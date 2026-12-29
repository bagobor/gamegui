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

	// The hidden window can throttle glFlush on macOS. Keep the original
	// workload and offer an offscreen target to isolate that wait.
	struct Offscreen
	{
		GLuint framebuffer = 0;
		GLuint color = 0;

		void create()
		{
			const auto gen = reinterpret_cast<PFNGLGENFRAMEBUFFERSPROC>(glfwGetProcAddress("glGenFramebuffers"));
			const auto bind = reinterpret_cast<PFNGLBINDFRAMEBUFFERPROC>(glfwGetProcAddress("glBindFramebuffer"));
			const auto attach = reinterpret_cast<PFNGLFRAMEBUFFERTEXTURE2DPROC>(glfwGetProcAddress("glFramebufferTexture2D"));
			const auto status = reinterpret_cast<PFNGLCHECKFRAMEBUFFERSTATUSPROC>(glfwGetProcAddress("glCheckFramebufferStatus"));
			if (!gen || !bind || !attach || !status)
				throw std::runtime_error("OpenGL framebuffer entry points unavailable");
			gen(1, &framebuffer);
			bind(GL_FRAMEBUFFER, framebuffer);
			glGenTextures(1, &color);
			glBindTexture(GL_TEXTURE_2D, color);
			glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, Width, Height, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
			attach(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, color, 0);
			glBindTexture(GL_TEXTURE_2D, 0);
			if (status(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE)
				throw std::runtime_error("Offscreen framebuffer incomplete");
		}

		~Offscreen()
		{
			if (framebuffer)
			{
				if (const auto remove = reinterpret_cast<PFNGLDELETEFRAMEBUFFERSPROC>(glfwGetProcAddress("glDeleteFramebuffers")))
					remove(1, &framebuffer);
				glDeleteTextures(1, &color);
			}
		}
	};

	struct Host
	{
		gui::ogl_platform::RenderDeviceGL gl{ nullptr, 1024, getProc };
		unsigned batch = 8;
		unsigned pending = 0;
		unsigned flushes = 0;
		double flushUs = 0;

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
			if (pixels)
			{
				// A synchronous read already covers the preceding commands.
				constexpr size_t stride = Width * 4;
				pixels->resize(stride * Height);
				glReadPixels(0, 0, Width, Height, GL_RGBA, GL_UNSIGNED_BYTE, pixels->data());
				pending = 0;
				for (size_t y = 0; y < Height / 2; ++y)
				{
					auto* row = pixels->data() + y * stride;
					std::swap_ranges(row, row + stride, pixels->data() + (Height - y - 1) * stride);
				}
			}
			else if (++pending == batch)
			{
				const auto start = atlas_bench::Clock::now();
				glFlush();
				flushUs += atlas_bench::elapsed(start);
				++flushes;
				pending = 0;
			}
			if (glGetError() != GL_NO_ERROR)
				throw std::runtime_error("OpenGL frame failed");
		}
		void finish()
		{
			glFinish();
			pending = 0;
		}
		void resetSubmissionStats()
		{
			flushes = 0;
			flushUs = 0;
		}
		void reportSubmissions() const
		{
			std::printf("batch %u explicit flushes %u flush time %.2f us\n", batch, flushes, flushUs);
		}
	};

	void checkFlushBoundaries(Host& host)
	{
		using atlas_bench::require;
		host.finish();
		host.resetSubmissionStats();
		atlas_bench::Atlas page(host.gl, gui::Texture::PF_RGBA8888, 8);
		for (unsigned i = 0; i < 2 * host.batch + 1; ++i)
		{
			host.begin();
			atlas_bench::drawPage(host.gl, *page.texture, false, page.side);
			host.end(nullptr);
		}
		require(host.flushes == 2 && host.pending == 1, "Expected two flushes and an incomplete batch");
		host.finish();
		require(!host.pending && host.flushes == 2, "A final drain must reset the batch without an extra flush");

		Bytes result;
		for (unsigned i = 0; i < host.batch; ++i)
		{
			host.begin();
			page.patch(i % 8, i / 8, 1, 1, 13);
			atlas_bench::drawPage(host.gl, *page.texture, false, page.side);
			atlas_bench::drawPage(host.gl, *page.texture, true, page.side);
			host.end(i + 1 == host.batch ? &result : nullptr);
		}
		require(host.flushes == 2 && !host.pending, "Readback must consume the batch without glFlush");
		region_test::verify(result, page.pixels, page.pixels, page.side, page.bpp);
	}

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

	void checkRotation(Host& host)
	{
		using atlas_bench::require;
		atlas_bench::Atlas atlas(host.gl, gui::Texture::PF_A8, 13);
		auto& texture = static_cast<gui::ogl_platform::TextureOGL&>(*atlas.texture);
		const auto first = texture.m_gl_handler;
		host.begin();
		atlas_bench::drawPage(host.gl, texture, false, atlas.side);
		const auto old = atlas.pixels;
		atlas.patch(1, 2, 2, 2, 23);
		const auto second = texture.m_gl_handler;
		require(first != second, "Updated the last sampled GL texture in place");
		atlas.patch(8, 9, 2, 2, 90);
		require(texture.m_gl_handler == second, "An unsampled texture must not rotate");
		atlas_bench::drawPage(host.gl, texture, true, atlas.side);
		Bytes output;
		host.end(&output);
		region_test::verify(output, old, atlas.pixels, atlas.side, atlas.bpp);
		atlas.patch(6, 5, 1, 1, 21);
		require(texture.m_gl_handler == first, "An edited GL page needs only two names");
		// A replacement invalidates the previous spare, including its layout.
		std::fill(atlas.pixels.begin(), atlas.pixels.end(), 107);
		texture.update(atlas.pixels.data(), atlas.pixels.size(), atlas.side, atlas.side, atlas.format);
		host.begin();
		atlas_bench::drawPage(host.gl, texture, false, atlas.side);
		const auto replaced = atlas.pixels;
		atlas.patch(1, 1, 3, 2, 41);
		atlas_bench::drawPage(host.gl, texture, true, atlas.side);
		host.end(&output);
		region_test::verify(output, replaced, atlas.pixels, atlas.side, atlas.bpp);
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
		Offscreen target;
		if (argc > 1 && std::strcmp(argv[1], "--offscreen") == 0)
		{
			target.create();
			--argc;
			++argv;
		}
		host.batch = region_test::batchSize(argc, argv, host.batch);
		result = region_test::run(host, argc, argv);
		if (result == 0 && argc == 1)
		{
			checkFlushBoundaries(host);
			checkRotation(host);
			checkUnpackState(host);
		}
	}
	catch (const std::exception& e)
	{
		std::fprintf(stderr, "opengl_upload_test: %s\n", e.what());
		result = 1;
	}
	glfwTerminate();
	return result;
}
