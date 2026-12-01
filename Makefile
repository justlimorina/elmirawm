# SPDX-License-Identifier: MIT
.POSIX:
.SUFFIXES:

include config.mk

CPPFLAGS = -I. -Isrc -DWLR_USE_UNSTABLE -D_POSIX_C_SOURCE=200809L \
	-DVERSION=\"$(VERSION)\" $(XWAYLAND)
DEVCFLAGS = -std=c11 -g -Wall -Wextra -Wshadow -Werror=implicit \
	-Werror=return-type -Werror=incompatible-pointer-types -Werror=strict-prototypes

PKGS      = wayland-server xkbcommon libinput cairo pangocairo $(XLIBS)
ELM_CFLAGS = `$(PKG_CONFIG) --cflags $(PKGS)` $(WLR_INCS) $(CPPFLAGS) $(DEVCFLAGS) $(CFLAGS)
LDLIBS    = `$(PKG_CONFIG) --libs $(PKGS)` $(WLR_LIBS) -lm $(LIBS)

OBJS = src/main.o src/log.o src/util.o src/output.o src/view.o src/input.o src/xwayland.o \
	toml.o config_loader.o render_titlebar.o render_menu.o

PROTOS = xdg-shell-protocol.h cursor-shape-v1-protocol.h \
	pointer-constraints-unstable-v1-protocol.h \
	wlr-layer-shell-unstable-v1-protocol.h \
	wlr-output-power-management-unstable-v1-protocol.h

all: elmirawm

elmirawm: $(OBJS)
	$(CC) $(OBJS) $(ELM_CFLAGS) $(LDFLAGS) $(LDLIBS) -o $@

$(OBJS): $(PROTOS) config.mk

src/main.o src/output.o src/view.o src/input.o src/xwayland.o: src/server.h src/log.h src/util.h config_loader.h
src/view.o: render_titlebar.h
src/input.o: render_menu.h

WAYLAND_SCANNER   = `$(PKG_CONFIG) --variable=wayland_scanner wayland-scanner`
WAYLAND_PROTOCOLS = `$(PKG_CONFIG) --variable=pkgdatadir wayland-protocols`

xdg-shell-protocol.h:
	$(WAYLAND_SCANNER) server-header \
		$(WAYLAND_PROTOCOLS)/stable/xdg-shell/xdg-shell.xml $@
cursor-shape-v1-protocol.h:
	$(WAYLAND_SCANNER) enum-header \
		$(WAYLAND_PROTOCOLS)/staging/cursor-shape/cursor-shape-v1.xml $@
pointer-constraints-unstable-v1-protocol.h:
	$(WAYLAND_SCANNER) enum-header \
		$(WAYLAND_PROTOCOLS)/unstable/pointer-constraints/pointer-constraints-unstable-v1.xml $@
wlr-layer-shell-unstable-v1-protocol.h:
	$(WAYLAND_SCANNER) enum-header \
		protocols/wlr-layer-shell-unstable-v1.xml $@
wlr-output-power-management-unstable-v1-protocol.h:
	$(WAYLAND_SCANNER) server-header \
		protocols/wlr-output-power-management-unstable-v1.xml $@

clean:
	rm -f elmirawm src/*.o *.o *-protocol.h

dist: clean
	mkdir -p elmirawm-$(VERSION)/src elmirawm-$(VERSION)/protocols
	cp -R LICENSE Makefile config.mk config.toml.example README.md elmirawm.1 elmirawm.desktop \
		toml.c toml.h config_loader.c config_loader.h render_titlebar.c render_titlebar.h \
		render_menu.c render_menu.h elmirawm-$(VERSION)
	cp -R src/* elmirawm-$(VERSION)/src/
	cp -R protocols/* elmirawm-$(VERSION)/protocols/
	tar -caf elmirawm-$(VERSION).tar.gz elmirawm-$(VERSION)
	rm -rf elmirawm-$(VERSION)

install: elmirawm
	mkdir -p $(DESTDIR)$(PREFIX)/bin $(DESTDIR)$(MANDIR)/man1 $(DESTDIR)$(DATADIR)/wayland-sessions
	rm -f $(DESTDIR)$(PREFIX)/bin/elmirawm
	cp -f elmirawm $(DESTDIR)$(PREFIX)/bin/elmirawm
	chmod 755 $(DESTDIR)$(PREFIX)/bin/elmirawm
	cp -f elmirawm.1 $(DESTDIR)$(MANDIR)/man1/elmirawm.1
	chmod 644 $(DESTDIR)$(MANDIR)/man1/elmirawm.1
	cp -f elmirawm.desktop $(DESTDIR)$(DATADIR)/wayland-sessions/elmirawm.desktop
	chmod 644 $(DESTDIR)$(DATADIR)/wayland-sessions/elmirawm.desktop

uninstall:
	rm -f $(DESTDIR)$(PREFIX)/bin/elmirawm $(DESTDIR)$(MANDIR)/man1/elmirawm.1 \
		$(DESTDIR)$(DATADIR)/wayland-sessions/elmirawm.desktop

.SUFFIXES: .c .o
.c.o:
	$(CC) $(ELM_CFLAGS) -c $< -o $@
