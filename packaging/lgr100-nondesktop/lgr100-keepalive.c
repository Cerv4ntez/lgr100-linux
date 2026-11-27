// SPDX-License-Identifier: BSL-1.0
/*
 * lgr100-keepalive: keep video going to the LG R100 until Monado takes over.
 *
 * The LG R100 gives the source ~6 s to deliver video after it (re)initialises
 * its display bridge (power-up, replug, internal recovery). If none arrives it
 * drops hotplug for good until it is power cycled. With the headset marked
 * non-desktop nobody drives it, so this tool leases the connector from the
 * Wayland compositor (wp_drm_lease_v1) as soon as it is offered, sets the
 * preferred mode with a black framebuffer and holds it. If the lease is
 * revoked (hotplug bounce) it leases again as soon as the connector returns.
 *
 * It steps aside while a monado-service process exists (Monado leases the
 * connector itself) and takes over again as soon as Monado is gone. The
 * handover waits until Monado is ready to lease (it logged "Requesting
 * connector" to the journal, or 5 s passed), then leaves the Wayland
 * compositor completely, like a killed client. Releasing the lease while
 * staying connected, as soon as Monado started, once crashed mutter 51.1's
 * KMS thread.
 *
 * usage: lgr100-keepalive [CONNECTOR]   (default DP-4)
 */

#define _GNU_SOURCE
#include <errno.h>
#include <poll.h>
#include <signal.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <dirent.h>
#include <time.h>
#include <unistd.h>

#include <systemd/sd-journal.h>
#include <wayland-client.h>
#include <xf86drm.h>
#include <xf86drmMode.h>

#include "drm-lease-v1-client-protocol.h"

static volatile sig_atomic_t quit = 0;
static const char *want = "DP-4";

static void
on_signal(int sig)
{
	(void)sig;
	quit = 1;
}

static void
logf_(const char *fmt, ...)
{
	struct timespec ts;
	clock_gettime(CLOCK_REALTIME, &ts);
	struct tm tm;
	localtime_r(&ts.tv_sec, &tm);
	fprintf(stderr, "%02d:%02d:%02d.%03ld lgr100-keepalive: ", tm.tm_hour, tm.tm_min, tm.tm_sec,
	        ts.tv_nsec / 1000000);
	va_list ap;
	va_start(ap, fmt);
	vfprintf(stderr, fmt, ap);
	va_end(ap);
	fputc('\n', stderr);
}

struct connector
{
	struct wp_drm_lease_connector_v1 *obj;
	struct device *dev;
	char *name;
	uint32_t id;
	bool done, withdrawn;
	//! Leasing or lighting it failed (e.g. offered via the wrong GPU), skip it.
	bool bad;
	struct connector *next;
};

struct device
{
	struct wp_drm_lease_device_v1 *obj;
	struct connector *connectors;
	struct device *next;
};

struct lease
{
	struct wp_drm_lease_v1 *obj;
	int fd;
	bool finished;
	uint32_t connector_id;
	struct connector *conn;
};

static struct device *devices = NULL;

// KMS state on the leased fd.
static uint32_t fb_id = 0, dumb_handle = 0;

/* Wayland listeners */

static void
conn_name(void *data, struct wp_drm_lease_connector_v1 *c, const char *name)
{
	struct connector *conn = data;
	free(conn->name);
	conn->name = strdup(name);
}

static void
conn_description(void *data, struct wp_drm_lease_connector_v1 *c, const char *d)
{}

static void
conn_id(void *data, struct wp_drm_lease_connector_v1 *c, uint32_t id)
{
	((struct connector *)data)->id = id;
}

static void
conn_done(void *data, struct wp_drm_lease_connector_v1 *c)
{
	struct connector *conn = data;
	conn->done = true;
	logf_("connector %s (id %u) offered", conn->name ? conn->name : "?", conn->id);
}

static void
conn_withdrawn(void *data, struct wp_drm_lease_connector_v1 *c)
{
	struct connector *conn = data;
	conn->withdrawn = true;
}

