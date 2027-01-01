//              ---- main.c ----
// this source code (making up part of the USB mouse driver)
// is copyright 2026-2027 Scott Parlane
// SPDX-License-Identifier: GPL-3.0-only

// USB mice. Each says what it sends (see report.c). If that can't be understood, it's asked to do what every one can, so
// that the BIOS can use them: three buttons, and no wheel

#include "stdio.h"
#include "stdlib.h"
#include "sys/os.h"
#include "devmgr/devmgr.h"
#include "console/console.h"
#include "usb/usb.h"

#include "report.h"

#define BOOT_MOUSE DEVMGR_CLASS(USB_CLASS_HID, 1, 2)
#define SET_IDLE 0x0A
#define SET_PROTOCOL 0x0B
#define TO_MOUSE (USB_CLASS | USB_TO_INTERFACE)
#define TAG_MOVED 1
#define DESCRIPTOR_REPORT 0x22
#define DESCRIPTOR_MAX 1024
#define PROTOCOL_BOOT 0
#define PROTOCOL_REPORT 1
#define ASKS_MAX 5

// Any of the packets that devmgr, the console or the bus sends
union packet {
	devmgr_packet header; // (they all start with the same)
	devmgr_driver_find_device found;
	devmgr_device_connect device;
	devmgr_driver_engine_connect engine;
	console_ident ident;
	struct {
		usb_answer answer;
		u8 report[REPORT_MAX];
	} usb;
};

struct mouse {
	struct mouse *next;
	u32 number; // what the console calls it. One that's plugged in gets the first that's free
	u32 id; // devmgr's (0: there isn't one with this number now)
	usb_device usb; // (its cap's 0 if we can't talk to it now)
	u32 console; // the console's id for it (0: it doesn't want what it does yet)
	u8 endpoint;
	u32 packet; // the most that it sends at once
	struct layout layout;
	u32 buttons;
	u32 asks; // how many times it's been told to send the full reports again
};

static struct mouse *mice = NULL;
static cap_id engine = { 0 }; // the console's

// ---- The console ----
static void send(const void *packet, size_t size){
	if(!ipc_reply(engine, (void *)packet, size, NULL, 0)){
		printf("USB-MOUSE: couldn't talk to the console\n");
	}
}

static void tell_console(const struct mouse *m){
	const console_ident ci = {
		.header = { CONSOLE_IDENT_POINTER, sizeof(ci) - sizeof(console_packet) },
		.drivid = m->number,
	};
	if(engine.id != 0){
		send(&ci, sizeof(ci));
	}
}

static void engine_connected(cap_id cap){
	engine = cap;
	for(const struct mouse *m = mice; m != NULL; m = m->next){
		tell_console(m);
	}
}

static void got_ident(const console_ident *ident){
	for(struct mouse *m = mice; m != NULL; m = m->next){
		if(m->number == ident->drivid){
			m->console = ident->conid;
		}
	}
}

static void moved(struct mouse *m, const struct movement *to){
	const console_pointer cp = {
		.header = { CONSOLE_POINTER, sizeof(cp) - sizeof(console_packet) },
		.id = m->console,
		.buttons = to->buttons,
		.x = to->x,
		.y = to->y,
		.wheel = to->wheel * CONSOLE_WHEEL_NOTCH,
		.sideways = to->sideways * CONSOLE_WHEEL_NOTCH,
	};
	const bool same = to->buttons == m->buttons && to->x == 0 && to->y == 0 && to->wheel == 0 && to->sideways == 0;
	m->buttons = to->buttons;
	if(m->console != 0 && !same){
		send(&cp, sizeof(cp));
	}
}

// ---- Finding them ----
static struct mouse *find(u32 id){
	struct mouse *m = mice;
	while(m != NULL && m->id != id){
		m = m->next;
	}
	return m;
}

static void ask_to_connect(const struct mouse *m){
	if(!devmgr_dev_connect(m->id)){
		printf("USB-MOUSE: couldn't talk to devmgr\n");
	}
}

static void mouse_found(u32 id){
	struct mouse *m = find(0);
	if(m == NULL){
		struct mouse **last = &mice;
		u32 number = 1;
		for(; *last != NULL; last = &(*last)->next){
			number++;
		}
		if((m = calloc(1, sizeof(struct mouse))) == NULL){
			printf("USB-MOUSE: no memory\n");
			return;
		}
		m->number = number;
		*last = m;
		tell_console(m);
	}
	m->id = id;
	ask_to_connect(m);
}

static void listen(const struct mouse *m){
	if(!usb_start_read(&m->usb, TAG_MOVED, m->endpoint, m->packet)){
		printf("USB-MOUSE: couldn't ask mouse %u where it is\n", (unsigned)m->number);
	}
}

static void not_there(struct mouse *m){
	usb_close(&m->usb);
	moved(m, &(struct movement){ 0 }); // (so no button's held for ever)
}

// The most that this endpoint sends at once, that we have room for
static u32 packet_size(const usb_about *about, u8 address){
	for(int i = 0; i < about->endpoints && i < USB_ENDPOINTS; i++){
		if(about->endpoint[i].address == address && about->endpoint[i].packet < REPORT_MAX){
			return about->endpoint[i].packet;
		}
	}
	return REPORT_MAX;
}

static bool set_protocol(const struct mouse *m, u16 protocol){
	return usb_control_transfer(&m->usb, TO_MOUSE, SET_PROTOCOL, protocol, m->usb.about.number, NULL, NULL) == usb_ok;
}

