// Vulkan for the sample: instance, device and swapchain on the GLFW window.
// Set GAMEGUI_VULKAN_VALIDATION=1 to load the Khronos validation layer; each
// message it reports counts as an error.

// for VkPhysicalDevicePortabilitySubsetFeaturesKHR
#define VK_ENABLE_BETA_EXTENSIONS

#include "graphics.h"

#include <guiplatform/renderer_vulkan.h>

#define GLFW_INCLUDE_NONE
#define GLFW_INCLUDE_VULKAN
#include <GLFW/glfw3.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace
{
	const uint32_t FRAMES_IN_FLIGHT = 2;

	bool vkOk(VkResult r, const char* what)
	{
		if (r == VK_SUCCESS)
			return true;
		fprintf(stderr, "[VULKAN ERROR] %s failed: %d\n", what, (int)r);
		return false;
	}

	bool hasExtension(const std::vector<VkExtensionProperties>& list, const char* name)
	{
		for (const auto& e : list)
			if (!strcmp(e.extensionName, name))
				return true;
		return false;
	}

	class GraphicsVulkan : public Graphics {
	public:
		~GraphicsVulkan()
		{
			if (m_device) {
				vkDeviceWaitIdle(m_device);
				destroySwapchain();
				if (m_readback) vkDestroyBuffer(m_device, m_readback, nullptr);
				if (m_readbackMemory) vkFreeMemory(m_device, m_readbackMemory, nullptr);
				for (uint32_t i = 0; i < FRAMES_IN_FLIGHT; ++i) {
					if (m_frames[i].queries) vkDestroyQueryPool(m_device, m_frames[i].queries, nullptr);
					if (m_frames[i].fence) vkDestroyFence(m_device, m_frames[i].fence, nullptr);
					if (m_frames[i].imageAvailable) vkDestroySemaphore(m_device, m_frames[i].imageAvailable, nullptr);
				}
				if (m_commandPool) vkDestroyCommandPool(m_device, m_commandPool, nullptr);
				if (m_loadPass)
					vkDestroyRenderPass(m_device, m_loadPass, nullptr);
				if (m_renderPass) vkDestroyRenderPass(m_device, m_renderPass, nullptr);
				vkDestroyDevice(m_device, nullptr);
			}
			if (m_surface) vkDestroySurfaceKHR(m_instance, m_surface, nullptr);
			if (m_messenger) {
				auto destroy = (PFN_vkDestroyDebugUtilsMessengerEXT)vkGetInstanceProcAddr(m_instance, "vkDestroyDebugUtilsMessengerEXT");
				if (destroy) destroy(m_instance, m_messenger, nullptr);
			}
			if (m_instance) vkDestroyInstance(m_instance, nullptr);
		}

		void beforeGlfwInit() override
		{
			// GLFW uses the Vulkan loader this program links instead of
			// searching for one (Homebrew's is not on the default path).
			glfwInitVulkanLoader(vkGetInstanceProcAddr);
		}

		void windowHints() override
		{
			glfwWindowHint(GLFW_CLIENT_API, GLFW_NO_API);
		}

		bool init(GLFWwindow* window) override
		{
			m_window = window;
			if (!glfwVulkanSupported()) {
				fprintf(stderr, "GLFW found no Vulkan loader.\n");
				return false;
			}
			return createInstance()
				&& vkOk(glfwCreateWindowSurface(m_instance, window, nullptr, &m_surface), "glfwCreateWindowSurface")
				&& pickDevice()
				&& createDevice()
				&& createRenderPass()
				&& createFrames();
		}

		gui::RenderDevicePtr createRenderDevice(gui::filesystem_ptr fs) override
		{
			gui::vulkan_platform::VulkanInitInfo info;
			info.physicalDevice = m_physical;
			info.device = m_device;
			info.queueFamily = m_queueFamily;
			info.queue = m_queue;
			info.renderPass = m_renderPass;
			info.framesInFlight = FRAMES_IN_FLIGHT;
			info.portabilitySwizzle = m_portabilitySwizzle;
			auto device = std::make_shared<gui::vulkan_platform::RenderDeviceVulkan>(fs, info);
			m_renderDevice = device;
			return device;
		}

		bool beginFrame(int fb_w, int fb_h) override
		{
			if (fb_w <= 0 || fb_h <= 0)
				return false;

			if (!m_swapchain || m_needRecreate
				|| (uint32_t)fb_w != m_extent.width || (uint32_t)fb_h != m_extent.height) {
				if (!createSwapchain(fb_w, fb_h))
					return false;
			}

			Frame& f = m_frames[m_frame];
			vkWaitForFences(m_device, 1, &f.fence, VK_TRUE, UINT64_MAX);
			readTimestamps(f);	// the frame this slot drew last time is finished

			VkResult r = vkAcquireNextImageKHR(m_device, m_swapchain, UINT64_MAX, f.imageAvailable, VK_NULL_HANDLE, &m_image);
			if (r == VK_ERROR_OUT_OF_DATE_KHR) {
				m_needRecreate = true;
				return false;
			}
			if (r == VK_SUBOPTIMAL_KHR)
				m_needRecreate = true;
			else if (!vkOk(r, "vkAcquireNextImageKHR"))
				return false;

			vkResetFences(m_device, 1, &f.fence);
			vkResetCommandBuffer(f.cmd, 0);

			VkCommandBufferBeginInfo bi = { VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO };
			bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
			vkBeginCommandBuffer(f.cmd, &bi);

			VkClearValue clear = {};
			clear.color.float32[0] = 0.32f;
			clear.color.float32[1] = 0.33f;
			clear.color.float32[2] = 0.35f;
			clear.color.float32[3] = 1.0f;

			VkRenderPassBeginInfo rp = { VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO };
			rp.renderPass = m_renderPass;
			rp.framebuffer = m_images[m_image].framebuffer;
			rp.renderArea.extent = m_extent;
			rp.clearValueCount = 1;
			rp.pClearValues = &clear;
			if (m_gpuTiming && f.queries) {
				f.epoch = m_gpuLog->current();
				vkCmdResetQueryPool(f.cmd, f.queries, 0, 2);
				vkCmdWriteTimestamp(f.cmd, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, f.queries, 0);
			}
			vkCmdBeginRenderPass(f.cmd, &rp, VK_SUBPASS_CONTENTS_INLINE);

			m_fb_w = (int)m_extent.width;
			m_fb_h = (int)m_extent.height;

			if (auto device = m_renderDevice.lock())
			{
				device->beginFrame(f.cmd, m_frame, m_extent);
				if (m_canReadBack)
					device->setGlassTarget(m_images[m_image].image, m_format.format, rp.framebuffer, m_loadPass, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR);
			}
			return true;
		}

		bool endFrame(bool present, std::vector<unsigned char>* pixels) override
		{
			Frame& f = m_frames[m_frame];
			if (auto device = m_renderDevice.lock())
			{
				device->endFrame();
				if (!device->isValid())
				{
					// Do not submit draws referencing an uninitialized image.
					m_uploadFailed = true;
					glfwSetWindowShouldClose(m_window, GLFW_TRUE);
					return false;
				}
			}
			vkCmdEndRenderPass(f.cmd);
			const bool timed = m_gpuTiming && f.queries;
			if (timed)
				vkCmdWriteTimestamp(f.cmd, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, f.queries, 1);

			const bool copy = pixels && m_canReadBack && prepareReadback();
			if (copy)
				recordReadback(f.cmd);
			vkEndCommandBuffer(f.cmd);

			const VkPipelineStageFlags waitStage = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
			VkSubmitInfo si = { VK_STRUCTURE_TYPE_SUBMIT_INFO };
			si.waitSemaphoreCount = 1;
			si.pWaitSemaphores = &f.imageAvailable;
			si.pWaitDstStageMask = &waitStage;
			si.commandBufferCount = 1;
			si.pCommandBuffers = &f.cmd;
			// A frame that is not shown leaves nothing to wait on its semaphore.
			si.signalSemaphoreCount = present ? 1 : 0;
			si.pSignalSemaphores = &m_images[m_image].renderFinished;
			bool ok = vkOk(vkQueueSubmit(m_queue, 1, &si, f.fence), "vkQueueSubmit");
			f.timed = ok && timed;

			if (ok && present) {
				VkPresentInfoKHR pi = { VK_STRUCTURE_TYPE_PRESENT_INFO_KHR };
				pi.waitSemaphoreCount = 1;
				pi.pWaitSemaphores = &m_images[m_image].renderFinished;
				pi.swapchainCount = 1;
				pi.pSwapchains = &m_swapchain;
				pi.pImageIndices = &m_image;
				VkResult r = vkQueuePresentKHR(m_queue, &pi);
				if (r == VK_ERROR_OUT_OF_DATE_KHR || r == VK_SUBOPTIMAL_KHR)
					m_needRecreate = true;
				else
					vkOk(r, "vkQueuePresentKHR");
			}

			if (pixels) {
				ok = ok && copy;
				if (ok) {
					vkWaitForFences(m_device, 1, &f.fence, VK_TRUE, UINT64_MAX);
					readPixels(*pixels);
				}
			}

			m_frame = (m_frame + 1) % FRAMES_IN_FLIGHT;
			return ok;
		}

	private:
		struct Frame
		{
			VkCommandBuffer cmd = VK_NULL_HANDLE;
			VkFence fence = VK_NULL_HANDLE;
			VkSemaphore imageAvailable = VK_NULL_HANDLE;
			VkQueryPool queries = VK_NULL_HANDLE;	// GPU start and end timestamps
			bool timed = false;
			unsigned epoch = 0;
		};

		struct SwapchainImage
		{
			VkImage image = VK_NULL_HANDLE;
			VkImageView view = VK_NULL_HANDLE;
			VkFramebuffer framebuffer = VK_NULL_HANDLE;
			// Per image, so a semaphore is never signalled again while the
			// presentation engine may still wait on it.
			VkSemaphore renderFinished = VK_NULL_HANDLE;
		};

		static VKAPI_ATTR VkBool32 VKAPI_CALL onValidation(VkDebugUtilsMessageSeverityFlagBitsEXT severity,
			VkDebugUtilsMessageTypeFlagsEXT, const VkDebugUtilsMessengerCallbackDataEXT* data, void*)
		{
			if (severity >= VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT) {
				fprintf(stderr, "[VULKAN VALIDATION] %s\n", data->pMessage);
				++s_validationMessages;
			}
			return VK_FALSE;
		}

		bool createInstance()
		{
			uint32_t count = 0;
			vkEnumerateInstanceExtensionProperties(nullptr, &count, nullptr);
			std::vector<VkExtensionProperties> available(count);
			vkEnumerateInstanceExtensionProperties(nullptr, &count, available.data());

			uint32_t glfwCount = 0;
			const char** glfwExts = glfwGetRequiredInstanceExtensions(&glfwCount);
			std::vector<const char*> exts(glfwExts, glfwExts + glfwCount);

			VkInstanceCreateInfo ci = { VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO };
			// MoltenVK is a portability implementation: the loader only lists
			// it when asked to.
			if (hasExtension(available, VK_KHR_PORTABILITY_ENUMERATION_EXTENSION_NAME)) {
				exts.push_back(VK_KHR_PORTABILITY_ENUMERATION_EXTENSION_NAME);
				ci.flags |= VK_INSTANCE_CREATE_ENUMERATE_PORTABILITY_BIT_KHR;
			}
			if (hasExtension(available, VK_KHR_GET_PHYSICAL_DEVICE_PROPERTIES_2_EXTENSION_NAME))
				exts.push_back(VK_KHR_GET_PHYSICAL_DEVICE_PROPERTIES_2_EXTENSION_NAME);

			std::vector<const char*> layers;
			const char* validation = getenv("GAMEGUI_VULKAN_VALIDATION");
			const bool wantValidation = validation && *validation && strcmp(validation, "0") != 0;
			if (wantValidation) {
				uint32_t layerCount = 0;
				vkEnumerateInstanceLayerProperties(&layerCount, nullptr);
				std::vector<VkLayerProperties> props(layerCount);
				vkEnumerateInstanceLayerProperties(&layerCount, props.data());
				for (const auto& l : props)
					if (!strcmp(l.layerName, "VK_LAYER_KHRONOS_validation"))
						layers.push_back("VK_LAYER_KHRONOS_validation");
				if (layers.empty())
					fprintf(stderr, "GAMEGUI_VULKAN_VALIDATION is set, but the validation layer is not installed.\n");
				else if (hasExtension(available, VK_EXT_DEBUG_UTILS_EXTENSION_NAME))
					exts.push_back(VK_EXT_DEBUG_UTILS_EXTENSION_NAME);
			}

			VkApplicationInfo app = { VK_STRUCTURE_TYPE_APPLICATION_INFO };
			app.pApplicationName = "guitest";
			app.pEngineName = "gamegui";
			app.apiVersion = VK_API_VERSION_1_0;

			ci.pApplicationInfo = &app;
			ci.enabledExtensionCount = (uint32_t)exts.size();
			ci.ppEnabledExtensionNames = exts.data();
			ci.enabledLayerCount = (uint32_t)layers.size();
			ci.ppEnabledLayerNames = layers.data();
			VkResult r = vkCreateInstance(&ci, nullptr, &m_instance);
			if (r == VK_ERROR_LAYER_NOT_PRESENT && !layers.empty()) {
				// Listed but not loadable: Homebrew's manifest names the library
				// without a path, so it needs DYLD_LIBRARY_PATH=$(brew --prefix)/lib.
				fprintf(stderr, "The validation layer would not load; running without it.\n");
				++s_validationMessages;
				layers.clear();
				if (!exts.empty() && !strcmp(exts.back(), VK_EXT_DEBUG_UTILS_EXTENSION_NAME))
					exts.pop_back();
				ci.enabledExtensionCount = (uint32_t)exts.size();
				ci.enabledLayerCount = 0;
				r = vkCreateInstance(&ci, nullptr, &m_instance);
			}
			if (!vkOk(r, "vkCreateInstance"))
				return false;

			if (!layers.empty()) {
				auto create = (PFN_vkCreateDebugUtilsMessengerEXT)vkGetInstanceProcAddr(m_instance, "vkCreateDebugUtilsMessengerEXT");
				if (create) {
					VkDebugUtilsMessengerCreateInfoEXT mi = { VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT };
					mi.messageSeverity = VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT;
					mi.messageType = VK_DEBUG_UTILS_MESSAGE_TYPE_GENERAL_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT
						| VK_DEBUG_UTILS_MESSAGE_TYPE_PERFORMANCE_BIT_EXT;
					mi.pfnUserCallback = onValidation;
					create(m_instance, &mi, nullptr, &m_messenger);
				}
			}
			return true;
		}

		bool pickDevice()
		{
			uint32_t count = 0;
			vkEnumeratePhysicalDevices(m_instance, &count, nullptr);
			std::vector<VkPhysicalDevice> devices(count);
			vkEnumeratePhysicalDevices(m_instance, &count, devices.data());

			for (VkPhysicalDevice pd : devices) {
				uint32_t qcount = 0;
				vkGetPhysicalDeviceQueueFamilyProperties(pd, &qcount, nullptr);
				std::vector<VkQueueFamilyProperties> families(qcount);
				vkGetPhysicalDeviceQueueFamilyProperties(pd, &qcount, families.data());

				for (uint32_t q = 0; q < qcount; ++q) {
					VkBool32 present = VK_FALSE;
					vkGetPhysicalDeviceSurfaceSupportKHR(pd, q, m_surface, &present);
					if ((families[q].queueFlags & VK_QUEUE_GRAPHICS_BIT) && present) {
						m_physical = pd;
						m_queueFamily = q;
						VkPhysicalDeviceProperties props;
						vkGetPhysicalDeviceProperties(pd, &props);
						const uint32_t bits = families[q].timestampValidBits;
						m_timestampPeriod = props.limits.timestampPeriod;
						m_timestampMask = bits >= 64 ? ~0ull : ((1ull << bits) - 1);
						m_canTimestamp = bits > 0 && m_timestampPeriod > 0.f;
						printf("Vulkan %u.%u, %s\n", VK_API_VERSION_MAJOR(props.apiVersion),
							VK_API_VERSION_MINOR(props.apiVersion), props.deviceName);
						return true;
					}
				}
			}
			fprintf(stderr, "No Vulkan device can draw to the window.\n");
			return false;
		}

		bool createDevice()
		{
			uint32_t count = 0;
			vkEnumerateDeviceExtensionProperties(m_physical, nullptr, &count, nullptr);
			std::vector<VkExtensionProperties> available(count);
			vkEnumerateDeviceExtensionProperties(m_physical, nullptr, &count, available.data());

			std::vector<const char*> exts;
			exts.push_back(VK_KHR_SWAPCHAIN_EXTENSION_NAME);
			// Required whenever the device offers it (MoltenVK does). The GUI
			// reads one-channel textures through swizzled image views, which
			// such a device allows only with imageViewFormatSwizzle.
			VkPhysicalDevicePortabilitySubsetFeaturesKHR portability = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PORTABILITY_SUBSET_FEATURES_KHR };
			bool hasPortability = false;
			if (hasExtension(available, "VK_KHR_portability_subset")) {
				exts.push_back("VK_KHR_portability_subset");
				hasPortability = true;
				auto getFeatures2 = (PFN_vkGetPhysicalDeviceFeatures2KHR)vkGetInstanceProcAddr(m_instance, "vkGetPhysicalDeviceFeatures2KHR");
				if (getFeatures2) {
					VkPhysicalDeviceFeatures2KHR features = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2_KHR };
					features.pNext = &portability;
					getFeatures2(m_physical, &features);
					// enable just the one feature
					const VkBool32 swizzle = portability.imageViewFormatSwizzle;
					portability = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PORTABILITY_SUBSET_FEATURES_KHR };
					portability.imageViewFormatSwizzle = swizzle;
					m_portabilitySwizzle = swizzle == VK_TRUE;
				}
			}

			const float priority = 1.f;
			VkDeviceQueueCreateInfo qci = { VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO };
			qci.queueFamilyIndex = m_queueFamily;
			qci.queueCount = 1;
			qci.pQueuePriorities = &priority;

			VkDeviceCreateInfo dci = { VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO };
			if (hasPortability)
				dci.pNext = &portability;
			dci.queueCreateInfoCount = 1;
			dci.pQueueCreateInfos = &qci;
			dci.enabledExtensionCount = (uint32_t)exts.size();
			dci.ppEnabledExtensionNames = exts.data();
			if (!vkOk(vkCreateDevice(m_physical, &dci, nullptr, &m_device), "vkCreateDevice"))
				return false;
			vkGetDeviceQueue(m_device, m_queueFamily, 0, &m_queue);
			return true;
		}

		bool createRenderPass()
		{
			uint32_t count = 0;
			vkGetPhysicalDeviceSurfaceFormatsKHR(m_physical, m_surface, &count, nullptr);
			std::vector<VkSurfaceFormatKHR> formats(count);
			vkGetPhysicalDeviceSurfaceFormatsKHR(m_physical, m_surface, &count, formats.data());
			if (formats.empty())
				return false;

			// A UNORM format blends and stores like the OpenGL default
			// framebuffer, so the GUI looks the same on both.
			m_format = formats[0];
			for (const auto& f : formats) {
				if ((f.format == VK_FORMAT_B8G8R8A8_UNORM || f.format == VK_FORMAT_R8G8B8A8_UNORM)
					&& f.colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR) {
					m_format = f;
					break;
				}
			}

			VkAttachmentDescription color = {};
			color.format = m_format.format;
			color.samples = VK_SAMPLE_COUNT_1_BIT;
			color.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
			color.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
			color.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
			color.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
			color.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
			color.finalLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;

			VkAttachmentReference ref = { 0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL };
			VkSubpassDescription subpass = {};
			subpass.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
			subpass.colorAttachmentCount = 1;
			subpass.pColorAttachments = &ref;

			// Wait for the acquired image before writing to it.
			VkSubpassDependency dep = {};
			dep.srcSubpass = VK_SUBPASS_EXTERNAL;
			dep.dstSubpass = 0;
			dep.srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
			dep.dstStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
			dep.dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;

			VkRenderPassCreateInfo rpci = { VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO };
			rpci.attachmentCount = 1;
			rpci.pAttachments = &color;
			rpci.subpassCount = 1;
			rpci.pSubpasses = &subpass;
			rpci.dependencyCount = 1;
			rpci.pDependencies = &dep;
			if (!vkOk(vkCreateRenderPass(m_device, &rpci, nullptr, &m_renderPass), "vkCreateRenderPass"))
				return false;

			// Continue drawing after a glass snapshot with the same framebuffer.
			color.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
			color.initialLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
			return vkOk(vkCreateRenderPass(m_device, &rpci, nullptr, &m_loadPass), "vkCreateRenderPass");
		}

		bool createFrames()
		{
			VkCommandPoolCreateInfo cpci = { VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO };
			cpci.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
			cpci.queueFamilyIndex = m_queueFamily;
			if (!vkOk(vkCreateCommandPool(m_device, &cpci, nullptr, &m_commandPool), "vkCreateCommandPool"))
				return false;

			for (uint32_t i = 0; i < FRAMES_IN_FLIGHT; ++i) {
				Frame& f = m_frames[i];
				VkCommandBufferAllocateInfo cbai = { VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO };
				cbai.commandPool = m_commandPool;
				cbai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
				cbai.commandBufferCount = 1;
				VkFenceCreateInfo fci = { VK_STRUCTURE_TYPE_FENCE_CREATE_INFO };
				fci.flags = VK_FENCE_CREATE_SIGNALED_BIT;
				VkSemaphoreCreateInfo sci = { VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO };
				if (!vkOk(vkAllocateCommandBuffers(m_device, &cbai, &f.cmd), "vkAllocateCommandBuffers")
					|| !vkOk(vkCreateFence(m_device, &fci, nullptr, &f.fence), "vkCreateFence")
					|| !vkOk(vkCreateSemaphore(m_device, &sci, nullptr, &f.imageAvailable), "vkCreateSemaphore"))
					return false;
				if (m_canTimestamp) {
					VkQueryPoolCreateInfo qpci = { VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO };
					qpci.queryType = VK_QUERY_TYPE_TIMESTAMP;
					qpci.queryCount = 2;
					if (vkCreateQueryPool(m_device, &qpci, nullptr, &f.queries) != VK_SUCCESS)
						f.queries = VK_NULL_HANDLE;	// frames go untimed
				}
			}
			return true;
		}

		void destroySwapchain()
		{
			for (auto& img : m_images) {
				if (img.framebuffer) vkDestroyFramebuffer(m_device, img.framebuffer, nullptr);
				if (img.view) vkDestroyImageView(m_device, img.view, nullptr);
				if (img.renderFinished) vkDestroySemaphore(m_device, img.renderFinished, nullptr);
			}
			m_images.clear();
			if (m_swapchain) vkDestroySwapchainKHR(m_device, m_swapchain, nullptr);
			m_swapchain = VK_NULL_HANDLE;
		}

		// Logs the GPU time of the frame a slot last drew; its fence is signalled.
		void readTimestamps(Frame& f)
		{
			if (!f.timed)
				return;
			uint64_t ts[2] = {};
			if (vkGetQueryPoolResults(m_device, f.queries, 0, 2, sizeof(ts), ts, sizeof(uint64_t),
					VK_QUERY_RESULT_64_BIT) == VK_SUCCESS) {
				const uint64_t ticks = (ts[1] - ts[0]) & m_timestampMask;
				m_gpuLog->add(f.epoch, (double)ticks * m_timestampPeriod / 1e6);
			}
			f.timed = false;
		}

		void finishGpuTiming() override
		{
			if (!m_device)
				return;
			for (uint32_t i = 0; i < FRAMES_IN_FLIGHT; ++i) {
				if (m_frames[i].timed) {
					vkWaitForFences(m_device, 1, &m_frames[i].fence, VK_TRUE, UINT64_MAX);
					readTimestamps(m_frames[i]);
				}
			}
		}

		// FIFO waits for the display and every device has it. Without vsync,
		// IMMEDIATE shows each frame at once and MAILBOX replaces the queued
		// one; either lets frames run as fast as the device draws them.
		VkPresentModeKHR presentMode()
		{
			if (m_vsync)
				return VK_PRESENT_MODE_FIFO_KHR;
			uint32_t count = 0;
			vkGetPhysicalDeviceSurfacePresentModesKHR(m_physical, m_surface, &count, nullptr);
			std::vector<VkPresentModeKHR> modes(count);
			vkGetPhysicalDeviceSurfacePresentModesKHR(m_physical, m_surface, &count, modes.data());
			for (VkPresentModeKHR wanted : { VK_PRESENT_MODE_IMMEDIATE_KHR, VK_PRESENT_MODE_MAILBOX_KHR })
				for (VkPresentModeKHR mode : modes)
					if (mode == wanted)
						return mode;
			printf("This device has no present mode without vsync; using FIFO.\n");
			return VK_PRESENT_MODE_FIFO_KHR;
		}

		bool createSwapchain(int fb_w, int fb_h)
		{
			vkDeviceWaitIdle(m_device);
			destroySwapchain();
			m_needRecreate = false;

			VkSurfaceCapabilitiesKHR caps;
			if (!vkOk(vkGetPhysicalDeviceSurfaceCapabilitiesKHR(m_physical, m_surface, &caps), "vkGetPhysicalDeviceSurfaceCapabilitiesKHR"))
				return false;

			if (caps.currentExtent.width != UINT32_MAX) {
				m_extent = caps.currentExtent;
			} else {
				m_extent.width = (uint32_t)fb_w;
				m_extent.height = (uint32_t)fb_h;
				if (m_extent.width < caps.minImageExtent.width) m_extent.width = caps.minImageExtent.width;
				if (m_extent.height < caps.minImageExtent.height) m_extent.height = caps.minImageExtent.height;
				if (m_extent.width > caps.maxImageExtent.width) m_extent.width = caps.maxImageExtent.width;
				if (m_extent.height > caps.maxImageExtent.height) m_extent.height = caps.maxImageExtent.height;
			}
			if (!m_extent.width || !m_extent.height)
				return false;

			uint32_t imageCount = caps.minImageCount + 1;
			if (caps.maxImageCount && imageCount > caps.maxImageCount)
				imageCount = caps.maxImageCount;

			m_canReadBack = (caps.supportedUsageFlags & VK_IMAGE_USAGE_TRANSFER_SRC_BIT) != 0;

			VkCompositeAlphaFlagBitsKHR alpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
			if (!(caps.supportedCompositeAlpha & alpha)) {
				for (uint32_t bit = 1; bit <= VK_COMPOSITE_ALPHA_INHERIT_BIT_KHR; bit <<= 1)
					if (caps.supportedCompositeAlpha & bit) { alpha = (VkCompositeAlphaFlagBitsKHR)bit; break; }
			}

			VkSwapchainCreateInfoKHR sci = { VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR };
			sci.surface = m_surface;
			sci.minImageCount = imageCount;
			sci.imageFormat = m_format.format;
			sci.imageColorSpace = m_format.colorSpace;
			sci.imageExtent = m_extent;
			sci.imageArrayLayers = 1;
			sci.imageUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | (m_canReadBack ? VK_IMAGE_USAGE_TRANSFER_SRC_BIT : 0);
			sci.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE;
			sci.preTransform = caps.currentTransform;
			sci.compositeAlpha = alpha;
			sci.presentMode = presentMode();
			sci.clipped = VK_TRUE;
			if (!vkOk(vkCreateSwapchainKHR(m_device, &sci, nullptr, &m_swapchain), "vkCreateSwapchainKHR"))
				return false;

			uint32_t count = 0;
			vkGetSwapchainImagesKHR(m_device, m_swapchain, &count, nullptr);
			std::vector<VkImage> images(count);
			vkGetSwapchainImagesKHR(m_device, m_swapchain, &count, images.data());

			m_images.resize(count);
			for (uint32_t i = 0; i < count; ++i) {
				SwapchainImage& img = m_images[i];
				img.image = images[i];

				VkImageViewCreateInfo vci = { VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO };
				vci.image = img.image;
				vci.viewType = VK_IMAGE_VIEW_TYPE_2D;
				vci.format = m_format.format;
				vci.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
				vci.subresourceRange.levelCount = 1;
				vci.subresourceRange.layerCount = 1;
				if (!vkOk(vkCreateImageView(m_device, &vci, nullptr, &img.view), "vkCreateImageView"))
					return false;

				VkFramebufferCreateInfo fci = { VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO };
				fci.renderPass = m_renderPass;
				fci.attachmentCount = 1;
				fci.pAttachments = &img.view;
				fci.width = m_extent.width;
				fci.height = m_extent.height;
				fci.layers = 1;
				if (!vkOk(vkCreateFramebuffer(m_device, &fci, nullptr, &img.framebuffer), "vkCreateFramebuffer"))
					return false;

				VkSemaphoreCreateInfo semi = { VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO };
				if (!vkOk(vkCreateSemaphore(m_device, &semi, nullptr, &img.renderFinished), "vkCreateSemaphore"))
					return false;
			}
			return true;
		}

		bool prepareReadback()
		{
			const VkDeviceSize bytes = (VkDeviceSize)m_extent.width * m_extent.height * 4;
			if (m_readback && m_readbackSize >= bytes)
				return true;

			if (m_readback) vkDestroyBuffer(m_device, m_readback, nullptr);
			if (m_readbackMemory) vkFreeMemory(m_device, m_readbackMemory, nullptr);
			m_readback = VK_NULL_HANDLE;
			m_readbackMemory = VK_NULL_HANDLE;
			m_readbackSize = 0;

			VkBufferCreateInfo bci = { VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO };
			bci.size = bytes;
			bci.usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT;
			if (!vkOk(vkCreateBuffer(m_device, &bci, nullptr, &m_readback), "vkCreateBuffer"))
				return false;

			VkMemoryRequirements req;
			vkGetBufferMemoryRequirements(m_device, m_readback, &req);
			VkPhysicalDeviceMemoryProperties mp;
			vkGetPhysicalDeviceMemoryProperties(m_physical, &mp);
			const VkMemoryPropertyFlags want = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
			uint32_t type = UINT32_MAX;
			for (uint32_t i = 0; i < mp.memoryTypeCount; ++i)
				if ((req.memoryTypeBits & (1u << i)) && (mp.memoryTypes[i].propertyFlags & want) == want) { type = i; break; }

			VkMemoryAllocateInfo mai = { VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO };
			mai.allocationSize = req.size;
			mai.memoryTypeIndex = type;
			if (type == UINT32_MAX
				|| !vkOk(vkAllocateMemory(m_device, &mai, nullptr, &m_readbackMemory), "vkAllocateMemory")
				|| !vkOk(vkBindBufferMemory(m_device, m_readback, m_readbackMemory, 0), "vkBindBufferMemory"))
				return false;
			m_readbackSize = bytes;
			return true;
		}

		void recordReadback(VkCommandBuffer cmd)
		{
			VkImageMemoryBarrier barrier = { VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER };
			barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
			barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
			barrier.image = m_images[m_image].image;
			barrier.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
			barrier.subresourceRange.levelCount = 1;
			barrier.subresourceRange.layerCount = 1;
			barrier.oldLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
			barrier.newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
			barrier.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
			barrier.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
			vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
				0, 0, nullptr, 0, nullptr, 1, &barrier);

			VkBufferImageCopy region = {};
			region.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
			region.imageSubresource.layerCount = 1;
			region.imageExtent.width = m_extent.width;
			region.imageExtent.height = m_extent.height;
			region.imageExtent.depth = 1;
			vkCmdCopyImageToBuffer(cmd, barrier.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, m_readback, 1, &region);

			barrier.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
			barrier.newLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
			barrier.srcAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
			barrier.dstAccessMask = 0;
			vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT,
				0, 0, nullptr, 0, nullptr, 1, &barrier);

			VkBufferMemoryBarrier hostBarrier = { VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER };
			hostBarrier.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
			hostBarrier.dstAccessMask = VK_ACCESS_HOST_READ_BIT;
			hostBarrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
			hostBarrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
			hostBarrier.buffer = m_readback;
			hostBarrier.size = VK_WHOLE_SIZE;
			vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT,
				0, 0, nullptr, 1, &hostBarrier, 0, nullptr);
		}

		void readPixels(std::vector<unsigned char>& out)
		{
			const size_t pixels = (size_t)m_extent.width * m_extent.height;
			out.resize(pixels * 4);
			void* mapped = nullptr;
			if (vkMapMemory(m_device, m_readbackMemory, 0, VK_WHOLE_SIZE, 0, &mapped) != VK_SUCCESS)
				return;
			const unsigned char* src = (const unsigned char*)mapped;
			const bool bgra = m_format.format == VK_FORMAT_B8G8R8A8_UNORM || m_format.format == VK_FORMAT_B8G8R8A8_SRGB;
			unsigned char* dst = out.data();
			for (size_t i = 0; i < pixels; ++i, src += 4, dst += 4) {
				dst[0] = bgra ? src[2] : src[0];
				dst[1] = src[1];
				dst[2] = bgra ? src[0] : src[2];
				dst[3] = 255;
			}
			vkUnmapMemory(m_device, m_readbackMemory);
		}

		static unsigned s_validationMessages;

		GLFWwindow* m_window = nullptr;
		VkInstance m_instance = VK_NULL_HANDLE;
		VkDebugUtilsMessengerEXT m_messenger = VK_NULL_HANDLE;
		VkSurfaceKHR m_surface = VK_NULL_HANDLE;
		VkPhysicalDevice m_physical = VK_NULL_HANDLE;
		uint32_t m_queueFamily = 0;
		bool m_canTimestamp = false;
		float m_timestampPeriod = 0.f;	// nanoseconds per tick
		uint64_t m_timestampMask = 0;
		VkDevice m_device = VK_NULL_HANDLE;
		VkQueue m_queue = VK_NULL_HANDLE;
		bool m_portabilitySwizzle = false;
		VkSurfaceFormatKHR m_format = {};
		VkRenderPass m_renderPass = VK_NULL_HANDLE;
		VkRenderPass m_loadPass = VK_NULL_HANDLE;
		VkCommandPool m_commandPool = VK_NULL_HANDLE;
		Frame m_frames[FRAMES_IN_FLIGHT];
		uint32_t m_frame = 0;

		VkSwapchainKHR m_swapchain = VK_NULL_HANDLE;
		VkExtent2D m_extent = { 0, 0 };
		std::vector<SwapchainImage> m_images;
		uint32_t m_image = 0;
		bool m_needRecreate = false;
		bool m_canReadBack = false;

		VkBuffer m_readback = VK_NULL_HANDLE;
		VkDeviceMemory m_readbackMemory = VK_NULL_HANDLE;
		VkDeviceSize m_readbackSize = 0;

		std::weak_ptr<gui::vulkan_platform::RenderDeviceVulkan> m_renderDevice;
		bool m_uploadFailed = false;

	public:
		unsigned errors() const override { return s_validationMessages + (m_uploadFailed ? 1u : 0u); }
	};

	unsigned GraphicsVulkan::s_validationMessages = 0;
}

std::unique_ptr<Graphics> createGraphicsVulkan()
{
	return std::unique_ptr<Graphics>(new GraphicsVulkan());
}
