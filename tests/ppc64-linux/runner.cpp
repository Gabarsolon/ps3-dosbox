// Minimal libretro frontend for the tests: runs one DOS program without video
// or sound output and stops when the program ends.
//   runner <core: normal|simple|dynamic> <program> [max frames] [cycles]
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <malloc.h>
#include "libretro.h"

static const char* core_name = "normal";
static const char* cycles = "20000";
static bool finished = false;
static bool verbose = false;

static void log_message(enum retro_log_level level, const char* fmt, ...) {
	if (!verbose && level < RETRO_LOG_ERROR) return;
	va_list ap;
	va_start(ap, fmt);
	vfprintf(stderr, fmt, ap);
	va_end(ap);
}

static bool environment(unsigned cmd, void* data) {
	switch (cmd) {
	case RETRO_ENVIRONMENT_GET_LOG_INTERFACE:
		((retro_log_callback*)data)->log = log_message;
		return true;
	case RETRO_ENVIRONMENT_GET_VARIABLE: {
		static const char* const vars[][2] = {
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
			{"dosbox_svn_sblaster_type", "none"},
			{"dosbox_svn_gus", "false"},
			{"dosbox_svn_virtual_keyboard", "false"},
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
static size_t audio_batch(const int16_t*, size_t frames) { return frames; }
static void input_poll() {}
static int16_t input_state(unsigned, unsigned, unsigned, unsigned) { return 0; }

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

int main(int argc, char** argv) {
	if (argc < 3) return 2;
	core_name = argv[1];
	int max_frames = argc > 3 ? atoi(argv[3]) : 6000;
	if (argc > 4) cycles = argv[4];
	verbose = getenv("VERBOSE") != NULL;
	// the recompiler needs host memory below 2 GB: keep malloc on the heap
	mallopt(M_MMAP_THRESHOLD, 1 << 30);

	retro_set_environment(environment);
	retro_set_video_refresh(video);
	retro_set_audio_sample(audio);
	retro_set_audio_sample_batch(audio_batch);
	retro_set_input_poll(input_poll);
	retro_set_input_state(input_state);
	retro_init();
	retro_game_info game = {argv[2], NULL, 0, NULL};
	if (!retro_load_game(&game)) return 3;
	clock_t start = clock();
	int frames = 0;
	while (!finished && frames < max_frames) { retro_run(); frames++; }
	double seconds = double(clock() - start) / CLOCKS_PER_SEC;
	if (getenv("PICTURE")) save_picture(getenv("PICTURE"));
	fprintf(stderr, "core=%s frames=%d seconds=%.2f %s\n", core_name, frames, seconds,
		finished ? "finished" : "TIMEOUT");
	fflush(NULL);
	_Exit(finished ? 0 : 1);
}
