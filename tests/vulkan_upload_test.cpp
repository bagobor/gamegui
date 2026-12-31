// Exercise the real Vulkan texture path without a window. Each frame draws an
// alpha atlas and a colour atlas side by side, with two frames in flight.
// --bench streams one 16x16 glyph per atlas per frame. --bench-full submits
// the same changes as full texture updates.
// --bench-glyphs <bin/data> compares first use with repeated cached text.
#include <guiplatform/renderer_vulkan.h>
#include "region_upload_test.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

namespace
{
	using gui::Texture;
	using gui::vulkan_platform::RenderDeviceVulkan;
	using gui::vulkan_platform::VulkanInitInfo;
	using atlas_bench::Atlas;
	using atlas_bench::Bytes;
	using atlas_bench::require;

	void checked(VkResult result)
	{
		if (result != VK_SUCCESS)
			throw std::runtime_error("Vulkan call failed with " + std::to_string(result));
	}

	bool has(const std::vector<VkExtensionProperties>& extensions, const char* name)
	{
		return std::any_of(extensions.begin(), extensions.end(),
			[name](const auto& extension) { return std::strcmp(extension.extensionName, name) == 0; });
	}

	struct Host
	{
		VkInstance instance{};
		VulkanInitInfo info;
		VkCommandPool pool{};
		std::array<VkCommandBuffer, 2> commands{};
		std::array<VkFence, 2> fences{};
		uint32_t slot = 0;
		VkImage image{};
		VkDeviceMemory imageMemory{};
		VkImageView view{};
		VkFramebuffer framebuffer{};
		VkBuffer readback{};
		VkDeviceMemory readMemory{};
		VkExtent2D extent{};
		std::unique_ptr<RenderDeviceVulkan> gui;

		~Host()
		{
			auto dev = info.device;
			if (dev)
			{
				vkDeviceWaitIdle(dev);
				gui.reset();
				for (VkFence fence : fences)
					vkDestroyFence(dev, fence, nullptr);
				vkDestroyCommandPool(dev, pool, nullptr);
				vkDestroyFramebuffer(dev, framebuffer, nullptr);
				vkDestroyRenderPass(dev, info.renderPass, nullptr);
				vkDestroyImageView(dev, view, nullptr);
				vkDestroyImage(dev, image, nullptr);
				vkFreeMemory(dev, imageMemory, nullptr);
				vkDestroyBuffer(dev, readback, nullptr);
				vkFreeMemory(dev, readMemory, nullptr);
				vkDestroyDevice(dev, nullptr);
			}
			if (instance)
				vkDestroyInstance(instance, nullptr);
		}

		bool open(uint32_t side)
		{
			uint32_t count = 0;
			checked(vkEnumerateInstanceExtensionProperties(nullptr, &count, nullptr));
			std::vector<VkExtensionProperties> available(count);
			checked(vkEnumerateInstanceExtensionProperties(nullptr, &count, available.data()));
			VkInstanceCreateInfo ci{ VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO };
			std::vector<const char*> exts;
			if (has(available, VK_KHR_PORTABILITY_ENUMERATION_EXTENSION_NAME))
			{
				exts.push_back(VK_KHR_PORTABILITY_ENUMERATION_EXTENSION_NAME);
				ci.flags |= VK_INSTANCE_CREATE_ENUMERATE_PORTABILITY_BIT_KHR;
			}
			if (has(available, VK_KHR_GET_PHYSICAL_DEVICE_PROPERTIES_2_EXTENSION_NAME))
				exts.push_back(VK_KHR_GET_PHYSICAL_DEVICE_PROPERTIES_2_EXTENSION_NAME);
			ci.enabledExtensionCount = static_cast<uint32_t>(exts.size());
			ci.ppEnabledExtensionNames = exts.data();
			const VkResult result = vkCreateInstance(&ci, nullptr, &instance);
			if (result == VK_ERROR_INCOMPATIBLE_DRIVER)
				return false;
			checked(result);
			checked(vkEnumeratePhysicalDevices(instance, &count, nullptr));
			std::vector<VkPhysicalDevice> devices(count);
			checked(vkEnumeratePhysicalDevices(instance, &count, devices.data()));
			for (auto device : devices)
			{
				vkGetPhysicalDeviceQueueFamilyProperties(device, &count, nullptr);
				std::vector<VkQueueFamilyProperties> queues(count);
				vkGetPhysicalDeviceQueueFamilyProperties(device, &count, queues.data());
				for (uint32_t i = 0; i < count; ++i)
				{
					if (queues[i].queueFlags & VK_QUEUE_GRAPHICS_BIT)
					{
						info.physicalDevice = device;
						info.queueFamily = i;
						extent = { side * 2, side };
						start();
						return true;
					}
				}
			}
			return false;
		}

