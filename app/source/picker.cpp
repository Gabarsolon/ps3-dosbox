// File list shown before the emulator starts.
#include "app.h"
#include <algorithm>
#include <string>
#include <vector>
#include <dirent.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

#define WIDTH 640
#define HEIGHT 400
#define ROWS 36

struct Entry { std::string name, path; bool directory; };

static bool is_directory(const std::string& path) {
	struct stat s;
	return !stat(path.c_str(), &s) && S_ISDIR(s.st_mode);
}

static bool can_start(const std::string& name) {
	static const char* const extensions[] = {".exe", ".com", ".bat", ".conf", ".iso", ".cue", ".img"};
	size_t dot = name.rfind('.');
	if (dot == std::string::npos) return false;
	for (const char* e : extensions) if (!strcasecmp(name.c_str() + dot, e)) return true;
	return false;
}

static bool before(const Entry& a, const Entry& b) {
	if (a.directory != b.directory) return a.directory;
	return strcasecmp(a.name.c_str(), b.name.c_str()) < 0;
}

static std::vector<Entry> list_folder(const std::string& folder) {
	std::vector<Entry> list;
	if (folder.empty()) {
		// two shortcuts, then every drive
		static const char* const roots[] = {DATA_DIR, "/dev_hdd0/game/PS3DOSBOX/USRDIR/dos", "/dev_hdd0",
			"/dev_usb000", "/dev_usb001", "/dev_usb002", "/dev_usb003", "/dev_usb004", "/dev_usb005", "/dev_usb006",
			"/dev_usb007", "/dev_bdvd", "/dev_cf", "/dev_sd", "/dev_ms"};
		for (const char* r : roots) if (is_directory(r)) list.push_back({r, r, true});
		return list;
	}
	if (DIR* d = opendir(folder.c_str())) {
		while (struct dirent* e = readdir(d)) {
			if (e->d_name[0] == '.') continue;
			std::string path = folder + "/" + e->d_name;
			bool directory = is_directory(path);
			if (directory || can_start(e->d_name)) list.push_back({e->d_name, path, directory});
		}
		closedir(d);
	}
	std::sort(list.begin(), list.end(), before);
	return list;
}

bool pick_program(char* result, size_t size, const char* notice) {
	static uint32_t canvas[WIDTH * HEIGHT];
	std::string folder;
	std::vector<Entry> list = list_folder(folder);
	int selected = 0, repeat = 0;
	unsigned old = ~0u;
	while (app_running()) {
		Pad pad = pad_read(0);
		if (pad.ly < -80) pad.held |= PAD_UP;
		if (pad.ly > 80) pad.held |= PAD_DOWN;
		unsigned pressed = pad.held & ~old;
		// hold a direction to scroll
		const unsigned scroll = PAD_UP | PAD_DOWN | PAD_L1 | PAD_R1;
		if (pad.held & old & scroll) { if (++repeat > 20 && repeat % 3 == 0) pressed |= pad.held & scroll; }
		else repeat = 0;
		old = pad.held;

		const int count = (int)list.size();
		if (pressed & PAD_UP) selected--;
		if (pressed & PAD_DOWN) selected++;
		if (pressed & PAD_L1) selected -= ROWS;
		if (pressed & PAD_R1) selected += ROWS;
		if (selected >= count) selected = count - 1;
		if (selected < 0) selected = 0;
		if (pressed & PAD_SQUARE) { settings.core = (settings.core + 1) % 3; settings_save(); }
		if (pressed & PAD_TRIANGLE) { settings.cycles = (settings.cycles + 1) % 10; settings_save(); }
		if (pressed & PAD_SELECT) { settings.sound = (settings.sound + 1) % 4; settings_save(); }
		if ((pressed & PAD_CROSS) && count) {
			const Entry e = list[selected];
			if (!e.directory) { snprintf(result, size, "%s", e.path.c_str()); return true; }
			folder = e.path;
			list = list_folder(folder);
			selected = 0;
		} else if ((pressed & PAD_START) && !folder.empty()) {
			// a folder starts the DOS prompt with the folder as drive C
			snprintf(result, size, "%s", folder.c_str());
			return true;
		} else if ((pressed & PAD_CIRCLE) && !folder.empty()) {
			const std::vector<Entry> roots = list_folder("");
			bool root = false;
			for (const Entry& e : roots) root = root || e.path == folder;
			const std::string child = folder;
			folder = root ? "" : folder.substr(0, folder.rfind('/'));
			list = list_folder(folder);
			selected = 0;
			for (size_t i = 0; i < list.size(); i++) if (list[i].path == child) selected = (int)i;
		}

		for (uint32_t& p : canvas) p = 0x101030;
		const size_t pitch = WIDTH * 4;
		char line[128];
		draw_text(canvas, WIDTH, HEIGHT, pitch, 16, 16, "DOSBox for PS3 " APP_VERSION, 0xFFFFFF, 0x101030);
		draw_text(canvas, WIDTH, HEIGHT, pitch, 200, 16, notice, 0xFFC040, 0x101030);
		snprintf(line, sizeof(line), "%.75s", folder.empty() ? "Choose a folder" : folder.c_str());
		draw_text(canvas, WIDTH, HEIGHT, pitch, 16, 32, line, 0x80C0FF, 0x101030);
		if (list.empty()) {
			draw_text(canvas, WIDTH, HEIGHT, pitch, 16, 56, "Nothing to start here.", 0xC0C0C0, 0x101030);
			draw_text(canvas, WIDTH, HEIGHT, pitch, 16, 72, "Only folders, .exe .com .bat .conf .iso .cue and .img files are listed.",
				0xC0C0C0, 0x101030);
		}
		const int first = selected - selected % ROWS;
		for (int i = first; i < (int)list.size() && i < first + ROWS; i++) {
			snprintf(line, sizeof(line), " %.70s%s ", list[i].name.c_str(), list[i].directory ? "/" : "");
			draw_text(canvas, WIDTH, HEIGHT, pitch, 16, 48 + (i - first) * 8, line, list[i].directory ? 0xFFFF80 : 0xE0E0E0,
				i == selected ? 0x3050A0 : 0x101030);
		}
		snprintf(line, sizeof(line), "Square: CPU core = %-8s Triangle: cycles = %-6s Select: sound = %s",
			core_names[settings.core], cycle_names[settings.cycles], sound_names[settings.sound]);
		draw_text(canvas, WIDTH, HEIGHT, pitch, 16, 352, line, 0x80FF80, 0x101030);
		draw_text(canvas, WIDTH, HEIGHT, pitch, 16, 366, "Cross: start / open   Circle: back   Start: DOS prompt in this folder", 0xC0C0C0, 0x101030);
		draw_text(canvas, WIDTH, HEIGHT, pitch, 16, 380, "In DOS: R3 pad mode, Select keyboard, L3 frames per second, L3+R3 back here", 0xC0C0C0, 0x101030);
		video_present(canvas, WIDTH, HEIGHT, pitch, 4.f / 3.f, true);
#ifdef AUTOTEST
		extern void save_picture(const uint32_t* pixels, unsigned w, unsigned h, size_t pitch, const char* name);
		if (folder.empty()) {
			save_picture(canvas, WIDTH, HEIGHT, pitch, "drives.ppm");
			folder = "/dev_hdd0";
			list = list_folder(folder);
			continue;
		}
		save_picture(canvas, WIDTH, HEIGHT, pitch, "autotest.ppm");
		return false;
#endif
		usleep(8000);
	}
	return false;
}
