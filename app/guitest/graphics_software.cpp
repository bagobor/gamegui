// The software render device for the sample. The GUI is drawn on the CPU into
// a pixel buffer; the window only shows that buffer, with OpenGL 1.1's
// glDrawPixels, so any OpenGL context will do and no shaders are involved.
// Screenshots copy the buffer itself.

#include "graphics.h"

#include <guiplatform/renderer_software.h>

#if defined(__APPLE__)
#	define GL_SILENCE_DEPRECATION
#endif
// Without GLFW_INCLUDE_NONE, GLFW includes the platform's OpenGL 1.x header.
#include <GLFW/glfw3.h>

#include <cstdio>

namespace
{
	using gui::software_platform::RenderDeviceSoftware;

	class GraphicsSoftware : public Graphics {
	public:
		void windowHints() override
		{
			// Any context that has glDrawPixels: the default (legacy or
			// compatibility profile) one does.
			glfwWindowHint(GLFW_CLIENT_API, GLFW_OPENGL_API);
		}

		bool init(GLFWwindow* window) override
		{
			m_window = window;
			glfwMakeContextCurrent(window);
			glfwSwapInterval(1);
			printf("Software renderer, shown with OpenGL %s\n", (const char*)glGetString(GL_VERSION));
			return true;
		}

		gui::RenderDevicePtr createRenderDevice(gui::filesystem_ptr fs) override
		{
			auto device = std::make_shared<RenderDeviceSoftware>(fs);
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
			m_target.order = RenderDeviceSoftware::RGBA;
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

			if (pixels)
				*pixels = m_frame;

			if (present) {
				// Rows are top first: start at the top left and draw downwards.
				glViewport(0, 0, m_fb_w, m_fb_h);
				glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
				glRasterPos2f(-1.f, 1.f);
				glPixelZoom(1.f, -1.f);
				glDrawPixels(m_fb_w, m_fb_h, GL_RGBA, GL_UNSIGNED_BYTE, m_frame.data());
				glfwSwapBuffers(m_window);
			}
			return true;
		}

	private:
		GLFWwindow* m_window = nullptr;
		std::weak_ptr<RenderDeviceSoftware> m_renderDevice;
		std::vector<unsigned char> m_frame;
		RenderDeviceSoftware::Target m_target;
	};
}

std::unique_ptr<Graphics> createGraphicsSoftware()
{
	return std::unique_ptr<Graphics>(new GraphicsSoftware());
}
