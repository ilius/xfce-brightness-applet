PLUGIN    = brightness
TARGET    = lib$(PLUGIN).so
SOURCE    = src/brightness-plugin.c
PKGS      = libxfce4panel-2.0 gtk+-3.0 libxfce4util-1.0

CC        ?= gcc
CFLAGS    += -O2 -Wall -Wextra -fPIC $(shell pkg-config --cflags $(PKGS))
LIBS      = $(shell pkg-config --libs $(PKGS))

PLUGIN_DIR = $(shell pkg-config --variable=libdir libxfce4panel-2.0)/xfce4/panel/plugins
DESKTOP_DIR = $(shell pkg-config --variable=datarootdir libxfce4panel-2.0)/xfce4/panel/plugins

all: $(TARGET)

$(TARGET): $(SOURCE)
	$(CC) $(CFLAGS) -shared -o $@ $< $(LIBS)

install: $(TARGET)
	install -d $(DESTDIR)$(PLUGIN_DIR)
	install -m 755 $(TARGET) $(DESTDIR)$(PLUGIN_DIR)/$(TARGET)
	install -d $(DESTDIR)$(DESKTOP_DIR)
	install -m 644 $(PLUGIN).desktop $(DESTDIR)$(DESKTOP_DIR)/$(PLUGIN).desktop

uninstall:
	rm -f $(DESTDIR)$(PLUGIN_DIR)/$(TARGET)
	rm -f $(DESTDIR)$(DESKTOP_DIR)/$(PLUGIN).desktop

clean:
	rm -f $(TARGET)

.PHONY: all install uninstall clean
