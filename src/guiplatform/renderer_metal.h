#pragma once

// Metal render device (macOS and iOS).
//
// The application owns the Metal objects: the device, the command buffer and
// the render pass. Each frame it opens a render command encoder on its
// target, hands it to beginFrame(), lets gui::System render, then calls
// endFrame() before ending the encoder and committing the command buffer.
//
// The header is plain C++: the Metal objects pass through as void*, so a
// .cpp file can create the device. From Objective-C++ with ARC, cast them
// with (__bridge void*).

#include <guilib/guilib.h>
#include <guilib/src/renderer.h>

#include <cstdint>
#include <memory>

namespace gui
{
	namespace metal_platform
	{
		class RenderDeviceMetal : public RenderDevice
		{
		public:
			/// mtl_device: id<MTLDevice>.
			/// color_pixel_format: the MTLPixelFormat of the render target the
			/// GUI draws into (MTLPixelFormatBGRA8Unorm for a default CAMetalLayer).
			/// frames_in_flight limits distinct outstanding command buffers.
			/// Passes on the same command buffer share one slot.
			RenderDeviceMetal(filesystem_ptr fs, void* mtl_device, unsigned long color_pixel_format,
				unsigned int frames_in_flight = 3);
			~RenderDeviceMetal();

			/// command_buffer: id<MTLCommandBuffer> the frame is recorded in.
			/// encoder: id<MTLRenderCommandEncoder> on that buffer, drawing into
			/// a target of color_pixel_format without depth or stencil test.
			/// The first draw acquires a slot and waits only if all are busy.
			/// End each pass before opening another and commit every command
			/// buffer that draws. An empty pass consumes no slot.
			void beginFrame(void* command_buffer, void* encoder);
			/// Reserve a slot up front to avoid waiting during the draw.
			/// Return false without installing the encoder if all slots are
			/// busy. Commit each accepted command buffer, even for empty passes.
			bool tryBeginFrame(void* command_buffer, void* encoder);

			/// Call after starting each frame to refract windows behind glass.
			/// Supply the pass's sole colour attachment (id<MTLTexture>),
			/// a full-size, blit-readable 2D target with MTLStoreActionStore.
			/// A capture ends the encoder and resumes with MTLLoadActionLoad.
			/// Get currentEncoder() before endFrame() and end that encoder.
			void setGlassTarget(void* texture);

			struct FrameStats
			{
				uint64_t acquisitions = 0;
				uint64_t sharedPasses = 0;
				uint64_t waits = 0;
				uint64_t waitNanoseconds = 0;
				uint64_t busy = 0;
			};
			/// Cumulative slot activity on the host's encoding thread.
			FrameStats frameStats() const;
			/// Maximum idle or in-use copies to retain per newly created texture,
			/// in addition to the current image. Defaults to frames_in_flight.
			/// Hosts editing an atlas in several passes per command buffer may
			/// trade more retained memory for fewer full replacements.
			void setTextureSpareLimit(unsigned int limit);
			/// Drop cached copies after this many new command buffers without
			/// a region edit. Defaults to frames_in_flight + 1. Zero disables aging.
			void setTextureSpareIdleLimit(unsigned int commands);
			/// Release all spare references without waiting for GPU readers.
			void trimTextureSpares();

			struct TextureMemoryStats
			{
				uint64_t liveBytes = 0;
				uint64_t liveVersions = 0;
				uint64_t peakBytes = 0;
				uint64_t allocations = 0;
				uint64_t spareBytes = 0;
				uint64_t spareVersions = 0;
			};
			/// Renderer-owned Metal texture versions, including in-flight draws.
			/// Spares are a subset of live versions. Query on the encoding thread.
			TextureMemoryStats textureMemoryStats() const;
			/// Stops recording; the encoder is the application's again.
			void endFrame();

			/// The active encoder, including after a glass capture. Fetch it
			/// inside each after-render callback. Null outside a frame.
			void* currentEncoder() const;

			/// False if the shaders did not build; nothing is drawn then.
			bool isValid() const;

			TexturePtr createTexture(const void* data, size_t size, unsigned int width, unsigned int height, Texture::PixelFormat format) override;
			TexturePtr createTexture(const std::string& filename) override;

			void renderImmediate(const QuadInfo& q, Texture* texture, bool isAdditive) override;
			void render(const Batches& batches, const Quads& quads, size_t num_batches, Size scale) override;

			struct Impl;
		private:
			filesystem_ptr m_filesystem;
			std::unique_ptr<Impl> m_impl;
		};
	}
}
