// Controllers, USB keyboard and USB mouse.
#include "app.h"
#include <string.h>
#include <io/kb.h>
#include <io/mouse.h>
#include <io/pad.h>
#include "libretro.h"

static Pad pads[2];

void input_init(void) {
	int pad = ioPadInit(7), keyboard = ioKbInit(2), mouse = ioMouseInit(2);
	log_line("input: pad %08x keyboard %08x mouse %08x", (unsigned)pad, (unsigned)keyboard, (unsigned)mouse);
}

const Pad& pad_read(unsigned port) {
	padInfo info;
	unsigned found = 0;
	if (port > 1 || ioPadGetInfo(&info)) return pads[port & 1];
	for (int i = 0; i < 7; i++) {
		if (!info.status[i] || found++ != port) continue;
		padData d;
		// no data means that nothing changed
		if (ioPadGetData(i, &d) || d.len <= 0) return pads[port];
		Pad& p = pads[port];
		p.held = (d.BTN_UP ? PAD_UP : 0) | (d.BTN_DOWN ? PAD_DOWN : 0) | (d.BTN_LEFT ? PAD_LEFT : 0) |
			(d.BTN_RIGHT ? PAD_RIGHT : 0) | (d.BTN_CROSS ? PAD_CROSS : 0) | (d.BTN_CIRCLE ? PAD_CIRCLE : 0) |
			(d.BTN_SQUARE ? PAD_SQUARE : 0) | (d.BTN_TRIANGLE ? PAD_TRIANGLE : 0) | (d.BTN_L1 ? PAD_L1 : 0) |
			(d.BTN_R1 ? PAD_R1 : 0) | (d.BTN_L2 ? PAD_L2 : 0) | (d.BTN_R2 ? PAD_R2 : 0) | (d.BTN_L3 ? PAD_L3 : 0) |
			(d.BTN_R3 ? PAD_R3 : 0) | (d.BTN_START ? PAD_START : 0) | (d.BTN_SELECT ? PAD_SELECT : 0);
		p.lx = (int)d.ANA_L_H - 128;
		p.ly = (int)d.ANA_L_V - 128;
		p.rx = (int)d.ANA_R_H - 128;
		p.ry = (int)d.ANA_R_V - 128;
		return p;
	}
	memset(&pads[port], 0, sizeof(Pad));
	return pads[port];
}

void mouse_read(Mouse* mouse) {
	static unsigned buttons;
	mouseInfo info;
	mouse->dx = mouse->dy = 0;
	if (!ioMouseGetInfo(&info) && info.connected && info.status[0]) {
		// one report per call; stop at an empty one
		for (int i = 0; i < 32; i++) {
			mouseData d;
			memset(&d, 0, sizeof(d));
			if (ioMouseGetData(0, &d) || !d.update) break;
			mouse->dx += d.x_axis;
			mouse->dy += d.y_axis;
			buttons = d.buttons;
		}
	} else buttons = 0;
	mouse->buttons = buttons;
}

static unsigned retro_key(unsigned raw) {
	if (raw >= 0x04 && raw <= 0x1D) return RETROK_a + raw - 0x04;
	if (raw >= 0x1E && raw <= 0x26) return RETROK_1 + raw - 0x1E;
	if (raw >= 0x3A && raw <= 0x45) return RETROK_F1 + raw - 0x3A;
	if (raw >= 0x59 && raw <= 0x61) return RETROK_KP1 + raw - 0x59;
	switch (raw) {
	case 0x27: return RETROK_0;
	case 0x28: return RETROK_RETURN;
	case 0x29: return RETROK_ESCAPE;
	case 0x2A: return RETROK_BACKSPACE;
	case 0x2B: return RETROK_TAB;
	case 0x2C: return RETROK_SPACE;
	case 0x2D: return RETROK_MINUS;
	case 0x2E: return RETROK_EQUALS;
	case 0x2F: return RETROK_LEFTBRACKET;
	case 0x30: return RETROK_RIGHTBRACKET;
	case 0x31: case 0x32: return RETROK_BACKSLASH;
	case 0x33: return RETROK_SEMICOLON;
	case 0x34: return RETROK_QUOTE;
	case 0x35: return RETROK_BACKQUOTE;
	case 0x36: return RETROK_COMMA;
	case 0x37: return RETROK_PERIOD;
	case 0x38: return RETROK_SLASH;
	case 0x39: return RETROK_CAPSLOCK;
	case 0x47: return RETROK_SCROLLOCK;
	case 0x48: return RETROK_PAUSE;
	case 0x49: return RETROK_INSERT;
	case 0x4A: return RETROK_HOME;
	case 0x4B: return RETROK_PAGEUP;
	case 0x4C: return RETROK_DELETE;
	case 0x4D: return RETROK_END;
	case 0x4E: return RETROK_PAGEDOWN;
	case 0x4F: return RETROK_RIGHT;
	case 0x50: return RETROK_LEFT;
	case 0x51: return RETROK_DOWN;
	case 0x52: return RETROK_UP;
	case 0x53: return RETROK_NUMLOCK;
	case 0x54: return RETROK_KP_DIVIDE;
	case 0x55: return RETROK_KP_MULTIPLY;
	case 0x56: return RETROK_KP_MINUS;
	case 0x57: return RETROK_KP_PLUS;
	case 0x58: return RETROK_KP_ENTER;
	case 0x62: return RETROK_KP0;
	case 0x63: return RETROK_KP_PERIOD;
	}
	return 0;
}

void keyboard_poll(key_event_t event) {
	static bool configured;
	static bool held[512];
	bool now[512];
	KbInfo info;
	if (ioKbGetInfo(&info) || !info.connected || !info.status[0]) {
		configured = false;
		for (int i = 0; i < 512; i++) if (held[i]) { held[i] = false; event(false, i); }
		return;
	}
	if (!configured) {
		ioKbSetCodeType(0, KB_CODETYPE_RAW);
		ioKbSetReadMode(0, KB_RMODE_PACKET);
		ioKbClearBuf(0);
		configured = true;
	}
	KbData data;
	memset(&data, 0, sizeof(data));
	// a report lists every held key; no codes at all means no new report
	if (ioKbRead(0, &data) || data.nb_keycode <= 0) return;
	memset(now, 0, sizeof(now));
	for (int i = 0; i < data.nb_keycode && i < MAX_KEYCODES; i++) {
		unsigned key = retro_key(data.keycode[i] & 0xFF);
		if (key && key < 512) now[key] = true;
	}
	const KbMkey& m = data.mkey;
	now[RETROK_LCTRL] = m.l_ctrl;
	now[RETROK_LSHIFT] = m.l_shift;
	now[RETROK_LALT] = m.l_alt;
	now[RETROK_RCTRL] = m.r_ctrl;
	now[RETROK_RSHIFT] = m.r_shift;
	now[RETROK_RALT] = m.r_alt;
	for (int i = 0; i < 512; i++)
		if (now[i] != held[i]) { held[i] = now[i]; event(now[i], i); }
}
