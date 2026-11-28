// SPDX-License-Identifier: BSL-1.0
// Minimal OpenXR test for the OpenGL path: headless EGL context on a chosen
// GPU (XR_MNDX_egl_enable), one swapchain per eye or one 2-layer swapchain,
// plus a depth swapchain the app renders against. Same patterns as
// xr_array_test (xr_test_pattern.h): numbered grid + diagonal, or orient.
// Each eye's pattern is built on the CPU once and copied into the swapchain
// image with glCopyImageSubData; the depth image is attached and cleared.
//
// build: cc -O2 -o xr_gl_test xr_gl_test.c -lopenxr_loader -lEGL -lGL
// usage: xr_gl_test [seconds, default 30] [single|array] [grid|orient]
//        [render node, default /dev/dri/by-path/pci-0000:03:00.0-render]

#define XR_USE_PLATFORM_EGL
#define XR_USE_GRAPHICS_API_OPENGL
#include <EGL/egl.h>
#include <EGL/eglext.h>
#define GL_GLEXT_PROTOTYPES
#include <GL/gl.h>
#include <GL/glext.h>
#include <openxr/openxr.h>
#include <openxr/openxr_platform.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "xr_test_pattern.h"

#define XR_CK(x)                                                                                                       \
	do {                                                                                                           \
		XrResult r_ = (x);                                                                                     \
		if (XR_FAILED(r_)) {                                                                                   \
			fprintf(stderr, "%s failed: %d (line %d)\n", #x, r_, __LINE__);                                \
			exit(1);                                                                                       \
		}                                                                                                      \
	} while (0)

static double
now_s(void)
{
	struct timespec ts;
	clock_gettime(CLOCK_MONOTONIC, &ts);
	return ts.tv_sec + ts.tv_nsec / 1e9;
}

static EGLDisplay
open_device_display(const char *node)
{
	PFNEGLQUERYDEVICESEXTPROC query_devices = (PFNEGLQUERYDEVICESEXTPROC)eglGetProcAddress("eglQueryDevicesEXT");
	PFNEGLQUERYDEVICESTRINGEXTPROC query_string =
	    (PFNEGLQUERYDEVICESTRINGEXTPROC)eglGetProcAddress("eglQueryDeviceStringEXT");
	PFNEGLGETPLATFORMDISPLAYEXTPROC get_display =
	    (PFNEGLGETPLATFORMDISPLAYEXTPROC)eglGetProcAddress("eglGetPlatformDisplayEXT");
	char want[256];
	if (!realpath(node, want)) {
		fprintf(stderr, "no such render node %s\n", node);
		exit(1);
	}
	EGLDeviceEXT devs[16];
	EGLint n = 0;
	query_devices(16, devs, &n);
	for (EGLint i = 0; i < n; i++) {
		const char *rn = query_string(devs[i], EGL_DRM_RENDER_NODE_FILE_EXT);
		if (rn && strcmp(rn, want) == 0) {
			return get_display(EGL_PLATFORM_DEVICE_EXT, devs[i], NULL);
		}
	}
	fprintf(stderr, "no EGL device for %s\n", want);
	exit(1);
}

int
main(int argc, char **argv)
{
	double duration = argc > 1 ? atof(argv[1]) : 30.0;
	int single = argc > 2 && strcmp(argv[2], "single") == 0;
	int orient = argc > 3 && strcmp(argv[3], "orient") == 0;
	const char *node = argc > 4 ? argv[4] : "/dev/dri/by-path/pci-0000:03:00.0-render";

	// EGL, headless
	EGLDisplay dpy = open_device_display(node);
	EGLint major, minor;
	if (!eglInitialize(dpy, &major, &minor)) {
		fprintf(stderr, "eglInitialize failed\n");
		return 1;
	}
	eglBindAPI(EGL_OPENGL_API);
	EGLint cfg_attrs[] = {EGL_SURFACE_TYPE, EGL_PBUFFER_BIT, EGL_RENDERABLE_TYPE, EGL_OPENGL_BIT, EGL_NONE};
	EGLConfig cfg;
	EGLint ncfg = 0;
	eglChooseConfig(dpy, cfg_attrs, &cfg, 1, &ncfg);
	EGLint ctx_attrs[] = {EGL_CONTEXT_MAJOR_VERSION, 4, EGL_CONTEXT_MINOR_VERSION, 5, EGL_CONTEXT_OPENGL_PROFILE_MASK,
	                      EGL_CONTEXT_OPENGL_CORE_PROFILE_BIT, EGL_NONE};
	EGLContext ctx = eglCreateContext(dpy, cfg, EGL_NO_CONTEXT, ctx_attrs);
	if (ctx == EGL_NO_CONTEXT || !eglMakeCurrent(dpy, EGL_NO_SURFACE, EGL_NO_SURFACE, ctx)) {
		fprintf(stderr, "EGL context failed\n");
		return 1;
	}
	printf("rendering on: %s (%s)\n", (const char *)glGetString(GL_RENDERER), node);

	// OpenXR
	const char *exts[] = {XR_KHR_OPENGL_ENABLE_EXTENSION_NAME, XR_MNDX_EGL_ENABLE_EXTENSION_NAME,
	                      XR_KHR_COMPOSITION_LAYER_DEPTH_EXTENSION_NAME};
	XrInstanceCreateInfo ici = {.type = XR_TYPE_INSTANCE_CREATE_INFO, .enabledExtensionCount = 3,
	                            .enabledExtensionNames = exts};
	strcpy(ici.applicationInfo.applicationName, "xr_gl_test");
	ici.applicationInfo.apiVersion = XR_API_VERSION_1_0;
	XrInstance inst;
	XR_CK(xrCreateInstance(&ici, &inst));
	XrSystemGetInfo sgi = {.type = XR_TYPE_SYSTEM_GET_INFO, .formFactor = XR_FORM_FACTOR_HEAD_MOUNTED_DISPLAY};
	XrSystemId sys;
	XR_CK(xrGetSystem(inst, &sgi, &sys));
	PFN_xrGetOpenGLGraphicsRequirementsKHR get_reqs;
	XR_CK(xrGetInstanceProcAddr(inst, "xrGetOpenGLGraphicsRequirementsKHR", (PFN_xrVoidFunction *)&get_reqs));
	XrGraphicsRequirementsOpenGLKHR reqs = {.type = XR_TYPE_GRAPHICS_REQUIREMENTS_OPENGL_KHR};
	XR_CK(get_reqs(inst, sys, &reqs));

	XrGraphicsBindingEGLMNDX gb = {.type = XR_TYPE_GRAPHICS_BINDING_EGL_MNDX,
	                               .getProcAddress = eglGetProcAddress,
	                               .display = dpy,
	                               .config = cfg,
	                               .context = ctx};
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

	// Colour + depth swapchains (two of each in single mode)
	uint32_t nsc = single ? 2 : 1, layers = single ? 1 : 2;
	XrSwapchainCreateInfo cci = {.type = XR_TYPE_SWAPCHAIN_CREATE_INFO,
	                             .usageFlags = XR_SWAPCHAIN_USAGE_COLOR_ATTACHMENT_BIT,
	                             .format = GL_SRGB8_ALPHA8,
	                             .sampleCount = 1,
	                             .width = W,
	                             .height = H,
	                             .faceCount = 1,
	                             .arraySize = layers,
	                             .mipCount = 1};
	XrSwapchainCreateInfo dci = cci;
	dci.usageFlags = XR_SWAPCHAIN_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT;
	dci.format = GL_DEPTH_COMPONENT32F;
	XrSwapchain csc[2], dsc[2];
	XrSwapchainImageOpenGLKHR cimg[2][8], dimg[2][8];
	uint32_t nimg = 0, ndimg = 0;
	for (uint32_t k = 0; k < nsc; k++) {
		XR_CK(xrCreateSwapchain(sess, &cci, &csc[k]));
		XR_CK(xrCreateSwapchain(sess, &dci, &dsc[k]));
		for (int i = 0; i < 8; i++) {
			cimg[k][i] = (XrSwapchainImageOpenGLKHR){.type = XR_TYPE_SWAPCHAIN_IMAGE_OPENGL_KHR};
			dimg[k][i] = (XrSwapchainImageOpenGLKHR){.type = XR_TYPE_SWAPCHAIN_IMAGE_OPENGL_KHR};
		}
		XR_CK(xrEnumerateSwapchainImages(csc[k], 8, &nimg, (XrSwapchainImageBaseHeader *)cimg[k]));
		XR_CK(xrEnumerateSwapchainImages(dsc[k], 8, &ndimg, (XrSwapchainImageBaseHeader *)dimg[k]));
	}
	printf("%u colour + %u depth swapchain(s) %ux%u x%u layers, %u images\n", nsc, nsc, W, H, layers, nimg);

	GLuint fbo;
	glGenFramebuffers(1, &fbo);

	// Pattern textures, one per eye, same pixels as xr_array_test
	// (xr_test_pattern.h). GL row 0 is the bottom row, so rows are flipped.
	GLuint pattern[2];
	{
		uint8_t *px = malloc((size_t)W * H * 4);
		glGenTextures(2, pattern);
		glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
		for (uint32_t e = 0; e < 2; e++) {
			xr_test_fill(px, W, H, e, orient, 0, 1);
			glBindTexture(GL_TEXTURE_2D, pattern[e]);
			glTexStorage2D(GL_TEXTURE_2D, 1, GL_SRGB8_ALPHA8, (GLsizei)W, (GLsizei)H);
			glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, (GLsizei)W, (GLsizei)H, GL_RGBA, GL_UNSIGNED_BYTE, px);
		}
		glBindTexture(GL_TEXTURE_2D, 0);
		free(px);
	}

	int running = 0, quit = 0;
	double start = now_s();
	unsigned long long frames = 0;
	while (!quit) {
		XrEventDataBuffer ev = {.type = XR_TYPE_EVENT_DATA_BUFFER};
		while (xrPollEvent(inst, &ev) == XR_SUCCESS) {
			if (ev.type == XR_TYPE_EVENT_DATA_SESSION_STATE_CHANGED) {
				XrSessionState st = ((XrEventDataSessionStateChanged *)&ev)->state;
				if (st == XR_SESSION_STATE_READY) {
					XrSessionBeginInfo sbi = {
					    .type = XR_TYPE_SESSION_BEGIN_INFO,
					    .primaryViewConfigurationType = XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO};
					XR_CK(xrBeginSession(sess, &sbi));
					running = 1;
					start = now_s();
				} else if (st == XR_SESSION_STATE_STOPPING) {
					XR_CK(xrEndSession(sess));
					running = 0;
					quit = 1;
				} else if (st == XR_SESSION_STATE_EXITING || st == XR_SESSION_STATE_LOSS_PENDING) {
					quit = 1;
				}
			}
			ev = (XrEventDataBuffer){.type = XR_TYPE_EVENT_DATA_BUFFER};
		}
		if (!running) {
			struct timespec ts = {0, 10 * 1000 * 1000};
			nanosleep(&ts, NULL);
			continue;
		}
		if (now_s() - start > duration) {
			XR_CK(xrRequestExitSession(sess));
			running = 0;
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

		uint32_t cidx[2], didx[2];
		for (uint32_t k = 0; k < nsc; k++) {
			XrSwapchainImageAcquireInfo ai = {.type = XR_TYPE_SWAPCHAIN_IMAGE_ACQUIRE_INFO};
			XrSwapchainImageWaitInfo wi = {.type = XR_TYPE_SWAPCHAIN_IMAGE_WAIT_INFO,
			                               .timeout = XR_INFINITE_DURATION};
			XR_CK(xrAcquireSwapchainImage(csc[k], &ai, &cidx[k]));
			XR_CK(xrWaitSwapchainImage(csc[k], &wi));
			XR_CK(xrAcquireSwapchainImage(dsc[k], &ai, &didx[k]));
			XR_CK(xrWaitSwapchainImage(dsc[k], &wi));
		}

		// Draw: per eye, clear colour and depth, then copy the pattern in.
		// The depth image is attached and cleared, so a depth swapchain that
		// can't be used as an attachment fails the framebuffer check.
		glBindFramebuffer(GL_FRAMEBUFFER, fbo);
		for (uint32_t e = 0; e < 2; e++) {
			uint32_t k = single ? e : 0, layer = single ? 0 : e;
			if (single) {
				glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D,
				                       cimg[k][cidx[k]].image, 0);
				glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D,
				                       dimg[k][didx[k]].image, 0);
			} else {
				glFramebufferTextureLayer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, cimg[k][cidx[k]].image, 0,
				                          (GLint)layer);
				glFramebufferTextureLayer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, dimg[k][didx[k]].image, 0,
				                          (GLint)layer);
			}
			if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
				fprintf(stderr, "framebuffer incomplete (eye %u)\n", e);
				return 1;
			}
			glViewport(0, 0, (GLsizei)W, (GLsizei)H);
			glDisable(GL_SCISSOR_TEST);
			glClearColor(e ? 0.25f : 0.0f, 0.0f, e ? 0.0f : 0.25f, 1.0f);
			glClearDepth(1.0);
			glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
			glCopyImageSubData(pattern[e], GL_TEXTURE_2D, 0, 0, 0, 0, cimg[k][cidx[k]].image,
			                   single ? GL_TEXTURE_2D : GL_TEXTURE_2D_ARRAY, 0, 0, 0, (GLint)layer, (GLsizei)W,
			                   (GLsizei)H, 1);
		}
		glBindFramebuffer(GL_FRAMEBUFFER, 0);

		for (uint32_t k = 0; k < nsc; k++) {
			XrSwapchainImageReleaseInfo ri = {.type = XR_TYPE_SWAPCHAIN_IMAGE_RELEASE_INFO};
			XR_CK(xrReleaseSwapchainImage(csc[k], &ri));
			XR_CK(xrReleaseSwapchainImage(dsc[k], &ri));
		}

		XrCompositionLayerDepthInfoKHR di[2];
		XrCompositionLayerProjectionView pv[2];
		for (uint32_t e = 0; e < 2; e++) {
			uint32_t k = single ? e : 0, layer = single ? 0 : e;
			di[e] = (XrCompositionLayerDepthInfoKHR){
			    .type = XR_TYPE_COMPOSITION_LAYER_DEPTH_INFO_KHR,
			    .subImage = {.swapchain = dsc[k], .imageRect = {{0, 0}, {(int32_t)W, (int32_t)H}}, .imageArrayIndex = layer},
			    .minDepth = 0,
			    .maxDepth = 1,
			    .nearZ = 0.1f,
			    .farZ = 100.0f};
			pv[e] = (XrCompositionLayerProjectionView){
			    .type = XR_TYPE_COMPOSITION_LAYER_PROJECTION_VIEW,
			    .next = &di[e],
			    .pose = views[e].pose,
			    .fov = views[e].fov,
			    .subImage = {.swapchain = csc[k], .imageRect = {{0, 0}, {(int32_t)W, (int32_t)H}}, .imageArrayIndex = layer}};
		}
		XrCompositionLayerProjection proj = {.type = XR_TYPE_COMPOSITION_LAYER_PROJECTION,
		                                     .space = space,
		                                     .viewCount = 2,
		                                     .views = pv};
		const XrCompositionLayerBaseHeader *lp[1] = {(XrCompositionLayerBaseHeader *)&proj};
		XrFrameEndInfo fei = {.type = XR_TYPE_FRAME_END_INFO,
		                      .displayTime = fs.predictedDisplayTime,
		                      .environmentBlendMode = XR_ENVIRONMENT_BLEND_MODE_OPAQUE,
		                      .layerCount = fs.shouldRender ? 1 : 0,
		                      .layers = lp};
		XR_CK(xrEndFrame(sess, &fei));
		frames++;
	}

	printf("%llu frames in %.1f s\n", frames, now_s() - start);
	for (uint32_t k = 0; k < nsc; k++) {
		xrDestroySwapchain(csc[k]);
		xrDestroySwapchain(dsc[k]);
	}
	xrDestroySpace(space);
	xrDestroySession(sess);
	xrDestroyInstance(inst);
	return 0;
}
