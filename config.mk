# SPDX-License-Identifier: MIT
VERSION = 0.2.0-mit

PKG_CONFIG = pkg-config
CC         = cc

PREFIX  = /usr/local
MANDIR  = $(PREFIX)/share/man
DATADIR = $(PREFIX)/share

CFLAGS  ?= -O2 -pipe
LDFLAGS ?= -Wl,-O1,--as-needed

WLR_INCS = `$(PKG_CONFIG) --cflags wlroots-0.20 2>/dev/null || $(PKG_CONFIG) --cflags wlroots`
WLR_LIBS = `$(PKG_CONFIG) --libs wlroots-0.20 2>/dev/null || $(PKG_CONFIG) --libs wlroots`

# XWayland support
XWAYLAND = -DXWAYLAND
XLIBS    = xcb xcb-icccm
