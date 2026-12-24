// Runs on an SPE: turns the finished DOS picture (one byte per pixel and a
// palette) into RGB in video memory. See video_draw_indexed() in video.cpp.
#include <stdint.h>
#include <spu_intrinsics.h>
#include <spu_mfcio.h>
#include <sys/spu_thread.h>
#include "draw_job.h"

#define TAG_LOAD(i) (i)			// one tag per line buffer
#define TAG_STORE(i) (4 + (i))
#define TAG_JOB 8

static DrawJob job __attribute__((aligned(128)));
static uint32_t palette[256] __attribute__((aligned(128)));
static uint32_t lines[DRAW_MAX_LINES] __attribute__((aligned(128)));
static uint8_t in[2][DRAW_MAX_WIDTH + 256] __attribute__((aligned(128)));
static vec_uint4 out[2][DRAW_MAX_WIDTH / 4] __attribute__((aligned(128)));

static void wait_tag(unsigned tag) {
	mfc_write_tag_mask(1 << tag);
	mfc_read_tag_status_all();
}

static void load(int i, uint32_t from, unsigned bytes) {
	const unsigned head = from & 127;
	mfc_get(in[i], from - head, (head + bytes + 127) & ~127u, TAG_LOAD(i), 0, 0);
}

static void convert(vec_uint4* to, const uint8_t* from, unsigned pixels, unsigned twice) {
	unsigned x;
	if (twice) {
		for (x = 0; x < pixels; x += 4, to += 2) {
			const uint32_t a = palette[from[x]], b = palette[from[x + 1]], c = palette[from[x + 2]], d = palette[from[x + 3]];
			to[0] = (vec_uint4){a, a, b, b};
			to[1] = (vec_uint4){c, c, d, d};
		}
	} else {
		for (x = 0; x < pixels; x += 4, to++)
			*to = (vec_uint4){palette[from[x]], palette[from[x + 1]], palette[from[x + 2]], palette[from[x + 3]]};
	}
}

int main(uint64_t job_ea, uint64_t unused1, uint64_t unused2, uint64_t unused3) {
	static uint32_t label[4] __attribute__((aligned(16)));
	(void)unused1; (void)unused2; (void)unused3;
	while (spu_read_signal1() == DRAW_SIGNAL_JOB) {
		mfc_get(&job, job_ea, sizeof(job), TAG_JOB, 0, 0);
		wait_tag(TAG_JOB);
		mfc_get(palette, job.palette, sizeof(palette), TAG_JOB, 0, 0);
		mfc_get(lines, job.lines, sizeof(lines), TAG_JOB, 0, 0);
		wait_tag(TAG_JOB);
		const unsigned bytes = (job.width << job.twice) * 4;
		uint32_t to = job.to;
		if (job.height) load(0, lines[0], job.width);
		for (unsigned y = 0; y < job.height; y++, to += bytes) {
			const int i = y & 1;
			if (y + 1 < job.height) load(!i, lines[y + 1], job.width);
			mfc_write_tag_mask(1 << TAG_LOAD(i) | 1 << TAG_STORE(i));
			mfc_read_tag_status_all();
			convert(out[i], in[i] + (lines[y] & 127), job.width, job.twice);
			mfc_put(out[i], to, bytes, TAG_STORE(i), 0, 0);
		}
		mfc_write_tag_mask(1 << TAG_STORE(0) | 1 << TAG_STORE(1));
		mfc_read_tag_status_all();
		// tells the RSX that the picture is complete
		label[(job.label >> 2) & 3] = job.number;
		mfc_put((char*)label + (job.label & 15), job.label, 4, TAG_JOB, 0, 0);
		wait_tag(TAG_JOB);
	}
	sys_spu_thread_exit(0);		// returning from main() is a fatal stop code and hangs the join
	return 0;
}
