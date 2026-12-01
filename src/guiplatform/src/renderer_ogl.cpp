#include "stdafx.h"

#include <guilib/guilib.h>

#include "../renderer_ogl.h"
#include "opengl.h"

#include "render_gl.h"
#include "../common/image_decode.h"
#include "../common/quad_vertices.h"


// GLSL 3.30 core: the oldest version every OpenGL 3.3 core context accepts,
// and the newest one macOS offers a shader language for alongside 4.1.
const char* vertex_shader_src =
"#version 330 core\n"
"\n"
"in vec2 a_position;\n"
"in vec2 a_texCoord;\n"
"in vec4 a_color;\n"
"in vec2 a_sdf;\n"
"uniform vec2 v_viewportSize;\n"
"out vec4 v_fragmentColor;\n"
"out vec2 v_texCoord;\n"
"flat out vec2 v_sdf;\n"

"void main()\n"
"{\n"
"    gl_Position = vec4(\n"
"		(2.0 * a_position.x / v_viewportSize.x) - 1.0,\n"
"		1.0 - (2.0 * a_position.y / v_viewportSize.y),\n"
"		0.5,\n"
"		1.0\n"
"	);\n"
"\n"
"	// colours arrive as packed ARGB words: the bytes read b, g, r, a\n"
"	v_fragmentColor = a_color.bgra;\n"
"	v_texCoord = a_texCoord;\n"
"	v_sdf = a_sdf;\n"
"}\n";


const char* fragment_shader_src =
"#version 330 core\n"
"\n"
"in vec4 v_fragmentColor;\n"
"in vec2 v_texCoord;\n"
"flat in vec2 v_sdf;\n"
"uniform sampler2D Texture0;\n"
"out vec4 color;\n"
"\n"
"// The texture's alpha at v_texCoord, filtered bilinearly by hand: textures\n"
"// are sampled nearest, which would make a scaled field blocky.\n"
"float fieldAt(vec2 uv)\n"
"{\n"
"	ivec2 size = textureSize(Texture0, 0);\n"
"	vec2 p = uv * vec2(size) - 0.5;\n"
"	vec2 f = fract(p);\n"
"	ivec2 i = ivec2(floor(p));\n"
"	ivec2 hi = size - 1;\n"
"	float a = texelFetch(Texture0, clamp(i, ivec2(0), hi), 0).a;\n"
"	float b = texelFetch(Texture0, clamp(i + ivec2(1, 0), ivec2(0), hi), 0).a;\n"
"	float c = texelFetch(Texture0, clamp(i + ivec2(0, 1), ivec2(0), hi), 0).a;\n"
"	float d = texelFetch(Texture0, clamp(i + ivec2(1, 1), ivec2(0), hi), 0).a;\n"
"	return mix(mix(a, b, f.x), mix(c, d, f.x), f.y);\n"
"}\n"
"\n"
"void main()\n"
"{\n"
"	if (v_sdf.x > 0.0)\n"
"	{\n"
"		// distance field: cover above the edge, fading over the softness\n"
"		float soft = max(v_sdf.y, 1e-5);\n"
"		float a = smoothstep(v_sdf.x - soft, v_sdf.x + soft, fieldAt(v_texCoord));\n"
"		color = vec4(v_fragmentColor.rgb, v_fragmentColor.a * a);\n"
"	}\n"
"	else\n"
"		color = v_fragmentColor * texture(Texture0, v_texCoord);\n"
"}\n";

namespace gui
{
	namespace ogl_platform
	{
		unsigned int bitsPerPixelForFormat(Texture::PixelFormat format)
		{
			switch (format) {
			case Texture::PF_RGB888:
			case Texture::PF_RGBA8888:
				return 32;
				
			case Texture::PF_RGB565:
			case Texture::PF_RGBA4444:
				return 16;

			case Texture::PF_PVRTC4:
				return 4;

			case Texture::PF_PVRTC2:
				return 2;
			}

			return (unsigned)-1;
		}

