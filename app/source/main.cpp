// PS3 DOSBox: a small libretro frontend around the DOSBox core.
#include "app.h"
#include "script.h"
#include <sys/timeb.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <sys/time.h>
#include <unistd.h>
#include <sys/process.h>
#include <sys/systime.h>
#include <sysutil/sysutil.h>
#include <cell/np/drm.h>
#include <cell/np/init.h>
#include <cell/sysmodule.h>
#include "libretro.h"

SYS_PROCESS_PARAM(1001, 0x100000);

extern bool VKBD_Visible(void);		// the core's on-screen keyboard
extern bool dosbox_exit;
extern int32_t CPU_CycleMax;

static bool quit, leave, finished;
static bool jit_ok;
static bool joystick_mode;
static int show_status;			// 0: nothing, 1: frames per second, 2: and the speed of the CPU
static char status[128], frame_rate[16];
static bool rate_known;			// frame_rate is for a whole second
static bool presented;			// this time there was a picture
static const char* message = "";
static uint64_t message_until;
static float aspect = 4.f / 3.f;
static retro_keyboard_event_t key_callback;
static const uint32_t* frame;		// last picture of the core
static unsigned frame_width, frame_height;
static size_t frame_pitch;
static Mouse mouse;
static Pad pad[2];
static Script script;			// see run_script()
static bool scripted;
static int script_frame;
static uint64_t video_time;

static void system_event(u64 event, u64, void*) {
	if (event == SYSUTIL_EXIT_GAME) quit = true;
}

bool app_running(void) {
	sysUtilCheckCallback();
	return !quit;
}

