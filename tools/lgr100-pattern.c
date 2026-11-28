// SPDX-License-Identifier: BSL-1.0
// lgr100-pattern: OpenXR test pictures for tuning the LG 360 VR (R100) with
// lgr100-tune. Everything is drawn by viewing angle from each eye's current
// field of view (as the runtime reports it every frame), so a target "at
// infinity" sits at exactly the same angle in both eyes even when the eyes'
// fields of view are asymmetric. When the runtime's FOV or eye positions
// change (live tuning), the pictures are redrawn.
//
// Pictures (head-locked):
//   grid:    alignment grid at infinity, red in the left eye, green in the
//            right eye, a line every 5 degrees. Fused and aligned it looks
//            like one grid; lines that stay doubled show the misalignment.
//   depth:   white posts at 0.5, 1, 2 and 4 m and at infinity, drawn with the
//            right disparity for the eye distance. If only the near ones
//            double, the scale or eye distance is off, not the position.
//   ruler:   nothing to fuse: the left eye sees a red cross, the right eye
//            green scales in degrees. Where the red lines cross the scales
//            shows where the eyes point when nothing holds them together.
//   lens:    the same white grid and circles (10/20/30 degrees) in both eyes,
//            for checking that lines are straight and circles round.
//   target:  the same picture in both eyes: crosshair, rings and an "F".
//
// The picture and two lines of text come from a state file written by
// lgr100-tune ($XDG_RUNTIME_DIR/lgr100-tune.state, or the first argument):
//   pattern=grid
//   line1=LEFT EYE HORIZONTAL +1.30 MM
//   line2=ARROWS CHANGE, TAB NEXT
// Without a state file it shows the grid. Exits on SIGTERM/SIGINT.
//
// build: cc -O2 -o lgr100-pattern lgr100-pattern.c -lopenxr_loader -lvulkan -lm

#define XR_USE_GRAPHICS_API_VULKAN
#include <vulkan/vulkan.h>
#include <openxr/openxr.h>
#include <openxr/openxr_platform.h>

#include <math.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>

