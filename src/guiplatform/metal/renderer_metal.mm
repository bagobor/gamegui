// Metal render device. Built with ARC.

#include "../renderer_metal.h"
#include "../common/image_decode.h"
#include "../common/dirty_regions.h"
#include "../common/quad_vertices.h"

#import <Metal/Metal.h>
#include <dispatch/dispatch.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <vector>

#if !__has_feature(objc_arc)
#	error "renderer_metal.mm needs ARC (-fobjc-arc)"
#endif

namespace
{
	// Positions arrive in GUI units with the origin top left; the viewport
	// size turns them into clip space. Colours are packed ARGB words, so the
	// normalised bytes read b, g, r, a.
	const char* kShaderSource = R"msl(
#include <metal_stdlib>
using namespace metal;

struct VertexIn {
	float2 position [[attribute(0)]];
	float2 texCoord [[attribute(1)]];
	float4 color    [[attribute(2)]];
	float2 sdf      [[attribute(3)]];
};

struct VertexOut {
	float4 position [[position]];
	float4 color;
	float2 texCoord;
	float4 sdf [[flat]];
	float4 screen;
	float3 light;
};

vertex VertexOut gui_vertex(VertexIn in [[stage_in]],
                            constant float4* params [[buffer(1)]])
{
	const float4 viewport = params[0];
	const float4 pointer = params[1];
	VertexOut out;
	out.position = float4(2.0 * in.position.x / viewport.x - 1.0,
	                      1.0 - 2.0 * in.position.y / viewport.y,
	                      0.5, 1.0);
	out.color = in.color.zyxw;
	out.texCoord = in.texCoord;
	out.sdf = float4(in.sdf, viewport.zw);
	out.screen = float4(in.position / viewport.xy, 1.0 / viewport.xy);
	out.light = float3((pointer.xy - in.position) * pointer.z, dot(in.position, float2(1.0, 0.65)) / 390.0);
	return out;
}

// The texture's alpha at uv, filtered bilinearly by hand: textures are
// sampled nearest, which would make a scaled field blocky.
static float fieldAt(texture2d<float> tex, float2 uv)
{
	const int2 size = int2(tex.get_width(), tex.get_height());
	const float2 p = uv * float2(size) - 0.5;
	const float2 f = fract(p);
	const int2 i = int2(floor(p));
	const int2 hi = size - 1;
	const float a = tex.read(uint2(clamp(i, int2(0), hi))).a;
	const float b = tex.read(uint2(clamp(i + int2(1, 0), int2(0), hi))).a;
	const float c = tex.read(uint2(clamp(i + int2(0, 1), int2(0), hi))).a;
	const float d = tex.read(uint2(clamp(i + int2(1, 1), int2(0), hi))).a;
	return mix(mix(a, b, f.x), mix(c, d, f.x), f.y);
}

// Glass UVs measure the distance from the flat centre in GUI units.
// Bend the view towards the centre at the rim and soften the scene behind it.
static float4 glass(VertexOut in, texture2d<float> tex, sampler smp)
{
	const float radius = -in.sdf.x;
	const float len = length(in.texCoord);
	const float d = radius - len;
	const float shoulder = min(radius, 18.0 + 0.18 * radius);
	const float t = clamp(1.0 - d / shoulder, 0.0, 1.0);
	// Snell's law for a rounded surface, air to glass (index 1.5).
	// Normalise tan(incident - transmitted) at grazing incidence.
	const float cosI = 1.0 - t * t;
	const float sinI = t * sqrt(1.0 + cosI);
	const float sinT = (2.0 / 3.0) * sinI;
	const float cosT = sqrt(1.0 - sinT * sinT);
	const float tangent = (sinI * cosT - cosI * sinT) / (cosI * cosT + sinI * sinT);
	const float bend = abs(in.sdf.y) * (0.5 + 0.5 * t) * ((2.0 / sqrt(5.0)) * tangent);
	const float2 n = in.texCoord / max(len, 0.001);
	const float2 uv = in.screen.xy - n * bend * in.screen.zw;
	float3 rgb = float3(0.0);
	if (in.sdf.z == 0.0)
		rgb = tex.sample(smp, uv, level(0.0)).rgb;
	else if (in.sdf.y < 0.0)
	{
		// A rotated grid softens lettering without repeating its strokes.
		// Narrow the filter near the rim to keep the bend visible.
		int reach = 3 + int(max(in.sdf.z - 0.5, 0.0));
		float2 stepUV = in.sdf.z * (2.25 / float(reach)) * (1.0 - 0.55 * t * t) * in.screen.zw;
		for (int y = -reach; y <= reach; ++y)
			for (int x = -reach; x <= reach; ++x)
			{
				float2 offset = float2(2.0 * x - 0.87 * y, 0.87 * x + 2.0 * y) * stepUV;
				rgb += tex.sample(smp, uv + offset, level(0.0)).rgb;
			}
		float side = float(2 * reach + 1);
		rgb /= side * side;
	}
	else
	{
		const float2 a = in.sdf.z * min(3.0, radius * 0.25) * in.screen.zw;
		const float2 b = float2(a.x, -a.y);
		rgb = 0.4 * tex.sample(smp, uv, level(0.0)).rgb
			+ 0.15 * (tex.sample(smp, uv + a, level(0.0)).rgb + tex.sample(smp, uv - a, level(0.0)).rgb
			        + tex.sample(smp, uv + b, level(0.0)).rgb + tex.sample(smp, uv - b, level(0.0)).rgb);
	}
	// The pointer lights a short arc of the rim. A second light stays
	// in screen space so a pane sweeps through it even during a drag.
	float falloff = max(0.0, 1.0 - dot(in.light.xy, in.light.xy));
	float arc = in.light.y * n.x - in.light.x * n.y;
	float spot = falloff * falloff * (0.24 + 0.76 / (1.0 + 34.0 * arc * arc));
	float phase = fract(in.light.z - 0.055 * t * (n.x + 0.65 * n.y));
	float sweep = 1.0 - smoothstep(0.035, 0.27, abs(phase - 0.5));
	float gleam = in.sdf.w * t * t * (1.18 * spot + 0.38 * sweep);

	// Mirror the scene across the rounded edge. Soften along the
	// tangent and weight grazing angles more heavily (Schlick).
	float band = min(radius, 6.0);
	if (in.sdf.w > 0.0 && d < band)
	{
		float2 mirrorUV = in.screen.xy + n * (1.5 * max(d, 0.0)) * in.screen.zw;
		float2 along = float2(-n.y, n.x) * in.screen.zw;
		float bias = 0.22 * falloff * falloff * clamp(4.0 * arc, -1.0, 1.0);
		float3 reflected = 0.5 * tex.sample(smp, mirrorUV, level(0.0)).rgb
			+ (0.25 + bias) * tex.sample(smp, mirrorUV + along, level(0.0)).rgb
			+ (0.25 - bias) * tex.sample(smp, mirrorUV - along, level(0.0)).rgb;
		// Blend towards the edge as the light passes. Both samples
		// stay within the same captured strip of the surrounding UI.
		float2 edgeUV = in.screen.xy + n * max(d, 0.0) * in.screen.zw;
		reflected = mix(reflected, tex.sample(smp, edgeUV, level(0.0)).rgb, 0.58 * spot + 0.28 * sweep);
		float fresnel = 0.04 + 0.96 * pow(1.0 - cosI, 5.0);
		float weight = in.sdf.w * (0.5 + 0.5 * fresnel) * (1.0 - smoothstep(0.0, band, d));
		rgb += weight * (reflected - rgb * (0.15 + 0.85 * reflected));
	}
	// Directional glints define the silhouette even on a flat scene.
	const float rim = 1.0 - smoothstep(0.0, 1.4, d);
	const float axis = 0.5 * n.x + 0.8660254 * n.y;
	const float facing = axis * axis;
	const float lobe = facing * facing;
	const float grazing = t * t * t * t;
	const float shine = min(1.0, rim * (0.16 + 0.78 * lobe) + grazing * (0.07 + 0.14 * facing) + gleam);
	const float shade = 1.0 - 0.32 * rim * (1.0 - facing);
	return in.color * float4(mix(rgb * shade, float3(1.0), shine), smoothstep(-0.5, 0.5, d));
}

fragment float4 gui_fragment(VertexOut in [[stage_in]],
                             texture2d<float> tex [[texture(0)]],
                             sampler smp [[sampler(0)]])
{
	if (in.sdf.x > 0.0)
	{
		// distance field: cover above the edge, fading over the softness
		const float soft = max(in.sdf.y, 1e-5);
		const float a = smoothstep(in.sdf.x - soft, in.sdf.x + soft, fieldAt(tex, in.texCoord));
		return float4(in.color.rgb, in.color.a * a);
	}
	if (in.sdf.x < 0.0)
		return glass(in, tex, smp);
	return in.color * tex.sample(smp, in.texCoord);
}
)msl";

	enum
	{
		VERTEX_BUFFER_INDEX = 0,
		VIEWPORT_BUFFER_INDEX = 1,
		// Offsets into the per-frame vertex buffer are kept to this alignment.
		VERTEX_OFFSET_ALIGNMENT = 256,
		INITIAL_VERTEX_BYTES = 256 * 1024,
	};

	size_t alignUp(size_t v, size_t a) { return (v + a - 1) / a * a; }
}

