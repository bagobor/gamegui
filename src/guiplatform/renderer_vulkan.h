#pragma once

// Vulkan render device.
//
// The application owns the Vulkan instance, device, swapchain and render
// pass. Each frame it begins its render pass on a command buffer, hands the
// command buffer to beginFrame(), lets gui::System render, then calls
// endFrame() before ending the render pass and submitting.
//
// endFrame() submits any pending texture copies before the application
// submits its draws. Use the same graphics queue for both submissions.
// Serialize queue access and wait for the host frame before reusing its slot.

#include <guilib/guilib.h>
#include <guilib/src/renderer.h>

#include <vulkan/vulkan.h>

#include <cstdint>
#include <memory>

namespace gui
{
	namespace vulkan_platform
	{
		struct VulkanInitInfo
		{
			VkPhysicalDevice physicalDevice = VK_NULL_HANDLE;
			VkDevice         device = VK_NULL_HANDLE;
			/// Graphics queue and family used to submit the GUI frame.
			uint32_t         queueFamily = 0;
			VkQueue          queue = VK_NULL_HANDLE;
			/// The render pass and subpass the GUI is drawn in. The subpass
			/// needs one single-sample colour attachment; a depth attachment is
			/// allowed and left untouched.
			VkRenderPass     renderPass = VK_NULL_HANDLE;
			uint32_t         subpass = 0;
			/// Frames the application records before waiting for the oldest one.
			uint32_t         framesInFlight = 2;
			/// Optional allocation callbacks for every object the device makes.
			const VkAllocationCallbacks* allocator = nullptr;
			/// Only for a device with VK_KHR_portability_subset (MoltenVK):
			/// true when the device was created with its imageViewFormatSwizzle
			/// feature enabled. Otherwise Texture::PF_A8 textures, which need
			/// a swizzled view, are stored as RGBA8.
			bool             portabilitySwizzle = false;
			/// How a texture is sampled where it is drawn at another size than
			/// its own. Nearest keeps texels crisp; linear blends them, for
			/// artwork stretched over a scaled layout. Text and pictures drawn
			/// pixel for pixel look the same with either.
			VkFilter filter = VK_FILTER_NEAREST;
		};

		class RenderDeviceVulkan : public RenderDevice
		{
		public:
			RenderDeviceVulkan(filesystem_ptr fs, const VulkanInitInfo& info);
			~RenderDeviceVulkan();

			/// cmd: a command buffer inside the render pass given at creation.
			/// frame_index: 0 .. framesInFlight-1; the application must already
			/// have waited for the GPU to finish the last frame recorded with
			/// this index. extent: the framebuffer size in pixels, used for
			/// the viewport and scissor the GUI sets.
			void beginFrame(VkCommandBuffer cmd, uint32_t frame_index, VkExtent2D extent);
			/// Optional after beginFrame(). To refract earlier windows, use a
			/// single-subpass render pass with one stored colour attachment
			/// (TRANSFER_SRC, mip and layer zero). Supply a compatible LOAD
			/// pass with initial layout COLOR_ATTACHMENT_OPTIMAL. Both passes
			/// must end in finalLayout. The GUI can end and resume the pass.
			void setGlassTarget(VkImage image, VkFormat format, VkFramebuffer framebuffer, VkRenderPass loadPass, VkImageLayout finalLayout);
			/// Submit pending texture copies. Check isValid() before submitting
			/// the host frame. If it fails, discard the frame and rebuild the device.
			void endFrame();

			struct UploadStats
			{
				uint64_t bytes = 0;
				uint64_t copies = 0;
				uint64_t submissions = 0;
				uint64_t images = 0;
				uint64_t stagingAllocations = 0;
			};
			/// Cumulative submitted payload (excluding alignment) and allocations.
			UploadStats uploadStats() const;

			/// The command buffer passed to beginFrame(), for after-render
			/// callbacks that draw their own content. Null outside a frame.
			VkCommandBuffer currentCommandBuffer() const;

			/// False if the pipeline or a buffer could not be created.
			bool isValid() const;

			TexturePtr createTexture(const void* data, size_t size, unsigned int width, unsigned int height, Texture::PixelFormat format) override;
			TexturePtr createTexture(const std::string& filename) override;

			void renderImmediate(const QuadInfo& q, Texture* texture, bool isAdditive) override;
			void render(const Batches& batches, const Quads& quads, size_t num_batches, Size scale) override;

			struct Impl;
			Impl& impl() { return *m_impl; }
		private:
			filesystem_ptr m_filesystem;
			std::unique_ptr<Impl> m_impl;
		};
	}
}