static const struct wp_drm_lease_connector_v1_listener conn_listener = {
    .name = conn_name,
    .description = conn_description,
    .connector_id = conn_id,
    .done = conn_done,
    .withdrawn = conn_withdrawn,
};

static void
dev_drm_fd(void *data, struct wp_drm_lease_device_v1 *d, int fd)
{
	close(fd); // not needed, we only use the leased fd
}

static void
dev_connector(void *data, struct wp_drm_lease_device_v1 *d, struct wp_drm_lease_connector_v1 *c)
{
	struct device *dev = data;
	struct connector *conn = calloc(1, sizeof(*conn));
	conn->obj = c;
	conn->dev = dev;
	wp_drm_lease_connector_v1_add_listener(c, &conn_listener, conn);
	conn->next = dev->connectors;
	dev->connectors = conn;
}

static void
dev_done(void *data, struct wp_drm_lease_device_v1 *d)
{}

static void
dev_released(void *data, struct wp_drm_lease_device_v1 *d)
{}

static const struct wp_drm_lease_device_v1_listener dev_listener = {
    .drm_fd = dev_drm_fd,
    .connector = dev_connector,
    .done = dev_done,
    .released = dev_released,
};

static void
lease_fd(void *data, struct wp_drm_lease_v1 *l, int32_t fd)
{
	((struct lease *)data)->fd = fd;
}

static void
lease_finished(void *data, struct wp_drm_lease_v1 *l)
{
	((struct lease *)data)->finished = true;
}

static const struct wp_drm_lease_v1_listener lease_listener = {
    .lease_fd = lease_fd,
    .finished = lease_finished,
};

static void
reg_global(void *data, struct wl_registry *reg, uint32_t name, const char *iface, uint32_t version)
{
	if (strcmp(iface, wp_drm_lease_device_v1_interface.name) != 0) {
		return;
	}
	struct device *dev = calloc(1, sizeof(*dev));
	dev->obj = wl_registry_bind(reg, name, &wp_drm_lease_device_v1_interface, 1);
	wp_drm_lease_device_v1_add_listener(dev->obj, &dev_listener, dev);
	dev->next = devices;
	devices = dev;
}

static void
reg_global_remove(void *data, struct wl_registry *reg, uint32_t name)
{}

static const struct wl_registry_listener reg_listener = {
    .global = reg_global,
    .global_remove = reg_global_remove,
};

static struct connector *
find_offered(void)
{
	for (struct device *dev = devices; dev; dev = dev->next) {
		for (struct connector *c = dev->connectors; c; c = c->next) {
			if (c->done && !c->withdrawn && !c->bad && c->name && strcmp(c->name, want) == 0) {
				return c;
			}
		}
	}
	return NULL;
}


// Connector status from sysfs, the lease fd doesn't tell us about hotplug.
static bool
sysfs_connected(void)
{
	char path[256];
	for (int card = 0; card < 16; card++) {
		snprintf(path, sizeof(path), "/sys/class/drm/card%d-%s/status", card, want);
		FILE *f = fopen(path, "r");
		if (!f) {
			continue;
		}
		char buf[32] = {0};
		bool ok = fgets(buf, sizeof(buf), f) && strncmp(buf, "connected", 9) == 0;
		fclose(f);
		return ok;
	}
	return false;
}


// PID of a running monado-service (it leases the connector itself), or 0.
static pid_t
monado_pid(void)
{
	DIR *d = opendir("/proc");
	if (!d) {
		return 0;
	}
	pid_t found = 0;
	struct dirent *e;
	char path[300], comm[32];
	while (!found && (e = readdir(d)) != NULL) {
		if (e->d_name[0] < '0' || e->d_name[0] > '9') {
			continue;
		}
		snprintf(path, sizeof(path), "/proc/%s/comm", e->d_name);
		FILE *f = fopen(path, "r");
		if (!f) {
			continue;
		}
		if (fgets(comm, sizeof(comm), f) && strcmp(comm, "monado-service\n") == 0) {
			found = (pid_t)atoi(e->d_name);
		}
		fclose(f);
	}
	closedir(d);
	return found;
}

