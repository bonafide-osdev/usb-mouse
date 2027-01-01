//              ---- test.c ----
// this source code (making up part of the USB mouse driver)
// is copyright 2026-2027 Scott Parlane
// SPDX-License-Identifier: GPL-3.0-only

// Does report.c understand what mice say about themselves ? And is it careful with what makes no sense ?
// It's for Linux: test SEED TIMES

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "report.h"

// Three buttons, and a byte each for x, y and the wheel
static const u8 simple[] = {
	0x05, 0x01, 0x09, 0x02, 0xA1, 0x01, 0x09, 0x01, 0xA1, 0x00, 0x05, 0x09, 0x19, 0x01, 0x29, 0x03, 0x15, 0x00, 0x25, 0x01,
	0x95, 0x03, 0x75, 0x01, 0x81, 0x02, 0x95, 0x01, 0x75, 0x05, 0x81, 0x01, 0x05, 0x01, 0x09, 0x30, 0x09, 0x31, 0x09, 0x38,
	0x15, 0x81, 0x25, 0x7F, 0x75, 0x08, 0x95, 0x03, 0x81, 0x06, 0xC0, 0xC0
};
// A keyboard's volume keys first (report 1), and then the mouse (report 2): five buttons, 12 bits each for x and y, a
// wheel that's between a push and a pop, and one that goes sideways
static const u8 fancy[] = {
	0x05, 0x0C, 0x09, 0x01, 0xA1, 0x01, 0x85, 0x01, 0x19, 0x00, 0x2A, 0x3C, 0x02, 0x75, 0x10, 0x95, 0x01, 0x81, 0x00, 0xC0,
	0x05, 0x01, 0x09, 0x02, 0xA1, 0x01, 0x85, 0x02, 0x09, 0x01, 0xA1, 0x00, 0x05, 0x09, 0x19, 0x01, 0x29, 0x05, 0x15, 0x00,
	0x25, 0x01, 0x75, 0x01, 0x95, 0x05, 0x81, 0x02, 0x75, 0x03, 0x95, 0x01, 0x81, 0x03, 0x05, 0x01, 0x16, 0x01, 0xF8, 0x26,
	0xFF, 0x07, 0x75, 0x0C, 0x95, 0x02, 0x09, 0x30, 0x09, 0x31, 0x81, 0x06, 0xA4, 0x75, 0x08, 0x95, 0x01, 0x09, 0x38, 0x81,
	0x06, 0xB4, 0x75, 0x08, 0x95, 0x01, 0x0B, 0x38, 0x02, 0x0C, 0x00, 0x81, 0x06, 0xC0, 0xC0
};
// Something that says where it is, not how far it's moved
static const u8 tablet[] = {
	0x05, 0x01, 0x09, 0x02, 0xA1, 0x01, 0x09, 0x30, 0x09, 0x31, 0x75, 0x10, 0x95, 0x02, 0x81, 0x02, 0xC0
};

// What a Logitech receiver's mouse sends (report 2: 16 buttons, 12 bits each for x and y, and the wheels), with two others
static const u8 receiver[] = {
	0x05, 0x01, 0x09, 0x02, 0xA1, 0x01, 0x85, 0x02, 0x09, 0x01, 0xA1, 0x00, 0x05, 0x09, 0x19, 0x01, 0x29, 0x10, 0x15, 0x00,
	0x25, 0x01, 0x95, 0x10, 0x75, 0x01, 0x81, 0x02, 0x05, 0x01, 0x16, 0x01, 0xF8, 0x26, 0xFF, 0x07, 0x75, 0x0C, 0x95, 0x02,
	0x09, 0x30, 0x09, 0x31, 0x81, 0x06, 0x75, 0x08, 0x95, 0x01, 0x09, 0x38, 0x81, 0x06, 0x05, 0x0C, 0x0A, 0x38, 0x02, 0x95,
	0x01, 0x81, 0x06, 0xC0, 0xC0, 0x05, 0x0C, 0x09, 0x01, 0xA1, 0x01, 0x85, 0x03, 0x75, 0x10, 0x95, 0x02, 0x19, 0x01, 0x2A,
	0xFF, 0x02, 0x81, 0x00, 0xC0, 0x05, 0x01, 0x09, 0x80, 0xA1, 0x01, 0x85, 0x04, 0x75, 0x08, 0x95, 0x01, 0x09, 0x82, 0x81,
	0x02, 0xC0
};

static void fail(const char *what){
	printf("report: %s: FAIL\n", what);
	exit(1);
}

static void is(const char *what, const struct layout *l, const u8 *report, size_t size, struct movement right){
	struct movement to;
	if(!layout_use(l, report, size, &to) || memcmp(&to, &right, sizeof(to)) != 0){
		fail(what);
	}
}

