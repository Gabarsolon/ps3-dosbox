#include "app.h"
#include <stdio.h>

Settings settings = {0, 0, 0};
const char* const core_names[3] = {"dynamic", "auto", "normal"};
const char* const cycle_names[10] = {"auto", "max", "1000", "3000", "6000", "10000", "15000", "20000", "30000", "50000"};
const char* const sound_names[4] = {"sb16", "sbpro2", "sb2", "none"};

#define SETTINGS_FILE DATA_DIR "/ps3-dosbox.cfg"

void settings_load(void) {
	if (FILE* f = fopen(SETTINGS_FILE, "r")) {
		Settings s;
		if (fscanf(f, "core=%d cycles=%d sound=%d", &s.core, &s.cycles, &s.sound) == 3 && s.core >= 0 && s.core < 3 &&
			s.cycles >= 0 && s.cycles < 10 && s.sound >= 0 && s.sound < 4) settings = s;
		fclose(f);
	}
}

void settings_save(void) {
	if (FILE* f = fopen(SETTINGS_FILE, "w")) {
		fprintf(f, "core=%d cycles=%d sound=%d\n", settings.core, settings.cycles, settings.sound);
		fclose(f);
	}
}
