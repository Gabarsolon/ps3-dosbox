// Picture output: the RSX scales the DOS picture with its 2D engine.
#include "app.h"
#include <malloc.h>
#include <string.h>
#include <unistd.h>
#include <cell/gcm.h>
#include <rsx/rsx.h>
#include <sysutil/video.h>

#define HOST_SIZE (1024 * 1024)
#define MAX_WIDTH 1024
#define MAX_HEIGHT 768

extern unsigned char int10_font_08[256 * 8];	// the core's VGA font

static uint32_t* screen[2];
static uint32_t screen_offset[2];
static uint32_t* source[2];
static uint32_t source_offset[2];
static unsigned screen_width, screen_height;
static bool wide;
static int back;
static bool pending;
static int clear_frames;
static unsigned last_width, last_height;
static float last_aspect;

bool video_init(void) {
	void* host = memalign(1024 * 1024, HOST_SIZE);
	if (!host || cellGcmInit(0x80000, HOST_SIZE, host)) { log_line("video: GCM init failed"); return false; }
	videoState state;
	videoResolution resolution;
	memset(&state, 0, sizeof(state));
	if (videoGetState(0, 0, &state) || videoGetResolution(state.displayMode.resolution, &resolution)) {
		log_line("video: no display mode");
		return false;
	}
	screen_width = resolution.width;
	screen_height = resolution.height;
	wide = state.displayMode.aspect == VIDEO_ASPECT_16_9;
	videoConfiguration config;
	memset(&config, 0, sizeof(config));
	config.resolution = state.displayMode.resolution;
	config.format = VIDEO_BUFFER_FORMAT_XRGB;
	config.pitch = screen_width * 4;
	int rc = videoConfigure(0, &config, NULL, 0);
	log_line("video: %ux%u %s, configure %08x", screen_width, screen_height, wide ? "16:9" : "4:3", (unsigned)rc);
	if (rc) return false;
	cellGcmSetFlipMode(GCM_FLIP_VSYNC);
	for (int i = 0; i < 2; i++) {
		screen[i] = (uint32_t*)rsxMemalign(64, screen_width * screen_height * 4);
		source[i] = (uint32_t*)rsxMemalign(64, MAX_WIDTH * MAX_HEIGHT * 4);
		if (!screen[i] || !source[i] || cellGcmAddressToOffset(screen[i], &screen_offset[i]) ||
			cellGcmAddressToOffset(source[i], &source_offset[i]) ||
			cellGcmSetDisplayBuffer(i, screen_offset[i], screen_width * 4, screen_width, screen_height)) {
			log_line("video: no memory for the buffers");
			return false;
		}
		memset(screen[i], 0, screen_width * screen_height * 4);
	}
	cellGcmResetFlipStatus();
	return true;
}

void draw_text(uint32_t* pixels, unsigned width, unsigned height, size_t pitch, int x, int y, const char* text,
		uint32_t color, uint32_t background) {
	for (; *text; text++, x += 8) {
		if (x < 0 || y < 0 || x + 8 > (int)width || y + 8 > (int)height) return;
		const unsigned char* glyph = &int10_font_08[(unsigned char)*text * 8];
		for (int row = 0; row < 8; row++) {
			uint32_t* out = (uint32_t*)((char*)pixels + (y + row) * pitch) + x;
			for (int col = 0; col < 8; col++) out[col] = (glyph[row] & (0x80 >> col)) ? color : background;
		}
	}
}

void video_present(const uint32_t* pixels, unsigned width, unsigned height, size_t pitch, float aspect,
		const char* status, bool wait) {
	if (!pixels || !width || !height || width > MAX_WIDTH || height > MAX_HEIGHT) return;
	if (pending) {
		int timeout = 100;
		while (cellGcmGetFlipStatus() != 0) {
			if (!wait || !timeout--) return;
			usleep(1000);
		}
		pending = false;
	}
	if (width != last_width || height != last_height || aspect != last_aspect) {
		last_width = width;
		last_height = height;
		last_aspect = aspect;
		clear_frames = 2;
	}
	if (clear_frames) {
		memset(screen[back], 0, screen_width * screen_height * 4);
		clear_frames--;
	}
	uint32_t* to = source[back];
	for (unsigned y = 0; y < height; y++)
		memcpy(to + y * width, (const char*)pixels + y * pitch, width * 4);
	if (status && *status) draw_text(to, width, height, width * 4, 0, height - 8, status, 0xFFFFFF, 0x000060);

	// largest picture with the wanted shape; pixels are not square in SD modes
	if (aspect < 0.5f || aspect > 3.f) aspect = 4.f / 3.f;
	float shape = (wide ? 16.f / 9.f : 4.f / 3.f);
	unsigned out_width = screen_width, out_height = screen_height;
	if (aspect < shape) out_width = (unsigned)(screen_width * aspect / shape) & ~1u;
	else out_height = (unsigned)(screen_height * shape / aspect) & ~1u;

	gcmTransferScale scale;
	gcmTransferSurface surface;
	memset(&scale, 0, sizeof(scale));
	memset(&surface, 0, sizeof(surface));
	scale.conversion = GCM_TRANSFER_CONVERSION_TRUNCATE;
	scale.format = GCM_TRANSFER_SCALE_FORMAT_X8R8G8B8;
	scale.operation = GCM_TRANSFER_OPERATION_SRCCOPY;
	scale.origin = GCM_TRANSFER_ORIGIN_CORNER;
	scale.interp = GCM_TRANSFER_INTERPOLATOR_LINEAR;
	scale.clipX = scale.outX = (screen_width - out_width) / 2;
	scale.clipY = scale.outY = (screen_height - out_height) / 2;
	scale.clipW = scale.outW = out_width;
	scale.clipH = scale.outH = out_height;
	scale.ratioX = rsxGetFixedSint32((float)width / out_width);
	scale.ratioY = rsxGetFixedSint32((float)height / out_height);
	scale.inW = width;
	scale.inH = height;
	scale.pitch = width * 4;
	scale.offset = source_offset[back];
	surface.format = GCM_TRANSFER_SURFACE_FORMAT_A8R8G8B8;
	surface.pitch = screen_width * 4;
	surface.offset = screen_offset[back];
	__asm__ volatile("sync" : : : "memory");
	gcmContextData* context = (gcmContextData*)CELL_GCM_CURRENT;
	rsxSetTransferScaleMode(context, GCM_TRANSFER_LOCAL_TO_LOCAL, GCM_TRANSFER_SURFACE);
	rsxSetTransferScaleSurface(context, &scale, &surface);
	cellGcmResetFlipStatus();
	if (cellGcmSetFlip(CELL_GCM_CURRENT, back) != 0) return;
	cellGcmFlush(CELL_GCM_CURRENT);
	cellGcmSetWaitFlip(CELL_GCM_CURRENT);
	pending = true;
	back ^= 1;
}

#ifdef AUTOTEST
void save_picture(const uint32_t* pixels, unsigned w, unsigned h, size_t pitch, const char* name);
void video_save_screen(void) {
	usleep(100000);
	save_picture(screen[back ^ 1], screen_width, screen_height, screen_width * 4, "screen.ppm");
}
#endif