namespace gui
{
	namespace metal_platform
	{
		using platform_common::QuadVertex;

		// The host allocates versions, but a command completion can release
		// the last reference on a Metal thread.
		struct TextureUsage
		{
			std::atomic<uint64_t> bytes{ 0 };
			std::atomic<uint64_t> versions{ 0 };
			uint64_t peak = 0;
			uint64_t allocations = 0;
		};

		class TextureMetal : public Texture
		{
		public:
			// A command buffer holds each version it samples until completion.
			// Only the GUI thread edits the dirty bounds and the frame number.
			struct Version
			{
				Version(id<MTLTexture> texture, const std::shared_ptr<TextureUsage>& counters, uint64_t payload)
					: image(texture)
					, usage(counters)
					, bytes(payload)
				{
					if (@available(macOS 10.13, iOS 11.0, *))
						bytes = texture.allocatedSize;
					const auto live = usage->bytes.fetch_add(bytes, std::memory_order_relaxed) + bytes;
					usage->peak = std::max(usage->peak, live);
					usage->versions.fetch_add(1, std::memory_order_relaxed);
					++usage->allocations;
				}

				~Version()
				{
					usage->bytes.fetch_sub(bytes, std::memory_order_relaxed);
					usage->versions.fetch_sub(1, std::memory_order_relaxed);
				}