// Has monado-service <pid> logged that it is waiting for a connector? Only
// works when its output goes to the journal (monado.service).
static bool
monado_requesting(pid_t pid)
{
	sd_journal *j;
	if (sd_journal_open(&j, SD_JOURNAL_LOCAL_ONLY) < 0) {
		return false;
	}
	char match[32];
	snprintf(match, sizeof(match), "_PID=%d", (int)pid);
	bool found = false;
	if (sd_journal_add_match(j, match, 0) >= 0) {
		while (!found && sd_journal_next(j) > 0) {
			const void *data;
			size_t len;
			if (sd_journal_get_data(j, "MESSAGE", &data, &len) >= 0 &&
			    memmem(data, len, "Requesting connector", 20) != NULL) {
				found = true;
			}
		}
	}
	sd_journal_close(j);
	return found;
}

/* KMS: light the leased connector with a black framebuffer */

static bool
light_up(int fd, uint32_t connector_id)
{
	drmModeRes *res = drmModeGetResources(fd);
	if (!res) {
		logf_("drmModeGetResources failed: %s", strerror(errno));
		return false;
	}

	drmModeConnector *conn = drmModeGetConnector(fd, connector_id);
	if (!conn || conn->count_modes == 0) {
		logf_("connector %u has no modes", connector_id);
		drmModeFreeResources(res);
		if (conn) {
			drmModeFreeConnector(conn);
		}
		return false;
	}

	// Preferred mode first, else the first one.
	drmModeModeInfo mode = conn->modes[0];
	for (int i = 0; i < conn->count_modes; i++) {
		if (conn->modes[i].type & DRM_MODE_TYPE_PREFERRED) {
			mode = conn->modes[i];
			break;
		}
	}

	if (res->count_crtcs < 1) {
		logf_("lease has no CRTC");
		drmModeFreeConnector(conn);
		drmModeFreeResources(res);
		return false;
	}
	uint32_t crtc_id = res->crtcs[0];

	// Re-lighting after a hotplug bounce: drop the old buffer first.
	if (fb_id) {
		drmModeRmFB(fd, fb_id);
		fb_id = 0;
	}
	if (dumb_handle) {
		struct drm_mode_destroy_dumb destroy = {.handle = dumb_handle};
		drmIoctl(fd, DRM_IOCTL_MODE_DESTROY_DUMB, &destroy);
		dumb_handle = 0;
	}

	struct drm_mode_create_dumb create = {.width = mode.hdisplay, .height = mode.vdisplay, .bpp = 32};
	if (drmIoctl(fd, DRM_IOCTL_MODE_CREATE_DUMB, &create) != 0) {
		logf_("create dumb buffer failed: %s", strerror(errno));
		drmModeFreeConnector(conn);
		drmModeFreeResources(res);
		return false;
	}
	dumb_handle = create.handle;

	// Dumb buffers are zero-initialised (black), no need to map them.
	if (drmModeAddFB(fd, mode.hdisplay, mode.vdisplay, 24, 32, create.pitch, create.handle, &fb_id) != 0) {
		logf_("drmModeAddFB failed: %s", strerror(errno));
		drmModeFreeConnector(conn);
		drmModeFreeResources(res);
		return false;
	}

	int ret = drmModeSetCrtc(fd, crtc_id, fb_id, 0, 0, &connector_id, 1, &mode);
	drmModeFreeConnector(conn);
	drmModeFreeResources(res);
	if (ret != 0) {
		logf_("drmModeSetCrtc failed: %s", strerror(errno));
		return false;
	}

	logf_("sending black video, %ux%u@%u", mode.hdisplay, mode.vdisplay, mode.vrefresh);
	return true;
}

