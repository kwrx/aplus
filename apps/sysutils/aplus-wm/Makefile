INCLUDES += include
INCLUDES += $(ROOTDIR)/include
INCLUDES += $(ROOTDIR)/lib/aplus/ui/include
INCLUDES += $(ROOTDIR)/lib/aplus/ulog/include

CFLAGS   += -include $(ROOTDIR)/config.h
CFLAGS   += -isystem $(SYSROOT)/usr/include
CFLAGS   += -isystem $(SYSROOT)/usr/include/freetype2

LDFLAGS += -L$(ROOTDIR)/lib/aplus/ui
LDFLAGS += -L$(ROOTDIR)/lib/aplus/ulog

LIBS     += ui ulog cairo fontconfig expat pixman-1 freetype png webp z

RESOURCES 	+= $(SYSROOT)/etc/init.d/01-aplus-wm.sh
RESOURCES 	+= $(patsubst assets/%,$(SYSROOT)/%,$(wildcard assets/usr/share/themes/*.conf))
RESOURCES 	+= $(SYSROOT)/etc/ui/theme.conf

$(SYSROOT)/etc/init.d/01-aplus-wm.sh: assets/etc/init.d/01-aplus-wm.sh
	$(QUIET)echo "    INSTALL $(shell realpath --relative-base=$(ROOTDIR) $@)"
	$(QUIET)install -m 744 $< $@

$(SYSROOT)/usr/share/themes/%.conf: assets/usr/share/themes/%.conf
	$(QUIET)echo "    INSTALL $(shell realpath -m --relative-base=$(ROOTDIR) $@)"
	$(QUIET)install -D -m 644 $< $@

$(SYSROOT)/etc/ui/theme.conf: | $(SYSROOT)/usr/share/themes/glass.conf
	$(QUIET)echo "    LN      $(shell realpath -m -s --relative-base=$(ROOTDIR) $@)"
	$(QUIET)mkdir -p $(dir $@)
	$(QUIET)ln -sfn ../../usr/share/themes/glass.conf $@

include $(ROOTDIR)/build/cross.mk
include $(ROOTDIR)/build/build-binary.mk
