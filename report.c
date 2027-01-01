//              ---- report.c ----
// this source code (making up part of the USB mouse driver)
// is copyright 2026-2027 Scott Parlane
// SPDX-License-Identifier: GPL-3.0-only

// What a mouse sends isn't always the same, so each has a list of what's in it: its report descriptor. That's items, one
// after another. Some set something for all of those after them, and then each input is some fields with those settings.
// (USB's "Device Class Definition for Human Interface Devices" has all of it)

#include "string.h"

#include "report.h"

// An item's first byte, without how much data there is after it
#define ITEM_SIZE 0x03 // (3: 4 bytes)
#define ITEM_LONG 0xFE // (its size is in the next byte)
#define INPUT 0x80
#define OUTPUT 0x90
#define COLLECTION 0xA0
#define FEATURE 0xB0
#define COLLECTION_END 0xC0
#define PAGE 0x04
#define REPORT_SIZE 0x74
#define REPORT_ID 0x84
#define REPORT_COUNT 0x94
#define PUSH 0xA4
#define POP 0xB4
#define USAGE 0x08
#define USAGE_FIRST 0x18
#define USAGE_LAST 0x28

// What an input's data says
#define IS_CONSTANT 0x01
#define IS_VARIABLE 0x02 // (or it's a list of which are on)
#define IS_RELATIVE 0x04

// What a field is for: its page, and its number there
#define USAGE_X 0x00010030
#define USAGE_Y 0x00010031
#define USAGE_WHEEL 0x00010038
#define USAGE_BUTTON 0x00090000 // (from 1)
#define USAGE_SIDEWAYS 0x000C0238

#define USAGES 32
#define PUSHES 4
#define FIELD_MAX 32

struct settings { // (these are kept until they're changed)
	u32 page, size, count;
	u8 id;
};

struct reader {
	struct settings now, pushed[PUSHES];
	int pushes;
	u32 usage[USAGES]; // (these are only for the next input)
	u32 usages, first;
	bool range;
	u32 bits[256]; // how much there is already in the report with each id
	bool ids; // (they have them)
};

// (one that's 4 bytes has its page too)
static u32 full_usage(const struct reader *r, u32 data, int length){
	return (length == 4) ? data : (r->now.page << 16) | data;
}

static u32 find_usage(const struct reader *r, u32 i){
	if(r->range){
		return r->first + i;
	}
	if(r->usages == 0){
		return 0;
	}
	return r->usage[(i < r->usages) ? i : r->usages - 1]; // (the last is for all the rest)
}

static void add_field(struct layout *l, u32 usage, bool relative, struct field f){
	struct field *to = NULL;
	if(usage > USAGE_BUTTON && usage <= USAGE_BUTTON + BUTTONS){
		to = &l->button[usage - USAGE_BUTTON - 1];
	}else if(relative){
		to = (usage == USAGE_X) ? &l->x : (usage == USAGE_Y) ? &l->y : (usage == USAGE_WHEEL) ? &l->wheel
			: (usage == USAGE_SIDEWAYS) ? &l->sideways : NULL;
	}
	if(to != NULL && to->size == 0){
		*to = f;
	}
}

// Some fields that are in what it sends. false: there's too much
static bool input(struct reader *r, struct layout *l, u32 flags){
	const u32 size = r->now.size, count = r->now.count, start = r->bits[r->now.id];
	if(size > REPORT_MAX * 8 || count > REPORT_MAX * 8 || start + size * count > REPORT_MAX * 8){
		return false;
	}
	r->bits[r->now.id] = start + size * count;
	if((flags & IS_CONSTANT) || !(flags & IS_VARIABLE) || size == 0 || size > FIELD_MAX){
		return true;
	}
	for(u32 i = 0; i < count; i++){
		const u32 usage = find_usage(r, i);
		// (the mouse is whichever report has x in it. The buttons could be before that)
		if(l->id != r->now.id){
			if(usage != USAGE_X || !(flags & IS_RELATIVE) || l->x.size != 0){
				continue;
			}
			*l = (struct layout){ .id = r->now.id };
		}
		add_field(l, usage, flags & IS_RELATIVE, (struct field){ .bit = start + i * size, .size = size });
	}
	return true;
}

