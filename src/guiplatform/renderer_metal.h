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
			/// frames_in_flight: how many frames the application lets the GPU
			/// work on at once; beginFrame() waits for the oldest to finish.
			RenderDeviceMetal(filesystem_ptr fs, void* mtl_device, unsigned long color_pixel_format,
				unsigned int frames_in_flight = 3);
			~RenderDeviceMetal();

			/// command_buffer: id<MTLCommandBuffer> the frame is recorded in.
			/// encoder: id<MTLRenderCommandEncoder> on that buffer, drawing into
			/// a target of color_pixel_format without depth or stencil test.
			/// The GUI sets its own pipeline, buffers and texture on the encoder.
			void beginFrame(void* command_buffer, void* encoder);
			/// Stops recording; the encoder is the application's again.
			void endFrame();

			/// The encoder passed to beginFrame(), for after-render callbacks
			/// that draw their own content. Null outside a frame.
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