static void check_known(void){
	struct layout l;
	struct movement to;
	if(!layout_read(&l, simple, sizeof(simple))){
		fail("a simple mouse");
	}
	is("a simple mouse", &l, (const u8[]){ 0x05, 0xFF, 0x7F, 0xFE }, 4, (struct movement){ 5, -1, 127, -2, 0 });
	is("one that didn't send its wheel", &l, (const u8[]){ 0x02, 1, 2 }, 3, (struct movement){ 2, 1, 2, 0, 0 });
	if(layout_use(&l, (const u8[]){ 0x02 }, 1, &to) || layout_use(&l, NULL, 0, &to)){
		fail("too little");
	}
	if(!layout_read(&l, fancy, sizeof(fancy)) || l.id != 2){
		fail("a fancy mouse");
	}
	// x is -2047 (0x801), and y is 1000 (0x3E8)
	is("a fancy mouse", &l, (const u8[]){ 2, 0x18, 0x01, 0x88, 0x3E, 0x01, 0xFF }, 7,
		(struct movement){ 0x18, -2047, 1000, 1, -1 });
	if(layout_use(&l, (const u8[]){ 1, 0xE9, 0, 0, 0, 0, 0 }, 7, &to)){
		fail("a key isn't the mouse");
	}
	if(layout_read(&l, tablet, sizeof(tablet)) || layout_read(&l, simple, 0)){
		fail("something else");
	}
	layout_boot(&l);
	is("what every mouse can do", &l, (const u8[]){ 0x04, 3, 0xFD, 9 }, 4, (struct movement){ 4, 3, -3, 0, 0 });
}

// A receiver's keyboard half was told to send simple reports, and the mouse's changed too. (All of these are from a real one)
static void check_changed(void){
	struct layout l, simplest;
	struct movement to;
	if(!layout_read(&l, receiver, sizeof(receiver)) || l.id != 2){
		fail("a receiver");
	}
	const u8 full[] = { 2, 0, 0, 0x16, 0xE0, 0xFE, 0, 0 };
	is("a receiver", &l, full, sizeof(full), (struct movement){ 0, 22, -18, 0, 0 });
	if(!layout_has(&l, full, sizeof(full)) || !layout_has(&l, (const u8[]){ 3, 0, 0, 0, 0 }, 5)
			|| !layout_has(&l, (const u8[]){ 4, 0 }, 2) || layout_has(&l, NULL, 0)){
		fail("a receiver's other reports");
	}
	layout_boot(&simplest);
	// (the last has the second button, which is the same as the full one's id)
	const u8 changed[][4] = { { 0, 0xEF, 0xFD, 0 }, { 1, 0xFD, 1, 0 }, { 2, 0xFF, 2, 0 } };
	const struct movement right[] = { { 0, -17, -3, 0, 0 }, { 1, -3, 1, 0, 0 }, { 2, -1, 2, 0, 0 } };
	for(int i = 0; i < 3; i++){
		if(layout_use(&l, changed[i], 4, &to) || layout_has(&l, changed[i], 4)){
			fail("one that's changed");
		}
		is("one that's changed", &simplest, changed[i], 4, right[i]);
	}
}

// (each is its own memory, so that anything that's read past its end is noticed)
static void check_damaged(const u8 *about, size_t size, unsigned long times){
	unsigned long understood = 0;
	for(unsigned long i = 0; i < times; i++){
		const size_t length = (rand() % 4 == 0) ? rand() % (size + 1) : size, sent = rand() % (REPORT_MAX + 1);
		u8 *copy = malloc(length + 1), *report = malloc(sent + 1);
		if(copy == NULL || report == NULL){
			fail("no memory");
		}
		u8 *start = copy + 1, *said = report + 1; // (so the ends are the ends of the memory)
		memcpy(start, about, length);
		for(int changes = rand() % 6; changes > 0 && length > 0; changes--){
			start[rand() % length] = rand();
		}
		for(size_t j = 0; j < sent; j++){
			said[j] = (j == 0) ? rand() % 4 : rand();
		}
		struct layout l;
		struct movement to;
		if(layout_read(&l, start, length)){
			understood++;
			layout_use(&l, said, sent, &to);
			layout_has(&l, said, sent);
		}
		free(copy);
		free(report);
	}
	printf("report: %lu of %lu damaged ones could still be understood\n", understood, times);
}

int main(int argc, char **argv){
	if(argc != 3){
		printf("test SEED TIMES\n");
		return 1;
	}
	srand(strtoul(argv[1], NULL, 0));
	check_known();
	check_changed();
	check_damaged(simple, sizeof(simple), strtoul(argv[2], NULL, 0));
	check_damaged(fancy, sizeof(fancy), strtoul(argv[2], NULL, 0));
	printf("report: PASS\n");
	return 0;
}
