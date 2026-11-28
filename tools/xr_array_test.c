// SPDX-License-Identifier: BSL-1.0
// Minimal OpenXR test for array (multiview-style) swapchains: one swapchain
// with arraySize 2, layer 0 = left eye, layer 1 = right eye, filled with a
// grid pattern by a buffer->image copy (no shaders).
//
// Left eye: dark blue with white grid lines every 64 px, a white diagonal and
// numbered squares (see xr_test_pattern.h). Right eye: dark red, same grid. If the image pitch is wrong the vertical
// grid lines come out slanted or broken.
//
// build: cc -O2 -o xr_array_test xr_array_test.c -lopenxr_loader -lvulkan
// usage: xr_array_test [seconds, default 30] [single|array] [grid|orient|measure|maddox]
//   single: two swapchains with arraySize 1 (one per eye) instead of one
//   with arraySize 2, same pattern, for comparison.
//   measure: the orient picture (no corners, nothing repeats, so the eyes
//   can only fuse it one way) with a live sideways shift of the two eyes'
//   pictures (see xr_test_pattern.h), adjusted from the terminal: left/right
//   arrow -/+ 4 px, down/up arrow -/+ 16 px, 0 resets, q quits. Positive
//   moves the pictures outwards. The shift is shown in the left eye.
//   maddox: like measure, but with nothing the eyes can fuse: a red
//   vertical line in the left eye, a green dot in the right eye; adjust until
//   the line runs through the dot.
//   orient: the same image in both eyes: a big "F" in the centre (shows any
//   mirroring/rotation), red top-left, green top-right, blue bottom-left
//   corner squares, and a crosshair with rings in the centre that should
//   fuse into one with both eyes open.

#define XR_USE_GRAPHICS_API_VULKAN
#include <vulkan/vulkan.h>
#include <openxr/openxr.h>
#include <openxr/openxr_platform.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <fcntl.h>
#include <termios.h>
#include <unistd.h>

#include "xr_test_pattern.h"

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

