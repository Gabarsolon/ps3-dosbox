// Shared by the app and the SPU program that draws pictures.
#ifndef PS3_DOSBOX_DRAW_JOB_H
#define PS3_DOSBOX_DRAW_JOB_H

#include <stdint.h>

#define DRAW_MAX_WIDTH 1024
#define DRAW_MAX_LINES 768
#define DRAW_SIGNAL_JOB 1	// anything else ends the program

typedef struct {
	uint32_t lines;		// address of the table with the address of each line
	uint32_t palette;	// address of 256 colours, 0x00RRGGBB
	uint32_t to;		// where the picture goes, without gaps between the lines
	uint32_t label;		// receives number when the picture is complete
	uint32_t number;
	uint32_t width;		// source pixels, a multiple of 8
	uint32_t height;
	uint32_t twice;		// 1: every pixel twice
	uint32_t unused[24];
} DrawJob;

#endif