static void core_log(enum retro_log_level, const char* fmt, ...) {
	char line[512];
	va_list ap;
	va_start(ap, fmt);
	vsnprintf(line, sizeof(line), fmt, ap);
	va_end(ap);
	log_line("%s", line);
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
	if (!(scripted && script.cycles[0] <= '9')) return __real_gettimeofday(tv, zone);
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

static const char* option(const char* key) {
	static const char* const fixed[][2] = {
		{"use_options", "true"}, {"adv_options", "false"}, {"exit_on_program_end", "true"},
		{"core_timing", "internal_fixed"}, {"cpu_type", "auto"}, {"cpu_cycles_multiplier", "1"},
		{"cpu_cycles_multiplier_fine", "1"}, {"cpu_cycles_fine", "0"}, {"cpu_cycles_limit", "100%"},
		{"memory_size", "16"}, {"machine_type", "svga_s3"}, {"virtual_keyboard", "true"},
		{"aspect_correction", "true"}, {"scaler", "none"}, {"joystick_timed", "true"}, {"gus", "false"},
		{"emulated_mouse", "false"}, {"save_overlay", "false"},
	};
	const char* cycles = cycle_names[settings.cycles];
	if (scripted) cycles = script.cycles;
	const bool number = cycles[0] >= '0' && cycles[0] <= '9';
	if (strncmp(key, "dosbox_svn_", 11)) return NULL;
	key += 11;
	if (scripted) {
		if (!strcmp(key, "cpu_core") && jit_ok) return script.core;
		if (!strcmp(key, "sblaster_type")) return script.sound;
		if (!strcmp(key, "core_timing") && number) return "external";
	}
	if (!strcmp(key, "cpu_core")) return jit_ok ? core_names[settings.core] : "normal";
	if (!strcmp(key, "cpu_cycles_mode")) return number ? "fixed" : cycles;
	if (!strcmp(key, "cpu_cycles")) return number ? cycles : "3000";
	if (!strcmp(key, "sblaster_type")) return sound_names[settings.sound];
	for (auto& f : fixed) if (!strcmp(key, f[0])) return f[1];
	return NULL;
}

static bool environment(unsigned command, void* data) {
	switch (command) {
	case RETRO_ENVIRONMENT_GET_LOG_INTERFACE:
		((retro_log_callback*)data)->log = core_log;
		return true;
	case RETRO_ENVIRONMENT_GET_VARIABLE: {
		retro_variable* v = (retro_variable*)data;
		v->value = option(v->key);
		return v->value != NULL;
	}
	case RETRO_ENVIRONMENT_GET_SYSTEM_DIRECTORY:
	case RETRO_ENVIRONMENT_GET_SAVE_DIRECTORY:
		*(const char**)data = DATA_DIR;
		return true;
	case RETRO_ENVIRONMENT_SET_KEYBOARD_CALLBACK:
		key_callback = ((retro_keyboard_callback*)data)->callback;
		return true;
	case RETRO_ENVIRONMENT_SET_SYSTEM_AV_INFO:
		aspect = ((retro_system_av_info*)data)->geometry.aspect_ratio;
		return true;
	case RETRO_ENVIRONMENT_SET_GEOMETRY:
		aspect = ((retro_game_geometry*)data)->aspect_ratio;
		return true;
	case RETRO_ENVIRONMENT_SET_PIXEL_FORMAT:
		return true;
	case RETRO_ENVIRONMENT_SHUTDOWN:
		finished = true;
		return true;
	}
	return false;
}

static void video_refresh(const void* data, unsigned width, unsigned height, size_t pitch) {
	if (data) { frame = (const uint32_t*)data; frame_width = width; frame_height = height; frame_pitch = pitch; }
	const uint64_t start = sysGetSystemTime();
	const bool text = start < message_until || show_status;
	if (data) video_present(frame, frame_width, frame_height, frame_pitch, aspect, false);
	else if (text && !presented) video_repeat();
	presented = false;
	// for the next picture
	video_text(TEXT_TOP, show_status ? frame_rate : NULL);
	video_text(TEXT_BOTTOM, start < message_until ? message : show_status > 1 ? status : NULL);
	video_time += sysGetSystemTime() - start;
}

// Pictures with a palette go to an SPE, unless something is drawn over them.
extern bool (*ps3_draw_wanted)(void);
extern bool (*ps3_draw)(const uint8_t* const* lines, unsigned width, unsigned height, bool twice, const uint32_t* palette);
static bool spe_drawing;
static struct { const uint8_t* lines[768]; unsigned width, height; const uint32_t* palette; } drawn;
static int new_pictures;	// of the game, only counted while a test runs
static bool draw_wanted(void) {
	const bool wanted = spe_drawing && !VKBD_Visible();
	if (!wanted) drawn.height = 0;
	return wanted;
}
static bool draw_picture(const uint8_t* const* lines, unsigned width, unsigned height, bool twice, const uint32_t* palette) {
	const uint64_t start = sysGetSystemTime();
	const bool ok = video_draw_indexed(lines, width, height, twice, palette, aspect);
	video_time += sysGetSystemTime() - start;
	if (!ok) spe_drawing = false;
	presented = ok;
	if (scripted) {
		memcpy(drawn.lines, lines, height * sizeof(*lines));
		drawn.width = width;
		drawn.height = height;
		drawn.palette = palette;
		// some lines are enough to see whether the picture is new
		static uint32_t last;
		uint32_t hash = 2166136261u;
		for (unsigned y = 0; y < height; y += 8) {
			const uint32_t* row = (const uint32_t*)lines[y];
			for (unsigned x = 0; x < width / 4; x++) hash = (hash ^ row[x]) * 16777619u;
		}
		if (hash != last) new_pictures++;
		last = hash;
	}
	return ok;
}

// hash of the last picture, for comparing two test runs
static uint32_t picture_hash(void) {
	static uint32_t copy[1024 * 768];
	if (!drawn.height) return frame ? Script::picture_hash(frame, frame_width, frame_height, frame_pitch) : 0;
	for (unsigned y = 0; y < drawn.height; y++)
		for (unsigned x = 0; x < drawn.width; x++) copy[y * drawn.width + x] = drawn.palette[drawn.lines[y][x]];
	return Script::picture_hash(copy, drawn.width, drawn.height, drawn.width * 4);
}

static void audio_sample(int16_t, int16_t) {}
static size_t audio_batch(const int16_t* data, size_t frames) { audio_push(data, frames); return frames; }

static void send_key(bool down, unsigned key) {
	if (key_callback) key_callback(down, key, 0, 0);
}

void VGA_CountFrames(bool on);
unsigned VGA_CountedFrames(void);
static void set_status(int level) {
	show_status = level;
	rate_known = false;
	snprintf(frame_rate, sizeof(frame_rate), " -- fps");
	VGA_CountFrames(level != 0);
}

static void show_message(const char* text) {
	message = text;
	message_until = sysGetSystemTime() + 2000000;
}

static void poll_input(void) {
	if (scripted) return;
	static unsigned old;
	static unsigned sent;		// buttons whose key is held down
	static const struct { unsigned button, key; } keys[] = {
		{PAD_UP, RETROK_UP}, {PAD_DOWN, RETROK_DOWN}, {PAD_LEFT, RETROK_LEFT}, {PAD_RIGHT, RETROK_RIGHT},
		{PAD_SQUARE, RETROK_SPACE}, {PAD_TRIANGLE, RETROK_RETURN}, {PAD_L1, RETROK_LCTRL}, {PAD_R1, RETROK_LALT},
		{PAD_L2, RETROK_LSHIFT}, {PAD_R2, RETROK_y}, {PAD_START, RETROK_ESCAPE},
	};
	pad[0] = pad_read(0);
	pad[1] = pad_read(1);
	mouse_read(&mouse);
	keyboard_poll(send_key);

	const unsigned held = pad[0].held, pressed = held & ~old;
	old = held;
	if ((held & (PAD_L3 | PAD_R3)) == (PAD_L3 | PAD_R3)) leave = true;
	if (pressed & PAD_R3) {
		joystick_mode = !joystick_mode;
		show_message(joystick_mode ? "Pad: joystick" : "Pad: mouse and keys");
	}
	if (pressed & PAD_L3) set_status((show_status + 1) % 3);

	const bool as_keys = !VKBD_Visible();
	for (auto& k : keys) {
		// in joystick mode only Start keeps its key
		const bool down = as_keys && (held & k.button) && (!joystick_mode || k.button == PAD_START);
		if (down != ((sent & k.button) != 0)) {
			sent ^= k.button;
			send_key(down, k.key);
		}
	}
	if (as_keys && !joystick_mode) {
		// left stick moves the mouse, faster towards the edge
		static float rest_x, rest_y;
		const int x = pad[0].lx, y = pad[0].ly;
		if (abs(x) > 24) rest_x += x * abs(x) / 1400.f;
		if (abs(y) > 24) rest_y += y * abs(y) / 1400.f;
		mouse.dx += (int)rest_x;
		mouse.dy += (int)rest_y;
		rest_x -= (int)rest_x;
		rest_y -= (int)rest_y;
		if (held & PAD_CROSS) mouse.buttons |= 1;
		if (held & PAD_CIRCLE) mouse.buttons |= 2;
	}
}

static int16_t input_state(unsigned port, unsigned device, unsigned index, unsigned id) {
	if (device == RETRO_DEVICE_MOUSE && port == 0) {
		switch (id) {
		case RETRO_DEVICE_ID_MOUSE_X: return mouse.dx;
		case RETRO_DEVICE_ID_MOUSE_Y: return mouse.dy;
		case RETRO_DEVICE_ID_MOUSE_LEFT: return mouse.buttons & 1;
		case RETRO_DEVICE_ID_MOUSE_RIGHT: return (mouse.buttons >> 1) & 1;
		case RETRO_DEVICE_ID_MOUSE_MIDDLE: return (mouse.buttons >> 2) & 1;
		}
		return 0;
	}
	if (device != RETRO_DEVICE_JOYPAD || port > 1 || index) return 0;
	unsigned held = pad[port].held;
	if (port == 0 && !joystick_mode && !VKBD_Visible()) held &= PAD_SELECT;
	else {
		if (pad[port].lx < -64) held |= PAD_LEFT;
		if (pad[port].lx > 64) held |= PAD_RIGHT;
		if (pad[port].ly < -64) held |= PAD_UP;
		if (pad[port].ly > 64) held |= PAD_DOWN;
	}
	static const unsigned map[16] = {
		PAD_CROSS, PAD_SQUARE, PAD_SELECT, 0 /* Start is Esc */, PAD_UP, PAD_DOWN, PAD_LEFT, PAD_RIGHT,
		PAD_CIRCLE, PAD_TRIANGLE, PAD_L1, PAD_R1, PAD_L2, PAD_R2, 0, 0
	};
	if (id == RETRO_DEVICE_ID_JOYPAD_MASK) {
		int bits = 0;
		for (int i = 0; i < 16; i++) if (held & map[i]) bits |= 1 << i;
		return bits;
	}
	return id < 16 && (held & map[id]) ? 1 : 0;
}

// Runs a test script (/dev_hdd0/dosbox/test.txt, see script.h) as fast as
// possible and logs the time between its marks. With a fixed cycle number a
// run is repeatable: each frame is 1/60 s of DOS time.
extern unsigned long long ps3_time_cpu, ps3_time_draw, ps3_time_mix;
#ifdef BLOCKTIME
extern FILE* drc_block_log;
extern unsigned drc_counts[1 << 20], drc_times[1 << 20];
// between the marks "race" and "raceend"
static void block_times(bool start) {
	if (start) {
		memset(drc_counts, 0, sizeof(drc_counts));
		memset(drc_times, 0, sizeof(drc_times));
		return;
	}
	FILE* f = fopen(DATA_DIR "/times.txt", "w");
	if (!f) return;
	for (int i = 0; i < 1 << 20; i++) if (drc_counts[i] || drc_times[i]) fprintf(f, "%d %u %u\n", i, drc_counts[i], drc_times[i]);
	fclose(f);
}
#endif

extern uint32_t drc_watch, drc_watch_count;
extern double ps3_cycles;
static void run_script(void) {
	drc_watch = script.watch;
	VGA_CountFrames(true);
	set_status(script.show % 3);
	if (!script.show) VGA_CountFrames(script.watch != 0);
#ifdef BLOCKTIME
	drc_block_log = fopen(DATA_DIR "/blocks.txt", "w");
	if (drc_block_log) setvbuf(drc_block_log, NULL, _IOFBF, 1 << 20);
#endif
	const double ticks = sysGetTimebaseFrequency() / 1e6;
	uint64_t start = sysGetSystemTime(), slowest = 0;
	uint64_t cpu0 = 0, draw0 = 0, mix0 = 0;
	double cycles = ps3_cycles;
	int first = 0;
	new_pictures = 0;
	for (int n = 0; n <= script.frames && app_running() && !finished; n++) {
		const char* mark = n == script.frames ? "end" : script.mark(n);
		if (mark && n) {
			const uint64_t now = sysGetSystemTime();
			const double all = now - start, pictures = VGA_CountedFrames() / all * 1e6;
			log_line("test %s: frames %d-%d, %.2f s, %.1f%% speed, slowest frame %.1f ms, cpu %.1f%%, picture %.1f%%, "
				"drawing %.1f%%, mixing %.1f%%, %.0f cycles/ms, %.1f changes/s, %.1f runs/s of the watched code, %.1f pictures/s, hash %08x", mark, first, n, all / 1e6, (n - first) / 60. / all * 1e8, slowest / 1000.,
				(ps3_time_cpu - cpu0) / ticks / all * 100, video_time / all * 100, (ps3_time_draw - draw0) / ticks / all * 100,
				(ps3_time_mix - mix0) / ticks / all * 100, (ps3_cycles - cycles) / ((n - first) * 1000 / 60.),
				new_pictures / all * 1e6, drc_watch_count / all * 1e6, pictures, picture_hash());
			if (show_status) snprintf(frame_rate, sizeof(frame_rate), "%3.0f fps", pictures);
			snprintf(status, sizeof(status), "%s, %.0f cycles/ms", mark, (ps3_cycles - cycles) / ((n - first) * 1000 / 60.));
			first = n;
			start = sysGetSystemTime();
			slowest = video_time = 0;
			cpu0 = ps3_time_cpu; draw0 = ps3_time_draw; mix0 = ps3_time_mix;
			cycles = ps3_cycles;
			new_pictures = 0;
			drc_watch_count = 0;
		}
		if (n == script.frames) break;
#ifdef BLOCKTIME
		if (mark && !strcmp(mark, "race")) block_times(true);
		if (mark && !strcmp(mark, "raceend")) block_times(false);
#endif
		if (script.show == 3 && n % 120 == 0) set_status(n / 120 % 3);
		script_frame = n;
		script.keys(n, [](bool down, int key) { send_key(down, key); });
		const uint64_t before = sysGetSystemTime();
		retro_run();
		const uint64_t time = sysGetSystemTime() - before;
		if (time > slowest) slowest = time;
		if (n == 0) retro_set_controller_port_device(0, RETRO_DEVICE_KEYBOARD);
	}
#ifdef BLOCKTIME
	if (drc_block_log) fclose(drc_block_log);
	drc_block_log = NULL;
#endif
	log_line("test done");
}

static void run_emulator(const char* path) {
	log_line("start: %s, core %s, cycles %s", path, option("dosbox_svn_cpu_core"),
		scripted ? script.cycles : cycle_names[settings.cycles]);
	retro_set_environment(environment);
	retro_set_video_refresh(video_refresh);
	retro_set_audio_sample(audio_sample);
	retro_set_audio_sample_batch(audio_batch);
	retro_set_input_poll(poll_input);
	retro_set_input_state(input_state);
	spe_drawing = video_draw_init();
	ps3_draw = draw_picture;
	ps3_draw_wanted = draw_wanted;
	retro_init();
	retro_game_info game = {path, NULL, 0, NULL};
	if (!retro_load_game(&game)) { log_line("the core did not start"); return; }
	retro_system_av_info av;
	retro_get_system_av_info(&av);
	aspect = av.geometry.aspect_ratio;
	audio_open(av.timing.sample_rate);

	if (scripted) { run_script(); audio_close(); return; }

	uint64_t since = sysGetSystemTime();
	unsigned frames = 0, seconds = 0;
	while (app_running() && !leave && !finished) {
		retro_run();
		if (frames == 0 && seconds == 0) retro_set_controller_port_device(0, RETRO_DEVICE_JOYPAD);
		frames++;
		const uint64_t now = sysGetSystemTime();
		if (now - since >= 1000000) {
			snprintf(status, sizeof(status), "%s core, %d cycles/ms, %u%% speed", option("dosbox_svn_cpu_core"),
				(int)CPU_CycleMax, (unsigned)(frames * 100000000ull / 60 / (now - since)));
			if (show_status) {
				const unsigned pictures = VGA_CountedFrames();
				if (rate_known) snprintf(frame_rate, sizeof(frame_rate), "%3u fps", (unsigned)((pictures * 1000000ull + 500000) / (now - since)));
				rate_known = true;
			}
			if (++seconds % 10 == 1) log_line("%s", status);
			frames = 0;
			since = now;
#ifdef AUTOTEST
			extern unsigned autotest_seconds(void);
			if (seconds >= autotest_seconds()) leave = true;
#endif
		}
	}
	log_line("stop: quit=%d leave=%d finished=%d", quit, leave, finished);
	audio_close();
}

#ifdef AUTOTEST
// Test builds only. autotest.txt holds the core number, the cycles number, the
// seconds to run and the program, or "list" to draw the file list once; the last
// DOS picture (autotest.ppm) and TV picture (screen.ppm) are saved.
static unsigned test_seconds;
unsigned autotest_seconds(void) { return test_seconds; }
static bool autotest(char* path, size_t size) {
	FILE* f = fopen(DATA_DIR "/autotest.txt", "r");
	if (!f) return false;
	char line[512] = "";
	const bool ok = fscanf(f, "%d %d %u %511[^\r\n]", &settings.core, &settings.cycles, &test_seconds, line) == 4;
	fclose(f);
	snprintf(path, size, "%s", line);
	return ok;
}
void video_save_screen(void);
void save_picture(const uint32_t* pixels, unsigned w, unsigned h, size_t pitch, const char* name) {
	char file[64];
	snprintf(file, sizeof(file), DATA_DIR "/%s", name);
	FILE* f = fopen(file, "wb");
	if (!f) return;
	fprintf(f, "P6\n%u %u\n255\n", w, h);
	for (unsigned y = 0; y < h; y++) {
		const uint32_t* row = (const uint32_t*)((const char*)pixels + y * pitch);
		static unsigned char line[1920 * 3];
		for (unsigned x = 0; x < w; x++) { line[x * 3] = row[x] >> 16; line[x * 3 + 1] = row[x] >> 8; line[x * 3 + 2] = row[x]; }
		fwrite(line, 3, w, f);
	}
	fclose(f);
}
#endif

// The core cannot be started twice in one process: start the app again.
static void restart(void) {
	static const char self[] = "/dev_hdd0/game/PS3DOSBOX/USRDIR/EBOOT.BIN";
	static uint8_t pool[128 * 1024] __attribute__((aligned(16)));
	log_line("restart");
	// The file is signed as an application of the hard disk, which needs its own call.
	// These calls only come back if they fail.
	int rc = cellSysmoduleLoadModule(CELL_SYSMODULE_SYSUTIL_NP);
	log_line("restart: module %08x", (unsigned)rc);
	rc = sceNpDrmProcessExitSpawn2(NULL, self, NULL, NULL, 0, 0, 1001, SYS_PROCESS_SPAWN_STACK_SIZE_1M);
	log_line("restart: first try %08x", (unsigned)rc);
	rc = sceNpInit(sizeof(pool), pool);
	log_line("restart: init %08x", (unsigned)rc);
	rc = sceNpDrmProcessExitSpawn2(NULL, self, NULL, NULL, 0, 0, 1001, SYS_PROCESS_SPAWN_STACK_SIZE_1M);
	log_line("restart: second try %08x", (unsigned)rc);
	sysProcessExitSpawn2(self, NULL, NULL, NULL, 0, 1001, SYS_PROCESS_SPAWN_STACK_SIZE_1M);
}

int main(void) {
	static char path[1024];
	log_open();
	log_line("PS3 DOSBox " APP_VERSION);
	sysUtilRegisterCallback(SYSUTIL_EVENT_SLOT0, system_event, NULL);
	if (!video_init()) return 1;
	input_init();
	settings_load();
	const char* why;
	jit_ok = jit_probe(&why);
	log_line("recompiler: %s%s", jit_ok ? "available" : "NOT available: ", why);
	static char notice[128];
	snprintf(notice, sizeof(notice), "%s%.50s", jit_ok ? "Recompiler works on this console" : "Interpreter only: ", why);
#ifdef AUTOTEST
	if (!autotest(path, sizeof(path))) return 1;
	if (!strcmp(path, "list")) pick_program(path, sizeof(path), notice);
	else {
		run_emulator(path);
		save_picture(frame, frame_width, frame_height, frame_pitch, "autotest.ppm");
		video_save_screen();
	}
	log_line("autotest done");
	quit = true;
#else
	// a test script runs once
	scripted = script.load(DATA_DIR "/test.txt");
	if (scripted) {
		remove(DATA_DIR "/test.txt");
		run_emulator(script.program);
		if (script.restart) rename(DATA_DIR "/again.txt", DATA_DIR "/test.txt");
		else quit = true;
	} else if (pick_program(path, sizeof(path), notice)) run_emulator(path);
#endif
	video_close();
	if (!quit) restart();
	// skip the static destructors: the emulator thread was not unwound
	_exit(0);
}
