// The software render device for the sample. The GUI is drawn on the CPU into
// a pixel buffer; the window only shows that buffer, uploaded to a texture
// and drawn as one quad with fixed-function OpenGL, so any legacy or
// compatibility context will do and no shaders are involved. Screenshots
// copy the buffer itself.

#include "graphics.h"

#include <guiplatform/renderer_software.h>

#if defined(__APPLE__)
#	define GL_SILENCE_DEPRECATION
#endif
// Without GLFW_INCLUDE_NONE, GLFW includes the platform's OpenGL 1.x header.
#include <GLFW/glfw3.h>

#include <cstdio>
#include <cstdlib>

// BGRA uploads are the drivers' fast path; Windows' gl.h stops at 1.1.
#ifndef GL_BGRA
#	define GL_BGRA 0x80E1
#endif
#ifndef GL_UNSIGNED_INT_8_8_8_8_REV
#	define GL_UNSIGNED_INT_8_8_8_8_REV 0x8367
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
			glfwMakeContextCurrent(window);
			glfwSwapInterval(m_vsync ? 1 : 0);
			printf("Software renderer, shown with OpenGL %s\n", (const char*)glGetString(GL_VERSION));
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
				device->setThreadCount((unsigned)atoi(threads));
			printf("Software renderer: %u thread(s)\n", device->threadCount());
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
			// The other APIs clear to (0.32, 0.33, 0.35) in floats.
			RenderDeviceSoftware::clear(m_target, 82, 84, 89, 255);

			if (auto device = m_renderDevice.lock())
				device->beginFrame(m_target);
			return true;
		}

		bool endFrame(bool present, std::vector<unsigned char>* pixels) override
		{
			if (auto device = m_renderDevice.lock())
				device->endFrame();

			if (pixels) {
				// The buffer is BGRA; screenshots take RGBA.
				pixels->resize(m_frame.size());
				const unsigned char* src = m_frame.data();
				unsigned char* dst = pixels->data();
				for (size_t i = 0; i < m_frame.size(); i += 4) {
					dst[i] = src[i + 2]; dst[i + 1] = src[i + 1]; dst[i + 2] = src[i]; dst[i + 3] = src[i + 3];
				}
			}

			if (present)
				show();
			return true;
		}

	private:
		// Uploads the buffer to a texture of its size and draws it over
		// the window.
		void show()
		{
			glViewport(0, 0, m_fb_w, m_fb_h);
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
			} else {
				glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, m_fb_w, m_fb_h,
					GL_BGRA, GL_UNSIGNED_INT_8_8_8_8_REV, m_frame.data());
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

		GLFWwindow* m_window = nullptr;
		GLuint m_texture = 0;
		int m_texW = 0, m_texH = 0;
		std::weak_ptr<RenderDeviceSoftware> m_renderDevice;
		std::vector<unsigned char> m_frame;
		RenderDeviceSoftware::Target m_target;
	};
}

std::unique_ptr<Graphics> createGraphicsSoftware()
{
	return std::unique_ptr<Graphics>(new GraphicsSoftware());
}