static bool item(struct reader *r, struct layout *l, u8 type, u32 data, int length){
	switch(type){
		case PAGE: r->now.page = data & 0xFFFF; return true;
		case REPORT_SIZE: r->now.size = data; return true;
		case REPORT_COUNT: r->now.count = data; return true;
		case REPORT_ID:
			r->now.id = data;
			r->ids = true;
			return data != 0 && data < 256;
		case PUSH:
			if(r->pushes == PUSHES){
				return false;
			}
			r->pushed[r->pushes++] = r->now;
			return true;
		case POP:
			if(r->pushes == 0){
				return false;
			}
			r->now = r->pushed[--r->pushes];
			return true;
		case USAGE:
			if(r->usages < USAGES){
				r->usage[r->usages++] = full_usage(r, data, length);
			}
			return true;
		case USAGE_FIRST:
			r->first = full_usage(r, data, length);
			r->range = true;
			return true;
		case INPUT:
			if(!input(r, l, data)){
				return false;
			}
			break;
		case OUTPUT: case FEATURE: case COLLECTION: case COLLECTION_END:
			break;
		default: // (what the numbers mean, or USAGE_LAST, which the count says too)
			return true;
	}
	r->usages = 0; // (those were for that one)
	r->range = false;
	return true;
}

static bool read_items(struct reader *r, struct layout *l, const u8 *about, size_t size){
	size_t at = 0;
	while(at < size){
		const u8 start = about[at++];
		if(start == ITEM_LONG){
			if(size - at < 2 || size - at - 2 < about[at]){
				return false;
			}
			at += 2 + about[at]; // (nothing uses these)
			continue;
		}
		const int length = ((start & ITEM_SIZE) == 3) ? 4 : (start & ITEM_SIZE);
		u32 data = 0;
		if(size - at < (size_t)length){
			return false;
		}
		for(int i = 0; i < length; i++){
			data |= (u32)about[at++] << (i * 8);
		}
		if(!item(r, l, start & ~ITEM_SIZE, data, length)){
			return false;
		}
	}
	return true;
}

bool layout_read(struct layout *l, const u8 *about, size_t size){
	static struct reader r;
	// Once to find which report has x, and then again for all that's in that one
	memset(l, 0, sizeof(*l));
	memset(&r, 0, sizeof(r));
	if(!read_items(&r, l, about, size) || l->x.size == 0){
		return false;
	}
	*l = (struct layout){ .id = l->id };
	memset(&r, 0, sizeof(r));
	if(!read_items(&r, l, about, size) || l->x.size == 0 || l->y.size == 0){
		return false;
	}
	for(u32 id = 0; id < 256; id++){
		l->bytes[id] = (r.bits[id] + 7) / 8;
	}
	return true;
}

bool layout_has(const struct layout *l, const u8 *report, size_t size){
	if(l->id == 0){
		return size == l->bytes[0];
	}
	return size > 1 && l->bytes[report[0]] == size - 1;
}

void layout_boot(struct layout *l){
	memset(l, 0, sizeof(*l));
	for(int i = 0; i < 3; i++){
		l->button[i] = (struct field){ .bit = i, .size = 1 };
	}
	l->x = (struct field){ .bit = 8, .size = 8 };
	l->y = (struct field){ .bit = 16, .size = 8 };
}

// (size: of the report, in bits. What's past its end is 0)
static s32 get(struct field f, const u8 *report, size_t size){
	if(f.size == 0 || (size_t)f.bit + f.size > size){
		return 0;
	}
	u32 value = 0;
	for(u32 i = 0; i < f.size; i++){
		const u32 bit = f.bit + i;
		value |= (u32)((report[bit / 8] >> (bit % 8)) & 1) << i;
	}
	if(f.size > 1 && f.size < 32 && (value >> (f.size - 1))){
		value |= ~0u << f.size; // (it's less than 0)
	}
	return value;
}

bool layout_use(const struct layout *l, const u8 *report, size_t size, struct movement *to){
	if(l->id != 0){
		if(size == 0 || report[0] != l->id){
			return false;
		}
		report++;
		size--;
	}
	if(size * 8 < (size_t)l->x.bit + l->x.size){
		return false;
	}
	size *= 8;
	*to = (struct movement){
		.x = get(l->x, report, size),
		.y = get(l->y, report, size),
		.wheel = get(l->wheel, report, size),
		.sideways = get(l->sideways, report, size),
	};
	for(int i = 0; i < BUTTONS; i++){
		to->buttons |= (get(l->button[i], report, size) != 0) ? 1u << i : 0;
	}
	return true;
}
