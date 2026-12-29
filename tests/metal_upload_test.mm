// Offscreen RGBA target for the shared texture checks and benchmarks.
#include <guiplatform/renderer_metal.h>
#include "region_upload_test.h"

#import <Metal/Metal.h>

#include <cstdio>
#include <stdexcept>

namespace
{
	using region_test::Height;
	using region_test::Width;

	class Host
	{
	public:
		explicit Host(id<MTLDevice> gpu)
			: m_queue([gpu newCommandQueue])
			, m_gui(nullptr, (__bridge void*)gpu, MTLPixelFormatRGBA8Unorm, 2)
		{
			auto* desc = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA8Unorm width:Width height:Height mipmapped:NO];
			desc.usage = MTLTextureUsageRenderTarget;
			desc.storageMode = MTLStorageModePrivate;
			m_target = [gpu newTextureWithDescriptor:desc];
			m_readback = [gpu newBufferWithLength:Width * Height * 4 options:MTLResourceStorageModeShared];
			if (!m_queue || !m_gui.isValid() || !m_target || !m_readback)
				throw std::runtime_error("Could not initialize the offscreen Metal renderer");
			m_gui.setViewport({ 0, 0, Width, Height });
		}

		~Host()
		{
			// If a check failed mid-frame, still release the renderer's frame slot.
			if (m_encoder)
				end(nullptr);
			[m_last waitUntilCompleted];
		}

		gui::RenderDevice& device() { return m_gui; }

		void begin()
		{
			@autoreleasepool
			{
				auto* pass = [MTLRenderPassDescriptor renderPassDescriptor];
				pass.colorAttachments[0].texture = m_target;
				pass.colorAttachments[0].loadAction = MTLLoadActionClear;
				pass.colorAttachments[0].storeAction = MTLStoreActionStore;
				pass.colorAttachments[0].clearColor = MTLClearColorMake(0, 0, 0, 1);
				m_cmd = [m_queue commandBuffer];
				m_encoder = [m_cmd renderCommandEncoderWithDescriptor:pass];
				if (!m_encoder)
					throw std::runtime_error("Could not begin Metal render pass");
				m_gui.beginFrame((__bridge void*)m_cmd, (__bridge void*)m_encoder);
			}
		}

		void end(region_test::Bytes* pixels)
		{
			@autoreleasepool
			{
				m_gui.endFrame();
				[m_encoder endEncoding];
				m_encoder = nil;
				if (pixels)
				{
					id<MTLBlitCommandEncoder> copy = [m_cmd blitCommandEncoder];
					[copy copyFromTexture:m_target
									 sourceSlice:0
									 sourceLevel:0
									sourceOrigin:MTLOriginMake(0, 0, 0)
									  sourceSize:MTLSizeMake(Width, Height, 1)
										toBuffer:m_readback
							   destinationOffset:0
						  destinationBytesPerRow:Width * 4
						destinationBytesPerImage:Width * Height * 4];
					[copy endEncoding];
				}
				[m_cmd commit];
				m_last = m_cmd;
				m_cmd = nil;
				if (pixels)
				{
					finish();
					const auto* src = static_cast<const uint8_t*>(m_readback.contents);
					pixels->assign(src, src + Width * Height * 4);
				}
			}
		}

		void finish()
		{
			if (!m_last)
				return;
			[m_last waitUntilCompleted];
			if (m_last.status != MTLCommandBufferStatusCompleted)
				throw std::runtime_error("Metal frame failed");
			m_last = nil;
		}

	private:
		id<MTLCommandQueue> m_queue;
		id<MTLTexture> m_target;
		id<MTLBuffer> m_readback;
		id<MTLCommandBuffer> m_cmd;
		id<MTLRenderCommandEncoder> m_encoder;
		id<MTLCommandBuffer> m_last;
		gui::metal_platform::RenderDeviceMetal m_gui;
	};

	void checkNativeUpload(Host& host)
	{
		constexpr unsigned side = 13;
		for (auto format : { gui::Texture::PF_A8, gui::Texture::PF_RGBA8888 })
		{
			const unsigned bpp = gui::Texture::bytesPerPixel(format);
			auto page = host.device().createTexture(nullptr, 0, side, side, format);
			atlas_bench::require(page != nullptr, "Unable to create an empty texture");
			region_test::Bytes pixels(side * side * bpp, 255);
			const auto before = host.device().textureUpdateStats();
			page->update(pixels.data(), pixels.size() - 1, side, side, format);
			atlas_bench::require(host.device().textureUpdateStats().fullUpdates == before.fullUpdates,
				"Metal accepted a short buffer");
			host.begin();
			atlas_bench::drawPage(host.device(), *page, false, side);
			page->update(pixels.data(), pixels.size(), side, side, format);
			atlas_bench::drawPage(host.device(), *page, true, side);
			const auto expected = pixels;
			std::fill(pixels.begin(), pixels.end(), 0);
			region_test::Bytes result;
			host.end(&result);
			region_test::verify(result, pixels, expected, side, bpp);
		}
	}
}

int main(int argc, char** argv)
{
	@autoreleasepool
	{
		id<MTLDevice> gpu = MTLCreateSystemDefaultDevice();
		if (!gpu)
		{
			std::puts("No Metal device available");
			return 77;
		}
		try
		{
			std::printf("Metal device: %s\n", gpu.name.UTF8String);
			Host host(gpu);
			if (argc == 1)
				checkNativeUpload(host);
			return region_test::run(host, argc, argv);
		}
		catch (const std::exception& e)
		{
			std::fprintf(stderr, "metal_upload_test: %s\n", e.what());
			return 1;
		}
	}
}