static double
now_s(void)
{
	struct timespec ts;
	clock_gettime(CLOCK_MONOTONIC, &ts);
	return ts.tv_sec + ts.tv_nsec / 1e9;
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
	double duration = argc > 1 ? atof(argv[1]) : 30.0;
	int single = argc > 2 && strcmp(argv[2], "single") == 0;
	int orient = argc > 3 && strcmp(argv[3], "orient") == 0;
	int maddox = argc > 3 && strcmp(argv[3], "maddox") == 0;
	int measure = maddox || (argc > 3 && strcmp(argv[3], "measure") == 0);
	int pattern = maddox ? 2 : (orient || measure) ? 1 : 0;
	int shift = 0;

	// Instance
	const char *exts[] = {XR_KHR_VULKAN_ENABLE2_EXTENSION_NAME};
	XrInstanceCreateInfo ici = {.type = XR_TYPE_INSTANCE_CREATE_INFO,
	                            .enabledExtensionCount = 1,
	                            .enabledExtensionNames = exts};
	strcpy(ici.applicationInfo.applicationName, "xr_array_test");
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

	// Vulkan through the runtime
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
	VkPhysicalDeviceProperties props;
	vkGetPhysicalDeviceProperties(pd, &props);
	printf("rendering on: %s\n", props.deviceName);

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

	// Session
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

	// Views
	XrViewConfigurationView vcv[2] = {{.type = XR_TYPE_VIEW_CONFIGURATION_VIEW},
	                                  {.type = XR_TYPE_VIEW_CONFIGURATION_VIEW}};
	uint32_t nviews = 0;
	XR_CK(xrEnumerateViewConfigurationViews(inst, sys, XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO, 2, &nviews,
	                                        vcv));
	uint32_t W = vcv[0].recommendedImageRectWidth, H = vcv[0].recommendedImageRectHeight;

	// Swapchain format: prefer 8 bit sRGB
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

	XrSwapchainCreateInfo swci = {.type = XR_TYPE_SWAPCHAIN_CREATE_INFO,
	                              .usageFlags = XR_SWAPCHAIN_USAGE_COLOR_ATTACHMENT_BIT |
	                                            XR_SWAPCHAIN_USAGE_TRANSFER_DST_BIT,
	                              .format = fmt,
	                              .sampleCount = 1,
	                              .width = W,
	                              .height = H,
	                              .faceCount = 1,
	                              .arraySize = single ? 1 : 2,
	                              .mipCount = 1};
	uint32_t nsc = single ? 2 : 1;
	XrSwapchain swcs[2];
	uint32_t nimg = 0;
	XrSwapchainImageVulkan2KHR imgs[2][8];
	for (uint32_t k = 0; k < nsc; k++) {
		XR_CK(xrCreateSwapchain(sess, &swci, &swcs[k]));
		XR_CK(xrEnumerateSwapchainImages(swcs[k], 0, &nimg, NULL));
		for (uint32_t i = 0; i < 8; i++) {
			imgs[k][i] = (XrSwapchainImageVulkan2KHR){.type = XR_TYPE_SWAPCHAIN_IMAGE_VULKAN2_KHR};
		}
		XR_CK(xrEnumerateSwapchainImages(swcs[k], nimg, &nimg, (XrSwapchainImageBaseHeader *)imgs[k]));
	}
	printf("%u swapchain(s) %ux%u x%u layers, format %ld, %u images\n", nsc, W, H, swci.arraySize, (long)fmt,
	       nimg);

	// Pattern in a host buffer: both layers back to back, tightly packed
	VkDeviceSize layer_bytes = (VkDeviceSize)W * H * 4;
	VkBufferCreateInfo bci = {.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO,
	                          .size = layer_bytes * 2,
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
	int bgra = fmt == VK_FORMAT_B8G8R8A8_SRGB;
	for (uint32_t l = 0; l < 2; l++) {
		xr_test_fill_shifted(px + l * layer_bytes, W, H, l, pattern, bgra, 0, 0, measure);
	}

	// measure: raw, non-blocking terminal for the arrow keys
	struct termios tio_saved;
	if (measure) {
		tcgetattr(0, &tio_saved);
		struct termios tio = tio_saved;
		tio.c_lflag &= ~(ICANON | ECHO);
		tcsetattr(0, TCSANOW, &tio);
		fcntl(0, F_SETFL, fcntl(0, F_GETFL) | O_NONBLOCK);
		printf("measure: left/right -/+4 px, down/up -/+16 px, 0 reset, q quit\n");
	}

	// One command buffer per swapchain image, recorded once
	VkCommandPoolCreateInfo cpci = {.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO, .queueFamilyIndex = qf};
	VkCommandPool pool;
	VK_CK(vkCreateCommandPool(dev, &cpci, NULL, &pool));
	VkCommandBuffer cmds[2][8];
	VkCommandBufferAllocateInfo cbai = {.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
	                                    .commandPool = pool,
	                                    .level = VK_COMMAND_BUFFER_LEVEL_PRIMARY,
	                                    .commandBufferCount = nimg};
	for (uint32_t k = 0; k < nsc; k++) {
		VK_CK(vkAllocateCommandBuffers(dev, &cbai, cmds[k]));
		for (uint32_t i = 0; i < nimg; i++) {
			VkCommandBufferBeginInfo cbbi = {.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
			VK_CK(vkBeginCommandBuffer(cmds[k][i], &cbbi));
			uint32_t layers = single ? 1 : 2;
			VkImageMemoryBarrier b = {.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
			                          .srcAccessMask = 0,
			                          .dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT,
			                          .oldLayout = VK_IMAGE_LAYOUT_UNDEFINED,
			                          .newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
			                          .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
			                          .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
			                          .image = imgs[k][i].image,
			                          .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, layers}};
			vkCmdPipelineBarrier(cmds[k][i], VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
			                     0, 0, NULL, 0, NULL, 1, &b);
			// single: swapchain k gets eye k's pattern; array: both layers at once.
			VkBufferImageCopy reg = {.bufferOffset = single ? k * layer_bytes : 0,
			                         .imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, layers},
			                         .imageExtent = {W, H, 1}};
			vkCmdCopyBufferToImage(cmds[k][i], buf, imgs[k][i].image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1,
			                       &reg);
			// The runtime expects COLOR_ATTACHMENT_OPTIMAL on release.
			b.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
			b.dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
			b.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
			b.newLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
			vkCmdPipelineBarrier(cmds[k][i], VK_PIPELINE_STAGE_TRANSFER_BIT,
			                     VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, 0, 0, NULL, 0, NULL, 1, &b);
			VK_CK(vkEndCommandBuffer(cmds[k][i]));
		}
	}

	// Frame loop
	int running = 0, quit = 0;
	double start = now_s();
	uint64_t frames = 0;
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
		if (measure) {
			unsigned char kb[16];
			ssize_t n = read(0, kb, sizeof(kb));
			int old = shift;
			for (ssize_t i = 0; i < n; i++) {
				if (kb[i] == 'q') {
					duration = 0;
				} else if (kb[i] == '0') {
					shift = 0;
				} else if (kb[i] == 27 && i + 2 < n && kb[i + 1] == '[') {
					char a = (char)kb[i + 2];
					shift += a == 'C' ? 4 : a == 'D' ? -4 : a == 'A' ? 16 : a == 'B' ? -16 : 0;
					i += 2;
				}
			}
			if (shift != old) {
				vkQueueWaitIdle(queue); // the buffer is copied from every frame
				for (uint32_t l = 0; l < 2; l++) {
					xr_test_fill_shifted(px + l * layer_bytes, W, H, l, pattern, bgra, 0, shift, 1);
				}
				printf("shift %+d px\n", shift);
				fflush(stdout);
			}
		}
		if (now_s() - start > duration) {
			XR_CK(xrRequestExitSession(sess));
			running = 0; // wait for STOPPING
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
		if (frames == 0) {
			printf("view state flags 0x%llx\n", (unsigned long long)vs.viewStateFlags);
			for (uint32_t e = 0; e < 2; e++) {
				printf("  eye %u: fov L %.3f R %.3f U %.3f D %.3f, pos %.4f %.4f %.4f, rot %.3f %.3f %.3f %.3f\n",
				       e, views[e].fov.angleLeft, views[e].fov.angleRight, views[e].fov.angleUp,
				       views[e].fov.angleDown, views[e].pose.position.x, views[e].pose.position.y,
				       views[e].pose.position.z, views[e].pose.orientation.x, views[e].pose.orientation.y,
				       views[e].pose.orientation.z, views[e].pose.orientation.w);
			}
		}

		for (uint32_t k = 0; k < nsc; k++) {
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

		XrCompositionLayerProjectionView pv[2];
		for (uint32_t e = 0; e < 2; e++) {
			pv[e] = (XrCompositionLayerProjectionView){
			    .type = XR_TYPE_COMPOSITION_LAYER_PROJECTION_VIEW,
			    .pose = views[e].pose,
			    .fov = views[e].fov,
			    .subImage = {.swapchain = single ? swcs[e] : swcs[0],
			                 .imageRect = {{0, 0}, {(int32_t)W, (int32_t)H}},
			                 .imageArrayIndex = single ? 0 : e}};
		}
		XrCompositionLayerProjection proj = {.type = XR_TYPE_COMPOSITION_LAYER_PROJECTION,
		                                     .space = space,
		                                     .viewCount = 2,
		                                     .views = pv};
		const XrCompositionLayerBaseHeader *layers[1] = {(XrCompositionLayerBaseHeader *)&proj};
		XrFrameEndInfo fei = {.type = XR_TYPE_FRAME_END_INFO,
		                      .displayTime = fs.predictedDisplayTime,
		                      .environmentBlendMode = XR_ENVIRONMENT_BLEND_MODE_OPAQUE,
		                      .layerCount = fs.shouldRender ? 1 : 0,
		                      .layers = layers};
		XR_CK(xrEndFrame(sess, &fei));
		frames++;
	}

	if (measure) {
		tcsetattr(0, TCSANOW, &tio_saved);
		fcntl(0, F_SETFL, fcntl(0, F_GETFL) & ~O_NONBLOCK);
		printf("final shift %+d px\n", shift);
	}
	printf("%llu frames in %.1f s\n", (unsigned long long)frames, now_s() - start);
	vkDeviceWaitIdle(dev);
	for (uint32_t k = 0; k < nsc; k++) {
		xrDestroySwapchain(swcs[k]);
	}
	xrDestroySpace(space);
	xrDestroySession(sess);
	xrDestroyInstance(inst);
	return 0;
}
