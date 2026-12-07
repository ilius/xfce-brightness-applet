PLUGIN    = brightness
TARGET    = lib$(PLUGIN).so
SOURCE    = src/brightness-plugin.c
PKGS      = libxfce4panel-2.0 gtk+-3.0 libxfce4util-1.0 x11 xrandr

BUILD_DIR   = build
ICON_SIZE  ?= 28
ICON_SVGS   = $(wildcard icons/*.svg)
ICON_PNGS   = $(patsubst icons/%.svg,$(BUILD_DIR)/icons/%.png,$(ICON_SVGS))
RESOURCE_XML = icons/brightness.gresource.xml
RESOURCE_C   = $(BUILD_DIR)/brightness-resources.c
SVG2PNG      = $(BUILD_DIR)/svg2png

CC        ?= gcc
CFLAGS    += -O2 -Wall -Wextra -fPIC $(shell pkg-config --cflags $(PKGS))
LIBS      = $(shell pkg-config --libs $(PKGS))

PLUGIN_DIR = $(shell pkg-config --variable=libdir libxfce4panel-2.0)/xfce4/panel/plugins
DESKTOP_DIR = $(shell pkg-config --variable=datarootdir libxfce4panel-2.0)/xfce4/panel/plugins

all: $(TARGET)

$(TARGET): $(SOURCE) $(RESOURCE_C)
	$(CC) $(CFLAGS) -shared -o $@ $(SOURCE) $(RESOURCE_C) $(LIBS)

$(SVG2PNG): tools/svg2png.c
	@mkdir -p $(BUILD_DIR)
	$(CC) -O2 -o $@ $< $(shell pkg-config --cflags --libs gdk-pixbuf-2.0)

$(BUILD_DIR)/icons/%.png: icons/%.svg $(SVG2PNG)
	@mkdir -p $(dir $@)
	$(SVG2PNG) $< $@ $(ICON_SIZE)

$(RESOURCE_C): $(RESOURCE_XML) $(ICON_PNGS)
	@mkdir -p $(BUILD_DIR)
	glib-compile-resources --generate-source --c-name $(PLUGIN) \
		--sourcedir=$(BUILD_DIR)/icons --target=$@ $(RESOURCE_XML)

install: $(TARGET)
	install -d $(DESTDIR)$(PLUGIN_DIR)
	install -m 755 $(TARGET) $(DESTDIR)$(PLUGIN_DIR)/$(TARGET)
	install -d $(DESTDIR)$(DESKTOP_DIR)
	install -m 644 $(PLUGIN).desktop $(DESTDIR)$(DESKTOP_DIR)/$(PLUGIN).desktop

uninstall:
	rm -f $(DESTDIR)$(PLUGIN_DIR)/$(TARGET)
	rm -f $(DESTDIR)$(DESKTOP_DIR)/$(PLUGIN).desktop

clean:
	rm -rf $(BUILD_DIR)
	rm -f $(TARGET)

.PHONY: all install uninstall clean
