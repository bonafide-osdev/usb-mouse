//              ---- main.c ----
// this source code (making up part of the USB mouse driver)
// is copyright 2008 ScottNZ LTD, ALL RIGHTS RESERVED
// this code is covered by the BGL (BFOS Global License)

// USB mice. It asks them to do what every one can, so that the BIOS can use them. Nothing uses mice yet, so for now this
// only follows them, and says in the log when a button's pressed

#include "stdio.h"
#include "stdlib.h"
#include "sys/os.h"
#include "devmgr/devmgr.h"
#include "usb/usb.h"

#define BOOT_MOUSE DEVMGR_CLASS(USB_CLASS_HID, 1, 2)
#define SET_IDLE 0x0A
#define SET_PROTOCOL 0x0B
#define TO_MOUSE (USB_CLASS | USB_TO_INTERFACE)
#define TAG_MOVED 1
#define REPORT_MAX 8 // (what's after the first three is up to the mouse)

struct report {
	u8 buttons; // (a bit for each: left, right and middle)
	s8 x, y; // how far it's moved
};

// Any of the packets that devmgr or the bus sends
union packet {
	devmgr_packet header; // (they all start with the same)
	devmgr_driver_find_device found;
	devmgr_device_connect device;
	struct {
		usb_answer answer;
		struct report report;
		u8 more[REPORT_MAX - sizeof(struct report)];
	} usb;
};

struct mouse {
	struct mouse *next;
	u32 id; // devmgr's
	usb_device usb; // (its cap's 0 if we can't talk to it now)
	u8 endpoint;
	u8 buttons;
	int x, y; // from where it was first
};

static struct mouse *mice = NULL;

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
	struct mouse *m = calloc(1, sizeof(struct mouse));
	if(m == NULL){
		printf("USB-MOUSE: no memory\n");
		return;
	}
	m->id = id;
	m->next = mice;
	mice = m;
	ask_to_connect(m);
}

static void listen(const struct mouse *m){
	if(!usb_start_read(&m->usb, TAG_MOVED, m->endpoint, REPORT_MAX)){
		printf("USB-MOUSE: couldn't ask a mouse where it is\n");
	}
}

static void connected(u32 id, cap_id cap){
	struct mouse *m = find(id);
	if(m == NULL){
		cap_destroy(cap);
		return;
	}
	usb_close(&m->usb);
	if(!usb_open(&m->usb, id, cap)){
		usb_close(&m->usb); // (we'll hear if it's gone)
		return;
	}
	const u8 number = m->usb.about.number;
	m->endpoint = usb_find_endpoint(&m->usb, usb_interrupt, USB_IN);
	if(m->endpoint == 0 || usb_control_transfer(&m->usb, TO_MOUSE, SET_PROTOCOL, 0, number, NULL, NULL) != usb_ok){
		printf("USB-MOUSE: can't use a mouse\n");
		return;
	}
	usb_control_transfer(&m->usb, TO_MOUSE, SET_IDLE, 0, number, NULL, NULL); // (only say when something changes. Not all can)
	printf("USB-MOUSE: it's ready\n");
	listen(m);
}

static void unplugged(u32 id){
	for(struct mouse **p = &mice; *p != NULL; p = &(*p)->next){
		struct mouse *m = *p;
		if(m->id == id){
			printf("USB-MOUSE: it's gone\n");
			*p = m->next;
			usb_close(&m->usb);
			free(m);
			return;
		}
	}
}

static void moved(struct mouse *m, const struct report *r){
	const u8 pressed = r->buttons & ~m->buttons;
	m->x += r->x;
	m->y += r->y;
	m->buttons = r->buttons;
	if(pressed != 0){
		printf("USB-MOUSE: button %u at %i, %i\n", (unsigned)__builtin_ctz(pressed) + 1, m->x, m->y);
	}
}

static void from_devmgr(const union packet *p, size_t size, cap_id cap){
	const u32 type = p->header.type;
	if(size == sizeof(p->found) && type == DEVMGR_DRIVER_FIND_DEVICE){
		mouse_found(p->found.Did);
	}else if(size == sizeof(p->device) && type == DEVMGR_DEVICE_CONNECT && cap.id != 0){
		connected(p->device.Did, cap);
	}else if(size == sizeof(p->device) && type == DEVMGR_DEVICE_GONE){
		unplugged(p->device.Did);
	}else{
		printf("USB-MOUSE: not handling 0x%x atm\n", (unsigned)type);
	}
}

static void got_answer(struct mouse *m, const union packet *p, size_t size){
	const usb_answer *answer = &p->usb.answer;
	if(answer->tag != TAG_MOVED || answer->status == usb_gone){
		return; // (devmgr will say if it's gone)
	}
	if(answer->status == usb_ok && size >= sizeof(*answer) + sizeof(struct report)){
		moved(m, &p->usb.report);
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
		}else if(size >= sizeof(p.usb.answer) && m != NULL && p.header.type == USB_TRANSFER){
			got_answer(m, &p, size);
		}else if(size == 0 && m != NULL){
			usb_close(&m->usb); // (the bus's driver has ended, or it's been unplugged)
			ask_to_connect(m);
		}else{
			yield(); // (NPM's doesn't wait)
		}
	}
}
