// The software render device for the sample. The GUI is drawn on the CPU into
// a pixel buffer; the window only shows that buffer, uploaded to a texture
// and drawn as one quad with fixed-function OpenGL, so any legacy or
// compatibility context will do and no shaders are involved. The device keeps
// the buffer from frame to frame and repaints only what changed
// (RenderDeviceSoftware::setKeepFrame); only those rects are uploaded.
// GAMEGUI_SOFTWARE_KEEP=0 clears and repaints the whole buffer every frame. A context older
// than OpenGL 2.0 (Windows' own 1.1 one, on a machine without a GPU driver)
// gets the buffer through glDrawPixels instead. Screenshots copy the buffer
// itself. Headless (init with no window) it only draws into the buffer:
// nothing is shown and no OpenGL is called.

#include "graphics.h"

#include <guiplatform/renderer_software.h>

#if defined(__APPLE__)
#	define GL_SILENCE_DEPRECATION
#endif
// Without GLFW_INCLUDE_NONE, GLFW includes the platform's OpenGL 1.x header.
#include <GLFW/glfw3.h>

#include <charconv>
#include <cstdio>
#include <cstdlib>
#include <cstring>

// BGRA uploads are the drivers' fast path; Windows' gl.h stops at 1.1.
#ifndef GL_BGRA
#	define GL_BGRA 0x80E1
#endif
#ifndef GL_UNSIGNED_INT_8_8_8_8_REV
#	define GL_UNSIGNED_INT_8_8_8_8_REV 0x8367
#endif
#ifndef GL_UNPACK_ROW_LENGTH
#	define GL_UNPACK_ROW_LENGTH 0x0CF2
#endif
#ifndef GL_CLAMP_TO_EDGE
#	define GL_CLAMP_TO_EDGE 0x812F
#endif

namespace
{
	using gui::software_platform::RenderDeviceSoftware;

	class GraphicsSoftware : public Graphics {
	public:
		void windowHints() override
		{
			// Any context with fixed-function texturing: the default (legacy or
			// compatibility profile) one does.
			glfwWindowHint(GLFW_CLIENT_API, GLFW_OPENGL_API);
		}

		bool init(GLFWwindow* window) override
		{
			m_window = window;
			if (!window) {
				printf("Software renderer, headless: no window, nothing shown\n");
				return true;
			}
			glfwMakeContextCurrent(window);
			glfwSwapInterval(m_vsync ? 1 : 0);
			const char* version = (const char*)glGetString(GL_VERSION);
			printf("Software renderer, shown with OpenGL %s\n", version ? version : "?");
			// Textures of any size and BGRA uploads need OpenGL 2.0.
			int major = 0, minor = 0;
			if (version)
				sscanf(version, "%d.%d", &major, &minor);
			m_useTexture = major >= 2;
			const char* extensions = (const char*)glGetString(GL_EXTENSIONS);
			m_bgra = m_useTexture || major > 1 || minor >= 2
				|| (extensions && strstr(extensions, "GL_EXT_bgra"));
			if (m_useTexture)
				glGenTextures(1, &m_texture);
			return true;
		}

		~GraphicsSoftware() override
		{
			if (m_texture && m_window) {
				glfwMakeContextCurrent(m_window);
				glDeleteTextures(1, &m_texture);
			}
		}

		gui::RenderDevicePtr createRenderDevice(gui::filesystem_ptr fs) override
		{
			auto device = std::make_shared<RenderDeviceSoftware>(fs);
			// GAMEGUI_SOFTWARE_THREADS=1 rasterises on the main thread only.
			if (const char* threads = getenv("GAMEGUI_SOFTWARE_THREADS"))
			{
				const char* end = threads + std::strlen(threads);
				unsigned int count = 0;
				const auto parsed = std::from_chars(threads, end, count);
				if (parsed.ec == std::errc{} && parsed.ptr == end)
					device->setThreadCount(count);
				else
					std::fprintf(stderr, "Ignoring invalid GAMEGUI_SOFTWARE_THREADS value: %s\n", threads);
			}
			// GAMEGUI_SOFTWARE_SOLID=0 samples every pixel (the same pixels, slower).
			if (const char* solid = getenv("GAMEGUI_SOFTWARE_SOLID"))
				device->setSolidFills(atoi(solid) != 0);
			const char* keep = getenv("GAMEGUI_SOFTWARE_KEEP");
			m_keep = !keep || atoi(keep) != 0;
			// The other APIs clear to (0.32, 0.33, 0.35) in floats.
			device->setKeepFrame(m_keep, 82, 84, 89, 255);
			printf("Software renderer: %u thread(s), %s\n", device->threadCount(),
				m_keep ? "repaints what changed" : "repaints every frame whole");
			m_renderDevice = device;
			return device;
		}

		bool beginFrame(int fb_w, int fb_h) override
		{
			if (fb_w <= 0 || fb_h <= 0)
				return false;
			m_fb_w = fb_w;
			m_fb_h = fb_h;
			m_frame.resize((size_t)fb_w * fb_h * 4);

			m_target.pixels = m_frame.data();
			m_target.width = (unsigned)fb_w;
			m_target.height = (unsigned)fb_h;
			m_target.stride = (size_t)fb_w * 4;
			m_target.order = RenderDeviceSoftware::BGRA;
			// A kept frame is cleared by the device, where it repaints.
			if (!m_keep)
				RenderDeviceSoftware::clear(m_target, 82, 84, 89, 255);

			if (auto device = m_renderDevice.lock())
				device->beginFrame(m_target);
			return true;
		}

