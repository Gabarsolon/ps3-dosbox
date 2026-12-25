// Minimal libretro frontend for the tests: runs one DOS program without video
// or sound output and stops when the program ends.
//   runner <core: normal|simple|dynamic> <program> [max frames] [cycles]
//   runner script <file> [core] [folder for pictures]    see app/source/script.h
#include <sys/timeb.h>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <malloc.h>
#include "libretro.h"
#include <unistd.h>
#include "../../app/source/script.h"

static const char* core_name = "normal";
static const char* cycles = "20000";
void VGA_CountFrames(bool on);
unsigned VGA_CountedFrames(void);
static bool finished = false;
static bool verbose = false;
static Script script;
static bool scripted = false;
static retro_keyboard_event_t key_callback;
static int script_frame;

// EIPS=<file>: where the DOS program is at each millisecond, and when it shows another part of the video memory
#include "dosbox.h"
#include "regs.h"
#include "timer.h"
#include "vga.h"
#include "cpu.h"
static FILE* eips;
static void eip_tick(void) {
	if (script_frame >= 4300) fprintf(eips, "%d %x %x %d\n", script_frame, (unsigned)(SegPhys(cs) + reg_eip), (unsigned)vga.config.display_start, (int)CPU_IODelayRemoved);
}

static void log_message(enum retro_log_level level, const char* fmt, ...) {
	if (!verbose && level < RETRO_LOG_ERROR) return;
	va_list ap;
	va_start(ap, fmt);
	vfprintf(stderr, fmt, ap);
	va_end(ap);
}

// Test runs always see the same date: some games seed their random numbers with it.
extern "C" time_t __real_time(time_t* t);
extern "C" time_t __wrap_time(time_t* t) {
	const time_t now = scripted ? 850000000 + script_frame / 60 : __real_time(NULL);
	if (t) *t = now;
	return now;
}
extern "C" int __real_gettimeofday(struct timeval* tv, void* zone);
extern "C" int __wrap_gettimeofday(struct timeval* tv, void* zone) {
	if (!(scripted)) return __real_gettimeofday(tv, zone);
	tv->tv_sec = 850000000 + script_frame / 60;
	tv->tv_usec = script_frame % 60 * 16666;
	return 0;
}

extern "C" int __real_ftime(struct timeb* t);
extern "C" int __wrap_ftime(struct timeb* t) {		// the BIOS clock
	if (!scripted) return __real_ftime(t);
	memset(t, 0, sizeof(*t));
	t->time = 850000000 + script_frame / 60;
	t->millitm = script_frame % 60 * 16;
	return 0;
}

static bool environment(unsigned cmd, void* data) {
	switch (cmd) {
	case RETRO_ENVIRONMENT_GET_LOG_INTERFACE:
		((retro_log_callback*)data)->log = log_message;
		return true;
	case RETRO_ENVIRONMENT_GET_VARIABLE: {
		const char* const vars[][2] = {
			{"dosbox_svn_use_options", "true"},
			{"dosbox_svn_adv_options", "false"},
			{"dosbox_svn_exit_on_program_end", "true"},
			{"dosbox_svn_core_timing", "external"},
			{"dosbox_svn_cpu_type", "auto"},
			{"dosbox_svn_cpu_cycles_mode", "fixed"},
			{"dosbox_svn_cpu_cycles_multiplier", "1"},
			{"dosbox_svn_cpu_cycles_multiplier_fine", "1"},
			{"dosbox_svn_cpu_cycles_fine", "0"},
			{"dosbox_svn_memory_size", "16"},
			{"dosbox_svn_machine_type", "svga_s3"},
			{"dosbox_svn_sblaster_type", scripted ? script.sound : "none"},
			{"dosbox_svn_gus", "false"},
			{"dosbox_svn_virtual_keyboard", "false"},
			{"dosbox_svn_save_overlay", "false"},
		};
		retro_variable* var = (retro_variable*)data;
		var->value = NULL;
		if (!strcmp(var->key, "dosbox_svn_cpu_core")) var->value = core_name;
		if (!strcmp(var->key, "dosbox_svn_cpu_cycles")) var->value = cycles;
		for (auto& v : vars) if (!strcmp(var->key, v[0])) var->value = v[1];
		return var->value != NULL;
	}
	case RETRO_ENVIRONMENT_GET_SYSTEM_DIRECTORY:
	case RETRO_ENVIRONMENT_GET_SAVE_DIRECTORY:
		*(const char**)data = "/tmp";
		return true;
	case RETRO_ENVIRONMENT_SET_KEYBOARD_CALLBACK:
		key_callback = ((retro_keyboard_callback*)data)->callback;
		return true;
	case RETRO_ENVIRONMENT_SHUTDOWN:
		finished = true;
		return true;
	case RETRO_ENVIRONMENT_SET_PIXEL_FORMAT:
	case RETRO_ENVIRONMENT_SET_SYSTEM_AV_INFO:
	case RETRO_ENVIRONMENT_SET_GEOMETRY:
		return true;
	}
	return false;
}

