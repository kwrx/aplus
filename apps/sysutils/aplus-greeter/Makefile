INCLUDES += $(ROOTDIR)/include
INCLUDES += $(ROOTDIR)/lib/aplus/ui/include
INCLUDES += $(ROOTDIR)/lib/aplus/ulog/include

CFLAGS += -include $(ROOTDIR)/config.h
CFLAGS += -isystem $(SYSROOT)/usr/include
CFLAGS += -isystem $(SYSROOT)/usr/include/freetype2

LDFLAGS += -L$(ROOTDIR)/lib/aplus/ui
LDFLAGS += -L$(ROOTDIR)/lib/aplus/ulog

LIBS += ui ulog cairo fontconfig expat pixman-1 freetype png z

DESTDIR      := $(SYSROOT)/usr/sbin
INSTALL_MODE := 700

include $(ROOTDIR)/build/cross.mk
include $(ROOTDIR)/build/build-binary.mk
