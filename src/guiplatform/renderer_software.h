#pragma once

// Software render device: draws the GUI on the CPU into a pixel buffer the
// application owns. It needs no graphics API, so it fits a headless server,
// a test, an embedded target or a frame the application shows its own way.
//
// Each frame the application clears its buffer (or leaves the last frame in
// it), hands it to beginFrame(), lets gui::System render, then calls
// endFrame() and shows or saves the pixels.
//
// Quads are rasterised the way the GPU devices draw them: pixel centres are
// sampled, edges follow the top-left fill rule on a 1/256 pixel grid,
// textures are sampled nearest-neighbour with clamped coordinates, and
// alpha and additive blending match the GPU blend equations. The sample's
// control gallery renders the same pixels as with OpenGL, Metal and Vulkan.
//
// Quads are queued until render() returns or an after-render callback runs,
// then drawn by bands of rows on worker threads (see setThreadCount()).
//
// With setKeepFrame() the device keeps the last frame instead: the
// application hands the same buffer, as the device left it, to every
// beginFrame() and render() repaints only where the renderer says the frame
// changed (RenderDevice::frameDamage()), giving the same pixels as a full
// redraw. dirtyRects() then says which pixels to show anew.
#include <vector>

#include <guilib/guilib.h>
#include <guilib/src/renderer.h>

#include <cstddef>
#include <cstdint>
#include <memory>

namespace gui
{
	namespace software_platform
	{
		class RenderDeviceSoftware : public RenderDevice
		{
		public:
			/// Byte order of a pixel in the target.
			enum PixelOrder
			{
				RGBA,	//!< r, g, b, a: what PNG writers and glDrawPixels(GL_RGBA) take
				BGRA,	//!< b, g, r, a: what Win32 DIBs, CoreGraphics and most swapchains take
			};

			/// A buffer of 8-bit, four-channel pixels, top row first.
			struct Target
			{
				uint8_t* pixels = nullptr;
				unsigned int width = 0;		//!< in pixels
				unsigned int height = 0;	//!< in pixels
				size_t stride = 0;			//!< bytes from one row to the next; 0 means width * 4
				PixelOrder order = RGBA;
			};

			explicit RenderDeviceSoftware(filesystem_ptr fs);
			~RenderDeviceSoftware();

			/// Draws into target until endFrame(). The viewport (in GUI units)
			/// is stretched over the whole target, so a target twice the
			/// viewport's size draws a HiDPI frame; set the renderer's pixel
			/// scale to match.
			void beginFrame(const Target& target);
			void endFrame();

			/// The target passed to beginFrame(), for after-render callbacks
			/// that draw their own content. Null pixels outside a frame.
			const Target& currentTarget() const;

			/// Threads that rasterise: the target is cut into bands of rows and
			/// each band is drawn by one thread, so the pixels are the same
			/// whatever the count. 0 (the default) uses one per CPU core, up to
			/// 8. Larger requests are capped at the greater of 8 and the CPU
			/// count. 1 draws on the calling thread alone. If worker creation
			/// fails, rendering uses one thread until setThreadCount is called.
			void setThreadCount(unsigned int count);
			unsigned int threadCount() const;

			/// A rectangle of pixels.
			struct PixelRect
			{
				unsigned int x = 0, y = 0, width = 0, height = 0;
			};

			/// Keeps what render() drew from one frame to the next and repaints
			/// only what changed, clearing it to the given colour (bytes in
			/// r, g, b, a order) first. The application must then hand the
			/// same buffer to beginFrame() each frame without clearing it, and
			/// not draw into it between frames: anything it changes there stays
			/// until the GUI next repaints it. A new buffer, size or pixel order
			/// is repainted whole, as is a frame after a texture or the viewport
			/// changed, or one with an after-render callback.
			void setKeepFrame(bool keep, uint8_t r = 0, uint8_t g = 0, uint8_t b = 0, uint8_t a = 255);
			bool keepFrame() const;

			/// The pixels this frame changed so far: what render() painted and
			/// what renderImmediate() drew since beginFrame(). They do not
			/// overlap, but for renderImmediate()'s. With keepFrame() off, or
			/// after a full repaint, the whole target. Empty when render() had
			/// nothing to paint: the target holds the last frame as it was.
			const std::vector<PixelRect>& dirtyRects() const;

			/// The device's shortcuts: triangles whose pixels all get one
			/// colour (the solid middles of distance field shapes and of
			/// stretched images) are filled without sampling their texture,
			/// distance field tiles past or before the edge are filled or
			/// skipped, pixels a later opaque rectangle covers are skipped,
			/// small distance field triangles (glyphs) met again replay
			/// their coverage from a cache, and on AArch64 the per-pixel
			/// loops take four pixels at a time. The pixels are the same either
			/// way: turning it off (it is on by default) is for checking
			/// that and timing the per-pixel path. Applies to quads rendered
			/// after the call.
			void setSolidFills(bool on);
			bool solidFills() const;

			/// Fills a target with one colour (bytes in r, g, b, a order;
			/// the target's own order is honoured).
			static void clear(const Target& target, uint8_t r, uint8_t g, uint8_t b, uint8_t a);

			TexturePtr createTexture(const void* data, size_t size, unsigned int width, unsigned int height, Texture::PixelFormat format) override;
			TexturePtr createTexture(const std::string& filename) override;

			bool supportsTiledQuads() const override { return true; }
			void renderImmediate(const QuadInfo& q, Texture* texture, bool isAdditive) override;
			void render(const Batches& batches, const Quads& quads, size_t num_batches, Size scale) override;

			struct Impl;
		private:
			filesystem_ptr m_filesystem;
			std::unique_ptr<Impl> m_impl;
		};
	}
}
