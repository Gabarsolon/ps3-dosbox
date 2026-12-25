// PS3 DOSBox frontend: shared declarations.
#ifndef PS3_DOSBOX_APP_H
#define PS3_DOSBOX_APP_H

#include <stdint.h>
#include <stddef.h>

#define APP_VERSION "0.4.1"
#define DATA_DIR "/dev_hdd0/dosbox"

// log.cpp: /dev_hdd0/dosbox/ps3-dosbox.log
void log_open(void);
void log_line(const char* fmt, ...) __attribute__((format(printf, 1, 2)));

// jit_probe.cpp: checks whether this console runs generated code.
// Returns true if it does; why explains a refusal.
bool jit_probe(const char** why);

// video.cpp
bool video_init(void);
// shows a picture, scaled to the given aspect ratio; skipped if the previous
// one is still waiting for the screen, unless wait is set
void video_present(const uint32_t* pixels, unsigned width, unsigned height, size_t pitch, float aspect,
	bool wait);
// lines of text over the game's pictures; NULL or "": none
enum { TEXT_TOP, TEXT_BOTTOM, TEXT_LINES };
void video_text(int line, const char* text);
// the last picture again, if only the text is new
void video_repeat(void);
// the same for a picture with a palette, drawn by an SPE; false if that is not possible
bool video_draw_init(void);
bool video_draw_indexed(const uint8_t* const* lines, unsigned width, unsigned height, bool twice,
	const uint32_t* palette, float aspect);
void video_close(void);
void draw_text(uint32_t* pixels, unsigned width, unsigned height, size_t pitch, int x, int y, const char* text,
	uint32_t color, uint32_t background);

// audio.cpp
bool audio_open(double source_rate);
void audio_push(const int16_t* samples, size_t frames);
void audio_close(void);

// input.cpp
enum {
	PAD_UP = 1 << 0, PAD_DOWN = 1 << 1, PAD_LEFT = 1 << 2, PAD_RIGHT = 1 << 3,
	PAD_CROSS = 1 << 4, PAD_CIRCLE = 1 << 5, PAD_SQUARE = 1 << 6, PAD_TRIANGLE = 1 << 7,
	PAD_L1 = 1 << 8, PAD_R1 = 1 << 9, PAD_L2 = 1 << 10, PAD_R2 = 1 << 11,
	PAD_L3 = 1 << 12, PAD_R3 = 1 << 13, PAD_START = 1 << 14, PAD_SELECT = 1 << 15
};
struct Pad { unsigned held; int lx, ly, rx, ry; };	// sticks -128..127
struct Mouse { int dx, dy; unsigned buttons; };
void input_init(void);
const Pad& pad_read(unsigned port);
void mouse_read(Mouse* mouse);		// movement since the last call
typedef void (*key_event_t)(bool down, unsigned retro_key);
void keyboard_poll(key_event_t event);

// settings.cpp: options the picker can change
struct Settings { int core, cycles, sound; };
extern Settings settings;
extern const char* const core_names[3];
extern const char* const cycle_names[10];
extern const char* const sound_names[4];
void settings_load(void);
void settings_save(void);

// picker.cpp: file list; returns false if the app should close
bool pick_program(char* path, size_t size, const char* notice);

// main.cpp
bool app_running(void);			// handles system events; false when the user quits

#endif
