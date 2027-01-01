#include "stdafx.h"

#include <guilib/guilib.h>

#include "../renderer_ogl.h"
#include "opengl.h"

#include "render_gl.h"
#include "../common/image_decode.h"
#include "../common/dirty_regions.h"

#include <utility>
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
	"uniform vec4 u_viewport; // width, height, glass blur, reflection\n"
	"out vec4 v_fragmentColor;\n"
	"out vec2 v_texCoord;\n"
	"flat out vec4 v_sdf;\n"
	"out vec4 v_screen;\n"
	"out vec3 v_light;\n"
	"uniform vec4 u_pointer;\n"

	"void main()\n"
	"{\n"
	"    gl_Position = vec4(\n"
	"		(2.0 * a_position.x / u_viewport.x) - 1.0,\n"
	"		1.0 - (2.0 * a_position.y / u_viewport.y),\n"
	"		0.5,\n"
	"		1.0\n"
	"	);\n"
	"\n"
	"	// colours arrive as packed ARGB words: the bytes read b, g, r, a\n"
	"	v_fragmentColor = a_color.bgra;\n"
	"	v_texCoord = a_texCoord;\n"
	"	v_sdf = vec4(a_sdf, u_viewport.zw);\n"
	"	v_screen = vec4(a_position / u_viewport.xy, 1.0 / u_viewport.xy);\n"
	"	v_light = vec3((u_pointer.xy - a_position) * u_pointer.z, dot(a_position, vec2(1.0, 0.65)) / 390.0);\n"
	"}\n";