				Version(const Version&) = delete;
				Version& operator=(const Version&) = delete;

				id<MTLTexture> image;
				std::shared_ptr<TextureUsage> usage;
				uint64_t bytes;
				uint64_t lastFrame = 0;
				platform_common::DirtyRegions dirty;
			};
			using Readers = std::vector<std::shared_ptr<Version>>;

			struct Spares
			{
				Readers copies;
				uint64_t lastEdit = 0;
			};

			// Track pages with spare copies only. A weak entry must never
			// extend the lifetime of a font, texture or its copies.
			struct Cache
			{
				std::shared_ptr<TextureUsage> usage = std::make_shared<TextureUsage>();
				std::vector<std::weak_ptr<Spares>> pages;
				uint64_t command = 0;
				uint64_t idleLimit = 0;

				void trim(bool all)
				{
					const auto expired = [this, all](const auto& weak) {
						if (!all && !idleLimit)
							return weak.expired();
						const auto page = weak.lock();
						if (!page)
							return true;
						if (!all && command - page->lastEdit < idleLimit)
							return false;
						// Outstanding draws hold their own references until completion.
						page->copies.clear();
						return true;
					};
					pages.erase(std::remove_if(pages.begin(), pages.end(), expired), pages.end());
				}
			};

			TextureMetal(RenderDevice& owner, unsigned int maxSpares, const std::shared_ptr<Cache>& cache)
				: Texture(owner)
				, m_maxSpares(maxSpares)
				, m_cache(cache)
			{}

			id<MTLTexture> bind(Readers& readers, uint64_t frame)
			{
				if (m_current->lastFrame != frame)
				{
					readers.push_back(m_current);
					m_current->lastFrame = frame;
				}
				return m_current->image;
			}

			bool init(id<MTLDevice> device, const void* data, size_t size, unsigned int width, unsigned int height, PixelFormat format)
			{
				if (!width || !height || width > SIZE_MAX / height / 8)
					return false;

				// replaceRegion consumes the caller's bytes before it returns.
				// Only an empty image or a conversion needs temporary storage.
				std::vector<uint8_t> pixels;
				MTLPixelFormat native;
				bool alphaOnly;
				if (nativeFormat(format, native, alphaOnly))
				{
					const size_t bytes = static_cast<size_t>(width) * height * bytesPerPixel(format);
					if (data && size && size < bytes)
						return false;
					if (!data)
					{
						pixels.resize(bytes);
						data = pixels.data();
					}
				}
				else
				{
					if (!platform_common::convertToRGBA8(data, size, width, height, format, pixels))
						return false;
					data = pixels.data();
					format = PF_RGBA8888;
					native = MTLPixelFormatRGBA8Unorm;
				}

				MTLTextureDescriptor* desc = [MTLTextureDescriptor
					texture2DDescriptorWithPixelFormat:native
					width:width height:height mipmapped:NO];
				desc.usage = MTLTextureUsageShaderRead;
				if (alphaOnly)
				{
					if (@available(macOS 10.15, iOS 13.0, *))
						desc.swizzle = MTLTextureSwizzleChannelsMake(MTLTextureSwizzleOne, MTLTextureSwizzleOne,
							MTLTextureSwizzleOne, MTLTextureSwizzleRed);
				}

				id<MTLTexture> texture = [device newTextureWithDescriptor:desc];
				if (!texture)
					return false;

				const size_t stride = static_cast<size_t>(width) * bytesPerPixel(format);
				[texture replaceRegion:MTLRegionMake2D(0, 0, width, height)
						   mipmapLevel:0
							 withBytes:data
						   bytesPerRow:stride];

				m_current = std::make_shared<Version>(texture, m_cache->usage, stride * height);
				m_owner.recordTextureUpdate(false, stride * height);
				m_size.width = (float)width;
				m_size.height = (float)height;
				m_format = format;
				return true;
			}

			/// The Metal format that stores format as it is. alphaOnly: a
			/// single channel read through a swizzle as white with that alpha.
			static bool nativeFormat(PixelFormat format, MTLPixelFormat& out, bool& alphaOnly)
			{
				alphaOnly = false;
				switch (format) {
				case PF_RGBA8888:	out = MTLPixelFormatRGBA8Unorm; return true;
				case PF_R8:			out = MTLPixelFormatR8Unorm; return true;
				case PF_RG8:		out = MTLPixelFormatRG8Unorm; return true;
				case PF_R16F:		out = MTLPixelFormatR16Float; return true;
				case PF_RGBA16F:	out = MTLPixelFormatRGBA16Float; return true;
				case PF_A8:
					if (@available(macOS 10.15, iOS 13.0, *)) {
						out = MTLPixelFormatR8Unorm;
						alphaOnly = true;
						return true;
					}
					return false;
				// The packed 16-bit formats exist only on Apple GPUs.
				default:			return false;
				}
			}

