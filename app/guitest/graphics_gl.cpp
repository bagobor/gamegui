#include "graphics.h"

#include <guiplatform/renderer_ogl.h>
// The renderer's header picks the right OpenGL header for the platform.
#include <guiplatform/src/opengl.h>

#define GLFW_INCLUDE_NONE
#include <GLFW/glfw3.h>

#include <cstdio>
#include <cstring>

namespace
{
	class GraphicsGL : public Graphics {
	public:
		void windowHints() override
		{
			glfwWindowHint(GLFW_RED_BITS, 8);
			glfwWindowHint(GLFW_GREEN_BITS, 8);
			glfwWindowHint(GLFW_BLUE_BITS, 8);
			glfwWindowHint(GLFW_DEPTH_BITS, 16);

			// OpenGL 3.3 core profile. macOS only creates a core context when
			// it is also forward compatible.
			glfwWindowHint(GLFW_CLIENT_API, GLFW_OPENGL_API);
			glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
			glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 3);
			glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
			glfwWindowHint(GLFW_OPENGL_FORWARD_COMPAT, GLFW_TRUE);
		}

		bool init(GLFWwindow* window) override
		{
			m_window = window;
			glfwMakeContextCurrent(window);
			glfwSwapInterval(1);

			printf("OpenGL %s, GLSL %s\n%s\n",
				(const char*)glGetString(GL_VERSION),
				(const char*)glGetString(GL_SHADING_LANGUAGE_VERSION),
				(const char*)glGetString(GL_RENDERER));
			return true;
		}

		gui::RenderDevicePtr createRenderDevice(gui::filesystem_ptr fs) override
		{
			return std::make_shared<gui::ogl_platform::RenderDeviceGL>(fs, 1024, &getProc);
		}

		bool beginFrame(int fb_w, int fb_h) override
		{
			m_fb_w = fb_w;
			m_fb_h = fb_h;

			glDisable(GL_BLEND);
			glDisable(GL_CULL_FACE);
			glDisable(GL_DEPTH_TEST);

			glViewport(0, 0, fb_w, fb_h);

			glClearColor(0.32f, 0.33f, 0.35f, 1.0f);
			glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
			return true;
		}

		bool endFrame(bool present, std::vector<unsigned char>* pixels) override
		{
			bool ok = true;
			if (pixels)
				ok = readBack(*pixels);
			if (present)
				glfwSwapBuffers(m_window);
			return ok;
		}

	private:
		static void* getProc(const char* name)
		{
			return (void*)glfwGetProcAddress(name);
		}

		bool readBack(std::vector<unsigned char>& out)
		{
			const size_t w = (size_t)m_fb_w, h = (size_t)m_fb_h;
			if (!w || !h) return false;

			std::vector<unsigned char> pixels(w * h * 4);
			glPixelStorei(GL_PACK_ALIGNMENT, 1);
			glReadBuffer(GL_BACK);
			glReadPixels(0, 0, (GLsizei)w, (GLsizei)h, GL_RGBA, GL_UNSIGNED_BYTE, &pixels[0]);
			if (glGetError() != GL_NO_ERROR) return false;

			// OpenGL rows run bottom to top.
			out.resize(pixels.size());
			const size_t row = w * 4;
			for (size_t y = 0; y < h; ++y)
				memcpy(&out[y * row], &pixels[(h - 1 - y) * row], row);
			return true;
		}

		GLFWwindow* m_window = nullptr;
	};
}

std::unique_ptr<Graphics> createGraphicsGL()
{
	return std::unique_ptr<Graphics>(new GraphicsGL());
}