const char* fragment_shader_src =
	"#version 330 core\n"
	"\n"
	"in vec4 v_fragmentColor;\n"
	"in vec2 v_texCoord;\n"
	"flat in vec4 v_sdf;\n"
	"in vec4 v_screen;\n"
	"in vec3 v_light;\n"
	"uniform sampler2D Texture0;\n"
	"uniform float u_flipGlass;\n"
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
	"// Glass UVs measure the distance from the flat centre in GUI units.\n"
	"// Bend the view towards the centre at the rim and soften the scene behind it.\n"
	"vec4 glass()\n"
	"{\n"
	"	float radius = -v_sdf.x;\n"
	"	float len = length(v_texCoord);\n"
	"	float d = radius - len;\n"
	"	float shoulder = min(radius, 18.0 + 0.18 * radius);\n"
	"	float t = clamp(1.0 - d / shoulder, 0.0, 1.0);\n"
	"	// Snell's law for a rounded surface, air to glass (index 1.5).\n"
	"	// Normalise tan(incident - transmitted) at grazing incidence.\n"
	"	float cosI = 1.0 - t * t;\n"
	"	float sinI = t * sqrt(1.0 + cosI);\n"
	"	float sinT = (2.0 / 3.0) * sinI;\n"
	"	float cosT = sqrt(1.0 - sinT * sinT);\n"
	"	float tangent = (sinI * cosT - cosI * sinT) / (cosI * cosT + sinI * sinT);\n"
	"	float bend = abs(v_sdf.y) * (0.5 + 0.5 * t) * ((2.0 / sqrt(5.0)) * tangent);\n"
	"	vec2 n = v_texCoord / max(len, 0.001);\n"
	"	vec2 uv = v_screen.xy - n * bend * v_screen.zw;\n"
	"	if (u_flipGlass > 0.0) uv.y = 1.0 - uv.y;\n"
	"	vec3 rgb = vec3(0.0);\n"
	"	if (v_sdf.z == 0.0)\n"
	"		rgb = textureLod(Texture0, uv, 0.0).rgb;\n"
	"	else if (v_sdf.y < 0.0)\n"
	"	{\n"
	"		// A rotated grid softens lettering without repeating its strokes.\n"
	"		// Narrow the filter near the rim to keep the bend visible.\n"
	"		int reach = 3 + int(max(v_sdf.z - 0.5, 0.0));\n"
	"		vec2 stepUV = v_sdf.z * (2.25 / float(reach)) * (1.0 - 0.55 * t * t) * v_screen.zw;\n"
	"		if (u_flipGlass > 0.0) stepUV.y = -stepUV.y;\n"
	"		for (int y = -reach; y <= reach; ++y)\n"
	"			for (int x = -reach; x <= reach; ++x)\n"
	"			{\n"
	"				vec2 offset = vec2(2.0 * x - 0.87 * y, 0.87 * x + 2.0 * y) * stepUV;\n"
	"				rgb += textureLod(Texture0, uv + offset, 0.0).rgb;\n"
	"			}\n"
	"		float side = float(2 * reach + 1);\n"
	"		rgb /= side * side;\n"
	"	}\n"
	"	else\n"
	"	{\n"
	"		vec2 a = v_sdf.z * min(3.0, radius * 0.25) * v_screen.zw;\n"
	"		vec2 b = vec2(a.x, -a.y);\n"
	"		rgb = 0.4 * textureLod(Texture0, uv, 0.0).rgb\n"
	"			+ 0.15 * (textureLod(Texture0, uv + a, 0.0).rgb + textureLod(Texture0, uv - a, 0.0).rgb\n"
	"			        + textureLod(Texture0, uv + b, 0.0).rgb + textureLod(Texture0, uv - b, 0.0).rgb);\n"
	"	}\n"
	"	// The pointer lights a short arc of the rim. A second light stays\n"
	"	// in screen space so a pane sweeps through it even during a drag.\n"
	"	float falloff = max(0.0, 1.0 - dot(v_light.xy, v_light.xy));\n"
	"	float arc = v_light.y * n.x - v_light.x * n.y;\n"
	"	float spot = falloff * falloff * (0.24 + 0.76 / (1.0 + 34.0 * arc * arc));\n"
	"	float phase = fract(v_light.z - 0.055 * t * (n.x + 0.65 * n.y));\n"
	"	float sweep = 1.0 - smoothstep(0.035, 0.27, abs(phase - 0.5));\n"
	"	float gleam = v_sdf.w * t * t * (1.18 * spot + 0.38 * sweep);\n"
	"\n"
	"	// Mirror the scene across the rounded edge. Soften along the\n"
	"	// tangent and weight grazing angles more heavily (Schlick).\n"
	"	float band = min(radius, 6.0);\n"
	"	if (v_sdf.w > 0.0 && d < band)\n"
	"	{\n"
	"		vec2 mirrorUV = v_screen.xy + n * (1.5 * max(d, 0.0)) * v_screen.zw;\n"
	"		vec2 along = vec2(-n.y, n.x) * v_screen.zw;\n"
	"		if (u_flipGlass > 0.0)\n"
	"		{\n"
	"			mirrorUV.y = 1.0 - mirrorUV.y;\n"
	"			along.y = -along.y;\n"
	"		}\n"
	"		float bias = 0.22 * falloff * falloff * clamp(4.0 * arc, -1.0, 1.0);\n"
	"		vec3 reflected = 0.5 * textureLod(Texture0, mirrorUV, 0.0).rgb\n"
	"			+ (0.25 + bias) * textureLod(Texture0, mirrorUV + along, 0.0).rgb\n"
	"			+ (0.25 - bias) * textureLod(Texture0, mirrorUV - along, 0.0).rgb;\n"
	"		// Blend towards the edge as the light passes. Both samples\n"
	"		// stay within the same captured strip of the surrounding UI.\n"
	"		vec2 edgeUV = v_screen.xy + n * max(d, 0.0) * v_screen.zw;\n"
	"		if (u_flipGlass > 0.0) edgeUV.y = 1.0 - edgeUV.y;\n"
	"		reflected = mix(reflected, textureLod(Texture0, edgeUV, 0.0).rgb, 0.58 * spot + 0.28 * sweep);\n"
	"		float fresnel = 0.04 + 0.96 * pow(1.0 - cosI, 5.0);\n"
	"		float weight = v_sdf.w * (0.5 + 0.5 * fresnel) * (1.0 - smoothstep(0.0, band, d));\n"
	"		rgb += weight * (reflected - rgb * (0.15 + 0.85 * reflected));\n"
	"	}\n"
	"	// Directional glints define the silhouette even on a flat scene.\n"
	"	float rim = 1.0 - smoothstep(0.0, 1.4, d);\n"
	"	float axis = 0.5 * n.x + 0.8660254 * n.y;\n"
	"	float facing = axis * axis;\n"
	"	float lobe = facing * facing;\n"
	"	float grazing = t * t * t * t;\n"
	"	float shine = min(1.0, rim * (0.16 + 0.78 * lobe) + grazing * (0.07 + 0.14 * facing) + gleam);\n"
	"	float shade = 1.0 - 0.32 * rim * (1.0 - facing);\n"
	"	return v_fragmentColor * vec4(mix(rgb * shade, vec3(1.0), shine), smoothstep(-0.5, 0.5, d));\n"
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
	"	else if (v_sdf.x < 0.0)\n"
	"		color = glass();\n"
	"	else\n"
	"		color = v_fragmentColor * texture(Texture0, v_texCoord);\n"
	"}\n";