		double repaintedShare() const override
		{
			return m_paintedFrames ? m_painted / (double)m_paintedFrames : -1.0;
		}
		void restartRepaintCount() override
		{
			m_painted = 0.0;
			m_paintedFrames = 0;
		}

		bool endFrame(bool present, std::vector<unsigned char>* pixels) override
		{
			if (auto device = m_renderDevice.lock()) {
				device->endFrame();
				size_t area = 0;
				for (const RenderDeviceSoftware::PixelRect& r : device->dirtyRects())
					area += (size_t)r.width * r.height;
				if (m_fb_w > 0 && m_fb_h > 0) {
					m_painted += (double)area / ((double)m_fb_w * m_fb_h);
					++m_paintedFrames;
				}
			}

			if (pixels) {
				// The buffer is BGRA; screenshots take RGBA.
				pixels->resize(m_frame.size());
				const unsigned char* src = m_frame.data();
				unsigned char* dst = pixels->data();
				for (size_t i = 0; i < m_frame.size(); i += 4) {
					dst[i] = src[i + 2]; dst[i + 1] = src[i + 1]; dst[i + 2] = src[i]; dst[i + 3] = src[i + 3];
				}
			}

			if (present && m_window)
				show();
			return true;
		}

	private:
		// Uploads the buffer to a texture of its size and draws it over
		// the window.
		void show()
		{
			glViewport(0, 0, m_fb_w, m_fb_h);
			if (!m_useTexture) {
				drawPixels();
				glfwSwapBuffers(m_window);
				return;
			}
			glBindTexture(GL_TEXTURE_2D, m_texture);
			glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
			if (m_texW != m_fb_w || m_texH != m_fb_h) {
				glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
				glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
				glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
				glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
				glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, m_fb_w, m_fb_h, 0,
					GL_BGRA, GL_UNSIGNED_INT_8_8_8_8_REV, m_frame.data());
				m_texW = m_fb_w;
				m_texH = m_fb_h;
			} else if (auto device = m_renderDevice.lock()) {
				// only the pixels the frame changed
				glPixelStorei(GL_UNPACK_ROW_LENGTH, m_fb_w);
				for (const RenderDeviceSoftware::PixelRect& r : device->dirtyRects())
					glTexSubImage2D(GL_TEXTURE_2D, 0, (GLint)r.x, (GLint)r.y, (GLsizei)r.width, (GLsizei)r.height,
						GL_BGRA, GL_UNSIGNED_INT_8_8_8_8_REV, m_frame.data() + ((size_t)r.y * m_fb_w + r.x) * 4);
				glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
			}

			// Rows are top first, so texture row 0 goes at the top.
			glEnable(GL_TEXTURE_2D);
			glBegin(GL_TRIANGLE_STRIP);
			glTexCoord2f(0.f, 1.f); glVertex2f(-1.f, -1.f);
			glTexCoord2f(1.f, 1.f); glVertex2f(1.f, -1.f);
			glTexCoord2f(0.f, 0.f); glVertex2f(-1.f, 1.f);
			glTexCoord2f(1.f, 0.f); glVertex2f(1.f, 1.f);
			glEnd();
			glDisable(GL_TEXTURE_2D);
			glfwSwapBuffers(m_window);
		}

		// OpenGL 1.1: the rows go up from the bottom, so draw them flipped
		// from the top-left corner.
		void drawPixels()
		{
			glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
			glRasterPos2f(-1.f, 1.f);
			glPixelZoom(1.f, -1.f);
			if (m_bgra) {
				glDrawPixels(m_fb_w, m_fb_h, GL_BGRA, GL_UNSIGNED_BYTE, m_frame.data());
			} else {
				m_rgba.resize(m_frame.size());
				for (size_t i = 0; i < m_frame.size(); i += 4) {
					m_rgba[i] = m_frame[i + 2]; m_rgba[i + 1] = m_frame[i + 1];
					m_rgba[i + 2] = m_frame[i]; m_rgba[i + 3] = m_frame[i + 3];
				}
				glDrawPixels(m_fb_w, m_fb_h, GL_RGBA, GL_UNSIGNED_BYTE, m_rgba.data());
			}
			glPixelZoom(1.f, 1.f);
		}

		GLFWwindow* m_window = nullptr;
		bool m_useTexture = true;
		bool m_bgra = true;
		std::vector<unsigned char> m_rgba;
		GLuint m_texture = 0;
		int m_texW = 0, m_texH = 0;
		std::weak_ptr<RenderDeviceSoftware> m_renderDevice;
		bool m_keep = true;
		double m_painted = 0.0;
		size_t m_paintedFrames = 0;
		std::vector<unsigned char> m_frame;
		RenderDeviceSoftware::Target m_target;
	};
}

std::unique_ptr<Graphics> createGraphicsSoftware()
{
	return std::unique_ptr<Graphics>(new GraphicsSoftware());
}
