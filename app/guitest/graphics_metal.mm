// Metal for the sample: a CAMetalLayer on the GLFW window. Built with ARC.

#include "graphics.h"

#include <guiplatform/renderer_metal.h>

#import <Cocoa/Cocoa.h>
#import <Metal/Metal.h>
#import <QuartzCore/CAMetalLayer.h>

#define GLFW_INCLUDE_NONE
#include <GLFW/glfw3.h>
#define GLFW_EXPOSE_NATIVE_COCOA
#include <GLFW/glfw3native.h>

#include <cstdio>
#include <cstring>

extern "C" void* objc_autoreleasePoolPush(void);
extern "C" void objc_autoreleasePoolPop(void* pool);

namespace
{
	class GraphicsMetal : public Graphics {
	public:
		~GraphicsMetal()
		{
			// The application destroys its render device first; wait for the
			// GPU before the queue and layer go.
			if (m_queue) {
				id<MTLCommandBuffer> cmd = [m_queue commandBuffer];
				[cmd commit];
				[cmd waitUntilCompleted];
			}
		}

		void windowHints() override
		{
			glfwWindowHint(GLFW_CLIENT_API, GLFW_NO_API);
		}

		bool init(GLFWwindow* window) override
		{
			m_window = window;
			m_device = MTLCreateSystemDefaultDevice();
			if (!m_device) {
				fprintf(stderr, "No Metal device.\n");
				return false;
			}
			m_queue = [m_device newCommandQueue];

			NSWindow* nswindow = glfwGetCocoaWindow(window);
			m_layer = [CAMetalLayer layer];
			m_layer.device = m_device;
			m_layer.pixelFormat = MTLPixelFormatBGRA8Unorm;
			// Screenshots copy the drawable, so it cannot be framebuffer only.
			m_layer.framebufferOnly = NO;
			m_layer.displaySyncEnabled = m_vsync ? YES : NO;
			m_layer.contentsScale = nswindow.backingScaleFactor;
			nswindow.contentView.layer = m_layer;
			nswindow.contentView.wantsLayer = YES;

			printf("Metal, %s\n", m_device.name.UTF8String);
			return true;
		}

		gui::RenderDevicePtr createRenderDevice(gui::filesystem_ptr fs) override
		{
			auto device = std::make_shared<gui::metal_platform::RenderDeviceMetal>(
				fs, (__bridge void*)m_device, (unsigned long)m_layer.pixelFormat, 3);
			m_renderDevice = device;
			return device;
		}

		bool beginFrame(int fb_w, int fb_h) override
		{
			if (fb_w <= 0 || fb_h <= 0)
				return false;

			m_pool = objc_autoreleasePoolPush();

			NSWindow* nswindow = glfwGetCocoaWindow(m_window);
			m_layer.contentsScale = nswindow.backingScaleFactor;
			m_layer.drawableSize = CGSizeMake(fb_w, fb_h);

			m_drawable = [m_layer nextDrawable];
			if (!m_drawable) {
				objc_autoreleasePoolPop(m_pool);
				m_pool = nullptr;
				return false;
			}
			m_fb_w = (int)m_drawable.texture.width;
			m_fb_h = (int)m_drawable.texture.height;

			MTLRenderPassDescriptor* pass = [MTLRenderPassDescriptor renderPassDescriptor];
			pass.colorAttachments[0].texture = m_drawable.texture;
			pass.colorAttachments[0].loadAction = MTLLoadActionClear;
			pass.colorAttachments[0].storeAction = MTLStoreActionStore;
			pass.colorAttachments[0].clearColor = MTLClearColorMake(0.32, 0.33, 0.35, 1.0);

			m_cmd = [m_queue commandBuffer];
			m_encoder = [m_cmd renderCommandEncoderWithDescriptor:pass];

			if (auto device = m_renderDevice.lock())
			{
				device->beginFrame((__bridge void*)m_cmd, (__bridge void*)m_encoder);
				device->setGlassTarget((__bridge void*)m_drawable.texture);
			}
			return true;
		}

		bool endFrame(bool present, std::vector<unsigned char>* pixels) override
		{
			if (auto device = m_renderDevice.lock())
			{
				m_encoder = (__bridge id<MTLRenderCommandEncoder>)device->currentEncoder();
				device->endFrame();
			}
			[m_encoder endEncoding];

			id<MTLBuffer> readback = nil;
			const NSUInteger w = (NSUInteger)m_fb_w, h = (NSUInteger)m_fb_h;
			if (pixels) {
				readback = [m_device newBufferWithLength:w * h * 4 options:MTLResourceStorageModeShared];
				id<MTLBlitCommandEncoder> blit = [m_cmd blitCommandEncoder];
				[blit copyFromTexture:m_drawable.texture
					sourceSlice:0 sourceLevel:0
					sourceOrigin:MTLOriginMake(0, 0, 0)
					sourceSize:MTLSizeMake(w, h, 1)
					toBuffer:readback destinationOffset:0
					destinationBytesPerRow:w * 4 destinationBytesPerImage:w * h * 4];
				[blit endEncoding];
			}

			if (present)
				[m_cmd presentDrawable:m_drawable];
			if (m_gpuTiming) {
				std::shared_ptr<GpuTimeLog> log = m_gpuLog;
				const unsigned epoch = log->current();
				log->expect();
				[m_cmd addCompletedHandler:^(id<MTLCommandBuffer> cb) {
					const bool ok = cb.status == MTLCommandBufferStatusCompleted && cb.GPUEndTime > cb.GPUStartTime;
					log->arrived(epoch, ok, ok ? (cb.GPUEndTime - cb.GPUStartTime) * 1000.0 : 0.0);
				}];
			}
			[m_cmd commit];

			bool ok = true;
			if (pixels) {
				[m_cmd waitUntilCompleted];
				ok = m_cmd.status == MTLCommandBufferStatusCompleted;
				if (ok) {
					// The drawable is BGRA.
					const unsigned char* src = (const unsigned char*)readback.contents;
					pixels->resize(w * h * 4);
					unsigned char* dst = pixels->data();
					for (size_t i = 0; i < (size_t)w * h; ++i, src += 4, dst += 4) {
						dst[0] = src[2]; dst[1] = src[1]; dst[2] = src[0]; dst[3] = 255;
					}
				}
			}

			m_encoder = nil;
			m_cmd = nil;
			m_drawable = nil;
			if (m_pool) {
				objc_autoreleasePoolPop(m_pool);
				m_pool = nullptr;
			}
			return ok;
		}

	private:
		GLFWwindow* m_window = nullptr;
		id<MTLDevice> m_device;
		id<MTLCommandQueue> m_queue;
		CAMetalLayer* m_layer;
		std::weak_ptr<gui::metal_platform::RenderDeviceMetal> m_renderDevice;

		void* m_pool = nullptr;
		id<CAMetalDrawable> m_drawable;
		id<MTLCommandBuffer> m_cmd;
		id<MTLRenderCommandEncoder> m_encoder;
	};
}

std::unique_ptr<Graphics> createGraphicsMetal()
{
	return std::unique_ptr<Graphics>(new GraphicsMetal());
}
