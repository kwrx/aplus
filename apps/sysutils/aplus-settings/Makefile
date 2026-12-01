INCLUDES += $(ROOTDIR)/include
INCLUDES += $(ROOTDIR)/lib/aplus/ui/include
INCLUDES += $(ROOTDIR)/lib/aplus/ulog/include
INCLUDES += $(ROOTDIR)/lib/aplus/ai/include

CFLAGS += -include $(ROOTDIR)/config.h
CFLAGS += -isystem $(SYSROOT)/usr/include
CFLAGS += -isystem $(SYSROOT)/usr/include/freetype2

LDFLAGS += -L$(ROOTDIR)/lib/aplus/ui
LDFLAGS += -L$(ROOTDIR)/lib/aplus/ulog
LDFLAGS += -L$(ROOTDIR)/lib/aplus/ai

LIBS      += ui ulog ai webp cairo pixman-1 fontconfig freetype expat png z
RESOURCES += $(SYSROOT)/usr/share/applications/aplus-settings.desktop

$(SYSROOT)/usr/share/applications/aplus-settings.desktop: assets/aplus-settings.desktop
	$(QUIET)echo "    INSTALL $(shell realpath --relative-base=$(ROOTDIR) $@)"
	$(QUIET)install -d $(@D)
	$(QUIET)install -m 644 $< $@

include $(ROOTDIR)/build/cross.mk
include $(ROOTDIR)/build/build-binary.mk