namespace gui
{
	namespace ogl_platform
	{
		namespace
		{
			// How OpenGL 3.3 core stores and reads each uncompressed format.
			struct FormatGL
			{
				GLint internalFormat;
				GLenum format;
				GLenum type;
				bool alphaOnly;	// a single channel sampled as white with that alpha
			};

			bool formatGL(Texture::PixelFormat format, FormatGL& out)
			{
				switch (format) {
				case Texture::PF_RGBA8888:	out = { GL_RGBA8, GL_RGBA, GL_UNSIGNED_BYTE, false }; return true;
				case Texture::PF_RGB888:	out = { GL_RGB8, GL_RGB, GL_UNSIGNED_BYTE, false }; return true;
				case Texture::PF_RGBA4444:	out = { GL_RGBA4, GL_RGBA, GL_UNSIGNED_SHORT_4_4_4_4, false }; return true;
				// GL_RGB565 is an internal format only from OpenGL 4.1
				case Texture::PF_RGB565:	out = { GL_RGB, GL_RGB, GL_UNSIGNED_SHORT_5_6_5, false }; return true;
				case Texture::PF_RGB5A1:	out = { GL_RGB5_A1, GL_RGBA, GL_UNSIGNED_SHORT_5_5_5_1, false }; return true;
				case Texture::PF_A8:		out = { GL_R8, GL_RED, GL_UNSIGNED_BYTE, true }; return true;
				case Texture::PF_R8:		out = { GL_R8, GL_RED, GL_UNSIGNED_BYTE, false }; return true;
				case Texture::PF_RG8:		out = { GL_RG8, GL_RG, GL_UNSIGNED_BYTE, false }; return true;
				case Texture::PF_R16F:		out = { GL_R16F, GL_RED, GL_HALF_FLOAT, false }; return true;
				case Texture::PF_RGBA16F:	out = { GL_RGBA16F, GL_RGBA, GL_HALF_FLOAT, false }; return true;
				default:					return false;
				}
			}