			void setSource(const std::string& filename)
			{
				m_filename = filename;
				m_image_format = DF_PNG;
			}

			void update(const void* data, size_t size, unsigned int width, unsigned int height, PixelFormat format) override
			{
				if (init(m_current->image.device, data, size, width, height, format))
					m_spares.reset();
			}

			void updateRegion(const void* data, size_t size, unsigned int width, unsigned int height, PixelFormat format,
				unsigned int x, unsigned int y, unsigned int regionWidth, unsigned int regionHeight) override
			{
				if (!validRegion(data, size, width, height, format, x, y, regionWidth, regionHeight))
					return;
				if (format != m_format || width != m_current->image.width || height != m_current->image.height)
				{
					update(data, size, width, height, format);
					return;
				}

				const platform_common::Patch patch{ x, y, regionWidth, regionHeight };
				// replaceRegion writes on the CPU. Never modify a texture that
				// a recorded or in-flight draw can still sample.
				bool fresh = false;
				if (m_current.use_count() != 1)
				{
					if (!m_maxSpares)
					{
						update(data, size, width, height, format);
						return;
					}
					if (!m_spares)
						m_spares = std::make_shared<Spares>();
					auto& copies = m_spares->copies;
					const auto idle = std::find_if(copies.begin(), copies.end(),
						[](const auto& version) { return version.use_count() == 1; });
					if (idle != copies.end())
						m_current.swap(*idle);
					else
					{
						auto previous = m_current;
						if (!init(previous->image.device, data, size, width, height, format))
							return;
						if (copies.empty())
							m_cache->pages.push_back(m_spares);
						if (copies.size() < m_maxSpares)
							copies.push_back(std::move(previous));
						fresh = true;
					}
				}
				if (m_spares)
				{
					m_spares->lastEdit = m_cache->command;
					for (auto& spare : m_spares->copies)
						spare->dirty.include(patch);
				}
				if (fresh)
					return;

				// The full backing image includes edits this version missed.
				m_current->dirty.include(patch);
				const size_t bpp = bytesPerPixel(format);
				for (const auto& r : m_current->dirty)
				{
					const size_t offset = (static_cast<size_t>(r.y) * width + r.x) * bpp;
					const auto* src = static_cast<const uint8_t*>(data) + offset;
					[m_current->image replaceRegion:MTLRegionMake2D(r.x, r.y, r.width, r.height) mipmapLevel:0 withBytes:src bytesPerRow:width * bpp];
					m_owner.recordTextureUpdate(true, static_cast<size_t>(r.area()) * bpp);
				}
				m_current->dirty.clear();
			}

		private:
			unsigned int m_maxSpares;
			std::shared_ptr<Version> m_current;
			std::shared_ptr<Cache> m_cache;
			std::shared_ptr<Spares> m_spares;
		};

		struct RenderDeviceMetal::Impl
		{
			id<MTLDevice> device;
			id<MTLRenderPipelineState> pipelineAlpha;
			id<MTLRenderPipelineState> pipelineAdditive;
			id<MTLSamplerState> sampler;
			id<MTLBuffer> indexBuffer;

			struct FrameReaders
			{
				TextureMetal::Readers versions;
				std::atomic<bool> complete{ true };
			};

			struct FrameSlot
			{
				std::shared_ptr<FrameReaders> readers = std::make_shared<FrameReaders>();
				// Identity only. A pending command owns its completion handler.
				void* command = nullptr;
				uint64_t serial = 0;
				id<MTLBuffer> vertices;
				id<MTLTexture> glassSnapshot;
				size_t used = 0;
				// The GUI vertices the last render() in this slot filled:
				// where each draw's start, and where they end. Drawn again
				// as they are while the frame version stays the same.
				platform_common::KeptVertices kept;
				std::vector<size_t> drawOffsets;
				size_t keptEnd = 0;
				// a new buffer was made: offsets recorded before it are gone
				bool reallocated = false;
			};
			std::vector<FrameSlot> slots;
			size_t slot = 0;
			dispatch_semaphore_t framesFree;
			unsigned int framesInFlight = 0;
			unsigned int textureSpareLimit = 0;
			std::shared_ptr<TextureMetal::Cache> cache = std::make_shared<TextureMetal::Cache>();

			// Valid between beginFrame() and endFrame().
			id<MTLRenderCommandEncoder> encoder;
			id<MTLCommandBuffer> frameCommand;
			id<MTLTexture> glassTarget;
			bool needsSlot = false;
			FrameStats stats;
			id<MTLRenderPipelineState> boundPipeline;
			std::vector<QuadVertex> scratch;

