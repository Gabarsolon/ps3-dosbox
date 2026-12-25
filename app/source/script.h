// Test script, shared by the PS3 application and the Linux test runner.
//   core dynamic|normal      cycles 30000        frames 1200
//   program /path/GAME.EXE
//   key 300 28               press the key at frame 300, release 6 frames later
//   hold 400 200 72          hold the key from frame 400 for 200 frames
//   mouse 300 10 40 -20      move the mouse by 40, -20 in each of 10 frames
//   click 320 1              press the left button (2: right) for 6 frames
//   picture 500              save the picture of frame 500
//   mark 600 race            start of a named part, for the timings
// Keys are libretro key codes (enum retro_key).
#ifndef PS3_DOSBOX_SCRIPT_H
#define PS3_DOSBOX_SCRIPT_H

#include <stdint.h>
#include <stdio.h>
#include <string.h>

struct Script {
	char core[16], cycles[16], sound[16], program[512];
	int frames;
	struct Event { char kind; int frame, length, key, dy; char name[24]; } events[256];
	int count;
	uint32_t hash;		// over all pictures
	int show;			// "show 1" or "show 2": like L3 on the pad; 3: L3 every two seconds
	bool restart;		// "restart": start the app again at the end, with again.txt as the next script
	unsigned watch;		// address of code that the game runs once per picture

	bool load(const char* file) {
		memset(this, 0, sizeof(*this));
		strcpy(core, "dynamic");
		strcpy(cycles, "20000");
		strcpy(sound, "sb16");
		frames = 600;
		hash = 2166136261u;
		FILE* f = fopen(file, "r");
		if (!f) return false;
		char line[600];
		while (fgets(line, sizeof(line), f)) {
			line[strcspn(line, "\r\n")] = 0;
			Event e;
			memset(&e, 0, sizeof(e));
			if (sscanf(line, "core %15s", core) == 1 || sscanf(line, "cycles %15s", cycles) == 1 ||
				sscanf(line, "sound %15s", sound) == 1 || sscanf(line, "frames %d", &frames) == 1 ||
				sscanf(line, "watch %x", &watch) == 1 || sscanf(line, "show %d", &show) == 1 || (!strncmp(line, "restart", 7) && (restart = true)) || sscanf(line, "program %511[^\n]", program) == 1) continue;
			if (sscanf(line, "key %d %d", &e.frame, &e.key) == 2) { e.kind = 'k'; e.length = 6; }
			else if (sscanf(line, "hold %d %d %d", &e.frame, &e.length, &e.key) == 3) e.kind = 'k';
			else if (sscanf(line, "mouse %d %d %d %d", &e.frame, &e.length, &e.key, &e.dy) == 4) e.kind = 'x';
			else if (sscanf(line, "click %d %d", &e.frame, &e.key) == 2) { e.kind = 'c'; e.length = 6; }
			else if (sscanf(line, "picture %d", &e.frame) == 1) e.kind = 'p';
			else if (sscanf(line, "mark %d %23s", &e.frame, e.name) == 2) e.kind = 'm';
			if (e.kind && count < 256) events[count++] = e;
		}
		fclose(f);
		return program[0] != 0;
	}
	// calls key(down, code) for the events of a frame
	template <class F> void keys(int frame, F key) const {
		for (int i = 0; i < count; i++) {
			const Event& e = events[i];
			if (e.kind != 'k') continue;
			if (e.frame == frame) key(true, e.key);
			if (e.frame + e.length == frame) key(false, e.key);
		}
	}
	// movement and buttons of the mouse in a frame
	void mouse(int frame, int& dx, int& dy, int& buttons) const {
		dx = dy = buttons = 0;
		for (int i = 0; i < count; i++) {
			const Event& e = events[i];
			if (frame < e.frame || frame >= e.frame + e.length) continue;
			if (e.kind == 'x') { dx += e.key; dy += e.dy; }
			if (e.kind == 'c') buttons |= e.key;
		}
	}
	// loudest sample since the last call, in percent: 0 means that the game is silent
	int peak;
	void listen(const int16_t* samples, size_t frames) {
		for (size_t i = 0; i < frames * 2; i++) {
			const int v = samples[i] < 0 ? -samples[i] : samples[i];
			if (v > peak) peak = v;
		}
	}
	int loudness(void) { const int v = peak * 100 / 32768; peak = 0; return v; }
	bool picture(int frame) const {
		for (int i = 0; i < count; i++) if (events[i].kind == 'p' && events[i].frame == frame) return true;
		return false;
	}
	const char* mark(int frame) const {
		for (int i = 0; i < count; i++) if (events[i].kind == 'm' && events[i].frame == frame) return events[i].name;
		return NULL;
	}
	// for comparing two runs: hash over one picture
	static uint32_t picture_hash(const uint32_t* pixels, unsigned w, unsigned h, size_t pitch) {
		uint32_t hash = 2166136261u;
		for (unsigned y = 0; y < h; y++) {
			const uint32_t* row = (const uint32_t*)((const char*)pixels + y * pitch);
			for (unsigned x = 0; x < w; x++) hash = (hash ^ (row[x] & 0xFFFFFF)) * 16777619u;
		}
		return hash;
	}
	void add_picture(const uint32_t* pixels, unsigned w, unsigned h, size_t pitch) {
		for (unsigned y = 0; y < h; y++) {
			const uint32_t* row = (const uint32_t*)((const char*)pixels + y * pitch);
			for (unsigned x = 0; x < w; x++) hash = (hash ^ (row[x] & 0xFFFFFF)) * 16777619u;
		}
	}
};

#endif