			GLuint createTextureName()
			{
				GLuint name = 0;
				GL_CHECK(glGenTextures(1, &name));
				GLint previous = 0;
				GL_CHECK(glGetIntegerv(GL_TEXTURE_BINDING_2D, &previous));
				GL_CHECK(glBindTexture(GL_TEXTURE_2D, name));
				GL_CHECK(glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST));
				GL_CHECK(glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST));
				GL_CHECK(glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE));
				GL_CHECK(glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE));
				GL_CHECK(glBindTexture(GL_TEXTURE_2D, static_cast<GLuint>(previous)));
				return name;
			}

			// Upload from a CPU image on the current texture unit. A host may
			// have an unpack buffer bound or use a different source layout.
			struct TextureUpload
			{
				struct Setting
				{
					GLenum name;
					GLint value;
					GLint previous = 0;
				};

				GLint texture = 0;
				GLint buffer = 0;
				Setting settings[5];

				TextureUpload(GLuint target, GLint rowLength)
					: settings{ { GL_UNPACK_ALIGNMENT, 1 }, { GL_UNPACK_ROW_LENGTH, rowLength },
						{ GL_UNPACK_SKIP_PIXELS, 0 }, { GL_UNPACK_SKIP_ROWS, 0 }, { GL_UNPACK_SWAP_BYTES, GL_FALSE } }
				{
					GL_CHECK(glGetIntegerv(GL_TEXTURE_BINDING_2D, &texture));
					GL_CHECK(glGetIntegerv(GL_PIXEL_UNPACK_BUFFER_BINDING, &buffer));
					GL_CHECK(glBindTexture(GL_TEXTURE_2D, target));
					if (buffer)
						GL_CHECK(glBindBuffer(GL_PIXEL_UNPACK_BUFFER, 0));
					for (auto& setting : settings)
					{
						GL_CHECK(glGetIntegerv(setting.name, &setting.previous));
						if (setting.previous != setting.value)
							GL_CHECK(glPixelStorei(setting.name, setting.value));
					}
				}

				~TextureUpload()
				{
					for (const auto& setting : settings)
						if (setting.previous != setting.value)
							GL_CHECK(glPixelStorei(setting.name, setting.previous));
					if (buffer)
						GL_CHECK(glBindBuffer(GL_PIXEL_UNPACK_BUFFER, static_cast<GLuint>(buffer)));
					GL_CHECK(glBindTexture(GL_TEXTURE_2D, static_cast<GLuint>(texture)));
				}
			};
		}

		struct TextureOGL::Spare
		{
			GLuint name = createTextureName();
			platform_common::DirtyRegions missed;
			~Spare() { GL_CHECK(glDeleteTextures(1, &name)); }
		};

		TextureOGL::TextureOGL(RenderDeviceGL& r)
			: Texture(r)
			, m_gl_handler(createTextureName())
			, renderer(r)
		{}

		TextureOGL::~TextureOGL() {
			GL_CHECK(glDeleteTextures(1, &m_gl_handler));
		}

		void TextureOGL::bind(size_t slot){
			m_sampled = true;
			GL_CHECK(glActiveTexture((GLenum)(GL_TEXTURE0 + slot)));
			GL_CHECK(glBindTexture(GL_TEXTURE_2D, m_gl_handler));
		}

		bool TextureOGL::init(const void* data, size_t size, unsigned int width, unsigned int height, Texture::PixelFormat format) {

			FormatGL gl;
			if (!formatGL(format, gl))
				return false;

			if (data && !validRegion(data, size, width, height, format, 0, 0, width, height))
				return false;

			m_size.width = static_cast<float>(width);
			m_size.height = static_cast<float>(height);
			m_format = format;
			m_image_format = Texture::DF_RAW;
			m_sampled = false;
			if (m_spare)
				m_spare->missed.clear();
			const TextureUpload upload(m_gl_handler, 0);
			GL_CHECK(glTexImage2D(GL_TEXTURE_2D, 0, gl.internalFormat, (GLsizei)width, (GLsizei)height, 0, gl.format, gl.type, data));

			// Set on every upload: an update may change the format.
			const GLint identity[4] = { GL_RED, GL_GREEN, GL_BLUE, GL_ALPHA };
			const GLint alphaOnly[4] = { GL_ONE, GL_ONE, GL_ONE, GL_RED };
			GL_CHECK(glTexParameteriv(GL_TEXTURE_2D, GL_TEXTURE_SWIZZLE_RGBA, gl.alphaOnly ? alphaOnly : identity));
			m_owner.recordTextureUpdate(false, static_cast<size_t>(width) * height * bytesPerPixel(format));
			return true;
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
				lowerCase[i] = static_cast<char>(tolower(static_cast<unsigned char>(lowerCase[i])));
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
			default:
				break;
			}
			return false;
		}

		void TextureOGL::update(const void* data, size_t size, unsigned int width, unsigned int height, Texture::PixelFormat format) {
			init(data, size, width, height, format);
		}

		void TextureOGL::updateRegion(const void* data, size_t size, unsigned int width, unsigned int height, PixelFormat format,
			unsigned int x, unsigned int y, unsigned int regionWidth, unsigned int regionHeight)
		{
			if (!validRegion(data, size, width, height, format, x, y, regionWidth, regionHeight))
				return;
			if (format != m_format || static_cast<float>(width) != m_size.width || static_cast<float>(height) != m_size.height)
			{
				update(data, size, width, height, format);
				return;
			}

			FormatGL gl;
			if (!formatGL(format, gl))
				return;
			const platform_common::Patch patch{ x, y, regionWidth, regionHeight };
			platform_common::DirtyRegions dirty;
			// Overwriting the last sampled image can serialize the CPU with
			// the GPU. Alternate two names only on pages edited after use.
			if (m_sampled && (format == PF_A8 || format == PF_RGBA8888))
			{
				if (!m_spare)
					m_spare = std::make_unique<Spare>();
				std::swap(m_gl_handler, m_spare->name);
				m_sampled = false;
				if (m_spare->missed.empty())
				{
					// First use or a full replacement changed the page.
					init(data, size, width, height, format);
					m_spare->missed.include(patch);
					return;
				}
				dirty = m_spare->missed;
				m_spare->missed.clear();
				m_spare->missed.include(patch);
			}
			else if (m_spare && !m_spare->missed.empty())
				m_spare->missed.include(patch);

			dirty.include(patch);
			const size_t bpp = bytesPerPixel(format);
			const TextureUpload upload(m_gl_handler, static_cast<GLint>(width));
			for (const auto& r : dirty)
			{
				const auto* src = static_cast<const unsigned char*>(data) + (static_cast<size_t>(r.y) * width + r.x) * bpp;
				GL_CHECK(glTexSubImage2D(GL_TEXTURE_2D, 0, static_cast<GLint>(r.x), static_cast<GLint>(r.y),
					static_cast<GLsizei>(r.width), static_cast<GLsizei>(r.height), gl.format, gl.type, src));
				m_owner.recordTextureUpdate(true, static_cast<size_t>(r.area()) * bpp);
			}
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

		vertex_attrib va[] = {
			{ "a_position", 2, GL_FLOAT, false, sizeof(QuadVertex), 0 },
			{ "a_texCoord", 2, GL_FLOAT, false, sizeof(QuadVertex), sizeof(float)* 2 },
			{ "a_color", 4, GL_UNSIGNED_BYTE, true, sizeof(QuadVertex), sizeof(float)* 4 },
			{ "a_sdf", 2, GL_FLOAT, false, sizeof(QuadVertex), offsetof(QuadVertex, sdfEdge) },
			{}
		};

		namespace
		{
			inline unsigned int fill_vertex(const QuadInfo& q, QuadVertex*& v, float scaleX, float scaleY, float ps)
			{
				platform_common::fillQuadVertices(q, v, scaleX, scaleY, ps);
				return VERTEX_PER_QUAD;
			}
		}

		RenderDeviceGL::RenderDeviceGL(filesystem_ptr fs, unsigned int /*max_quads*/, GetProcAddress get_proc)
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

					data[quad_index+0] = static_cast<unsigned short>(i + 0);
					data[quad_index+1] = static_cast<unsigned short>(i + 2);
					data[quad_index+2] = static_cast<unsigned short>(i + 1);

					data[quad_index+3] = static_cast<unsigned short>(i + 1);
					data[quad_index+4] = static_cast<unsigned short>(i + 2);
					data[quad_index+5] = static_cast<unsigned short>(i + 3);
				}

			auto ibuffer = index_buffer::create(INDEXBUFFER_CAPACITY*sizeof(unsigned short), data);
			// render() draws from a buffer per draw (m_drawMeshes); this mesh
			// only lends them its index buffer and layout
			auto vbuffer = vertex_buffer::create(0, nullptr, true);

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
			const point pointer = getGlassPointer();
			m_shader->set("u_pointer", glm::vec4(pointer.x, pointer.y, 1.f / glassLightRadius, 0.f));
			{

				auto vp = getViewport();
				const glm::vec4 viewport_size = { (float)vp.w, (float)vp.h, getGlassBlur(), getGlassReflection() };
				m_shader->set("u_viewport", viewport_size);
				m_shader->set("Texture0", (TextureOGL*)texture);

				static QuadVertex buffmem[VERTEX_PER_QUAD];

				float scaleX = 1.f;
				float scaleY = 1.f;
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


					m_small_mesh->bind();

					GL_CHECK(glDrawElements(GL_TRIANGLES, 6, GL_UNSIGNED_SHORT, nullptr));

					// reset buffer position to 0...
					m_bufferPos = 0;
					m_small_mesh->unbind();
				}

			}
			m_shader->end();
		}

		QuadVertex buffmem[QUADS_BUFFER * VERTEX_PER_QUAD];

		TextureOGL* RenderDeviceGL::captureGlass(const BatchInfo& batch, Size scale)
		{
			// A multisampled or separate read target needs a host resolve.
			GLint read = 0, draw = 0, readBuffer = 0, drawBuffer = 0, samples = 0, area[4] = {};
			GL_CHECK(glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &read));
			GL_CHECK(glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &draw));
			GL_CHECK(glGetIntegerv(GL_READ_BUFFER, &readBuffer));
			GL_CHECK(glGetIntegerv(GL_DRAW_BUFFER0, &drawBuffer));
			GL_CHECK(glGetIntegerv(GL_SAMPLES, &samples));
			GL_CHECK(glGetIntegerv(GL_VIEWPORT, area));
			if (read != draw || readBuffer == GL_NONE || (draw && readBuffer != drawBuffer) || samples > 1 || area[2] <= 0 || area[3] <= 0)
				return nullptr;

			const auto region = platform_common::glassRegion(batch, *this, scale, area[2], area[3]);
			if (!region.width || !region.height)
				return nullptr;
			if (!m_glassSnapshot)
				m_glassSnapshot = std::make_unique<TextureOGL>(*this);
			auto& copy = *m_glassSnapshot;
			if (copy.getWidth() != area[2] || copy.getHeight() != area[3])
				copy.init(nullptr, 0, area[2], area[3], Texture::PF_RGBA8888);
			copy.bind(0);
			// Both the framebuffer and its copy count rows from the bottom.
			// Only the framebuffer includes the viewport offset.
			const GLint x = (GLint)region.x;
			const GLint y = area[3] - (GLint)(region.y + region.height);
			GL_CHECK(glCopyTexSubImage2D(GL_TEXTURE_2D, 0, x, y, area[0] + x, area[1] + y, region.width, region.height));
			return &copy;
		}

		void RenderDeviceGL::render(const Batches& _batches, const Quads& _quads, size_t num_batches, Size scale)
		{
			const unsigned version = takeFrameVersion();
			if (!m_mesh || !m_shader) return;

			// The same frame as last render(): its draws' vertex buffers
			// already hold what they need.
			platform_common::KeptVertices kept;
			kept.keep(m_keptVersion, m_keptScaleX, m_keptScaleY, m_keptPixelScale);
			const bool matched = kept.matches(version, scale.width, scale.height, m_pixelScale);
			bool reuse = matched;
			std::size_t draw = 0;

			//setRenderStates();

			float scaleX = scale.width;
			float scaleY = scale.height;

			auto vp = getViewport();
			const glm::vec4 viewport_size = { (float)vp.w, (float)vp.h, getGlassBlur(), getGlassReflection() };

			//if(m_autoScale)
			//{
			//	Size& viewport = getViewportSize();
			//	scaleX = viewport.width / m_originalsize.width;
			//	scaleY = viewport.height / m_originalsize.height;
			//}
			GL_CHECK(glEnable(GL_BLEND));




			const BatchInfo* batches = &_batches.front();
			const QuadInfo* quads = &_quads.front();

			TextureOGL* snapshot = nullptr;
			m_shader->begin();
			const point pointer = getGlassPointer();
			m_shader->set("u_pointer", glm::vec4(pointer.x, pointer.y, 1.f / glassLightRadius, 0.f));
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

				if (batch.captureGlass)
					snapshot = captureGlass(batch, scale);
				const bool useSnapshot = batch.sampleGlass && snapshot;
				TextureOGL* texture = useSnapshot ? snapshot : static_cast<TextureOGL*>(batch.texture);
				// Framebuffer copies have their first row at the bottom.
				if (useSnapshot)
					GL_CHECK(glUniform1f(m_shader->get_handle("u_flipGlass").id, 1.f));
				m_shader->set("Texture0", texture);
				m_shader->set("u_viewport", viewport_size);

				// The vertex and index buffers hold QUADS_BUFFER quads, so a
				// larger batch is drawn in several pieces.
				const QuadInfo* quad = &quads[batch.startQuad];
				std::size_t remaining = batch.numQuads;
				while (remaining > 0)
				{
					const std::size_t numQ = remaining < (std::size_t)QUADS_BUFFER ? remaining : (std::size_t)QUADS_BUFFER;

					if (draw >= m_drawMeshes.size())
					{
						// empty: the draw's first fill gives it the size it needs
						mesh_ptr m = mesh::create(va, vertex_buffer::create(0, nullptr, true), m_mesh->ib);
						m->setShader(m_shader);
						m_drawMeshes.push_back(m);
					}
					mesh& target = *m_drawMeshes[draw];

					if (reuse && draw < m_keptDraws)
						quad += numQ;
					else
					{
						reuse = false;
						QuadVertex* buff = (QuadVertex*)&(buffmem[0]);
						for (std::size_t q = 0; q < numQ; ++q, ++quad)
						{
							fill_vertex(*quad, buff, scaleX, scaleY, m_pixelScale);
						}
						target.update_vb(sizeof(QuadVertex)* 4 * numQ, buffmem, true);
					}

					target.bind();

					GL_CHECK(glDrawElements(GL_TRIANGLES, (GLsizei)(numQ * 6), GL_UNSIGNED_SHORT, nullptr));

					target.unbind();

					++draw;
					remaining -= numQ;
				}

				if (useSnapshot)
					GL_CHECK(glUniform1f(m_shader->get_handle("u_flipGlass").id, 0.f));
				if (batch.callbackInfo.window && batch.callbackInfo.afterRenderCallback)
				{
					batch.callbackInfo.afterRenderCallback(batch.callbackInfo.window, batch.callbackInfo.dest, batch.callbackInfo.clip);
				}
			}

			m_shader->end();

			if (reuse && draw == m_keptDraws)
				++m_vertexReuses;
			else
			{
				// Filled this frame; or, when the kept draws did not fit it
				// after all, partly kept and partly filled: keep nothing.
				m_keptVersion = matched ? 0 : version;
				m_keptScaleX = scale.width;
				m_keptScaleY = scale.height;
				m_keptPixelScale = m_pixelScale;
				m_keptDraws = draw;
			}
		}
	}
}