#define XR_CK(x)                                                                                                       \
	do {                                                                                                           \
		XrResult r_ = (x);                                                                                     \
		if (XR_FAILED(r_)) {                                                                                   \
			fprintf(stderr, "%s failed: %d (line %d)\n", #x, r_, __LINE__);                                \
			exit(1);                                                                                       \
		}                                                                                                      \
	} while (0)
#define VK_CK(x)                                                                                                       \
	do {                                                                                                           \
		VkResult r_ = (x);                                                                                     \
		if (r_ != VK_SUCCESS) {                                                                                \
			fprintf(stderr, "%s failed: %d (line %d)\n", #x, r_, __LINE__);                                \
			exit(1);                                                                                       \
		}                                                                                                      \
	} while (0)

#define DEG (3.14159265358979 / 180.0)

static volatile sig_atomic_t g_stop = 0;

static void
on_signal(int sig)
{
	(void)sig;
	g_stop = 1;
}

/*
 * 5x7 font: '^' is drawn as a degree sign.
 */

static const char font_chars[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789 .,-+:/()=<>^%";
static const uint8_t font_rows[][7] = {
    {14, 17, 17, 31, 17, 17, 17}, {30, 17, 17, 30, 17, 17, 30}, {14, 17, 16, 16, 16, 17, 14}, // A B C
    {30, 17, 17, 17, 17, 17, 30}, {31, 16, 16, 30, 16, 16, 31}, {31, 16, 16, 30, 16, 16, 16}, // D E F
    {14, 17, 16, 23, 17, 17, 15}, {17, 17, 17, 31, 17, 17, 17}, {14, 4, 4, 4, 4, 4, 14},      // G H I
    {7, 2, 2, 2, 2, 18, 12},      {17, 18, 20, 24, 20, 18, 17}, {16, 16, 16, 16, 16, 16, 31}, // J K L
    {17, 27, 21, 21, 17, 17, 17}, {17, 17, 25, 21, 19, 17, 17}, {14, 17, 17, 17, 17, 17, 14}, // M N O
    {30, 17, 17, 30, 16, 16, 16}, {14, 17, 17, 17, 21, 18, 13}, {30, 17, 17, 30, 20, 18, 17}, // P Q R
    {15, 16, 16, 14, 1, 1, 30},   {31, 4, 4, 4, 4, 4, 4},       {17, 17, 17, 17, 17, 17, 14}, // S T U
    {17, 17, 17, 17, 17, 10, 4},  {17, 17, 17, 21, 21, 21, 10}, {17, 17, 10, 4, 10, 17, 17},  // V W X
    {17, 17, 10, 4, 4, 4, 4},     {31, 1, 2, 4, 8, 16, 31},                                   // Y Z
    {14, 17, 19, 21, 25, 17, 14}, {4, 12, 4, 4, 4, 4, 14},      {14, 17, 1, 2, 4, 8, 31},     // 0 1 2
    {31, 2, 4, 2, 1, 17, 14},     {2, 6, 10, 18, 31, 2, 2},     {31, 16, 30, 1, 1, 17, 14},   // 3 4 5
    {6, 8, 16, 30, 17, 17, 14},   {31, 1, 2, 4, 8, 8, 8},       {14, 17, 17, 14, 17, 17, 14}, // 6 7 8
    {14, 17, 17, 15, 1, 2, 12},                                                               // 9
    {0, 0, 0, 0, 0, 0, 0},        {0, 0, 0, 0, 0, 12, 12},      {0, 0, 0, 0, 12, 4, 8},       // space . ,
    {0, 0, 0, 31, 0, 0, 0},       {0, 4, 4, 31, 4, 4, 0},       {0, 12, 12, 0, 12, 12, 0},    // - + :
    {1, 2, 2, 4, 8, 8, 16},       {2, 4, 8, 8, 8, 4, 2},        {8, 4, 2, 2, 2, 4, 8},        // / ( )
    {0, 0, 31, 0, 31, 0, 0},      {2, 4, 8, 16, 8, 4, 2},       {8, 4, 2, 1, 2, 4, 8},        // = < >
    {12, 18, 18, 12, 0, 0, 0},    {25, 26, 2, 4, 8, 11, 19},                                  // ^ %
};

static const uint8_t *
glyph(char c)
{
	if (c >= 'a' && c <= 'z') {
		c = (char)(c - 'a' + 'A');
	}
	const char *p = strchr(font_chars, c);
	return p != NULL && c != '\0' ? font_rows[p - font_chars] : font_rows[36]; // unknown: space
}

/*
 * One eye's picture: pixel <-> tangent of the viewing angle (a right, b up).
 */

struct canvas
{
	uint8_t *px;
	int w, h;
	int bgra;
	double tl, tr, tu, td; // tan of the fov angles (tl, td negative)
	double ex;             // eye x position in metres (head centre = 0)
};

struct rgb
{
	uint8_t r, g, b;
};

static const struct rgb BG = {28, 28, 32};
static const struct rgb WHITE = {235, 235, 235};
static const struct rgb GREY = {120, 120, 120};
static const struct rgb RED = {255, 50, 40};
static const struct rgb GREEN = {40, 230, 60};
static const struct rgb YELLOW = {240, 210, 0};

static double
cx_of(const struct canvas *c, double a)
{
	return (a - c->tl) / (c->tr - c->tl) * c->w;
}

static double
cy_of(const struct canvas *c, double b)
{
	return (c->tu - b) / (c->tu - c->td) * c->h;
}

//! Pixels per unit of tan, horizontally.
static double
px_per_tan(const struct canvas *c)
{
	return c->w / (c->tr - c->tl);
}

static void
put(struct canvas *c, int x, int y, struct rgb col)
{
	if (x < 0 || y < 0 || x >= c->w || y >= c->h) {
		return;
	}
	uint8_t *p = c->px + ((size_t)y * c->w + x) * 4;
	p[0] = c->bgra ? col.b : col.r;
	p[1] = col.g;
	p[2] = c->bgra ? col.r : col.b;
	p[3] = 255;
}

static void
rect(struct canvas *c, double x0, double y0, double x1, double y1, struct rgb col)
{
	int ix0 = (int)floor(fmin(x0, x1)), ix1 = (int)ceil(fmax(x0, x1));
	int iy0 = (int)floor(fmin(y0, y1)), iy1 = (int)ceil(fmax(y0, y1));
	ix0 = ix0 < 0 ? 0 : ix0;
	iy0 = iy0 < 0 ? 0 : iy0;
	ix1 = ix1 > c->w ? c->w : ix1;
	iy1 = iy1 > c->h ? c->h : iy1;
	for (int y = iy0; y < iy1; y++) {
		for (int x = ix0; x < ix1; x++) {
			put(c, x, y, col);
		}
	}
}

//! Vertical line at angle a from b0 to b1, thickness in pixels.
static void
vline(struct canvas *c, double a, double b0, double b1, double thick, struct rgb col)
{
	double x = cx_of(c, a);
	rect(c, x - thick / 2, cy_of(c, b0), x + thick / 2, cy_of(c, b1), col);
}

static void
hline(struct canvas *c, double b, double a0, double a1, double thick, struct rgb col)
{
	double y = cy_of(c, b);
	rect(c, cx_of(c, a0), y - thick / 2, cx_of(c, a1), y + thick / 2, col);
}

//! Circle of angular radius r_deg around straight ahead (at infinity).
static void
circle(struct canvas *c, double r_deg, double thick, struct rgb col)
{
	double rt = tan(r_deg * DEG);
	int n = (int)(2 * 3.14159 * rt * px_per_tan(c)) + 16;
	for (int i = 0; i < n; i++) {
		double t = 2 * 3.14159265 * i / n;
		double x = cx_of(c, rt * cos(t)), y = cy_of(c, rt * sin(t));
		rect(c, x - thick / 2, y - thick / 2, x + thick / 2, y + thick / 2, col);
	}
}

static double
text_width(const char *s, double scale)
{
	return strlen(s) * 6 * scale - scale;
}

//! Text centred at pixel (x, y), scale = pixels per font dot.
static void
text_px(struct canvas *c, double x, double y, double scale, const char *s, struct rgb col)
{
	double x0 = x - text_width(s, scale) / 2, y0 = y - 3.5 * scale;
	for (size_t i = 0; s[i] != '\0'; i++) {
		const uint8_t *g = glyph(s[i]);
		for (int row = 0; row < 7; row++) {
			for (int bit = 0; bit < 5; bit++) {
				if (g[row] & (16 >> bit)) {
					double px = x0 + (i * 6 + bit) * scale, py = y0 + row * scale;
					rect(c, px, py, px + scale, py + scale, col);
				}
			}
		}
	}
}

//! Text at angle (a, b) at infinity, on a dark box so lines don't cut it.
static void
text_at(struct canvas *c, double a, double b, double scale, const char *s, struct rgb col)
{
	if (s[0] == '\0') {
		return;
	}
	double x = cx_of(c, a), y = cy_of(c, b), w = text_width(s, scale);
	rect(c, x - w / 2 - 2 * scale, y - 5.5 * scale, x + w / 2 + 2 * scale, y + 5.5 * scale, BG);
	text_px(c, x, y, scale, s, col);
}

/*
 * Pictures.
 */

static void
draw_grid(struct canvas *c, int eye)
{
	struct rgb col = eye == 0 ? RED : GREEN;
	for (int k = -16; k <= 16; k++) {
		double t = tan(k * 5 * DEG);
		double thick = k == 0 ? 4 : 2;
		vline(c, t, c->td, c->tu, thick, col);
		hline(c, t, c->tl, c->tr, thick, col);
	}
}

static void
draw_depth(struct canvas *c, double scale)
{
	// angle from the head centre, distance (0 = infinity), label
	static const struct
	{
		double deg, dist;
		const char *label;
	} posts[] = {
	    {-24, 0.5, "0.5 M"}, {-12, 1.0, "1 M"}, {0, 0.0, "INFINITY"}, {12, 2.0, "2 M"}, {24, 4.0, "4 M"},
	};
	for (size_t i = 0; i < sizeof(posts) / sizeof(posts[0]); i++) {
		double a, half_w;
		if (posts[i].dist == 0.0) {
			a = tan(posts[i].deg * DEG);
			half_w = 2.0 / px_per_tan(c);
		} else {
			double d = posts[i].dist;
			a = (d * tan(posts[i].deg * DEG) - c->ex) / d; // world x of the post seen from this eye
			half_w = 0.01 / d;                             // a post 2 cm wide
		}
		double x0 = cx_of(c, a - half_w), x1 = cx_of(c, a + half_w);
		rect(c, x0, cy_of(c, 0.20), x1, cy_of(c, -0.15), WHITE);
		// label at the post's distance too, so it fuses with it; the
		// infinity label goes above its post, where the near posts' labels
		// (shifted sideways by their depth) can't run into it
		double ly = posts[i].dist == 0.0 ? 0.24 : -0.20;
		text_px(c, cx_of(c, a), cy_of(c, ly), scale, posts[i].label, YELLOW);
	}
	// horizon line at infinity in both eyes as a reference
	hline(c, -0.26, -0.45, 0.45, 2, GREY);
}

static void
draw_ruler(struct canvas *c, int eye, double scale)
{
	if (eye == 0) {
		vline(c, 0, c->td, c->tu, 3, RED);
		hline(c, 0, c->tl, c->tr, 3, RED);
		return;
	}
	// right eye: scales through the centre, ticks every 0.5 degrees,
	// labels every 2 degrees (right/up positive)
	for (int k = -24; k <= 24; k++) {
		double t = tan(k * 0.5 * DEG);
		double len = (k % 4 == 0) ? 0.035 : (k % 2 == 0) ? 0.022 : 0.012;
		vline(c, t, -len, len, 2, GREEN);
		hline(c, t, -len, len, 2, GREEN);
		if (k % 4 == 0 && k != 0) {
			char s[8];
			snprintf(s, sizeof(s), "%+d", k / 2);
			text_px(c, cx_of(c, t), cy_of(c, -0.06), scale * 0.75, s, GREEN);
			text_px(c, cx_of(c, 0.07), cy_of(c, t), scale * 0.75, s, GREEN);
		}
	}
	hline(c, 0, tan(-12.5 * DEG), tan(12.5 * DEG), 1, GREEN);
	vline(c, 0, tan(-12.5 * DEG), tan(12.5 * DEG), 1, GREEN);
}

static void
draw_lens(struct canvas *c)
{
	for (int k = -16; k <= 16; k++) {
		double t = tan(k * 5 * DEG);
		vline(c, t, c->td, c->tu, k == 0 ? 3 : 2, WHITE);
		hline(c, t, c->tl, c->tr, k == 0 ? 3 : 2, WHITE);
	}
	circle(c, 10, 3, YELLOW);
	circle(c, 20, 3, YELLOW);
	circle(c, 30, 3, YELLOW);
}

static void
draw_target(struct canvas *c)
{
	double u = 0.05; // tan units
	for (int r = 1; r <= 6; r++) {
		circle(c, atan(r * u) / DEG, 2, GREY);
	}
	vline(c, 0, -0.32, 0.32, 3, WHITE);
	hline(c, 0, -0.45, 0.45, 3, WHITE);
	// "F", left of centre
	double fx = -5 * u, fy = 3 * u;
	rect(c, cx_of(c, fx), cy_of(c, fy), cx_of(c, fx + u), cy_of(c, fy - 6 * u), YELLOW);
	rect(c, cx_of(c, fx), cy_of(c, fy), cx_of(c, fx + 3 * u), cy_of(c, fy - u), YELLOW);
	rect(c, cx_of(c, fx), cy_of(c, fy - 2.5 * u), cx_of(c, fx + 2 * u), cy_of(c, fy - 3.5 * u), YELLOW);
}

struct state
{
	char pattern[32];
	char line1[96];
	char line2[96];
};

static void
draw(struct canvas *c, int eye, const struct state *st)
{
	for (int y = 0; y < c->h; y++) {
		for (int x = 0; x < c->w; x++) {
			put(c, x, y, BG);
		}
	}
	// text size: about 0.35 degrees per font dot
	double scale = fmax(2.0, round(tan(0.35 * DEG) * px_per_tan(c)));

	if (strcmp(st->pattern, "depth") == 0) {
		draw_depth(c, scale);
	} else if (strcmp(st->pattern, "ruler") == 0) {
		draw_ruler(c, eye, scale);
	} else if (strcmp(st->pattern, "lens") == 0) {
		draw_lens(c);
	} else if (strcmp(st->pattern, "target") == 0) {
		draw_target(c);
	} else {
		draw_grid(c, eye);
	}

	// the ruler's left eye stays empty apart from the cross, so the text
	// can't give the eyes anything to fuse
	if (!(strcmp(st->pattern, "ruler") == 0 && eye == 0)) {
		text_at(c, 0, tan(17 * DEG), scale, st->line1, WHITE);
		text_at(c, 0, tan(-17 * DEG), scale, st->line2, GREY);
	}
}

static void
read_state(const char *path, struct state *st)
{
	snprintf(st->pattern, sizeof(st->pattern), "grid");
	snprintf(st->line1, sizeof(st->line1), "LGR100 ALIGNMENT GRID");
	snprintf(st->line2, sizeof(st->line2), "START LGR100-TUNE TO ADJUST");
	FILE *f = fopen(path, "r");
	if (f == NULL) {
		return;
	}
	char line[160];
	while (fgets(line, sizeof(line), f) != NULL) {
		line[strcspn(line, "\r\n")] = '\0';
		if (strncmp(line, "pattern=", 8) == 0) {
			snprintf(st->pattern, sizeof(st->pattern), "%s", line + 8);
		} else if (strncmp(line, "line1=", 6) == 0) {
			snprintf(st->line1, sizeof(st->line1), "%s", line + 6);
		} else if (strncmp(line, "line2=", 6) == 0) {
			snprintf(st->line2, sizeof(st->line2), "%s", line + 6);
		}
	}
	fclose(f);
}

static uint32_t
find_memtype(VkPhysicalDevice pd, uint32_t bits, VkMemoryPropertyFlags want)
{
	VkPhysicalDeviceMemoryProperties mp;
	vkGetPhysicalDeviceMemoryProperties(pd, &mp);
	for (uint32_t i = 0; i < mp.memoryTypeCount; i++) {
		if ((bits & (1u << i)) && (mp.memoryTypes[i].propertyFlags & want) == want) {
			return i;
		}
	}
	fprintf(stderr, "no memory type\n");
	exit(1);
}

int
main(int argc, char **argv)
{
	char state_path[512];
	if (argc > 1) {
		snprintf(state_path, sizeof(state_path), "%s", argv[1]);
	} else {
		const char *rt = getenv("XDG_RUNTIME_DIR");
		snprintf(state_path, sizeof(state_path), "%s/lgr100-tune.state", rt != NULL ? rt : "/tmp");
	}

	struct sigaction sa = {.sa_handler = on_signal};
	sigaction(SIGTERM, &sa, NULL);
	sigaction(SIGINT, &sa, NULL);

	// Instance
	const char *exts[] = {XR_KHR_VULKAN_ENABLE2_EXTENSION_NAME};
	XrInstanceCreateInfo ici = {.type = XR_TYPE_INSTANCE_CREATE_INFO,
	                            .enabledExtensionCount = 1,
	                            .enabledExtensionNames = exts};
	strcpy(ici.applicationInfo.applicationName, "lgr100-pattern");
	ici.applicationInfo.apiVersion = XR_API_VERSION_1_0;
	XrInstance inst;
	XR_CK(xrCreateInstance(&ici, &inst));

	XrSystemGetInfo sgi = {.type = XR_TYPE_SYSTEM_GET_INFO, .formFactor = XR_FORM_FACTOR_HEAD_MOUNTED_DISPLAY};
	XrSystemId sys;
	XR_CK(xrGetSystem(inst, &sgi, &sys));

	PFN_xrGetVulkanGraphicsRequirements2KHR get_reqs;
	PFN_xrCreateVulkanInstanceKHR create_vk_inst;
	PFN_xrGetVulkanGraphicsDevice2KHR get_vk_dev;
	PFN_xrCreateVulkanDeviceKHR create_vk_dev;
	XR_CK(xrGetInstanceProcAddr(inst, "xrGetVulkanGraphicsRequirements2KHR", (PFN_xrVoidFunction *)&get_reqs));
	XR_CK(xrGetInstanceProcAddr(inst, "xrCreateVulkanInstanceKHR", (PFN_xrVoidFunction *)&create_vk_inst));
	XR_CK(xrGetInstanceProcAddr(inst, "xrGetVulkanGraphicsDevice2KHR", (PFN_xrVoidFunction *)&get_vk_dev));
	XR_CK(xrGetInstanceProcAddr(inst, "xrCreateVulkanDeviceKHR", (PFN_xrVoidFunction *)&create_vk_dev));

	XrGraphicsRequirementsVulkanKHR reqs = {.type = XR_TYPE_GRAPHICS_REQUIREMENTS_VULKAN2_KHR};
	XR_CK(get_reqs(inst, sys, &reqs));

	VkApplicationInfo vai = {.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO, .apiVersion = VK_API_VERSION_1_1};
	VkInstanceCreateInfo vici = {.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO, .pApplicationInfo = &vai};
	XrVulkanInstanceCreateInfoKHR xvici = {.type = XR_TYPE_VULKAN_INSTANCE_CREATE_INFO_KHR,
	                                       .systemId = sys,
	                                       .pfnGetInstanceProcAddr = vkGetInstanceProcAddr,
	                                       .vulkanCreateInfo = &vici};
	VkInstance vinst;
	VkResult vr;
	XR_CK(create_vk_inst(inst, &xvici, &vinst, &vr));
	VK_CK(vr);

	XrVulkanGraphicsDeviceGetInfoKHR gdi = {.type = XR_TYPE_VULKAN_GRAPHICS_DEVICE_GET_INFO_KHR,
	                                        .systemId = sys,
	                                        .vulkanInstance = vinst};
	VkPhysicalDevice pd;
	XR_CK(get_vk_dev(inst, &gdi, &pd));

	uint32_t qf = 0;
	{
		uint32_t n = 0;
		vkGetPhysicalDeviceQueueFamilyProperties(pd, &n, NULL);
		VkQueueFamilyProperties qfp[16];
		n = n > 16 ? 16 : n;
		vkGetPhysicalDeviceQueueFamilyProperties(pd, &n, qfp);
		for (uint32_t i = 0; i < n; i++) {
			if (qfp[i].queueFlags & VK_QUEUE_GRAPHICS_BIT) {
				qf = i;
				break;
			}
		}
	}
	float prio = 1.0f;
	VkDeviceQueueCreateInfo qci = {.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO,
	                               .queueFamilyIndex = qf,
	                               .queueCount = 1,
	                               .pQueuePriorities = &prio};
	VkDeviceCreateInfo dci = {.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO,
	                          .queueCreateInfoCount = 1,
	                          .pQueueCreateInfos = &qci};
	XrVulkanDeviceCreateInfoKHR xdci = {.type = XR_TYPE_VULKAN_DEVICE_CREATE_INFO_KHR,
	                                    .systemId = sys,
	                                    .pfnGetInstanceProcAddr = vkGetInstanceProcAddr,
	                                    .vulkanPhysicalDevice = pd,
	                                    .vulkanCreateInfo = &dci};
	VkDevice dev;
	XR_CK(create_vk_dev(inst, &xdci, &dev, &vr));
	VK_CK(vr);
	VkQueue queue;
	vkGetDeviceQueue(dev, qf, 0, &queue);

	XrGraphicsBindingVulkan2KHR gb = {.type = XR_TYPE_GRAPHICS_BINDING_VULKAN2_KHR,
	                                  .instance = vinst,
	                                  .physicalDevice = pd,
	                                  .device = dev,
	                                  .queueFamilyIndex = qf,
	                                  .queueIndex = 0};
	XrSessionCreateInfo sci = {.type = XR_TYPE_SESSION_CREATE_INFO, .next = &gb, .systemId = sys};
	XrSession sess;
	XR_CK(xrCreateSession(inst, &sci, &sess));

	XrReferenceSpaceCreateInfo rsci = {.type = XR_TYPE_REFERENCE_SPACE_CREATE_INFO,
	                                   .referenceSpaceType = XR_REFERENCE_SPACE_TYPE_VIEW,
	                                   .poseInReferenceSpace = {.orientation = {0, 0, 0, 1}}};
	XrSpace space;
	XR_CK(xrCreateReferenceSpace(sess, &rsci, &space));

	XrViewConfigurationView vcv[2] = {{.type = XR_TYPE_VIEW_CONFIGURATION_VIEW},
	                                  {.type = XR_TYPE_VIEW_CONFIGURATION_VIEW}};
	uint32_t nviews = 0;
	XR_CK(xrEnumerateViewConfigurationViews(inst, sys, XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO, 2, &nviews,
	                                        vcv));
	uint32_t W = vcv[0].recommendedImageRectWidth, H = vcv[0].recommendedImageRectHeight;

	int64_t fmts[64];
	uint32_t nf = 0;
	XR_CK(xrEnumerateSwapchainFormats(sess, 64, &nf, fmts));
	int64_t fmt = 0;
	for (uint32_t i = 0; i < nf && !fmt; i++) {
		if (fmts[i] == VK_FORMAT_R8G8B8A8_SRGB || fmts[i] == VK_FORMAT_B8G8R8A8_SRGB) {
			fmt = fmts[i];
		}
	}
	if (!fmt) {
		fprintf(stderr, "no 8 bit sRGB swapchain format\n");
		return 1;
	}
	int bgra = fmt == VK_FORMAT_B8G8R8A8_SRGB;

	// One single-layer swapchain per eye
	XrSwapchainCreateInfo swci = {.type = XR_TYPE_SWAPCHAIN_CREATE_INFO,
	                              .usageFlags =
	                                  XR_SWAPCHAIN_USAGE_COLOR_ATTACHMENT_BIT | XR_SWAPCHAIN_USAGE_TRANSFER_DST_BIT,
	                              .format = fmt,
	                              .sampleCount = 1,
	                              .width = W,
	                              .height = H,
	                              .faceCount = 1,
	                              .arraySize = 1,
	                              .mipCount = 1};
	XrSwapchain swcs[2];
	uint32_t nimg = 0;
	XrSwapchainImageVulkan2KHR imgs[2][8];
	for (uint32_t k = 0; k < 2; k++) {
		XR_CK(xrCreateSwapchain(sess, &swci, &swcs[k]));
		XR_CK(xrEnumerateSwapchainImages(swcs[k], 0, &nimg, NULL));
		nimg = nimg > 8 ? 8 : nimg;
		for (uint32_t i = 0; i < 8; i++) {
			imgs[k][i] = (XrSwapchainImageVulkan2KHR){.type = XR_TYPE_SWAPCHAIN_IMAGE_VULKAN2_KHR};
		}
		XR_CK(xrEnumerateSwapchainImages(swcs[k], nimg, &nimg, (XrSwapchainImageBaseHeader *)imgs[k]));
	}

	// Both eyes' pictures in one host buffer, copied to the swapchain every frame
	VkDeviceSize eye_bytes = (VkDeviceSize)W * H * 4;
	VkBufferCreateInfo bci = {.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO,
	                          .size = eye_bytes * 2,
	                          .usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT};
	VkBuffer buf;
	VK_CK(vkCreateBuffer(dev, &bci, NULL, &buf));
	VkMemoryRequirements mr;
	vkGetBufferMemoryRequirements(dev, buf, &mr);
	VkMemoryAllocateInfo mai = {
	    .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
	    .allocationSize = mr.size,
	    .memoryTypeIndex = find_memtype(pd, mr.memoryTypeBits,
	                                    VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT)};
	VkDeviceMemory bufmem;
	VK_CK(vkAllocateMemory(dev, &mai, NULL, &bufmem));
	VK_CK(vkBindBufferMemory(dev, buf, bufmem, 0));
	uint8_t *px;
	VK_CK(vkMapMemory(dev, bufmem, 0, bci.size, 0, (void **)&px));

	VkCommandPoolCreateInfo cpci = {.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO, .queueFamilyIndex = qf};
	VkCommandPool pool;
	VK_CK(vkCreateCommandPool(dev, &cpci, NULL, &pool));
	VkCommandBuffer cmds[2][8];
	VkCommandBufferAllocateInfo cbai = {.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
	                                    .commandPool = pool,
	                                    .level = VK_COMMAND_BUFFER_LEVEL_PRIMARY,
	                                    .commandBufferCount = nimg};
	for (uint32_t k = 0; k < 2; k++) {
		VK_CK(vkAllocateCommandBuffers(dev, &cbai, cmds[k]));
		for (uint32_t i = 0; i < nimg; i++) {
			VkCommandBufferBeginInfo cbbi = {.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
			VK_CK(vkBeginCommandBuffer(cmds[k][i], &cbbi));
			VkImageMemoryBarrier b = {.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
			                          .srcAccessMask = 0,
			                          .dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT,
			                          .oldLayout = VK_IMAGE_LAYOUT_UNDEFINED,
			                          .newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
			                          .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
			                          .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
			                          .image = imgs[k][i].image,
			                          .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1}};
			vkCmdPipelineBarrier(cmds[k][i], VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
			                     0, 0, NULL, 0, NULL, 1, &b);
			VkBufferImageCopy reg = {.bufferOffset = k * eye_bytes,
			                         .imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1},
			                         .imageExtent = {W, H, 1}};
			vkCmdCopyBufferToImage(cmds[k][i], buf, imgs[k][i].image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1,
			                       &reg);
			b.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
			b.dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
			b.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
			b.newLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
			vkCmdPipelineBarrier(cmds[k][i], VK_PIPELINE_STAGE_TRANSFER_BIT,
			                     VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, 0, 0, NULL, 0, NULL, 1, &b);
			VK_CK(vkEndCommandBuffer(cmds[k][i]));
		}
	}

	// What the current pictures were drawn for
	struct state st = {0};
	XrView drawn_views[2] = {0};
	int drawn = 0;
	struct timespec state_mtime = {0};
	int state_exists = -1;

	int running = 0, quit = 0, exit_requested = 0;
	while (!quit) {
		XrEventDataBuffer ev = {.type = XR_TYPE_EVENT_DATA_BUFFER};
		while (xrPollEvent(inst, &ev) == XR_SUCCESS) {
			if (ev.type == XR_TYPE_EVENT_DATA_SESSION_STATE_CHANGED) {
				XrSessionState s = ((XrEventDataSessionStateChanged *)&ev)->state;
				if (s == XR_SESSION_STATE_READY) {
					XrSessionBeginInfo sbi = {
					    .type = XR_TYPE_SESSION_BEGIN_INFO,
					    .primaryViewConfigurationType = XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO};
					XR_CK(xrBeginSession(sess, &sbi));
					running = 1;
				} else if (s == XR_SESSION_STATE_STOPPING) {
					XR_CK(xrEndSession(sess));
					running = 0;
					quit = 1;
				} else if (s == XR_SESSION_STATE_EXITING || s == XR_SESSION_STATE_LOSS_PENDING) {
					quit = 1;
				}
			}
			ev = (XrEventDataBuffer){.type = XR_TYPE_EVENT_DATA_BUFFER};
		}
		if (g_stop && !exit_requested) {
			exit_requested = 1;
			if (running) {
				xrRequestExitSession(sess);
			} else {
				quit = 1;
			}
		}
		if (!running) {
			struct timespec ts = {0, 10 * 1000 * 1000};
			nanosleep(&ts, NULL);
			continue;
		}

		XrFrameState fs = {.type = XR_TYPE_FRAME_STATE};
		XrFrameWaitInfo fwi = {.type = XR_TYPE_FRAME_WAIT_INFO};
		XR_CK(xrWaitFrame(sess, &fwi, &fs));
		XrFrameBeginInfo fbi = {.type = XR_TYPE_FRAME_BEGIN_INFO};
		XR_CK(xrBeginFrame(sess, &fbi));

		XrView views[2] = {{.type = XR_TYPE_VIEW}, {.type = XR_TYPE_VIEW}};
		XrViewLocateInfo vli = {.type = XR_TYPE_VIEW_LOCATE_INFO,
		                        .viewConfigurationType = XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO,
		                        .displayTime = fs.predictedDisplayTime,
		                        .space = space};
		XrViewState vs = {.type = XR_TYPE_VIEW_STATE};
		uint32_t nv = 0;
		XR_CK(xrLocateViews(sess, &vli, &vs, 2, &nv, views));

		// Redraw when the state file or the views changed
		struct stat sst;
		int exists = stat(state_path, &sst) == 0;
		int state_changed = exists != state_exists ||
		                    (exists && (sst.st_mtim.tv_sec != state_mtime.tv_sec ||
		                                sst.st_mtim.tv_nsec != state_mtime.tv_nsec));
		int views_changed = !drawn;
		for (int e = 0; e < 2 && !views_changed; e++) {
			views_changed = memcmp(&views[e].fov, &drawn_views[e].fov, sizeof(XrFovf)) != 0 ||
			                fabsf(views[e].pose.position.x - drawn_views[e].pose.position.x) > 1e-5f;
		}
		if (state_changed || views_changed) {
			if (state_changed) {
				read_state(state_path, &st);
				state_exists = exists;
				if (exists) {
					state_mtime = sst.st_mtim;
				}
			}
			if (views_changed) {
				printf("views: L fov %.2f %.2f %.2f %.2f deg x %.1f mm, R fov %.2f %.2f %.2f %.2f deg x %.1f mm\n",
				       views[0].fov.angleLeft / DEG, views[0].fov.angleRight / DEG, views[0].fov.angleUp / DEG,
				       views[0].fov.angleDown / DEG, views[0].pose.position.x * 1000,
				       views[1].fov.angleLeft / DEG, views[1].fov.angleRight / DEG, views[1].fov.angleUp / DEG,
				       views[1].fov.angleDown / DEG, views[1].pose.position.x * 1000);
				fflush(stdout);
			}
			vkQueueWaitIdle(queue); // the buffer is copied from every frame
			for (int e = 0; e < 2; e++) {
				struct canvas c = {.px = px + e * eye_bytes,
				                   .w = (int)W,
				                   .h = (int)H,
				                   .bgra = bgra,
				                   .tl = tan(views[e].fov.angleLeft),
				                   .tr = tan(views[e].fov.angleRight),
				                   .tu = tan(views[e].fov.angleUp),
				                   .td = tan(views[e].fov.angleDown),
				                   .ex = views[e].pose.position.x};
				draw(&c, e, &st);
				drawn_views[e] = views[e];
			}
			drawn = 1;
		}

		for (uint32_t k = 0; k < 2; k++) {
			uint32_t idx;
			XrSwapchainImageAcquireInfo ai = {.type = XR_TYPE_SWAPCHAIN_IMAGE_ACQUIRE_INFO};
			XR_CK(xrAcquireSwapchainImage(swcs[k], &ai, &idx));
			XrSwapchainImageWaitInfo wi = {.type = XR_TYPE_SWAPCHAIN_IMAGE_WAIT_INFO,
			                               .timeout = XR_INFINITE_DURATION};
			XR_CK(xrWaitSwapchainImage(swcs[k], &wi));
			VkSubmitInfo si = {.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO,
			                   .commandBufferCount = 1,
			                   .pCommandBuffers = &cmds[k][idx]};
			VK_CK(vkQueueSubmit(queue, 1, &si, VK_NULL_HANDLE));
			XrSwapchainImageReleaseInfo ri = {.type = XR_TYPE_SWAPCHAIN_IMAGE_RELEASE_INFO};
			XR_CK(xrReleaseSwapchainImage(swcs[k], &ri));
		}

		// Submitted with the fov and pose they were drawn for
		XrCompositionLayerProjectionView pv[2];
		for (uint32_t e = 0; e < 2; e++) {
			pv[e] = (XrCompositionLayerProjectionView){
			    .type = XR_TYPE_COMPOSITION_LAYER_PROJECTION_VIEW,
			    .pose = drawn_views[e].pose,
			    .fov = drawn_views[e].fov,
			    .subImage = {.swapchain = swcs[e], .imageRect = {{0, 0}, {(int32_t)W, (int32_t)H}}}};
		}
		XrCompositionLayerProjection proj = {
		    .type = XR_TYPE_COMPOSITION_LAYER_PROJECTION, .space = space, .viewCount = 2, .views = pv};
		const XrCompositionLayerBaseHeader *layers[1] = {(XrCompositionLayerBaseHeader *)&proj};
		XrFrameEndInfo fei = {.type = XR_TYPE_FRAME_END_INFO,
		                      .displayTime = fs.predictedDisplayTime,
		                      .environmentBlendMode = XR_ENVIRONMENT_BLEND_MODE_OPAQUE,
		                      .layerCount = fs.shouldRender ? 1 : 0,
		                      .layers = layers};
		XR_CK(xrEndFrame(sess, &fei));
	}

	vkDeviceWaitIdle(dev);
	for (uint32_t k = 0; k < 2; k++) {
		xrDestroySwapchain(swcs[k]);
	}
	xrDestroySpace(space);
	xrDestroySession(sess);
	xrDestroyInstance(inst);
	return 0;
}