			bool acquire(id<MTLCommandBuffer> cmd, bool wait)
			{
				void* command = (__bridge void*)cmd;
				// A second encoder on an uncommitted command must not wait
				// for that same command or overwrite its earlier vertices.
				for (size_t i = 0; i < slots.size(); ++i)
				{
					const auto& fs = slots[i];
					if (fs.command == command && !fs.readers->complete.load(std::memory_order_acquire))
					{
						slot = i;
						++stats.sharedPasses;
						return true;
					}
				}

				if (dispatch_semaphore_wait(framesFree, DISPATCH_TIME_NOW) != 0)
				{
					if (!wait)
					{
						++stats.busy;
						return false;
					}
					using namespace std::chrono;
					const auto start = steady_clock::now();
					dispatch_semaphore_wait(framesFree, DISPATCH_TIME_FOREVER);
					stats.waitNanoseconds += static_cast<uint64_t>(duration_cast<nanoseconds>(steady_clock::now() - start).count());
					++stats.waits;
				}

				// A permit guarantees *some* slot completed. Separate queues
				// may finish in a different order from the one we encoded.
				do
				{
					slot = (slot + 1) % slots.size();
				} while (!slots[slot].readers->complete.load(std::memory_order_acquire));

				auto& fs = slots[slot];
				fs.command = command;
				fs.serial = ++stats.acquisitions;
				cache->command = fs.serial;
				cache->trim(false);
				fs.used = 0;
				const auto readers = fs.readers;
				readers->complete.store(false, std::memory_order_relaxed);
				dispatch_semaphore_t sem = framesFree;
				[cmd addCompletedHandler:^(id<MTLCommandBuffer>) {
				  readers->versions.clear();
				  readers->complete.store(true, std::memory_order_release);
				  dispatch_semaphore_signal(sem);
				}];
				return true;
			}

			void ensureSlot()
			{
				if (needsSlot)
				{
					acquire(frameCommand, true);
					needsSlot = false;
				}
			}

			bool buildPipelines(unsigned long colorFormat)
			{
				NSError* error = nil;
				id<MTLLibrary> library = [device newLibraryWithSource:@(kShaderSource) options:nil error:&error];
				if (!library) {
					printf("[METAL ERROR] The GUI shaders did not compile: %s\n",
						error ? error.localizedDescription.UTF8String : "unknown error");
					return false;
				}

				MTLVertexDescriptor* vd = [MTLVertexDescriptor vertexDescriptor];
				vd.attributes[0].format = MTLVertexFormatFloat2;
				vd.attributes[0].offset = offsetof(QuadVertex, x);
				vd.attributes[0].bufferIndex = VERTEX_BUFFER_INDEX;
				vd.attributes[1].format = MTLVertexFormatFloat2;
				vd.attributes[1].offset = offsetof(QuadVertex, u);
				vd.attributes[1].bufferIndex = VERTEX_BUFFER_INDEX;
				vd.attributes[2].format = MTLVertexFormatUChar4Normalized;
				vd.attributes[2].offset = offsetof(QuadVertex, color);
				vd.attributes[2].bufferIndex = VERTEX_BUFFER_INDEX;
				vd.attributes[3].format = MTLVertexFormatFloat2;
				vd.attributes[3].offset = offsetof(QuadVertex, sdfEdge);
				vd.attributes[3].bufferIndex = VERTEX_BUFFER_INDEX;
				vd.layouts[VERTEX_BUFFER_INDEX].stride = sizeof(QuadVertex);

				MTLRenderPipelineDescriptor* pd = [[MTLRenderPipelineDescriptor alloc] init];
				pd.label = @"gamegui";
				pd.vertexFunction = [library newFunctionWithName:@"gui_vertex"];
				pd.fragmentFunction = [library newFunctionWithName:@"gui_fragment"];
				pd.vertexDescriptor = vd;

				MTLRenderPipelineColorAttachmentDescriptor* ca = pd.colorAttachments[0];
				ca.pixelFormat = (MTLPixelFormat)colorFormat;
				ca.blendingEnabled = YES;
				ca.rgbBlendOperation = MTLBlendOperationAdd;
				ca.alphaBlendOperation = MTLBlendOperationAdd;
				ca.sourceRGBBlendFactor = MTLBlendFactorSourceAlpha;
				ca.sourceAlphaBlendFactor = MTLBlendFactorSourceAlpha;

				ca.destinationRGBBlendFactor = MTLBlendFactorOneMinusSourceAlpha;
				ca.destinationAlphaBlendFactor = MTLBlendFactorOneMinusSourceAlpha;
				pipelineAlpha = [device newRenderPipelineStateWithDescriptor:pd error:&error];

				ca.destinationRGBBlendFactor = MTLBlendFactorOne;
				ca.destinationAlphaBlendFactor = MTLBlendFactorOne;
				pipelineAdditive = [device newRenderPipelineStateWithDescriptor:pd error:&error];

				if (!pipelineAlpha || !pipelineAdditive) {
					printf("[METAL ERROR] The GUI pipeline did not build: %s\n",
						error ? error.localizedDescription.UTF8String : "unknown error");
					return false;
				}
				return true;
			}

