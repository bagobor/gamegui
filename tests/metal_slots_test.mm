// Keep one command uncommitted to control exactly which frame slots are busy.
#include <guiplatform/renderer_metal.h>
#include "region_upload_test.h"

#import <Metal/Metal.h>

namespace
{
	using gui::metal_platform::RenderDeviceMetal;
	using region_test::Atlas;
	using region_test::Bytes;
	using region_test::Height;
	using region_test::Width;
	using region_test::require;

	constexpr unsigned Side = 8;
	constexpr MTLPixelFormat Format = MTLPixelFormatRGBA8Unorm;

	struct Command
	{
		id<MTLCommandBuffer> buffer;
		id<MTLTexture> target;

		explicit Command(id<MTLCommandQueue> queue)
			: buffer([queue commandBuffer])
		{
			auto* desc = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:Format width:Width height:Height mipmapped:NO];
			desc.storageMode = MTLStorageModePrivate;
			desc.usage = MTLTextureUsageRenderTarget;
			target = [queue.device newTextureWithDescriptor:desc];
			require(buffer && target, "Could not allocate Metal test resources");
		}

		~Command()
		{
			// Release any acquired slot even when an assertion fails before readback.
			if (buffer.status == MTLCommandBufferStatusNotEnqueued)
				[buffer commit];
			[buffer waitUntilCompleted];
		}

		id<MTLRenderCommandEncoder> beginPass(bool load)
		{
			auto* pass = [MTLRenderPassDescriptor renderPassDescriptor];
			pass.colorAttachments[0].texture = target;
			pass.colorAttachments[0].loadAction = load ? MTLLoadActionLoad : MTLLoadActionClear;
			pass.colorAttachments[0].storeAction = MTLStoreActionStore;
			pass.colorAttachments[0].clearColor = MTLClearColorMake(0, 0, 0, 1);
			id<MTLRenderCommandEncoder> encoder = [buffer renderCommandEncoderWithDescriptor:pass];
			require(encoder != nil, "Could not open a Metal render pass");
			return encoder;
		}

		bool draw(RenderDeviceMetal& device, const Atlas& page, bool right, bool load = false)
		{
			auto encoder = beginPass(load);
			const bool acquired = device.tryBeginFrame((__bridge void*)buffer, (__bridge void*)encoder);
			if (acquired)
			{
				region_test::drawPage(device, *page.texture, right, Side);
				device.endFrame();
			}
			[encoder endEncoding];
			return acquired;
		}

		void verify(const Bytes& left, const Bytes& right)
		{
			id<MTLBuffer> pixels = [target.device newBufferWithLength:Width * Height * 4 options:MTLResourceStorageModeShared];
			require(pixels != nil, "Could not allocate Metal readback buffer");
			id<MTLBlitCommandEncoder> copy = [buffer blitCommandEncoder];
			[copy copyFromTexture:target
							 sourceSlice:0
							 sourceLevel:0
							sourceOrigin:MTLOriginMake(0, 0, 0)
							  sourceSize:MTLSizeMake(Width, Height, 1)
								toBuffer:pixels
					   destinationOffset:0
				  destinationBytesPerRow:Width * 4
				destinationBytesPerImage:Width * Height * 4];
			[copy endEncoding];
			[buffer commit];
			[buffer waitUntilCompleted];
			require(buffer.status == MTLCommandBufferStatusCompleted, "Metal command failed");
			const auto* src = static_cast<const uint8_t*>(pixels.contents);
			region_test::verify(Bytes(src, src + pixels.length), left, right, Side, 1);
		}
	};

	void checkPasses(id<MTLDevice> gpu)
	{
		RenderDeviceMetal device(nullptr, (__bridge void*)gpu, Format, 1);
		require(device.isValid(), "Could not initialize Metal");
		device.setViewport({ 0, 0, Width, Height });
		Atlas page(device, gui::Texture::PF_A8, Side);
		const auto original = page.pixels;
		Command first([gpu newCommandQueue]);
		Command next([gpu newCommandQueue]);
		require(first.draw(device, page, false), "First command did not acquire its slot");
		// With the only slot held by an uncommitted command, waiting here
		// would deadlock. An ordinary empty pass must acquire nothing.
		auto empty = next.beginPass(false);
		device.beginFrame((__bridge void*)next.buffer, (__bridge void*)empty);
		device.render(gui::Batches(1), gui::Quads(), 1, gui::Size(1.f, 1.f));
		device.endFrame();
		[empty endEncoding];
		require(device.frameStats().acquisitions == 1, "Empty pass acquired a slot");
		require(!next.draw(device, page, true), "A second command exceeded the one-slot limit");
		require(!device.currentEncoder(), "Refused acquisition installed an encoder");
		page.patch(1, 2, 3, 4, 20);
		require(first.draw(device, page, true, true), "Another pass on the same command must share its slot");
		first.verify(original, page.pixels);
		require(next.draw(device, page, true), "Completed command did not return its slot");
		next.verify(Bytes(Side * Side, 0), page.pixels);
		const auto stats = device.frameStats();
		require(stats.acquisitions == 2 && stats.sharedPasses == 1 && stats.busy == 1 && !stats.waits,
			"Slot sharing and nonblocking refusal must not introduce a wait");
	}

	void checkOutOfOrder(id<MTLDevice> gpu)
	{
		RenderDeviceMetal device(nullptr, (__bridge void*)gpu, Format, 2);
		require(device.isValid(), "Could not initialize Metal");
		device.setViewport({ 0, 0, Width, Height });
		Atlas page(device, gui::Texture::PF_A8, Side);
		const Bytes blank(Side * Side, 0);
		const auto original = page.pixels;
		Command held([gpu newCommandQueue]);
		require(held.draw(device, page, false), "First command did not acquire a slot");
		id<MTLCommandQueue> queue = [gpu newCommandQueue];
		Command early(queue);
		require(early.draw(device, page, true), "Second command did not acquire a slot");
		early.verify(blank, original);

		// Only the second slot is free. A round-robin choice overwrites
		// the first command's left quad with the new right quad.
		page.patch(2, 1, 3, 4, 90);
		Command reuse(queue);
		require(reuse.draw(device, page, true), "Failed to reuse the completed slot");
		reuse.verify(blank, page.pixels);
		held.verify(original, blank);
	}
}

int main()
{
	@autoreleasepool
	{
		id<MTLDevice> gpu = MTLCreateSystemDefaultDevice();
		if (!gpu)
			return 77;
		try
		{
			checkPasses(gpu);
			checkOutOfOrder(gpu);
		}
		catch (const std::exception& e)
		{
			std::fprintf(stderr, "metal_slots_test: %s\n", e.what());
			return 1;
		}
	}
	return 0;
}