		TextureOGL::TextureOGL(RenderDeviceGL& r)
			: Texture(r),
			renderer(r),
			m_gl_handler(0)
		{
			GL_CHECK(glGenTextures(1, &m_gl_handler));
			GL_CHECK(glActiveTexture(GL_TEXTURE0));
			GL_CHECK(glBindTexture(GL_TEXTURE_2D, m_gl_handler));
			GL_CHECK(glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST));
			GL_CHECK(glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST));
			GL_CHECK(glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE));
			GL_CHECK(glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE));
		}

		TextureOGL::~TextureOGL() {
			GL_CHECK(glDeleteTextures(1, &m_gl_handler));
		}

		void TextureOGL::bind(size_t slot){
			GL_CHECK(glActiveTexture((GLenum)(GL_TEXTURE0 + slot)));
			GL_CHECK(glBindTexture(GL_TEXTURE_2D, m_gl_handler));
		}

		bool TextureOGL::init(const void* data, size_t size, unsigned int width, unsigned int height, Texture::PixelFormat format) {

			m_size.width = width;
			m_size.height = height;
			m_format = format;
			m_image_format = Texture::DF_RAW;

			unsigned int bitsPerPixel = 24;

			if (format != PF_RGB888) {
				bitsPerPixel = bitsPerPixelForFormat(format);
			}

			const unsigned int bytesPerRow = width * bitsPerPixel / 8;

			if (bytesPerRow % 8 == 0)
			{
				GL_CHECK(glPixelStorei(GL_UNPACK_ALIGNMENT, 8));
			}
			else if (bytesPerRow % 4 == 0)
			{
				GL_CHECK(glPixelStorei(GL_UNPACK_ALIGNMENT, 4));
			}
			else if (bytesPerRow % 2 == 0)
			{
				GL_CHECK(glPixelStorei(GL_UNPACK_ALIGNMENT, 2));
			}
			else
			{
				GL_CHECK(glPixelStorei(GL_UNPACK_ALIGNMENT, 1));
			}

			bind(0);

			switch (format) {
			//case Texture::PF_Default:
			case Texture::PF_RGBA8888:
				GL_CHECK(glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, (GLsizei)width, (GLsizei)height, 0, GL_RGBA, GL_UNSIGNED_BYTE, data));
				return true;

			case Texture::PF_RGB888:
				GL_CHECK(glTexImage2D(GL_TEXTURE_2D, 0, GL_RGB, (GLsizei)width, (GLsizei)height, 0, GL_RGB, GL_UNSIGNED_BYTE, data));
				return true;

			case Texture::PF_RGBA4444:
				GL_CHECK(glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, (GLsizei)width, (GLsizei)height, 0, GL_RGBA, GL_UNSIGNED_SHORT_4_4_4_4, data));
				return true;

			case Texture::PF_RGB565:
				GL_CHECK(glTexImage2D(GL_TEXTURE_2D, 0, GL_RGB, (GLsizei)width, (GLsizei)height, 0, GL_RGB, GL_UNSIGNED_SHORT_5_6_5, data));
				return true;
			}

			return false;
		}

		bool TextureOGL::loadPNG(data_ptr data) {
			if (!data || !data->ptr) return false;

			std::vector<uint8_t> pixels;
			unsigned int width = 0;
			unsigned int height = 0;

			if (!platform_common::decodePNG(data->ptr, data->size, pixels, width, height))
				return false;

			return init(&pixels[0], pixels.size(), width, height, Texture::PF_RGBA8888);
		}

		bool TextureOGL::init(const std::string& filename) {
			std::string lowerCase(filename);
			for (unsigned int i = 0; i < lowerCase.length(); ++i)
			{
				lowerCase[i] = tolower(lowerCase[i]);
			}

			if (std::string::npos != lowerCase.find(".png")) {
				m_image_format = Texture::DF_PNG;
			}

			if (m_image_format == Texture::DF_UNKNOWN)
				return false;

			data_ptr data = renderer.filesystem->load_binary(filename);
			if (!data) return false;

			m_filename = filename;

			switch (m_image_format)
			{
			//case gui::Texture::DF_FLAG_HARDWARE:
			//	break;
			//case gui::Texture::DF_JPG:
			//	break;
			//case gui::Texture::DF_PVR_APPLE:
			//	break;
			//case gui::Texture::DF_PVR_IMAGINATION:
			//	break;
			case gui::Texture::DF_PNG:
				return loadPNG(data);
				break;
			//case gui::Texture::DF_WEBP:
			//	break;
			//default:
			//	break;
			}
			return false;
		}

		void TextureOGL::update(const void* data, size_t size, unsigned int width, unsigned int height, Texture::PixelFormat format) {
			init(data, size, width, height, format);
		}

		using platform_common::QuadVertex;

		enum
		{
			VERTEX_PER_QUAD = 4,
			VERTEX_PER_TRIANGLE = 3,
			QUADS_BUFFER = 8000,
			VERTEXBUFFER_CAPACITY = QUADS_BUFFER * VERTEX_PER_QUAD,
			INDEXBUFFER_CAPACITY = QUADS_BUFFER * 6,
		};

		vertex_atrib va[] = {
			{ "a_position", 2, GL_FLOAT, false, sizeof(QuadVertex), 0 },
			{ "a_texCoord", 2, GL_FLOAT, false, sizeof(QuadVertex), sizeof(float)* 2 },
			{ "a_color", 4, GL_UNSIGNED_BYTE, true, sizeof(QuadVertex), sizeof(float)* 4 },
			{ "a_sdf", 2, GL_FLOAT, false, sizeof(QuadVertex), offsetof(QuadVertex, sdfEdge) },
			{ 0 }
		};

		namespace
		{
			inline unsigned int fill_vertex(const QuadInfo& q, QuadVertex*& v, float scaleX, float scaleY, float ps)
			{
				platform_common::fillQuadVertices(q, v, scaleX, scaleY, ps);
				return VERTEX_PER_QUAD;
			}
		}

		RenderDeviceGL::RenderDeviceGL(filesystem_ptr fs, unsigned int max_quads, GetProcAddress get_proc)
			: filesystem(fs)
		{
			viewport.x = viewport.y = 0;
			viewport.w = 1024;
			viewport.h = 768;

			if (!init_gl(get_proc)) {
				printf("[GL ERROR] The OpenGL context lacks functions the renderer needs; nothing will be drawn.\n");
				return;
			}

			m_shader = gpu_program::create(vertex_shader_src, fragment_shader_src);
			if (!m_shader) {
				printf("[GL ERROR] The GUI shader did not build; nothing will be drawn.\n");
				return;
			}
			
			unsigned short* data = new unsigned short[INDEXBUFFER_CAPACITY];

				for (int i = 0; i < VERTEXBUFFER_CAPACITY; i += VERTEX_PER_QUAD)
				{
					const size_t quad_index = (i / VERTEX_PER_QUAD)*6;

					data[quad_index+0] = i + 0;
					data[quad_index+1] = i + 2;
					data[quad_index+2] = i + 1;

					data[quad_index+3] = i + 1;
					data[quad_index+4] = i + 2;
					data[quad_index+5] = i + 3;
				}

			auto ibuffer = index_buffer::create(INDEXBUFFER_CAPACITY*sizeof(unsigned short), data);
			auto vbuffer = vertex_buffer::create(VERTEXBUFFER_CAPACITY * sizeof(QuadVertex), nullptr, true);

			delete[] data;

			m_mesh = mesh::create(va, vbuffer, ibuffer);
			m_mesh->setShader(m_shader);

			auto small_vbuffer = vertex_buffer::create(4 * sizeof(QuadVertex), nullptr, true);
			m_small_mesh = mesh::create(va, small_vbuffer, ibuffer);
			m_small_mesh->setShader(m_shader);
		}

		TexturePtr RenderDeviceGL::createTexture(const void* data, size_t size, unsigned int width, unsigned int height, Texture::PixelFormat format) {
			auto texture = std::make_shared<TextureOGL>(*this);
			if (!texture->init(data, size, width, height, format)) {
				return TexturePtr();
			}

			return texture;
		}

		TexturePtr RenderDeviceGL::createTexture(const std::string& filename) {
			auto texture = std::make_shared<TextureOGL>(*this);
			if (!texture->init(filename)) {
				return TexturePtr();
			}			

			return texture;
		}

		RenderDeviceGL::~RenderDeviceGL(void)
		{
		}

		void RenderDeviceGL::renderImmediate(const QuadInfo& q, Texture* texture, bool isAdditive)
		{
			if (!m_small_mesh || !m_shader || !texture)
				return;

			GL_CHECK(glDisable(GL_CULL_FACE));
			GL_CHECK(glDepthMask(GL_FALSE));
			GL_CHECK(glEnable(GL_BLEND));
			//glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
			GL_CHECK(glBlendFunc(GL_SRC_ALPHA, (isAdditive ? GL_ONE : GL_ONE_MINUS_SRC_ALPHA)));
			GL_CHECK(glEnable(GL_DEPTH_TEST));
			//GL_CHECK(glPolygonMode(GL_FRONT_AND_BACK, GL_FILL));
			//GL_CHECK(glPolygonMode(GL_FRONT_AND_BACK, GL_LINE));

			//GLuint vao;
			//glGenVertexArrays(1, &vao);			
		
			m_shader->begin();
			{

				auto vp = getViewport();
				glm::vec2 viewport_size = { vp.w,vp.h };
				m_shader->set("v_viewportSize", viewport_size);
				m_shader->set("Texture0", (TextureOGL*)texture);

				static QuadVertex buffmem[VERTEX_PER_QUAD];

				float scaleX = 1.f;
				float scaleY = 1.f;
				float m_autoScale = true;
				//if (m_autoScale)
				//{
				//	const Size viewport(viewport_size.x, viewport_size.y);
				//	scaleX = viewport.width / m_originalsize.width;
				//	scaleY = viewport.height / m_originalsize.height;
				//}

				QuadVertex* temp_ptr = (QuadVertex*)buffmem;
				unsigned int vert_filled = fill_vertex(q, temp_ptr, scaleX, scaleY, m_pixelScale);

				size_t m_bufferPos = vert_filled;

				// if bufferPos is 0 there is no data in the buffer and nothing to render
				if (m_bufferPos > 0) {
					m_small_mesh->update_vb(sizeof(QuadVertex)* 4, buffmem, true);

					typedef unsigned short uint16;
					const unsigned int prim_count = 2 * m_bufferPos / VERTEX_PER_QUAD;

					m_small_mesh->bind();

					GL_CHECK(glDrawElements(GL_TRIANGLES, 6, GL_UNSIGNED_SHORT, 0));

					// reset buffer position to 0...
					m_bufferPos = 0;
					m_small_mesh->unbind();
				}

			}
			m_shader->end();
		}
		
		QuadVertex buffmem[QUADS_BUFFER * VERTEX_PER_QUAD];

		void RenderDeviceGL::render(const Batches& _batches, const Quads& _quads, size_t num_batches, Size scale)
		{
			if (!m_mesh || !m_shader) return;

			//setRenderStates();
			Texture* cur_texture = nullptr;

			float scaleX = scale.width;
			float scaleY = scale.height;

			auto vp = getViewport();
			glm::vec2 viewport_size = { vp.w,vp.h };

			//if(m_autoScale)
			//{
			//	Size& viewport = getViewportSize();
			//	scaleX = viewport.width / m_originalsize.width;
			//	scaleY = viewport.height / m_originalsize.height;
			//}
			GL_CHECK(glEnable(GL_BLEND));
			

			
			static const unsigned int quad_size = VERTEX_PER_QUAD * sizeof(QuadVertex);

			const BatchInfo* batches = &_batches.front();
			const QuadInfo* quads = &_quads.front();
					
			m_shader->begin();
			for (std::size_t b = 0; b < num_batches; ++b)
			{
				const BatchInfo& batch = batches[b];
				GL_CHECK(glBlendFunc(GL_SRC_ALPHA, (batch.isAdditiveBlend ? GL_ONE : GL_ONE_MINUS_SRC_ALPHA)));
				//glBlendFunc(GL_SRC_ALPHA, GL_ONE);

				//buffmem = (QuadVertex*)m_buffer->lock
				//	(
				//	s_quadOffset * quad_size,
				//	batches[b].numQuads * quad_size,
				//	buffer::nooverwrite
				//	);

				//if (!buffmem)
				//	break;

				TextureOGL* texture = (TextureOGL*)batch.texture;
				m_shader->set("Texture0", texture);
				m_shader->set("v_viewportSize", viewport_size);

				// The vertex and index buffers hold QUADS_BUFFER quads, so a
				// larger batch is drawn in several pieces.
				const QuadInfo* quad = &quads[batch.startQuad];
				std::size_t remaining = batch.numQuads;
				while (remaining > 0)
				{
					const std::size_t numQ = remaining < (std::size_t)QUADS_BUFFER ? remaining : (std::size_t)QUADS_BUFFER;

					QuadVertex* buff = (QuadVertex*)&(buffmem[0]);
					for (std::size_t q = 0; q < numQ; ++q, ++quad)
					{
						fill_vertex(*quad, buff, scaleX, scaleY, m_pixelScale);
					}

					m_mesh->update_vb(sizeof(QuadVertex)* 4 * numQ, buffmem, true);

					m_mesh->bind();

					GL_CHECK(glDrawElements(GL_TRIANGLES, (GLsizei)(numQ * 6), GL_UNSIGNED_SHORT, 0));

					m_mesh->unbind();

					remaining -= numQ;
				}

				if (batch.callbackInfo.window && batch.callbackInfo.afterRenderCallback)
				{
					batch.callbackInfo.afterRenderCallback(batch.callbackInfo.window, batch.callbackInfo.dest, batch.callbackInfo.clip);
				}
			}
			
			m_shader->end();
		}
	}
}