static const void* last_frame;
static unsigned last_w, last_h;
static size_t last_pitch;
static void video(const void* data, unsigned w, unsigned h, size_t pitch) {
	if (data) { last_frame = data; last_w = w; last_h = h; last_pitch = pitch; }
}
static void audio(int16_t, int16_t) {}
static size_t audio_batch(const int16_t* data, size_t frames) { script.listen(data, frames); return frames; }
static void input_poll() {}
static int16_t input_state(unsigned port, unsigned device, unsigned, unsigned id) {
	if (!scripted || port || device != RETRO_DEVICE_MOUSE) return 0;
	int dx, dy, buttons;
	script.mouse(script_frame, dx, dy, buttons);
	return id == RETRO_DEVICE_ID_MOUSE_X ? dx : id == RETRO_DEVICE_ID_MOUSE_Y ? dy : id == RETRO_DEVICE_ID_MOUSE_LEFT ? buttons & 1 :
		id == RETRO_DEVICE_ID_MOUSE_RIGHT ? buttons >> 1 & 1 : 0;
}

// save the last picture as PPM
static void save_picture(const char* path) {
	FILE* f = last_frame ? fopen(path, "wb") : NULL;
	if (!f) return;
	fprintf(f, "P6\n%u %u\n255\n", last_w, last_h);
	for (unsigned y = 0; y < last_h; y++) {
		const unsigned* row = (const unsigned*)((const char*)last_frame + y * last_pitch);
		for (unsigned x = 0; x < last_w; x++) {
			fputc(row[x] >> 16, f); fputc(row[x] >> 8, f); fputc(row[x], f);
		}
	}
	fclose(f);
}

#if defined(__powerpc64__)
#include <signal.h>
#include <ucontext.h>
static void crash(int number, siginfo_t* info, void* context) {
	const unsigned long* regs = (const unsigned long*)((ucontext_t*)context)->uc_mcontext.gp_regs;
	fprintf(stderr, "signal %d, address %lx, code at %lx, ctr %lx, lr %lx\n", number, (long)info->si_addr, regs[32], regs[35], regs[36]);
	for (int i = 0; i < 32; i++) fprintf(stderr, "r%d=%lx%c", i, regs[i], i % 8 == 7 ? '\n' : ' ');
	const unsigned int* code = (const unsigned int*)(regs[32] & ~3ul);
	for (int i = -24; i < 8; i++) fprintf(stderr, "%08x%c", code[i], (i + 24) % 8 == 7 ? '\n' : ' ');
	_exit(1);
}

// PROFILE=file: samples of the program counter between the marks "race" and
// "raceend"; BLOCKLOG=file: all translated blocks
#include <sys/time.h>
static uint32_t samples[200000];
static volatile unsigned sample_count;
static void sample(int, siginfo_t*, void* context) {
	if (sample_count < 200000) samples[sample_count++] = ((ucontext_t*)context)->uc_mcontext.gp_regs[32];
}
extern FILE* drc_block_log;
extern unsigned drc_counts[1 << 20];
static void profile(bool on) {
	struct sigaction action = {};
	action.sa_sigaction = sample;
	action.sa_flags = SA_SIGINFO | SA_RESTART;
	sigaction(SIGPROF, &action, NULL);
	struct itimerval timer = {};
	timer.it_interval.tv_usec = timer.it_value.tv_usec = on ? 1000 : 0;
	setitimer(ITIMER_PROF, &timer, NULL);
	if (on) {
		memset(drc_counts, 0, sizeof(drc_counts));
		return;
	}
	FILE* f = fopen(getenv("PROFILE"), "w");
	for (unsigned i = 0; f && i < sample_count; i++) fprintf(f, "%x\n", samples[i]);
	if (f) fclose(f);
	// how often the blocks of BLOCKLOG ran
	if (getenv("COUNTS") && (f = fopen(getenv("COUNTS"), "w"))) {
		for (unsigned i = 0; i < 1 << 20; i++) if (drc_counts[i]) fprintf(f, "%u %u\n", i, drc_counts[i]);
		fclose(f);
	}
	// the generated code, for looking at the hot places
	if (getenv("PROFILE_CODE") && (f = fopen(getenv("PROFILE_CODE"), "wb"))) {
		fwrite((const void*)0xF400000, 1, 8 << 20, f);
		fclose(f);
	}
}
#else
static void profile(bool) {}
#endif

