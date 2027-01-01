#pragma once

#include <guilib/guilib.h>
#include <guilib/src/renderer.h>


typedef std::shared_ptr<struct gpu_program> gpu_program_ptr;
typedef std::shared_ptr<struct mesh> mesh_ptr;

namespace gui
{
	namespace ogl_platform
	{
		class RenderDeviceGL;

		class TextureOGL : public Texture {
		public:
			struct TexParams {
				unsigned    minFilter;
				unsigned    magFilter;
				unsigned    wrapS;
				unsigned    wrapT;
			};

			explicit TextureOGL(RenderDeviceGL& r);
			~TextureOGL();

			void update(const void* data, size_t size, unsigned int width, unsigned int height, Texture::PixelFormat format) override;
			void updateRegion(const void* data, size_t size, unsigned int width, unsigned int height, PixelFormat format,
				unsigned int x, unsigned int y, unsigned int regionWidth, unsigned int regionHeight) override;

			bool init(const void* data, size_t size, unsigned int width, unsigned int height, Texture::PixelFormat format);
			bool init(const std::string& filename);

			void bind(size_t slot);

			bool loadPNG(data_ptr data);

			// The current name can change on an atlas edit. Bind via bind().
			unsigned m_gl_handler;
			RenderDeviceGL& renderer;

		private:
			struct Spare;
			std::unique_ptr<Spare> m_spare;
			bool m_sampled = false;
		};

		class RenderDeviceGL : public RenderDevice
		{
		public:
			/// Looks an OpenGL function up by name in the current context;
			/// glfwGetProcAddress and SDL_GL_GetProcAddress both fit after a cast.
			typedef void* (*GetProcAddress)(const char* name);

			/// Needs a current OpenGL 3.3 (or newer) core profile context.
			/// get_proc is only used on Windows, where OpenGL functions newer
			/// than 1.1 have to be looked up; left null, WGL is asked directly.
			RenderDeviceGL(filesystem_ptr fs, unsigned int max_quads, GetProcAddress get_proc = nullptr);
			~RenderDeviceGL();

			TexturePtr createTexture(const void* data, size_t size, unsigned int width, unsigned int height, Texture::PixelFormat format) override;
			TexturePtr createTexture(const std::string& filename) override;

			void renderImmediate(const QuadInfo& q, Texture* texture, bool isAdditive) override;
			void render(const Batches& batches, const Quads& quads, size_t num_batches, Size scale) override;

			filesystem_ptr filesystem;
			gpu_program_ptr m_shader;
			mesh_ptr m_mesh;

			//for Immediate Drawing of sprites
			mesh_ptr m_small_mesh;

			// One vertex buffer per draw of the last render(), and what they
			// were filled from: drawn again as they are while the renderer's
			// frame version (frameDamage) stays the same.
			std::vector<mesh_ptr> m_drawMeshes;
			unsigned m_keptVersion = 0;
			float m_keptScaleX = 0.f, m_keptScaleY = 0.f, m_keptPixelScale = 0.f;
			size_t m_keptDraws = 0;

		private:
			std::unique_ptr<TextureOGL> m_glassSnapshot;
			TextureOGL* captureGlass(const BatchInfo& batch, Size scale);
		};
	}
}
