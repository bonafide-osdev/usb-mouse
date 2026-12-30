//              ---- report.h ----
// this source code (making up part of the USB mouse driver)
// is copyright 2026 Scott Parlane
// SPDX-License-Identifier: GPL-3.0-only

#ifndef report_h
#define report_h

#include "sys/types.h"

#define REPORT_MAX 64 // (bytes)
#define BUTTONS 8

struct field {
	u16 bit; // where it starts
	u8 size; // (in bits. 0: it doesn't have this)
};

// Where everything is in what a mouse sends
struct layout {
	u8 id; // what the first byte has to be, as it sends other things too (0: it doesn't)
	struct field button[BUTTONS];
	struct field x, y, wheel, sideways;
};

struct movement {
	u32 buttons;
	s32 x, y, wheel, sideways;
};

// Read what the mouse says that it sends (its report descriptor). false: it isn't something that this understands
bool layout_read(struct layout *l, const u8 *about, size_t size);
// What every mouse can send
void layout_boot(struct layout *l);
// It sent this. false: that wasn't about the mouse moving
bool layout_use(const struct layout *l, const u8 *report, size_t size, struct movement *to);

#endif