		void allocate(const VkMemoryRequirements& req, VkMemoryPropertyFlags flags, VkDeviceMemory& memory) const
		{
			VkPhysicalDeviceMemoryProperties props{};
			vkGetPhysicalDeviceMemoryProperties(info.physicalDevice, &props);
			for (uint32_t i = 0; i < props.memoryTypeCount; ++i)
			{
				if ((req.memoryTypeBits & (1u << i)) && (props.memoryTypes[i].propertyFlags & flags) == flags)
				{
					VkMemoryAllocateInfo ai{ VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO };
					ai.memoryTypeIndex = i;
					ai.allocationSize = req.size;
					checked(vkAllocateMemory(info.device, &ai, nullptr, &memory));
					return;
				}
			}
			throw std::runtime_error("No suitable memory type");
		}

		void start()
		{
			VkPhysicalDeviceProperties props{};
			vkGetPhysicalDeviceProperties(info.physicalDevice, &props);
			std::printf("Vulkan device: %s\n", props.deviceName);
			uint32_t count = 0;
			checked(vkEnumerateDeviceExtensionProperties(info.physicalDevice, nullptr, &count, nullptr));
			std::vector<VkExtensionProperties> extensions(count);
			checked(vkEnumerateDeviceExtensionProperties(info.physicalDevice, nullptr, &count, extensions.data()));
			const float priority = 1.f;
			VkDeviceQueueCreateInfo q{ VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO };
			q.queueFamilyIndex = info.queueFamily;
			q.queueCount = 1;
			q.pQueuePriorities = &priority;
			VkDeviceCreateInfo dc{ VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO };
			dc.queueCreateInfoCount = 1;
			dc.pQueueCreateInfos = &q;
			const char* portability = "VK_KHR_portability_subset";
			if (has(extensions, portability))
			{
				// Leave view swizzles off to exercise the A8-to-RGBA fallback on MoltenVK.
				dc.enabledExtensionCount = 1;
				dc.ppEnabledExtensionNames = &portability;
			}
			checked(vkCreateDevice(info.physicalDevice, &dc, nullptr, &info.device));
			auto dev = info.device;
			vkGetDeviceQueue(dev, info.queueFamily, 0, &info.queue);
			VkCommandPoolCreateInfo cp{ VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO };
			cp.queueFamilyIndex = info.queueFamily;
			cp.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
			checked(vkCreateCommandPool(dev, &cp, nullptr, &pool));
			VkCommandBufferAllocateInfo ca{ VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO };
			ca.commandPool = pool;
			ca.commandBufferCount = info.framesInFlight;
			checked(vkAllocateCommandBuffers(dev, &ca, commands.data()));
			VkFenceCreateInfo fc{ VK_STRUCTURE_TYPE_FENCE_CREATE_INFO };
			fc.flags = VK_FENCE_CREATE_SIGNALED_BIT;
			for (VkFence& fence : fences)
				checked(vkCreateFence(dev, &fc, nullptr, &fence));

			VkImageCreateInfo ic{ VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO };
			ic.imageType = VK_IMAGE_TYPE_2D;
			ic.format = VK_FORMAT_R8G8B8A8_UNORM;
			ic.extent = { extent.width, extent.height, 1 };
			ic.mipLevels = ic.arrayLayers = 1;
			ic.samples = VK_SAMPLE_COUNT_1_BIT;
			ic.usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
			checked(vkCreateImage(dev, &ic, nullptr, &image));
			VkMemoryRequirements req{};
			vkGetImageMemoryRequirements(dev, image, &req);
			allocate(req, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, imageMemory);
			checked(vkBindImageMemory(dev, image, imageMemory, 0));
			VkImageViewCreateInfo vc{ VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO };
			vc.image = image;
			vc.viewType = VK_IMAGE_VIEW_TYPE_2D;
			vc.format = ic.format;
			vc.subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
			checked(vkCreateImageView(dev, &vc, nullptr, &view));

			VkAttachmentDescription color{};
			color.format = ic.format;
			color.samples = ic.samples;
			color.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
			color.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
			color.finalLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
			VkAttachmentReference ref{ 0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL };
			VkSubpassDescription sub{};
			sub.colorAttachmentCount = 1;
			sub.pColorAttachments = &ref;
			// Order reuse of the offscreen attachment and its optional readback.
			const VkSubpassDependency deps[] = {
				{ VK_SUBPASS_EXTERNAL, 0, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT,
					VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_TRANSFER_READ_BIT, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, 0 },
				{ 0, VK_SUBPASS_EXTERNAL, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
					VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT, 0 }
			};
			VkRenderPassCreateInfo rc{ VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO };
			rc.attachmentCount = rc.subpassCount = 1;
			rc.pAttachments = &color;
			rc.pSubpasses = &sub;
			rc.dependencyCount = 2;
			rc.pDependencies = deps;
			checked(vkCreateRenderPass(dev, &rc, nullptr, &info.renderPass));
			VkFramebufferCreateInfo fb{ VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO };
			fb.renderPass = info.renderPass;
			fb.attachmentCount = fb.layers = 1;
			fb.pAttachments = &view;
			fb.width = extent.width;
			fb.height = extent.height;
			checked(vkCreateFramebuffer(dev, &fb, nullptr, &framebuffer));
			VkBufferCreateInfo bc{ VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO };
			bc.size = extent.width * extent.height * 4;
			bc.usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT;
			checked(vkCreateBuffer(dev, &bc, nullptr, &readback));
			vkGetBufferMemoryRequirements(dev, readback, &req);
			allocate(req, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, readMemory);
			checked(vkBindBufferMemory(dev, readback, readMemory, 0));
			gui = std::make_unique<RenderDeviceVulkan>(nullptr, info);
			require(gui->isValid(), "Vulkan renderer initialization failed");
			gui->setViewport({ 0, 0, extent.width, extent.height });
		}

