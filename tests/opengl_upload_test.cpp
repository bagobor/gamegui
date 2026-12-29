// A hidden OpenGL 3.3 core window for the atlas checks and benchmarks.
#include "region_upload_test.h"
#include <guiplatform/renderer_ogl.h>
#include <guiplatform/src/opengl.h>

#define GLFW_INCLUDE_NONE
#include <GLFW/glfw3.h>

#include <algorithm>
#include <cstdio>
#include <stdexcept>

namespace
{
	using region_test::Bytes;
	using region_test::Height;
	using region_test::Width;

	void* getProc(const char* name)
	{
		return reinterpret_cast<void*>(glfwGetProcAddress(name));
	}

	struct Host
	{
		gui::ogl_platform::RenderDeviceGL gl{ nullptr, 1024, getProc };

		Host()
		{
			if (!gl.m_shader)
				throw std::runtime_error("OpenGL renderer initialization failed");
			gl.setViewport({ 0, 0, Width, Height });
			glViewport(0, 0, Width, Height);
			glDisable(GL_DITHER);
			glClearColor(0.f, 0.f, 0.f, 1.f);
			glPixelStorei(GL_PACK_ALIGNMENT, 1);
		}

		gui::RenderDevice& device() { return gl; }
		void begin()
		{
			glDepthMask(GL_TRUE);
			glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
		}
		void end(Bytes* pixels)
		{
			glFlush();
			if (pixels)
			{
				// OpenGL starts with the bottom row.
				constexpr size_t stride = Width * 4;
				pixels->resize(stride * Height);
				glReadPixels(0, 0, Width, Height, GL_RGBA, GL_UNSIGNED_BYTE, pixels->data());
				for (size_t y = 0; y < Height / 2; ++y)
				{
					auto* row = pixels->data() + y * stride;
					std::swap_ranges(row, row + stride, pixels->data() + (Height - y - 1) * stride);
				}
			}
			if (glGetError() != GL_NO_ERROR)
				throw std::runtime_error("OpenGL frame failed");
		}
		void finish() { glFinish(); }
	};

	void checkUnpackState(Host& host)
	{
		// CPU pointers must still work when the host uses offsets into a PBO.
		GLuint pbo = 0, other = 0;
		glGenBuffers(1, &pbo);
		glBindBuffer(GL_PIXEL_UNPACK_BUFFER, pbo);
		glGenTextures(1, &other);
		glActiveTexture(GL_TEXTURE1);
		glBindTexture(GL_TEXTURE_2D, other);
		glPixelStorei(GL_UNPACK_ALIGNMENT, 8);
		glPixelStorei(GL_UNPACK_ROW_LENGTH, 17);
		glPixelStorei(GL_UNPACK_SKIP_PIXELS, 3);
		glPixelStorei(GL_UNPACK_SKIP_ROWS, 2);
		glPixelStorei(GL_UNPACK_SWAP_BYTES, GL_TRUE);

		Bytes page(7 * 5, 30);
		auto texture = host.device().createTexture(page.data(), page.size(), 7, 5, gui::Texture::PF_A8);
		if (!texture)
			throw std::runtime_error("OpenGL A8 texture creation failed");
		page[7 + 2] = 120;
		page[14 + 4] = 250;
		texture->updateRegion(page.data(), page.size(), 7, 5, gui::Texture::PF_A8, 2, 1, 3, 2);
		const auto state = [](GLenum key) {
			GLint value = 0;
			glGetIntegerv(key, &value);
			return value;
		};
		if (state(GL_ACTIVE_TEXTURE) != GL_TEXTURE1 || state(GL_TEXTURE_BINDING_2D) != static_cast<GLint>(other) ||
			state(GL_PIXEL_UNPACK_BUFFER_BINDING) != static_cast<GLint>(pbo) || state(GL_UNPACK_ALIGNMENT) != 8 ||
			state(GL_UNPACK_ROW_LENGTH) != 17 || state(GL_UNPACK_SKIP_PIXELS) != 3 ||
			state(GL_UNPACK_SKIP_ROWS) != 2 || state(GL_UNPACK_SWAP_BYTES) != GL_TRUE)
			throw std::runtime_error("OpenGL upload changed host unpack state or bindings");

		glDeleteBuffers(1, &pbo);
		glDeleteTextures(1, &other);
		static_cast<gui::ogl_platform::TextureOGL&>(*texture).bind(0);
		Bytes actual(page.size());
		glGetTexImage(GL_TEXTURE_2D, 0, GL_RED, GL_UNSIGNED_BYTE, actual.data());
		if (glGetError() != GL_NO_ERROR || actual != page)
			throw std::runtime_error("OpenGL upload used the host's unpack settings");
	}
}

int main(int argc, char** argv)
{
	if (!glfwInit())
	{
		std::puts("No display available for GLFW");
		return 77;
	}
	glfwWindowHint(GLFW_VISIBLE, GLFW_FALSE);
	glfwWindowHint(GLFW_SCALE_FRAMEBUFFER, GLFW_FALSE);
	glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
	glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 3);
	glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
	glfwWindowHint(GLFW_OPENGL_FORWARD_COMPAT, GLFW_TRUE);
	GLFWwindow* window = glfwCreateWindow(Width, Height, "OpenGL atlas test", nullptr, nullptr);
	if (!window)
	{
		std::puts("No OpenGL 3.3 core context available");
		glfwTerminate();
		return 77;
	}
	glfwMakeContextCurrent(window);
	int result = 1;
	try
	{
		std::printf("OpenGL device: %s\n", reinterpret_cast<const char*>(glGetString(GL_RENDERER)));
		Host host;
		result = region_test::run(host, argc, argv);
		if (result == 0 && argc == 1)
			checkUnpackState(host);
	}
	catch (const std::exception& e)
	{
		std::fprintf(stderr, "opengl_upload_test: %s\n", e.what());
		result = 1;
	}
	glfwTerminate();
	return result;
}
