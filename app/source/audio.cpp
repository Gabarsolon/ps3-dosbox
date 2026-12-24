// Sound output: a thread refills the blocks of the PS3 audio port from a ring
// buffer and converts to 48 kHz. The speed is adjusted by up to 0.5% to keep
// the buffer half full (idea from PSXONPS3's audio.c).
#include "app.h"
#include <string.h>
#include <audio/audio.h>
#include <sys/event_queue.h>
#include <sys/thread.h>

#define RING 8192	// stereo frames, power of two
#define TARGET 3072

static int16_t ring[RING * 2];
static volatile unsigned read_pos, write_pos;
static volatile bool running;
static u32 port;
static audioPortConfig config;
static sys_event_queue_t queue;
static sys_ipc_key_t queue_key;
static sys_ppu_thread_t thread;
static double source_step;

void audio_push(const int16_t* samples, size_t frames) {
	unsigned w = write_pos, space = RING - (w - read_pos);
	if (frames > space) frames = space;
	for (size_t i = 0; i < frames; i++) {
		unsigned k = (w + i) & (RING - 1);
		ring[k * 2] = samples[i * 2];
		ring[k * 2 + 1] = samples[i * 2 + 1];
	}
	__asm__ volatile("lwsync" : : : "memory");
	write_pos = w + frames;
}

static void fill_block(float* out) {
	static double fraction;
	static bool playing;
	unsigned w = write_pos, r = read_pos;
	__asm__ volatile("lwsync" : : : "memory");
	unsigned available = w - r;
	// after running dry, wait until there is some reserve again
	if (available >= TARGET) playing = true;
	double adjust = 0.005 * ((double)available - TARGET) / TARGET;
	if (adjust > 0.005) adjust = 0.005;
	const double step = source_step * (1.0 + adjust);
	for (int i = 0; i < AUDIO_BLOCK_SAMPLES; i++) {
		if (w - r < 3) playing = false;
		if (!playing) { out[i * 2] = out[i * 2 + 1] = 0; continue; }
		unsigned a = r & (RING - 1), b = (r + 1) & (RING - 1);
		float f = (float)fraction;
		out[i * 2] = (ring[a * 2] + (ring[b * 2] - ring[a * 2]) * f) * (1.f / 32768);
		out[i * 2 + 1] = (ring[a * 2 + 1] + (ring[b * 2 + 1] - ring[a * 2 + 1]) * f) * (1.f / 32768);
		fraction += step;
		while (fraction >= 1) { fraction -= 1; r++; }
	}
	__asm__ volatile("lwsync" : : : "memory");
	read_pos = r;
}

static void feeder(void*) {
	float* base = (float*)(uintptr_t)config.audioDataStart;
	volatile u64* index = (volatile u64*)(uintptr_t)config.readIndex;
	const u64 blocks = config.numBlocks;
	u64 last = *index;
	u64 next = (last + 4) % blocks;
	while (running) {
		sys_event_t event;
		sysEventQueueReceive(queue, &event, 100 * 1000);
		for (u64 now = *index; last != now; last = (last + 1) % blocks) {
			fill_block(base + next * 2 * AUDIO_BLOCK_SAMPLES);
			next = (next + 1) % blocks;
		}
	}
	sysThreadExit(0);
}

bool audio_open(double source_rate) {
	audioPortParam param;
	memset(&param, 0, sizeof(param));
	param.numChannels = AUDIO_PORT_2CH;
	param.numBlocks = AUDIO_BLOCK_8;
	param.level = 1.f;
	source_step = source_rate / 48000.0;
	int rc;
	if ((rc = audioInit()) || (rc = audioPortOpen(&param, &port)) || (rc = audioGetPortConfig(port, &config)) ||
		(rc = audioCreateNotifyEventQueue(&queue, &queue_key)) || (rc = audioSetNotifyEventQueue(queue_key))) {
		log_line("audio: start failed %08x", (unsigned)rc);
		return false;
	}
	sysEventQueueDrain(queue);
	memset((void*)(uintptr_t)config.audioDataStart, 0, config.numBlocks * 2 * AUDIO_BLOCK_SAMPLES * sizeof(float));
	running = true;
	if ((rc = sysThreadCreate(&thread, feeder, NULL, 100, 0x4000, THREAD_JOINABLE, (char*)"audio"))) {
		running = false;
		log_line("audio: thread failed %08x", (unsigned)rc);
		return false;
	}
	audioPortStart(port);
	log_line("audio: %.0f Hz source, %u blocks", source_rate, (unsigned)config.numBlocks);
	return true;
}

void audio_close(void) {
	if (!running) return;
	u64 result;
	running = false;
	sysThreadJoin(thread, &result);
	audioPortStop(port);
	audioRemoveNotifyEventQueue(queue_key);
	audioPortClose(port);
	sysEventQueueDestroy(queue, 0);
	audioQuit();
}