static bool choose_layout(struct mouse *m){
	static u8 about[DESCRIPTOR_MAX];
	u32 size = sizeof(about);
	if(usb_control_transfer(&m->usb, USB_IN | USB_STANDARD | USB_TO_INTERFACE, USB_GET_DESCRIPTOR, DESCRIPTOR_REPORT << 8,
			m->usb.about.number, about, &size) == usb_ok && size <= sizeof(about)
			&& layout_read(&m->layout, about, size) && set_protocol(m, PROTOCOL_REPORT)){
		return true;
	}
	layout_boot(&m->layout);
	return set_protocol(m, PROTOCOL_BOOT);
}

static void connected(u32 id, cap_id cap){
	struct mouse *m = find(id);
	if(id == 0 || m == NULL){
		cap_destroy(cap);
		return;
	}
	not_there(m);
	if(!usb_open(&m->usb, id, cap)){
		not_there(m); // (we'll hear if it's gone)
		return;
	}
	m->endpoint = usb_find_endpoint(&m->usb, usb_interrupt, USB_IN);
	if(m->endpoint == 0 || !choose_layout(m)){
		printf("USB-MOUSE: can't use mouse %u\n", (unsigned)m->number);
		return;
	}
	m->asks = 0;
	m->packet = packet_size(&m->usb.about, m->endpoint);
	usb_control_transfer(&m->usb, TO_MOUSE, SET_IDLE, 0, m->usb.about.number, NULL, NULL); // (only say when something changes. Not all can)
	printf("USB-MOUSE: mouse %u is ready%s\n", (unsigned)m->number, (m->layout.wheel.size != 0) ? ", with a wheel" : "");
	listen(m);
}

static void unplugged(u32 id){
	struct mouse *m = find(id);
	if(id != 0 && m != NULL){
		printf("USB-MOUSE: mouse %u is gone\n", (unsigned)m->number);
		not_there(m);
		m->id = 0;
	}
}

// One that's in the same device as a keyboard can change to the simple reports when the keyboard's driver asks for those
static void got_simple(struct mouse *m, const u8 *report, size_t size){
	struct layout simple;
	struct movement to;
	layout_boot(&simple);
	if(layout_use(&simple, report, size, &to)){
		moved(m, &to);
		if(m->asks < ASKS_MAX){ // (if it doesn't change back, these will do)
			m->asks++;
			set_protocol(m, PROTOCOL_REPORT);
		}
	}
}

// ---- Messages ----
static void from_devmgr(const union packet *p, size_t size, cap_id cap){
	const u32 type = p->header.type;
	if(size == sizeof(p->found) && type == DEVMGR_DRIVER_FIND_DEVICE){
		mouse_found(p->found.Did);
	}else if(size == sizeof(p->device) && type == DEVMGR_DEVICE_CONNECT && cap.id != 0){
		connected(p->device.Did, cap);
	}else if(size == sizeof(p->device) && type == DEVMGR_DEVICE_GONE){
		unplugged(p->device.Did);
	}else if(size == sizeof(p->engine) && type == DEVMGR_DRIVER_ENGINE_CONNECT){
		engine_connected(p->engine.cap);
	}else{
		printf("USB-MOUSE: not handling 0x%x atm\n", (unsigned)type);
	}
}

static void got_answer(struct mouse *m, const union packet *p, size_t size){
	const usb_answer *answer = &p->usb.answer;
	if(answer->tag != TAG_MOVED || answer->status == usb_gone){
		return; // (devmgr will say if it's gone)
	}
	struct movement to;
	const size_t length = size - sizeof(*answer);
	if(answer->status == usb_ok && layout_use(&m->layout, p->usb.report, length, &to)){
		moved(m, &to);
	}else if(answer->status == usb_ok && !layout_has(&m->layout, p->usb.report, length)){
		got_simple(m, p->usb.report, length);
	}else if(answer->status != usb_ok){
		thread_sleep(100); // (if it's always like this, that's enough)
	}
	listen(m);
}

static struct mouse *mouse_of(cap_id cap){
	struct mouse *m = mice;
	while(m != NULL && m->usb.cap.id != cap.id){
		m = m->next;
	}
	return m;
}

int main(void){
	if(!devmgr_driv_init("USB-Mouse", "POINTER", "UI") || !devmgr_driv_find_class("USB", BOOT_MOUSE, DEVMGR_CLASS_ALL)){
		printf("USB-MOUSE: FAILURE telling devmgr about us\n");
		return 1;
	}
	printf("USB-MOUSE: started\n");
	while(1){
		union packet p;
		cap_id from = { CAP_ALL }, cap = { 0 };
		const size_t size = ipc_recv(&from, &p, sizeof(p), &cap, 1, true);
		struct mouse *m = (from.id != CAP_ALL) ? mouse_of(from) : NULL;
		if(size >= sizeof(p.header) && from.id == devmgr_get_cap().id){
			from_devmgr(&p, size, cap);
		}else if(size == sizeof(p.ident) && from.id == engine.id && p.header.type == CONSOLE_IDENT_POINTER){
			got_ident(&p.ident);
		}else if(size >= sizeof(p.usb.answer) && m != NULL && p.header.type == USB_TRANSFER){
			got_answer(m, &p, size);
		}else if(size == 0 && m != NULL){
			not_there(m); // (the bus's driver has ended, or it's been unplugged)
			ask_to_connect(m);
		}else{
			yield(); // (NPM's doesn't wait)
		}
	}
}