// Give the lease back. Order matters: mutter (51.x) crashes its KMS thread
// if it tries to revoke a lease the kernel no longer has (revoke -> ENOENT
// -> bad unref). Closing the leased fd ends the lease in the kernel, so the
// compositor must have processed our destroy request (roundtrip) before we
// close the fd.
static void
drop_lease(struct wl_display *display, struct lease *l)
{
	if (l->obj) {
		wp_drm_lease_v1_destroy(l->obj);
		if (display && wl_display_roundtrip(display) < 0) {
			logf_("Wayland roundtrip failed while releasing the lease");
		}
	}
	if (l->fd >= 0) {
		close(l->fd); // also frees the framebuffer and dumb buffer
	}
	*l = (struct lease){.fd = -1};
	fb_id = dumb_handle = 0;
}

static double
now_s(void)
{
	struct timespec ts;
	clock_gettime(CLOCK_MONOTONIC, &ts);
	return ts.tv_sec + ts.tv_nsec / 1e9;
}

static struct wl_display *
wl_connect(void)
{
	struct wl_display *display = wl_display_connect(NULL);
	if (!display) {
		logf_("cannot connect to the Wayland display");
		return NULL;
	}
	struct wl_registry *reg = wl_display_get_registry(display);
	wl_registry_add_listener(reg, &reg_listener, NULL);
	wl_display_roundtrip(display);
	if (!devices) {
		logf_("compositor has no drm-lease support");
		wl_display_disconnect(display);
		return NULL;
	}
	wl_display_roundtrip(display);
	wl_registry_destroy(reg);
	return display;
}

// Release the lease (destroy + roundtrip, then close the fd, see
// drop_lease) and only then drop the Wayland connection.
static void
wl_leave(struct wl_display **display, struct lease *l)
{
	drop_lease(*display, l);
	if (*display) {
		wl_display_disconnect(*display);
		*display = NULL;
	}

	// The proxies died with the connection, free our bookkeeping.
	while (devices) {
		struct device *dev = devices;
		devices = dev->next;
		while (dev->connectors) {
			struct connector *c = dev->connectors;
			dev->connectors = c->next;
			free(c->name);
			free(c);
		}
		free(dev);
	}
}

enum handover
{
	HOLDING,  // we drive the connector
	WAITING,  // monado-service started, waiting until it requests the connector
	RELEASED, // Monado has it, we are disconnected from Wayland
};

// How long to wait for Monado's "Requesting connector" before releasing
// anyway (Monado waits up to XRT_COMPOSITOR_WAYLAND_CONNECTOR_WAIT, 10 s).
#define REQUEST_TIMEOUT_S 5.0
// Pause between Monado requesting the connector and us releasing it.
#define RELEASE_DELAY_S 0.2