int main(int argc, char** argv) {
	if (argc < 3) return 2;
	core_name = argv[1];
	int max_frames = argc > 3 ? atoi(argv[3]) : 6000;
	if (argc > 4) cycles = argv[4];
	const char* program = argv[2];
	const char* folder = "/tmp";
	if (!strcmp(core_name, "script")) {
		if (!script.load(argv[2])) return 2;
		scripted = true;
		core_name = argc > 3 ? argv[3] : script.core;
		if (argc > 4) folder = argv[4];
		cycles = script.cycles;
		max_frames = script.frames;
		program = script.program;
		if (getenv("PROGRAM")) program = getenv("PROGRAM");
	}
	verbose = getenv("VERBOSE") != NULL;
	// the recompiler needs host memory below 2 GB: keep malloc on the heap
	mallopt(M_MMAP_THRESHOLD, 1 << 30);

	setvbuf(stdout, NULL, _IOLBF, 0);
#if defined(__powerpc64__)
	struct sigaction action = {};
	action.sa_sigaction = crash;
	action.sa_flags = SA_SIGINFO;
	sigaction(SIGSEGV, &action, NULL);
	sigaction(SIGILL, &action, NULL);
	sigaction(SIGBUS, &action, NULL);
#endif

#if defined(__powerpc64__)
	if (getenv("BLOCKLOG")) drc_block_log = fopen(getenv("BLOCKLOG"), "w");
#endif
	retro_set_environment(environment);
	retro_set_video_refresh(video);
	retro_set_audio_sample(audio);
	retro_set_audio_sample_batch(audio_batch);
	retro_set_input_poll(input_poll);
	retro_set_input_state(input_state);
	retro_init();
	retro_game_info game = {program, NULL, 0, NULL};
	if (!retro_load_game(&game)) return 3;
	retro_set_controller_port_device(0, RETRO_DEVICE_KEYBOARD);	// this registers the key callback
	clock_t start = clock();
	int frames = 0;
	while (!finished && frames < max_frames) {
		script_frame = frames;
		if (scripted) script.keys(frames, [](bool down, int key) { if (key_callback) key_callback(down, key, 0, 0); });
		const char* mark = scripted ? script.mark(frames) : NULL;
		if (getenv("COUNTFPS")) {
			VGA_CountFrames(true);
			if (mark) fprintf(stderr, "frame %d %s: %u pictures of the program\n", frames, mark, VGA_CountedFrames());
		}
		if (mark && getenv("PROFILE")) profile(!strcmp(mark, "race"));
		if (mark) fprintf(stderr, "frame %d %s: %.2f s, sound %d%%, hash %08x\n", frames, mark, double(clock() - start) / CLOCKS_PER_SEC, script.loudness(),
			last_frame ? Script::picture_hash((const uint32_t*)last_frame, last_w, last_h, last_pitch) : 0);
		retro_run();
		if (!frames && getenv("EIPS") && (eips = fopen(getenv("EIPS"), "w"))) TIMER_AddTickHandler(eip_tick);
		if (scripted && last_frame) {
			script.add_picture((const uint32_t*)last_frame, last_w, last_h, last_pitch);
			if (frames % 100 == 99) printf("%d %08x\n", frames, script.hash);
			if (getenv("FPS")) {	// how often the picture changes, 60 looks per second
				static uint32_t last;
				static int changes;
				const uint32_t hash = Script::picture_hash((const uint32_t*)last_frame, last_w, last_h, last_pitch);
				if (hash != last) changes++;
				last = hash;
				if (frames % 100 == 99) { fprintf(stderr, "FPS %d %.1f\n", frames, changes * .6); changes = 0; }
			}
			if (script.picture(frames)) {
				char file[600];
				snprintf(file, sizeof(file), "%s/%05d.ppm", folder, frames);
				save_picture(file);
			}
		}
		frames++;
	}
	double seconds = double(clock() - start) / CLOCKS_PER_SEC;
	if (getenv("PICTURE")) save_picture(getenv("PICTURE"));
	fprintf(stderr, "core=%s frames=%d seconds=%.2f %s\n", core_name, frames, seconds,
		finished ? "finished" : "TIMEOUT");
	fflush(NULL);
	_Exit(finished ? 0 : 1);
}