		void begin()
		{
			checked(vkWaitForFences(info.device, 1, &fences[slot], VK_TRUE, UINT64_MAX));
			checked(vkResetFences(info.device, 1, &fences[slot]));
			const auto cmd = commands[slot];
			VkCommandBufferBeginInfo bi{ VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO };
			bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
			checked(vkBeginCommandBuffer(cmd, &bi));
			VkClearValue clear{};
			VkRenderPassBeginInfo rp{ VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO };
			rp.renderPass = info.renderPass;
			rp.framebuffer = framebuffer;
			rp.renderArea.extent = extent;
			rp.clearValueCount = 1;
			rp.pClearValues = &clear;
			vkCmdBeginRenderPass(cmd, &rp, VK_SUBPASS_CONTENTS_INLINE);
			gui->beginFrame(cmd, slot, extent);
		}

		void draw(Texture& texture, bool right) const
		{
			atlas_bench::drawPage(*gui, texture, right, extent.height);
		}

		gui::RenderDevice& device() { return *gui; }
		void finish() { checked(vkQueueWaitIdle(info.queue)); }
		void end(Bytes* pixels)
		{
			submit(pixels != nullptr);
			if (!pixels)
				return;
			pixels->resize(extent.width * extent.height * 4);
			void* raw = nullptr;
			checked(vkMapMemory(info.device, readMemory, 0, VK_WHOLE_SIZE, 0, &raw));
			std::memcpy(pixels->data(), raw, pixels->size());
			vkUnmapMemory(info.device, readMemory);
		}
		auto updates() const { return gui->uploadStats(); }

		void reportUpdates(const RenderDeviceVulkan::UploadStats& before) const
		{
			const auto after = updates();
			std::printf("bytes %llu copies %llu submissions %llu images %llu staging allocations %llu\n",
				static_cast<unsigned long long>(after.bytes - before.bytes),
				static_cast<unsigned long long>(after.copies - before.copies),
				static_cast<unsigned long long>(after.submissions - before.submissions),
				static_cast<unsigned long long>(after.images - before.images),
				static_cast<unsigned long long>(after.stagingAllocations - before.stagingAllocations));
		}

