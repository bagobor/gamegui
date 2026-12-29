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
	constexpr unsigned FramesInFlight = 2;

	void reportMemory(const char* phase, const gui::metal_platform::RenderDeviceMetal::TextureMemoryStats& stats)
	{
		std::printf("%s live bytes %llu versions %llu spare bytes %llu spares %llu peak bytes %llu allocations %llu\n",
			phase, static_cast<unsigned long long>(stats.liveBytes), static_cast<unsigned long long>(stats.liveVersions),
			static_cast<unsigned long long>(stats.spareBytes), static_cast<unsigned long long>(stats.spareVersions),
			static_cast<unsigned long long>(stats.peakBytes), static_cast<unsigned long long>(stats.allocations));
	}

	class Host
	{
	public:
		Host(id<MTLDevice> gpu, unsigned batch)
			: m_queue([gpu newCommandQueue])
			, m_batch(batch)
			, m_gui(nullptr, (__bridge void*)gpu, MTLPixelFormatRGBA8Unorm, FramesInFlight)
		{
			// Each pass may edit the same atlas before either command retires.
			m_gui.setTextureSpareLimit(batch * FramesInFlight);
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
			commit();
			[m_last waitUntilCompleted];
		}

		gui::metal_platform::RenderDeviceMetal& device() { return m_gui; }

		void begin()
		{
			@autoreleasepool
			{
				auto* pass = [MTLRenderPassDescriptor renderPassDescriptor];
				pass.colorAttachments[0].texture = m_target;
				pass.colorAttachments[0].loadAction = MTLLoadActionClear;
				pass.colorAttachments[0].storeAction = MTLStoreActionStore;
				pass.colorAttachments[0].clearColor = MTLClearColorMake(0, 0, 0, 1);
				if (!m_cmd)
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
				++m_pending;
				if (pixels)
				{
					finish();
					const auto* src = static_cast<const uint8_t*>(m_readback.contents);
					pixels->assign(src, src + Width * Height * 4);
				}
				else if (m_pending == m_batch)
					commit();
			}
		}

		void finish()
		{
			commit();
			if (!m_last)
				return;
			[m_last waitUntilCompleted];
			if (m_last.status != MTLCommandBufferStatusCompleted)
				throw std::runtime_error("Metal frame failed");
			m_last = nil;
		}

		void resetSubmissionStats() { m_before = m_gui.frameStats(); }
		void reportSubmissions() const
		{
			const auto stats = m_gui.frameStats();
			std::printf("batch %u commands %llu shared passes %llu slot waits %llu slot wait time %.2f us\n", m_batch,
				static_cast<unsigned long long>(stats.acquisitions - m_before.acquisitions),
				static_cast<unsigned long long>(stats.sharedPasses - m_before.sharedPasses),
				static_cast<unsigned long long>(stats.waits - m_before.waits),
				static_cast<double>(stats.waitNanoseconds - m_before.waitNanoseconds) / 1000.0);
			reportMemory("drained", m_gui.textureMemoryStats());
		}

	private:
		void commit()
		{
			if (!m_cmd)
				return;
			[m_cmd commit];
			m_last = m_cmd;
			m_cmd = nil;
			m_pending = 0;
		}

		id<MTLCommandQueue> m_queue;
		id<MTLTexture> m_target;
		id<MTLBuffer> m_readback;
		id<MTLCommandBuffer> m_cmd;
		id<MTLRenderCommandEncoder> m_encoder;
		id<MTLCommandBuffer> m_last;
		unsigned m_batch;
		unsigned m_pending = 0;
		gui::metal_platform::RenderDeviceMetal::FrameStats m_before;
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

	void checkBatches(id<MTLDevice> gpu)
	{
		using atlas_bench::require;
		constexpr unsigned batch = 2;
		Host host(gpu, batch);
		auto& device = host.device();
		atlas_bench::Atlas page(device, gui::Texture::PF_A8, 13);
		region_test::Bytes pixels;
		for (unsigned i = 0; i < 13; ++i)
		{
			host.begin();
			page.patch(i, i, 1, 1, 41);
			atlas_bench::drawPage(device, *page.texture, false, page.side);
			atlas_bench::drawPage(device, *page.texture, true, page.side);
			host.end(i == 12 ? &pixels : nullptr);
		}
		region_test::verify(pixels, page.pixels, page.pixels, page.side, page.bpp);
		const auto stats = device.frameStats();
		require(stats.acquisitions == 7 && stats.sharedPasses == 6, "Readback must submit the incomplete batch");
		require(device.textureUpdateStats().fullUpdates <= 1 + batch * FramesInFlight,
			"Repeated passes keep replacing the atlas");
		host.begin();
		atlas_bench::drawPage(device, *page.texture, true, page.side);
		host.end(nullptr);
		host.finish();
		require(device.frameStats().acquisitions == 8, "The final drain lost a pass");
	}

	// Keep all logical pages alive while editing one pair per command.
	// Draining between pairs makes the retained copies independent of GPU speed.
	void benchmarkMemory(Host& host, unsigned batch, bool keep)
	{
		using atlas_bench::require;
		using gui::Texture;
		auto& device = host.device();
		std::vector<atlas_bench::Atlas> pages;
		constexpr unsigned pairs = 16;
		for (unsigned i = 0; i < pairs; ++i)
		{
			pages.emplace_back(device, Texture::PF_A8);
			pages.emplace_back(device, Texture::PF_RGBA8888);
		}
		const auto initial = device.textureMemoryStats();
		reportMemory("initial", initial);
		host.resetSubmissionStats();
		for (size_t i = 0; i < pages.size(); i += 2)
		{
			@autoreleasepool
			{
				for (unsigned pass = 0; pass < batch; ++pass)
				{
					host.begin();
					for (unsigned j = 0; j < 2; ++j)
					{
						auto& page = pages[i + j];
						page.patch(pass * 16, 0, 16, 16, static_cast<uint8_t>(i + pass));
						atlas_bench::drawPage(device, *page.texture, j != 0);
					}
					host.end(nullptr);
				}
				host.finish();
			}
		}
		host.reportSubmissions();
		const auto drained = device.textureMemoryStats();
		const auto retained = keep ? pairs : FramesInFlight + 1;
		require(drained.spareVersions == 2 * retained * (batch - 1), "Unexpected spare count after cycling through pages");
		require(drained.liveBytes == initial.liveBytes + drained.spareBytes, "Unaccounted texture storage after drain");
		device.trimTextureSpares();
		const auto trimmed = device.textureMemoryStats();
		reportMemory("trimmed", trimmed);
		require(trimmed.liveBytes == initial.liveBytes && !trimmed.spareBytes, "Trimming must retain just the current images");
		pages.clear();
		require(!device.textureMemoryStats().liveBytes, "A texture outlived its final owner");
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
			const bool keep = argc > 1 && std::string_view(argv[1]) == "--keep-spares";
			if (keep)
			{
				--argc;
				++argv;
			}
			const auto batch = region_test::batchSize(argc, argv, argc == 1 ? 1u : 2u);
			Host host(gpu, batch);
			if (keep)
				host.device().setTextureSpareIdleLimit(0);
			if (argc == 2 && std::string_view(argv[1]) == "--bench-memory")
			{
				benchmarkMemory(host, batch, keep);
				return 0;
			}
			if (argc == 1)
			{
				checkNativeUpload(host);
				checkBatches(gpu);
			}
			return region_test::run(host, argc, argv);
		}
		catch (const std::exception& e)
		{
			std::fprintf(stderr, "metal_upload_test: %s\n", e.what());
			return 1;
		}
	}
}
