MODULE_NAME = usb-mouse
C_CODE = main.c report.c
ASM_CODE =
CLEAN =
ALL_TARGETS =

LDOPTS = $(STAGING)/lib/libusb.a $(STAGING)/lib/libdevmgr.a
ALL_OBJS = $(STAGING)/lib/libusb.a $(STAGING)/lib/libdevmgr.a

include $(BUILD_HELPERS)/Makefile.user
