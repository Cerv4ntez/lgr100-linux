# SPDX-License-Identifier: BSL-1.0
PROTO := /usr/share/wayland-protocols/staging/drm-lease/drm-lease-v1.xml
CFLAGS += -O2 -Wall -Wextra -Wno-unused-parameter $(shell pkg-config --cflags libdrm wayland-client libsystemd)
LDLIBS += $(shell pkg-config --libs libdrm wayland-client libsystemd)

lgr100-keepalive: lgr100-keepalive.c drm-lease-v1-protocol.c drm-lease-v1-client-protocol.h
	$(CC) $(CFLAGS) -I. -o $@ lgr100-keepalive.c drm-lease-v1-protocol.c $(LDLIBS)

drm-lease-v1-client-protocol.h: $(PROTO)
	wayland-scanner client-header $< $@
drm-lease-v1-protocol.c: $(PROTO)
	wayland-scanner private-code $< $@

clean:
	rm -f lgr100-keepalive drm-lease-v1-protocol.c drm-lease-v1-client-protocol.h