int
main(int argc, char **argv)
{
	if (argc > 1) {
		want = argv[1];
	}

	struct sigaction sa = {.sa_handler = on_signal};
	sigaction(SIGINT, &sa, NULL);
	sigaction(SIGTERM, &sa, NULL);

	struct lease l = {.fd = -1};
	struct wl_display *display = NULL;
	enum handover state = HOLDING;
	pid_t mpid = monado_pid();
	double wait_start = 0, requested_at = 0;

	if (mpid) {
		// Started while Monado runs (e.g. restarted): stay out of its way.
		logf_("monado-service (pid %d) is running, leaving %s to it", (int)mpid, want);
		state = RELEASED;
	} else if (!(display = wl_connect())) {
		return 1;
	}
	if (display) {
		logf_("waiting for %s", want);
	}

	bool lit = false;
	bool was_connected = sysfs_connected();

	struct timespec last_clear = {0};
	bool refused_logged = false;
	int monado_check = 0;

	while (!quit) {
		double t = now_s();

		// Monado state, checked every ~200 ms (every poll while handing over).
		if (state == WAITING || monado_check-- <= 0) {
			monado_check = 4;
			pid_t p = monado_pid();
			if (state == HOLDING && p) {
				logf_("monado-service (pid %d) started, holding %s until it requests it", (int)p, want);
				state = WAITING;
				mpid = p;
				wait_start = t;
				requested_at = 0;
			} else if (state == WAITING && p != mpid) {
				logf_("monado-service (pid %d) went away before taking %s, keeping it", (int)mpid, want);
				state = HOLDING;
			} else if (state == RELEASED && !p) {
				logf_("monado-service is gone, taking %s over again", want);
				if (!(display = wl_connect())) {
					// Compositor gone (session ending), systemd restarts us.
					return 1;
				}
				state = HOLDING;
				lit = false;
				refused_logged = false;
			}
		}

		if (state == WAITING) {
			if (!requested_at) {
				if (monado_requesting(mpid)) {
					requested_at = t;
					logf_("monado-service requested %s", want);
				} else if (t - wait_start >= REQUEST_TIMEOUT_S) {
					requested_at = t - RELEASE_DELAY_S;
					logf_("no connector request from monado-service seen in %.0f s, releasing anyway",
					      REQUEST_TIMEOUT_S);
				}
			}
			if (requested_at && t - requested_at >= RELEASE_DELAY_S) {
				logf_("releasing %s to monado-service (pid %d)", want, (int)mpid);
				wl_leave(&display, &l);
				lit = false;
				state = RELEASED;
			}
		}

		if (state == RELEASED) {
			// Disconnected from Wayland, just watch for Monado to go away.
			struct timespec ts = {.tv_nsec = 50 * 1000 * 1000};
			nanosleep(&ts, NULL);
			continue;
		}

		// Give connectors that failed another chance every 2 s, the
		// compositor may keep offering the same object after a replug.
		struct timespec now;
		clock_gettime(CLOCK_MONOTONIC, &now);
		if (now.tv_sec - last_clear.tv_sec >= 2) {
			last_clear = now;
			for (struct device *dev = devices; dev; dev = dev->next) {
				for (struct connector *c = dev->connectors; c; c = c->next) {
					c->bad = false;
				}
			}
		}

		// The compositor may keep our lease across a hotplug bounce, but the
		// link has to be trained again: set the mode again when it returns.
		bool connected = sysfs_connected();
		if (connected != was_connected) {
			logf_("%s %s", want, connected ? "reconnected" : "disconnected");
			if (connected && l.fd >= 0) {
				lit = false;
			}
			was_connected = connected;
		}

		if (l.obj == NULL) {
			struct connector *c = find_offered();
			if (c) {
				struct wp_drm_lease_request_v1 *req = wp_drm_lease_device_v1_create_lease_request(c->dev->obj);
				wp_drm_lease_request_v1_request_connector(req, c->obj);
				l = (struct lease){.obj = wp_drm_lease_request_v1_submit(req), .fd = -1,
				                   .connector_id = c->id, .conn = c};
				wp_drm_lease_v1_add_listener(l.obj, &lease_listener, &l);
				lit = false;
				if (!refused_logged) {
					logf_("requesting lease for %s", want);
				}
			}
		} else if (l.finished) {
			if (l.fd < 0 && l.conn) {
				// Refused before we got an fd, try another offer of it.
				l.conn->bad = true;
				if (!refused_logged) {
					logf_("lease refused (display not there yet?), retrying quietly");
					refused_logged = true;
				}
			} else {
				logf_("lease ended (display lost), waiting for %s again", want);
			}
			drop_lease(display, &l);
		} else if (l.fd >= 0 && !lit && connected) {
			lit = light_up(l.fd, l.connector_id);
			refused_logged = false;
			if (!lit) {
				l.conn->bad = true;
				drop_lease(display, &l);
			}
		}

		// Wait for Wayland events (or a signal).
		wl_display_flush(display);
		struct pollfd pfd = {.fd = wl_display_get_fd(display), .events = POLLIN};
		if (wl_display_prepare_read(display) != 0) {
			wl_display_dispatch_pending(display);
			continue;
		}
		int n = poll(&pfd, 1, 50);
		if (n > 0) {
			wl_display_read_events(display);
		} else {
			wl_display_cancel_read(display);
		}
		if (wl_display_dispatch_pending(display) < 0) {
			logf_("Wayland connection lost");
			break;
		}
	}

	logf_("exiting, releasing %s", want);
	wl_leave(&display, &l);
	return 0;
}
