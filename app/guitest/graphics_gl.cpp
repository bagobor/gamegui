#include "graphics.h"

#include <guiplatform/renderer_ogl.h>
// The renderer's header picks the right OpenGL header for the platform.
#include <guiplatform/src/opengl.h>

#define GLFW_INCLUDE_NONE
#include <GLFW/glfw3.h>

#include <cstdio>
#include <cstring>

#ifndef GL_TIME_ELAPSED
#	define GL_TIME_ELAPSED 0x88BF
#endif

namespace
{
#if defined(_WIN32)
#	define GAMEGUI_GL_CALL __stdcall
#else
#	define GAMEGUI_GL_CALL
#endif
	// Timer queries (core since 3.3), loaded here so that the renderer's own
	// function list stays as it is.
	struct TimerQueries
	{
		void (GAMEGUI_GL_CALL* genQueries)(GLsizei, GLuint*) = nullptr;
		void (GAMEGUI_GL_CALL* deleteQueries)(GLsizei, const GLuint*) = nullptr;
		void (GAMEGUI_GL_CALL* beginQuery)(GLenum, GLuint) = nullptr;
		void (GAMEGUI_GL_CALL* endQuery)(GLenum) = nullptr;
		void (GAMEGUI_GL_CALL* getQueryObjectui64v)(GLuint, GLenum, uint64_t*) = nullptr;

		bool load()
		{
			genQueries = (decltype(genQueries))glfwGetProcAddress("glGenQueries");
			deleteQueries = (decltype(deleteQueries))glfwGetProcAddress("glDeleteQueries");
			beginQuery = (decltype(beginQuery))glfwGetProcAddress("glBeginQuery");
			endQuery = (decltype(endQuery))glfwGetProcAddress("glEndQuery");
			getQueryObjectui64v = (decltype(getQueryObjectui64v))glfwGetProcAddress("glGetQueryObjectui64v");
			return genQueries && deleteQueries && beginQuery && endQuery && getQueryObjectui64v;
		}
	};
	const int kTimers = 4;	// frames a result may lag behind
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
			glfwSwapInterval(m_vsync ? 1 : 0);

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

		~GraphicsGL() override
		{
			if (m_timersMade) {
				glfwMakeContextCurrent(m_window);
				m_gl.deleteQueries(kTimers, m_timers);
			}
		}

		bool beginFrame(int fb_w, int fb_h) override
		{
			m_fb_w = fb_w;
			m_fb_h = fb_h;

			if (m_gpuTiming && !m_timersTried) {
				// Tried once: a context without timer queries stays untimed.
				m_timersTried = true;
				if (m_gl.load()) {
					m_gl.genQueries(kTimers, m_timers);
					m_timersMade = true;
				}
			}
			if (m_gpuTiming && m_timersMade) {
				// The query this slot ran kTimers frames ago is done by now
				// or soon; reading it waits for it.
				readTimer(m_timer);
				m_timerEpoch[m_timer] = m_gpuLog->current();
				m_gl.beginQuery(GL_TIME_ELAPSED, m_timers[m_timer]);
				m_timing = true;
			}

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
			if (m_timing) {
				m_gl.endQuery(GL_TIME_ELAPSED);
				m_timerPending[m_timer] = true;
				m_timer = (m_timer + 1) % kTimers;
				m_timing = false;
			}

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

		void readTimer(int slot)
		{
			if (!m_timerPending[slot])
				return;
			uint64_t ns = 0;
			m_gl.getQueryObjectui64v(m_timers[slot], GL_QUERY_RESULT, &ns);
			m_gpuLog->add(m_timerEpoch[slot], (double)ns / 1e6);
			m_timerPending[slot] = false;
		}

		void finishGpuTiming() override
		{
			if (!m_timersMade)
				return;
			glfwMakeContextCurrent(m_window);
			for (int i = 0; i < kTimers; ++i)
				readTimer((m_timer + i) % kTimers);
		}

		GLFWwindow* m_window = nullptr;
		TimerQueries m_gl;
		GLuint m_timers[kTimers] = {};
		bool m_timerPending[kTimers] = {};
		unsigned m_timerEpoch[kTimers] = {};
		int m_timer = 0;
		bool m_timersTried = false;
		bool m_timersMade = false;
		bool m_timing = false;
	};
}

std::unique_ptr<Graphics> createGraphicsGL()
{
	return std::unique_ptr<Graphics>(new GraphicsGL());
}