		void submit(bool capture = false)
		{
			gui->endFrame();
			require(gui->isValid(), "Texture submission failed");
			const auto cmd = commands[slot];
			vkCmdEndRenderPass(cmd);
			if (capture)
			{
				VkBufferImageCopy copy{};
				copy.imageSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 };
				copy.imageExtent = { extent.width, extent.height, 1 };
				vkCmdCopyImageToBuffer(cmd, image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, readback, 1, &copy);
				VkMemoryBarrier barrier{ VK_STRUCTURE_TYPE_MEMORY_BARRIER };
				barrier.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
				barrier.dstAccessMask = VK_ACCESS_HOST_READ_BIT;
				vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT, 0, 1, &barrier, 0, nullptr, 0, nullptr);
			}
			checked(vkEndCommandBuffer(cmd));
			VkSubmitInfo si{ VK_STRUCTURE_TYPE_SUBMIT_INFO };
			si.commandBufferCount = 1;
			si.pCommandBuffers = &cmd;
			checked(vkQueueSubmit(info.queue, 1, &si, fences[slot]));
			if (capture)
				checked(vkWaitForFences(info.device, 1, &fences[slot], VK_TRUE, UINT64_MAX));
			slot = 1 - slot;
		}

		void verify(const Bytes& alpha, const Bytes& rgba) const
		{
			void* raw = nullptr;
			checked(vkMapMemory(info.device, readMemory, 0, VK_WHOLE_SIZE, 0, &raw));
			const auto* pixels = static_cast<const uint8_t*>(raw);
			const uint32_t side = extent.height;
			for (uint32_t i = 0; i < side * side; ++i)
			{
				const auto* left = pixels + 4 * (i + i / side * side);
				require(left[0] == alpha[i] && left[1] == alpha[i] && left[2] == alpha[i], "A8 texel mismatch");
				require(std::memcmp(left + 4 * side, &rgba[4 * i], 4) == 0, "RGBA texel mismatch");
			}
			vkUnmapMemory(info.device, readMemory);
		}

		// The red channel of the left half's top row, after submit(true).
		Bytes firstRow() const
		{
			void* raw = nullptr;
			checked(vkMapMemory(info.device, readMemory, 0, VK_WHOLE_SIZE, 0, &raw));
			const auto* pixels = static_cast<const uint8_t*>(raw);
			Bytes row;
			for (uint32_t x = 0; x < extent.height; ++x)
				row.push_back(pixels[4 * x]);
			vkUnmapMemory(info.device, readMemory);
			return row;
		}
	};

	void test(Host& host)
	{
		Atlas alpha(host.device(), Texture::PF_A8, host.extent.height);
		Atlas color(host.device(), Texture::PF_RGBA8888, host.extent.height);
		// A dead page before the first frame and overlapping writes before
		// the initial upload. Modifying the CPU data must not affect a queued copy.
		Atlas(host.device(), Texture::PF_A8, host.extent.height).patch(1, 1, 2, 2, 7);
		alpha.patch(1, 1, 3, 3, 10);
		alpha.patch(2, 3, 3, 1, 60);
		color.patch(3, 2, 3, 2, 11);
		const uint8_t saved = alpha.pixels[alpha.side + 1];
		alpha.pixels[alpha.side + 1] = 0;
		host.begin();
		host.draw(*alpha.texture, false);
		host.draw(*color.texture, true);
		host.submit(true);
		alpha.pixels[alpha.side + 1] = saved;
		host.verify(alpha.pixels, color.pixels);
		require(host.gui->uploadStats().submissions == 1, "Initial uploads did not share a submission");

		Atlas(host.device(), Texture::PF_RGBA8888, host.extent.height).patch(1, 1, 2, 2, 99);
		const auto before = host.gui->uploadStats();
		require(before.submissions == 1, "A texture dropped between frames triggered an upload");
		for (uint32_t i = 0; i < 6; ++i)
		{
			alpha.patch(2, i + 1, 3, 2, static_cast<uint8_t>(40 + i));
			host.begin();
			color.patch(5, i, 3, 2, static_cast<uint8_t>(100 + i));
			host.draw(*alpha.texture, false);
			host.draw(*color.texture, true);
			host.submit(i == 5);
		}
		host.verify(alpha.pixels, color.pixels);
		const auto after = host.gui->uploadStats();
		require(after.images == before.images, "Region updates replaced an image");
		require(after.submissions - before.submissions == 6, "Expected one upload submission per frame");
		require(after.copies - before.copies == 12, "Expected two atlas copies per frame");
		const auto texel = Texture::bytesPerPixel(alpha.texture->getPixelFormat());
		require(after.bytes - before.bytes == 6 * 3 * 2 * (texel + 4), "Region copies transferred excess texels");
		require(after.stagingAllocations <= before.stagingAllocations + 1, "Staging buffers did not survive slot reuse");

		// A later edit must not change the pixels of an already recorded draw.
		for (bool full : { true, false })
		{
			host.begin();
			const Bytes original = color.pixels;
			host.draw(*color.texture, true);
			color.patch(1, 2, 4, 4, full ? 97 : 33, full);
			host.draw(*alpha.texture, false);
			host.submit(true);
			host.verify(alpha.pixels, original);
		}
		const auto submitted = host.gui->uploadStats().submissions;
		host.begin();
		host.draw(*alpha.texture, false);
		host.draw(*color.texture, true);
		color.texture.reset();
		host.submit(true);
		host.verify(alpha.pixels, color.pixels);
		require(host.gui->uploadStats().submissions == submitted, "An unchanged frame submitted uploads");
	}
}