			// Copies quads into this frame's vertex buffer and binds them;
			// at, when given, gets their offset.
			bool pushVertices(const QuadVertex* v, size_t count, size_t* at = nullptr)
			{
				FrameSlot& fs = slots[slot];
				const size_t bytes = count * sizeof(QuadVertex);
				size_t offset = alignUp(fs.used, VERTEX_OFFSET_ALIGNMENT);

				if (!fs.vertices || offset + bytes > fs.vertices.length) {
					// Draws already recorded keep the old buffer alive.
					size_t capacity = fs.vertices ? fs.vertices.length * 2 : (size_t)INITIAL_VERTEX_BYTES;
					while (capacity < bytes)
						capacity *= 2;
					fs.vertices = [device newBufferWithLength:capacity options:MTLResourceStorageModeShared];
					fs.kept.invalidate();
					fs.reallocated = true;
					if (!fs.vertices)
						return false;
					offset = 0;
				}

				// written over what the slot kept (an immediate draw before
				// render(), say): it no longer holds the kept frame
				if (offset < fs.keptEnd)
					fs.kept.invalidate();
				memcpy((uint8_t*)fs.vertices.contents + offset, v, bytes);
				fs.used = offset + bytes;
				if (at)
					*at = offset;
				[encoder setVertexBuffer:fs.vertices offset:offset atIndex:VERTEX_BUFFER_INDEX];
				return true;
			}

			id<MTLTexture> captureGlass(const BatchInfo& batch, const RenderDevice& owner, Size scale)
			{
				if (!glassTarget || glassTarget.framebufferOnly || glassTarget.textureType != MTLTextureType2D)
					return nil;

				// Reuse one private copy per in-flight command. The render and
				// blit encoders on this command access the copy in draw order.
				const NSUInteger w = glassTarget.width, h = glassTarget.height;
				const auto region = platform_common::glassRegion(batch, owner, scale, (unsigned)w, (unsigned)h);
				if (!region.width || !region.height)
					return nil;
				auto& copy = slots[slot].glassSnapshot;
				if (!copy || copy.width != w || copy.height != h || copy.pixelFormat != glassTarget.pixelFormat)
				{
					auto* desc = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:glassTarget.pixelFormat width:w height:h mipmapped:NO];
					desc.storageMode = MTLStorageModePrivate;
					desc.usage = MTLTextureUsageShaderRead;
					copy = [device newTextureWithDescriptor:desc];
					if (!copy)
						return nil;
				}

				[encoder endEncoding];
				id<MTLBlitCommandEncoder> blit = [frameCommand blitCommandEncoder];
				const MTLOrigin origin = MTLOriginMake(region.x, region.y, 0);
				[blit copyFromTexture:glassTarget
						  sourceSlice:0
						  sourceLevel:0
						 sourceOrigin:origin
						   sourceSize:MTLSizeMake(region.width, region.height, 1)
							toTexture:copy
					 destinationSlice:0
					 destinationLevel:0
					destinationOrigin:origin];
				[blit endEncoding];

				auto* pass = [MTLRenderPassDescriptor renderPassDescriptor];
				pass.colorAttachments[0].texture = glassTarget;
				pass.colorAttachments[0].loadAction = MTLLoadActionLoad;
				pass.colorAttachments[0].storeAction = MTLStoreActionStore;
				encoder = [frameCommand renderCommandEncoderWithDescriptor:pass];
				boundPipeline = nil;
				return blit ? copy : nil;
			}

			void bindState(const RenderDevice& owner, bool additive, Texture* texture, id<MTLTexture> image = nil)
			{
				id<MTLRenderPipelineState> pipeline = additive ? pipelineAdditive : pipelineAlpha;
				if (pipeline != boundPipeline) {
					[encoder setRenderPipelineState:pipeline];
					boundPipeline = pipeline;
				}
				const RenderDevice::ViewPort& vp = owner.getViewport();
				const point pointer = owner.getGlassPointer();
				const float viewport[8] = { (float)vp.w, (float)vp.h, owner.getGlassBlur(), owner.getGlassReflection(),
					pointer.x, pointer.y, 1.f / RenderDevice::glassLightRadius, 0.f };
				[encoder setVertexBytes:viewport length:sizeof(viewport) atIndex:VIEWPORT_BUFFER_INDEX];
				if (!image)
					image = static_cast<TextureMetal*>(texture)->bind(slots[slot].readers->versions, slots[slot].serial);
				[encoder setFragmentTexture:image atIndex:0];
				[encoder setFragmentSamplerState:sampler atIndex:0];
			}

			void runCallback(const RenderCallbackInfo& callback)
			{
				if (callback.window && callback.afterRenderCallback)
				{
					callback.afterRenderCallback(callback.window, callback.dest, callback.clip);
					boundPipeline = nil;
				}
			}

			void draw(size_t quadCount)
			{
				[encoder drawIndexedPrimitives:MTLPrimitiveTypeTriangle
					indexCount:quadCount * platform_common::INDICES_PER_QUAD
					indexType:MTLIndexTypeUInt16
					indexBuffer:indexBuffer
					indexBufferOffset:0];
			}
		};