namespace
{
	// A texture of one black and one white texel over eight pixels: nearest
	// sampling draws two flat halves, linear sampling a ramp between them.
	void testFilter(Host& host, bool linear)
	{
		const uint8_t texels[] = { 0, 0, 0, 255, 255, 255, 255, 255 };
		auto texture = host.device().createTexture(texels, sizeof(texels), 2, 1, Texture::PF_RGBA8888);
		require(texture != nullptr, "The filter texture was not created");
		host.begin();
		host.draw(*texture, false);
		host.submit(true);
		const Bytes row = host.firstRow();
		require(row[0] == 0 && row[7] == 255, "The ends of a stretched texture changed colour");
		for (size_t i = 1; i < row.size(); ++i)
			require(row[i] >= row[i - 1], "A stretched texture is not monotonic");
		const bool between = row[3] > 64 && row[3] < 128 && row[4] > 128 && row[4] < 192;
		require(between == linear, linear ? "Linear filtering did not blend the texels" : "Nearest filtering blended the texels");

		// Repeat vertically and stretch horizontally. The ramp must still
		// match the host's filter, including the first and last texels.
		gui::Renderer renderer(host.device(), std::make_shared<test_support::DiskFilesystem>(""));
		gui::Imageset set("filter");
		gui::Image::SubImages parts(1);
		parts[0].m_ordinal = set.AppendTexture(texture);
		parts[0].m_src = gui::Rect(0, 0, 2, 1);
		const gui::Image image(&set, "ramp", gui::Size(2, 1), parts);
		const gui::Rect dest(0, 0, 8, 8);
		host.begin();
		renderer.beginBatching();
		renderer.draw(image, dest, 1.f, dest, gui::Color(1.f, 1.f, 1.f, 1.f), gui::ImageOps::Stretch, gui::ImageOps::Tile);
		renderer.endBatching();
		renderer.doRender();
		host.submit(true);
		require(renderer.quadCount() == 1 && host.firstRow() == row, "Tiling changed the Vulkan filter");
	}
}

int main(int argc, char** argv)
{
	try
	{
		const bool glyphs = argc == 3 && std::strcmp(argv[1], "--bench-glyphs") == 0;
		const bool full = argc == 2 && std::strcmp(argv[1], "--bench-full") == 0;
		if (argc != 1 && !full && !glyphs && !(argc == 2 && std::strcmp(argv[1], "--bench") == 0))
		{
			std::fprintf(stderr, "Usage: vulkan_upload_test [--bench | --bench-full | --bench-glyphs <bin/data>]\n");
			return 2;
		}
		Host host;
		if (!host.open(argc == 1 ? 8u : 256u))
		{
			std::puts("No Vulkan graphics queue available");
			return 77;
		}
		if (argc == 1)
		{
			test(host);
			testFilter(host, false);
			region_test::testTiling(host);
			Host smooth;
			smooth.info.filter = VK_FILTER_LINEAR;
			require(smooth.open(8u), "The second device did not open");
			// Atlas texels drawn one to one come out the same with either filter.
			test(smooth);
			testFilter(smooth, true);
		}
		else if (glyphs)
			atlas_bench::benchmarkGlyphs(host, argv[2]);
		else
			atlas_bench::benchmark(host, full);
	}
	catch (const std::exception& e)
	{
		std::fprintf(stderr, "vulkan_upload_test: %s\n", e.what());
		return 1;
	}
	return 0;
}