		RenderDeviceMetal::RenderDeviceMetal(filesystem_ptr fs, void* mtl_device, unsigned long color_pixel_format,
			unsigned int frames_in_flight)
			: m_filesystem(fs)
			, m_impl(new Impl)
		{
			viewport.x = viewport.y = 0;
			viewport.w = 1024;
			viewport.h = 768;

			Impl& m = *m_impl;
			m.device = (__bridge id<MTLDevice>)mtl_device;
			m.framesInFlight = frames_in_flight ? frames_in_flight : 1;
			m.textureSpareLimit = m.framesInFlight;
			// Keep a full rotation of commands plus the edit that can happen
			// before the first draw acquires its slot.
			m.cache->idleLimit = static_cast<uint64_t>(m.framesInFlight) + 1;
			m.slots.resize(m.framesInFlight);
			m.slot = m.framesInFlight - 1;
			m.framesFree = dispatch_semaphore_create(m.framesInFlight);

			if (!m.device) {
				printf("[METAL ERROR] No Metal device; nothing will be drawn.\n");
				return;
			}

			if (!m.buildPipelines(color_pixel_format)) {
				m.pipelineAlpha = nil;
				m.pipelineAdditive = nil;
				return;
			}

			MTLSamplerDescriptor* sd = [[MTLSamplerDescriptor alloc] init];
			sd.minFilter = MTLSamplerMinMagFilterNearest;
			sd.magFilter = MTLSamplerMinMagFilterNearest;
			sd.sAddressMode = MTLSamplerAddressModeClampToEdge;
			sd.tAddressMode = MTLSamplerAddressModeClampToEdge;
			m.sampler = [m.device newSamplerStateWithDescriptor:sd];

			std::vector<uint16_t> indices(platform_common::MAX_QUADS_PER_DRAW * platform_common::INDICES_PER_QUAD);
			platform_common::fillQuadIndices(indices.data(), platform_common::MAX_QUADS_PER_DRAW);
			m.indexBuffer = [m.device newBufferWithBytes:indices.data()
				length:indices.size() * sizeof(uint16_t)
				options:MTLResourceStorageModeShared];
		}

		RenderDeviceMetal::~RenderDeviceMetal()
		{
			// Wait for every frame still on the GPU: their completion handlers
			// signal the semaphore, which must be back at its initial value
			// before it is released.
			Impl& m = *m_impl;
			for (unsigned int i = 0; i < m.framesInFlight; ++i)
				dispatch_semaphore_wait(m.framesFree, DISPATCH_TIME_FOREVER);
			for (unsigned int i = 0; i < m.framesInFlight; ++i)
				dispatch_semaphore_signal(m.framesFree);
		}

		bool RenderDeviceMetal::isValid() const
		{
			return m_impl->pipelineAlpha != nil;
		}

		void RenderDeviceMetal::beginFrame(void* command_buffer, void* encoder)
		{
			// Let the CPU prepare glyphs and quads while an older command
			// finishes. An empty pass needs no vertex buffer or readers.
			m_impl->frameCommand = (__bridge id<MTLCommandBuffer>)command_buffer;
			m_impl->needsSlot = command_buffer != nullptr;
			m_impl->glassTarget = nil;
			m_impl->encoder = command_buffer ? (__bridge id<MTLRenderCommandEncoder>)encoder : nil;
			m_impl->boundPipeline = nil;
		}

		bool RenderDeviceMetal::tryBeginFrame(void* command_buffer, void* encoder)
		{
			if (!command_buffer || !encoder || m_impl->encoder || !m_impl->acquire((__bridge id<MTLCommandBuffer>)command_buffer, false))
				return false;
			m_impl->frameCommand = (__bridge id<MTLCommandBuffer>)command_buffer;
			m_impl->needsSlot = false;
			m_impl->glassTarget = nil;
			m_impl->encoder = (__bridge id<MTLRenderCommandEncoder>)encoder;
			m_impl->boundPipeline = nil;
			return true;
		}

		void RenderDeviceMetal::setGlassTarget(void* texture)
		{
			m_impl->glassTarget = (__bridge id<MTLTexture>)texture;
		}

		RenderDeviceMetal::FrameStats RenderDeviceMetal::frameStats() const
		{
			return m_impl->stats;
		}

		void RenderDeviceMetal::setTextureSpareLimit(unsigned int limit)
		{
			m_impl->textureSpareLimit = limit;
		}

		void RenderDeviceMetal::setTextureSpareIdleLimit(unsigned int commands)
		{
			m_impl->cache->idleLimit = commands;
		}

		void RenderDeviceMetal::trimTextureSpares()
		{
			m_impl->cache->trim(true);
		}

		RenderDeviceMetal::TextureMemoryStats RenderDeviceMetal::textureMemoryStats() const
		{
			const auto& cache = *m_impl->cache;
			TextureMemoryStats stats;
			stats.liveBytes = cache.usage->bytes.load(std::memory_order_relaxed);
			stats.liveVersions = cache.usage->versions.load(std::memory_order_relaxed);
			stats.peakBytes = cache.usage->peak;
			stats.allocations = cache.usage->allocations;
			for (const auto& weak : cache.pages)
			{
				if (const auto page = weak.lock())
				{
					stats.spareVersions += page->copies.size();
					for (const auto& copy : page->copies)
						stats.spareBytes += copy->bytes;
				}
			}
			return stats;
		}

		void RenderDeviceMetal::endFrame()
		{
			m_impl->frameCommand = nil;
			m_impl->needsSlot = false;
			m_impl->glassTarget = nil;
			m_impl->encoder = nil;
			m_impl->boundPipeline = nil;
		}

		void* RenderDeviceMetal::currentEncoder() const
		{
			return (__bridge void*)m_impl->encoder;
		}

		TexturePtr RenderDeviceMetal::createTexture(const void* data, size_t size, unsigned int width, unsigned int height, Texture::PixelFormat format)
		{
			if (!m_impl->device)
				return TexturePtr();
			auto texture = std::make_shared<TextureMetal>(*this, m_impl->textureSpareLimit, m_impl->cache);
			if (!texture->init(m_impl->device, data, size, width, height, format))
				return TexturePtr();
			return texture;
		}

		TexturePtr RenderDeviceMetal::createTexture(const std::string& filename)
		{
			if (!m_impl->device || !m_filesystem)
				return TexturePtr();

			std::vector<uint8_t> rgba;
			unsigned int width = 0, height = 0;
			if (!platform_common::loadImageFile(*m_filesystem, filename, rgba, width, height))
				return TexturePtr();

			auto texture = std::make_shared<TextureMetal>(*this, m_impl->textureSpareLimit, m_impl->cache);
			if (!texture->init(m_impl->device, rgba.data(), rgba.size(), width, height, Texture::PF_RGBA8888))
				return TexturePtr();
			texture->setSource(filename);
			return texture;
		}

		void RenderDeviceMetal::renderImmediate(const QuadInfo& q, Texture* texture, bool isAdditive)
		{
			Impl& m = *m_impl;
			if (!m.encoder || !m.pipelineAlpha || !texture)
				return;

			m.ensureSlot();
			QuadVertex vertices[platform_common::VERTICES_PER_QUAD];
			QuadVertex* v = vertices;
			platform_common::fillQuadVertices(q, v, 1.f, 1.f, m_pixelScale);

			m.bindState(*this, isAdditive, texture);
			if (m.pushVertices(vertices, platform_common::VERTICES_PER_QUAD))
				m.draw(1);
		}

		void RenderDeviceMetal::render(const Batches& batches, const Quads& quads, size_t num_batches, Size scale)
		{
			Impl& m = *m_impl;
			const unsigned version = takeFrameVersion();
			if (!m.encoder || !m.pipelineAlpha || !num_batches)
				return;

			// Empty batches can still have callbacks. Let an immediate draw
			// from a callback acquire the slot if it needs one.
			size_t b = 0;
			while (b < num_batches && !batches[b].captureGlass && (!batches[b].texture || !batches[b].numQuads))
			{
				m.runCallback(batches[b].callbackInfo);
				++b;
			}
			if (b == num_batches)
				return;

			m.ensureSlot();
			// The same frame as when this slot last filled its vertices: draw
			// them again. Only from the start of the slot's buffer, so a
			// second render() in a frame fills its own.
			Impl::FrameSlot& fs = m.slots[m.slot];
			const bool first = fs.used == 0;
			bool reuse = first && fs.vertices && fs.kept.matches(version, scale.width, scale.height, m_pixelScale);
			// filling from the slot's start: what it fills may be kept
			const bool recording = first && !reuse;
			if (reuse)
				fs.used = fs.keptEnd;
			else if (recording)
				fs.drawOffsets.clear();
			fs.reallocated = false;
			size_t draw = 0;

			id<MTLTexture> snapshot = nil;
			for (; b < num_batches; ++b)
			{
				const BatchInfo& batch = batches[b];
				if (batch.captureGlass)
					snapshot = m.captureGlass(batch, *this, scale);
				if (batch.texture && batch.numQuads)
				{
					m.bindState(*this, batch.isAdditiveBlend, batch.texture, batch.sampleGlass ? snapshot : nil);

					// One draw reaches MAX_QUADS_PER_DRAW quads through 16-bit
					// indices; a larger batch takes several.
					const QuadInfo* quad = &quads[batch.startQuad];
					size_t remaining = batch.numQuads;
					while (remaining > 0)
					{
						const size_t count = remaining < (size_t)platform_common::MAX_QUADS_PER_DRAW
							? remaining : (size_t)platform_common::MAX_QUADS_PER_DRAW;

						if (reuse && draw < fs.drawOffsets.size())
						{
							[m.encoder setVertexBuffer:fs.vertices offset:fs.drawOffsets[draw] atIndex:VERTEX_BUFFER_INDEX];
							quad += count;
						}
						else
						{
							// not what was kept after all: fill from here on
							reuse = false;
							m.scratch.resize(count * platform_common::VERTICES_PER_QUAD);
							QuadVertex* v = m.scratch.data();
							for (size_t i = 0; i < count; ++i, ++quad)
								platform_common::fillQuadVertices(*quad, v, scale.width, scale.height, m_pixelScale);

							size_t at = 0;
							if (!m.pushVertices(m.scratch.data(), m.scratch.size(), &at))
								return;
							if (recording)
								fs.drawOffsets.push_back(at);
						}
						m.draw(count);
						++draw;
						remaining -= count;
					}
				}

				m.runCallback(batch.callbackInfo);
			}

			if (reuse && draw == fs.drawOffsets.size())
				++m_vertexReuses;
			else if (recording && !fs.reallocated)
			{
				fs.kept.keep(version, scale.width, scale.height, m_pixelScale);
				fs.keptEnd = fs.used;
			}
			else if (first)
				fs.kept.invalidate();	// partly kept, partly filled
			// a later render() in the frame filled after keptEnd: what the
			// first one kept stays (a new buffer already dropped it)
		}
	}
}
