// Vulkan render device.

#include "../renderer_vulkan.h"
#include "../common/image_decode.h"
#include "../common/quad_vertices.h"
#include "gui_shaders_spv.h"

#include <algorithm>
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <functional>
#include <utility>
#include <vector>

namespace gui
{
	namespace vulkan_platform
	{
		using platform_common::QuadVertex;

		namespace
		{
			enum
			{
				INITIAL_VERTEX_BYTES = 256 * 1024,
				SETS_PER_DESCRIPTOR_POOL = 256,
			};

			struct PushConstants
			{
				float viewportSize[2];
				float glassBlur;
				float glassReflection;
				float glassPointer[2];
				float invLightRadius;
			};

			const char* resultString(VkResult r)
			{
				switch (r) {
				case VK_SUCCESS: return "VK_SUCCESS";
				case VK_ERROR_OUT_OF_HOST_MEMORY: return "VK_ERROR_OUT_OF_HOST_MEMORY";
				case VK_ERROR_OUT_OF_DEVICE_MEMORY: return "VK_ERROR_OUT_OF_DEVICE_MEMORY";
				case VK_ERROR_DEVICE_LOST: return "VK_ERROR_DEVICE_LOST";
				case VK_ERROR_OUT_OF_POOL_MEMORY: return "VK_ERROR_OUT_OF_POOL_MEMORY";
				case VK_ERROR_FRAGMENTED_POOL: return "VK_ERROR_FRAGMENTED_POOL";
				default: return "VkResult error";
				}
			}

			bool check(VkResult r, const char* what)
			{
				if (r == VK_SUCCESS)
					return true;
				printf("[VULKAN ERROR] %s failed: %s (%d)\n", what, resultString(r), (int)r);
				return false;
			}

			struct ImageResources
			{
				uint64_t lastUse = 0;
				VkImage image = VK_NULL_HANDLE;
				VkDeviceMemory memory = VK_NULL_HANDLE;
				VkImageView view = VK_NULL_HANDLE;
				VkDescriptorPool pool = VK_NULL_HANDLE;
				VkDescriptorSet set = VK_NULL_HANDLE;
			};

			struct Buffer
			{
				VkBuffer buffer = VK_NULL_HANDLE;
				VkDeviceMemory memory = VK_NULL_HANDLE;
				void* mapped = nullptr;
				VkDeviceSize size = 0;
			};
		}

		struct RenderDeviceVulkan::Impl
		{
			VulkanInitInfo info;
			VkPhysicalDeviceMemoryProperties memoryProperties = {};
			/// Image views may map components other than one to one.
			bool componentSwizzle = true;

			VkDescriptorSetLayout setLayout = VK_NULL_HANDLE;
			VkPipelineLayout pipelineLayout = VK_NULL_HANDLE;
			VkPipeline pipelineAlpha = VK_NULL_HANDLE;
			VkPipeline pipelineAdditive = VK_NULL_HANDLE;
			VkSampler sampler = VK_NULL_HANDLE;
			std::vector<VkDescriptorPool> descriptorPools;
			Buffer indexBuffer;

			VkCommandPool uploadPool = VK_NULL_HANDLE;
			struct Upload
			{
				VkImage image;
				bool initial;
				VkBufferImageCopy region;
				std::vector<uint8_t> pixels;
			};
			std::vector<Upload> uploads;
			UploadStats stats;
			bool uploadFailed = false;

			struct FrameSlot
			{
				VkCommandBuffer uploadCmd = VK_NULL_HANDLE;
				Buffer staging;
				Buffer vertices;
				ImageResources glass;
				VkExtent2D glassExtent{};
				VkFormat glassFormat = VK_FORMAT_UNDEFINED;
				VkDeviceSize used = 0;
				// The GUI vertices the last render() in this slot filled:
				// where each draw's start, and where they end. Drawn again
				// as they are while the frame version stays the same.
				platform_common::KeptVertices kept;
				std::vector<VkDeviceSize> drawOffsets;
				VkDeviceSize keptEnd = 0;
				// a new buffer was made: offsets recorded before it are gone
				bool reallocated = false;
				// Objects the frames recorded in this slot may still use; they
				// are destroyed when the slot comes round again.
				std::vector<std::function<void()> > garbage;
			};
			std::vector<FrameSlot> slots;
			uint32_t slot = 0;
			uint64_t frameSerial = 0;

			// Valid between beginFrame() and endFrame().
			VkCommandBuffer cmd = VK_NULL_HANDLE;
			VkExtent2D extent = { 0, 0 };
			struct GlassTarget
			{
				VkImage image = VK_NULL_HANDLE;
				VkFormat format = VK_FORMAT_UNDEFINED;
				VkFramebuffer framebuffer = VK_NULL_HANDLE;
				VkRenderPass loadPass = VK_NULL_HANDLE;
				VkImageLayout finalLayout = VK_IMAGE_LAYOUT_UNDEFINED;
			} target;
			VkDescriptorSet captureGlass(const platform_common::GlassRegion& region);
			VkPipeline boundPipeline = VK_NULL_HANDLE;
			bool stateDirty = true;
			std::vector<QuadVertex> scratch;

			VkDevice device() const { return info.device; }
			const VkAllocationCallbacks* alloc() const { return info.allocator; }

			uint32_t findMemoryType(uint32_t typeBits, VkMemoryPropertyFlags flags) const
			{
				for (uint32_t i = 0; i < memoryProperties.memoryTypeCount; ++i)
					if ((typeBits & (1u << i)) && (memoryProperties.memoryTypes[i].propertyFlags & flags) == flags)
						return i;
				return UINT32_MAX;
			}

			// Destroys something once no frame in flight can use it.
			void retire(std::function<void()> destroy)
			{
				if (frameSerial)
					slots[slot].garbage.push_back(std::move(destroy));
				else
					destroy();
			}

			void flush(FrameSlot& fs)
			{
				for (auto& destroy : fs.garbage)
					destroy();
				fs.garbage.clear();
			}

			bool createBuffer(VkDeviceSize size, VkBufferUsageFlags usage, Buffer& out)
			{
				VkBufferCreateInfo bci = { VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO };
				bci.size = size;
				bci.usage = usage;
				bci.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
				if (!check(vkCreateBuffer(device(), &bci, alloc(), &out.buffer), "vkCreateBuffer"))
					return false;

				VkMemoryRequirements req;
				vkGetBufferMemoryRequirements(device(), out.buffer, &req);

				VkMemoryAllocateInfo mai = { VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO };
				mai.allocationSize = req.size;
				mai.memoryTypeIndex = findMemoryType(req.memoryTypeBits,
					VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
				if (mai.memoryTypeIndex == UINT32_MAX
					|| !check(vkAllocateMemory(device(), &mai, alloc(), &out.memory), "vkAllocateMemory")
					|| !check(vkBindBufferMemory(device(), out.buffer, out.memory, 0), "vkBindBufferMemory")
					|| !check(vkMapMemory(device(), out.memory, 0, VK_WHOLE_SIZE, 0, &out.mapped), "vkMapMemory"))
				{
					destroyBuffer(out);
					return false;
				}
				out.size = size;
				return true;
			}

			void destroyBuffer(Buffer& b)
			{
				if (b.buffer) vkDestroyBuffer(device(), b.buffer, alloc());
				if (b.memory) vkFreeMemory(device(), b.memory, alloc());
				b = Buffer();
			}

			void retireBuffer(Buffer& b)
			{
				Buffer old = b;
				b = Buffer();
				retire([this, old]() mutable { destroyBuffer(old); });
			}

			VkShaderModule createShader(const uint32_t* code, size_t bytes)
			{
				VkShaderModuleCreateInfo ci = { VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO };
				ci.codeSize = bytes;
				ci.pCode = code;
				VkShaderModule module = VK_NULL_HANDLE;
				check(vkCreateShaderModule(device(), &ci, alloc(), &module), "vkCreateShaderModule");
				return module;
			}

			bool createPipelines()
			{
				VkDescriptorSetLayoutBinding binding = {};
				binding.binding = 0;
				binding.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
				binding.descriptorCount = 1;
				binding.stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;

				VkDescriptorSetLayoutCreateInfo slci = { VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO };
				slci.bindingCount = 1;
				slci.pBindings = &binding;
				if (!check(vkCreateDescriptorSetLayout(device(), &slci, alloc(), &setLayout), "vkCreateDescriptorSetLayout"))
					return false;

				VkPushConstantRange range = {};
				range.stageFlags = VK_SHADER_STAGE_VERTEX_BIT;
				range.size = sizeof(PushConstants);

				VkPipelineLayoutCreateInfo plci = { VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO };
				plci.setLayoutCount = 1;
				plci.pSetLayouts = &setLayout;
				plci.pushConstantRangeCount = 1;
				plci.pPushConstantRanges = &range;
				if (!check(vkCreatePipelineLayout(device(), &plci, alloc(), &pipelineLayout), "vkCreatePipelineLayout"))
					return false;

				VkShaderModule vs = createShader(gui_vert_spv, sizeof(gui_vert_spv));
				VkShaderModule fs = createShader(gui_frag_spv, sizeof(gui_frag_spv));
				bool ok = vs && fs;

				if (ok)
				{
					VkPipelineShaderStageCreateInfo stages[2] = {};
					stages[0].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
					stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
					stages[0].module = vs;
					stages[0].pName = "main";
					stages[1].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
					stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
					stages[1].module = fs;
					stages[1].pName = "main";

					VkVertexInputBindingDescription vb = {};
					vb.binding = 0;
					vb.stride = sizeof(QuadVertex);
					vb.inputRate = VK_VERTEX_INPUT_RATE_VERTEX;

					VkVertexInputAttributeDescription attrs[4] = {};
					attrs[0].location = 0; attrs[0].format = VK_FORMAT_R32G32_SFLOAT; attrs[0].offset = offsetof(QuadVertex, x);
					attrs[1].location = 1; attrs[1].format = VK_FORMAT_R32G32_SFLOAT; attrs[1].offset = offsetof(QuadVertex, u);
					attrs[2].location = 2; attrs[2].format = VK_FORMAT_R8G8B8A8_UNORM; attrs[2].offset = offsetof(QuadVertex, color);
					attrs[3].location = 3; attrs[3].format = VK_FORMAT_R32G32_SFLOAT; attrs[3].offset = offsetof(QuadVertex, sdfEdge);

					VkPipelineVertexInputStateCreateInfo vi = { VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO };
					vi.vertexBindingDescriptionCount = 1;
					vi.pVertexBindingDescriptions = &vb;
					vi.vertexAttributeDescriptionCount = 4;
					vi.pVertexAttributeDescriptions = attrs;

					VkPipelineInputAssemblyStateCreateInfo ia = { VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO };
					ia.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;

					VkPipelineViewportStateCreateInfo vp = { VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO };
					vp.viewportCount = 1;
					vp.scissorCount = 1;

					VkPipelineRasterizationStateCreateInfo rs = { VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO };
					rs.polygonMode = VK_POLYGON_MODE_FILL;
					rs.cullMode = VK_CULL_MODE_NONE;
					rs.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
					rs.lineWidth = 1.f;

					VkPipelineMultisampleStateCreateInfo ms = { VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO };
					ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;

					VkPipelineDepthStencilStateCreateInfo ds = { VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO };
					ds.depthTestEnable = VK_FALSE;
					ds.depthWriteEnable = VK_FALSE;

					VkPipelineColorBlendAttachmentState blend = {};
					blend.blendEnable = VK_TRUE;
					blend.srcColorBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA;
					blend.srcAlphaBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA;
					blend.colorBlendOp = VK_BLEND_OP_ADD;
					blend.alphaBlendOp = VK_BLEND_OP_ADD;
					blend.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT
						| VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;

					VkPipelineColorBlendStateCreateInfo cb = { VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO };
					cb.attachmentCount = 1;
					cb.pAttachments = &blend;

					const VkDynamicState dynamic[] = { VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR };
					VkPipelineDynamicStateCreateInfo dyn = { VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO };
					dyn.dynamicStateCount = 2;
					dyn.pDynamicStates = dynamic;

					VkGraphicsPipelineCreateInfo pci = { VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO };
					pci.stageCount = 2;
					pci.pStages = stages;
					pci.pVertexInputState = &vi;
					pci.pInputAssemblyState = &ia;
					pci.pViewportState = &vp;
					pci.pRasterizationState = &rs;
					pci.pMultisampleState = &ms;
					pci.pDepthStencilState = &ds;
					pci.pColorBlendState = &cb;
					pci.pDynamicState = &dyn;
					pci.layout = pipelineLayout;
					pci.renderPass = info.renderPass;
					pci.subpass = info.subpass;

					blend.dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
					blend.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
					ok = check(vkCreateGraphicsPipelines(device(), VK_NULL_HANDLE, 1, &pci, alloc(), &pipelineAlpha), "vkCreateGraphicsPipelines");

					blend.dstColorBlendFactor = VK_BLEND_FACTOR_ONE;
					blend.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
					ok = ok && check(vkCreateGraphicsPipelines(device(), VK_NULL_HANDLE, 1, &pci, alloc(), &pipelineAdditive), "vkCreateGraphicsPipelines");
				}

				if (vs) vkDestroyShaderModule(device(), vs, alloc());
				if (fs) vkDestroyShaderModule(device(), fs, alloc());
				return ok;
			}

			bool createUploadContext()
			{
				VkCommandPoolCreateInfo cpci = { VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO };
				cpci.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT | VK_COMMAND_POOL_CREATE_TRANSIENT_BIT;
				cpci.queueFamilyIndex = info.queueFamily;
				if (!check(vkCreateCommandPool(device(), &cpci, alloc(), &uploadPool), "vkCreateCommandPool"))
					return false;

				VkCommandBufferAllocateInfo cbai = { VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO };
				cbai.commandPool = uploadPool;
				cbai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
				cbai.commandBufferCount = 1;
				for (auto& fs : slots)
					if (!check(vkAllocateCommandBuffers(device(), &cbai, &fs.uploadCmd), "vkAllocateCommandBuffers"))
						return false;
				return true;
			}

			VkDescriptorSet allocateSet(VkDescriptorPool& pool_out)
			{
				VkDescriptorSetAllocateInfo dsai = { VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO };
				dsai.descriptorSetCount = 1;
				dsai.pSetLayouts = &setLayout;

				VkDescriptorSet set = VK_NULL_HANDLE;
				if (!descriptorPools.empty()) {
					dsai.descriptorPool = descriptorPools.back();
					if (vkAllocateDescriptorSets(device(), &dsai, &set) == VK_SUCCESS) {
						pool_out = dsai.descriptorPool;
						return set;
					}
				}
				// Earlier pools may have room again after frees.
				for (size_t i = 0; i + 1 < descriptorPools.size(); ++i) {
					dsai.descriptorPool = descriptorPools[i];
					if (vkAllocateDescriptorSets(device(), &dsai, &set) == VK_SUCCESS) {
						pool_out = dsai.descriptorPool;
						return set;
					}
				}

				VkDescriptorPoolSize size = { VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, SETS_PER_DESCRIPTOR_POOL };
				VkDescriptorPoolCreateInfo dpci = { VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO };
				dpci.flags = VK_DESCRIPTOR_POOL_CREATE_FREE_DESCRIPTOR_SET_BIT;
				dpci.maxSets = SETS_PER_DESCRIPTOR_POOL;
				dpci.poolSizeCount = 1;
				dpci.pPoolSizes = &size;
				VkDescriptorPool pool = VK_NULL_HANDLE;
				if (!check(vkCreateDescriptorPool(device(), &dpci, alloc(), &pool), "vkCreateDescriptorPool"))
					return VK_NULL_HANDLE;
				descriptorPools.push_back(pool);

				dsai.descriptorPool = pool;
				if (!check(vkAllocateDescriptorSets(device(), &dsai, &set), "vkAllocateDescriptorSets"))
					return VK_NULL_HANDLE;
				pool_out = pool;
				return set;
			}

			// Keep an owned snapshot until endFrame, even for updates between frames.
			void enqueue(VkImage image, bool initial, std::vector<uint8_t> pixels,
				uint32_t x, uint32_t y, uint32_t width, uint32_t height)
			{
				VkBufferImageCopy region = {};
				region.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
				region.imageSubresource.layerCount = 1;
				region.imageOffset = { static_cast<int32_t>(x), static_cast<int32_t>(y), 0 };
				region.imageExtent = { width, height, 1 };
				uploads.push_back({ image, initial, region, std::move(pixels) });
			}

			static void recordCopy(VkCommandBuffer uploadCmd, VkBuffer staging, const Upload& upload)
			{
				VkImageMemoryBarrier barrier = { VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER };
				barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
				barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
				barrier.image = upload.image;
				barrier.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
				barrier.subresourceRange.levelCount = 1;
				barrier.subresourceRange.layerCount = 1;

				// An append preserves previous glyphs. Order it after reads by
				// earlier frames and any writes earlier in this batch.
				barrier.oldLayout = upload.initial ? VK_IMAGE_LAYOUT_UNDEFINED : VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
				barrier.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
				VkPipelineStageFlags src = VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT;
				if (!upload.initial)
				{
					src = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT;
					barrier.srcAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT;
				}
				barrier.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
				vkCmdPipelineBarrier(uploadCmd, src, VK_PIPELINE_STAGE_TRANSFER_BIT,
					0, 0, nullptr, 0, nullptr, 1, &barrier);
				vkCmdCopyBufferToImage(uploadCmd, staging, upload.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &upload.region);

				barrier.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
				barrier.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
				barrier.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
				barrier.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
				vkCmdPipelineBarrier(uploadCmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
					0, 0, nullptr, 0, nullptr, 1, &barrier);
			}

			// Each slot owns a reusable staging buffer and command buffer.
			// The host fence for the following draw also covers this submission.
			bool submitUploads(FrameSlot& fs)
			{
				if (uploads.empty())
					return true;

				VkDeviceSize bytes = 0;
				for (auto& upload : uploads)
				{
					// Eight bytes covers every native texel size, even after an odd A8 row.
					upload.region.bufferOffset = (bytes + 7) & ~VkDeviceSize(7);
					bytes = upload.region.bufferOffset + upload.pixels.size();
				}
				if (fs.staging.size < bytes)
				{
					destroyBuffer(fs.staging);
					if (!createBuffer((std::max)(bytes, VkDeviceSize(65536)), VK_BUFFER_USAGE_TRANSFER_SRC_BIT, fs.staging))
						return false;
					++stats.stagingAllocations;
				}

				VkCommandBufferBeginInfo bi = { VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO };
				bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
				if (!check(vkBeginCommandBuffer(fs.uploadCmd, &bi), "vkBeginCommandBuffer"))
					return false;
				uint64_t payload = 0;
				for (const auto& upload : uploads)
				{
					auto* dst = static_cast<uint8_t*>(fs.staging.mapped) + upload.region.bufferOffset;
					memcpy(dst, upload.pixels.data(), upload.pixels.size());
					payload += upload.pixels.size();
					recordCopy(fs.uploadCmd, fs.staging.buffer, upload);
				}
				if (!check(vkEndCommandBuffer(fs.uploadCmd), "vkEndCommandBuffer"))
					return false;
				VkSubmitInfo si = { VK_STRUCTURE_TYPE_SUBMIT_INFO };
				si.commandBufferCount = 1;
				si.pCommandBuffers = &fs.uploadCmd;
				if (!check(vkQueueSubmit(info.queue, 1, &si, VK_NULL_HANDLE), "vkQueueSubmit"))
					return false;

				stats.bytes += payload;
				stats.copies += uploads.size();
				++stats.submissions;
				uploads.clear();
				return true;
			}

			// at, when given, gets the offset the vertices were copied to.
			bool pushVertices(const QuadVertex* v, size_t count, VkDeviceSize* at = nullptr)
			{
				FrameSlot& fs = slots[slot];
				const VkDeviceSize bytes = count * sizeof(QuadVertex);

				if (!fs.vertices.buffer || fs.used + bytes > fs.vertices.size) {
					// Draws already recorded in this frame keep using the old
					// buffer until the slot comes round again.
					VkDeviceSize capacity = fs.vertices.buffer ? fs.vertices.size * 2 : (VkDeviceSize)INITIAL_VERTEX_BYTES;
					while (capacity < bytes)
						capacity *= 2;
					if (fs.vertices.buffer)
						retireBuffer(fs.vertices);
					fs.kept.invalidate();
					fs.reallocated = true;
					if (!createBuffer(capacity, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT, fs.vertices))
						return false;
					fs.used = 0;
				}

				// written over what the slot kept (an immediate draw before
				// render(), say): it no longer holds the kept frame
				if (fs.used < fs.keptEnd)
					fs.kept.invalidate();
				memcpy((uint8_t*)fs.vertices.mapped + fs.used, v, (size_t)bytes);
				vkCmdBindVertexBuffers(cmd, 0, 1, &fs.vertices.buffer, &fs.used);
				if (at)
					*at = fs.used;
				fs.used += bytes;
				return true;
			}

			void setFrameState()
			{
				VkViewport viewport = {};
				viewport.width = (float)extent.width;
				viewport.height = (float)extent.height;
				viewport.maxDepth = 1.f;
				vkCmdSetViewport(cmd, 0, 1, &viewport);

				VkRect2D scissor = {};
				scissor.extent = extent;
				vkCmdSetScissor(cmd, 0, 1, &scissor);

				vkCmdBindIndexBuffer(cmd, indexBuffer.buffer, 0, VK_INDEX_TYPE_UINT16);
				boundPipeline = VK_NULL_HANDLE;
				stateDirty = false;
			}

			void bindState(const RenderDevice& owner, bool additive, VkDescriptorSet set);

			void draw(size_t quadCount)
			{
				vkCmdDrawIndexed(cmd, (uint32_t)(quadCount * platform_common::INDICES_PER_QUAD), 1, 0, 0, 0);
			}
		};

		class TextureVulkan : public Texture
		{
		public:
			TextureVulkan(RenderDevice& owner, RenderDeviceVulkan::Impl& impl) : Texture(owner), m_impl(impl) {}

			~TextureVulkan()
			{
				release();
			}

			bool init(const void* data, size_t size, unsigned int width, unsigned int height, PixelFormat format)
			{
				if (!width || !height)
					return false;

				// Formats the device cannot store are widened to RGBA8.
				std::vector<uint8_t> pixels;
				VkFormat native;
				bool alphaOnly;
				if (nativeFormat(format, native, alphaOnly))
				{
					if (!platform_common::copyPixels(data, size, width, height, format, pixels))
						return false;
					return upload(std::move(pixels), width, height, format);
				}
				if (!platform_common::convertToRGBA8(data, size, width, height, format, pixels))
					return false;
				return upload(std::move(pixels), width, height, PF_RGBA8888);
			}

			// Puts the pixels, tightly packed rows of a native format, in a
			// new image. The old one, which a frame in flight may still
			// sample, is destroyed later.
			bool upload(std::vector<uint8_t> pixels, unsigned int width, unsigned int height, PixelFormat format)
			{
				RenderDeviceVulkan::Impl& m = m_impl;
				VkFormat native;
				bool alphaOnly;
				if (!nativeFormat(format, native, alphaOnly))
					return false;

				ImageResources r;
				if (!createImage(m, r, width, height, native, alphaOnly))
					return false;
				release();
				m_res = r;
				++m.stats.images;
				m.enqueue(r.image, true, std::move(pixels), 0, 0, width, height);
				m_size.width = (float)width;
				m_size.height = (float)height;
				m_format = format;
				return true;
			}

			static bool createImage(RenderDeviceVulkan::Impl& m, ImageResources& r, uint32_t width, uint32_t height, VkFormat native, bool alphaOnly)
			{
				VkDevice dev = m.device();
				VkImageCreateInfo ici = { VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO };
				ici.imageType = VK_IMAGE_TYPE_2D;
				ici.format = native;
				ici.extent.width = width;
				ici.extent.height = height;
				ici.extent.depth = 1;
				ici.mipLevels = 1;
				ici.arrayLayers = 1;
				ici.samples = VK_SAMPLE_COUNT_1_BIT;
				ici.tiling = VK_IMAGE_TILING_OPTIMAL;
				ici.usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
				ici.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
				ici.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;

				if (!check(vkCreateImage(dev, &ici, m.alloc(), &r.image), "vkCreateImage"))
					return false;

				VkMemoryRequirements req;
				vkGetImageMemoryRequirements(dev, r.image, &req);
				VkMemoryAllocateInfo mai = { VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO };
				mai.allocationSize = req.size;
				mai.memoryTypeIndex = m.findMemoryType(req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
				if (mai.memoryTypeIndex == UINT32_MAX)
					mai.memoryTypeIndex = m.findMemoryType(req.memoryTypeBits, 0);

				bool ok = mai.memoryTypeIndex != UINT32_MAX;
				if (ok)
					ok = check(vkAllocateMemory(dev, &mai, m.alloc(), &r.memory), "vkAllocateMemory");
				if (ok)
					ok = check(vkBindImageMemory(dev, r.image, r.memory, 0), "vkBindImageMemory");

				if (ok) {
					VkImageViewCreateInfo vci = { VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO };
					vci.image = r.image;
					vci.viewType = VK_IMAGE_VIEW_TYPE_2D;
					vci.format = native;
					if (alphaOnly)
						vci.components = { VK_COMPONENT_SWIZZLE_ONE, VK_COMPONENT_SWIZZLE_ONE,
							VK_COMPONENT_SWIZZLE_ONE, VK_COMPONENT_SWIZZLE_R };
					vci.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
					vci.subresourceRange.levelCount = 1;
					vci.subresourceRange.layerCount = 1;
					ok = check(vkCreateImageView(dev, &vci, m.alloc(), &r.view), "vkCreateImageView");
				}

				if (ok) {
					r.set = m.allocateSet(r.pool);
					ok = r.set != VK_NULL_HANDLE;
				}

				if (ok) {
					VkDescriptorImageInfo dii = {};
					dii.sampler = m.sampler;
					dii.imageView = r.view;
					dii.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
					VkWriteDescriptorSet w = { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET };
					w.dstSet = r.set;
					w.descriptorCount = 1;
					w.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
					w.pImageInfo = &dii;
					vkUpdateDescriptorSets(dev, 1, &w, 0, nullptr);
				}

				if (!ok) {
					destroy(m, r);
					return false;
				}

				return true;
			}

			/// The Vulkan format that stores format as it is, when the device
			/// can sample it. alphaOnly: a single channel read through the
			/// view's swizzle as white with that alpha.
			bool nativeFormat(PixelFormat format, VkFormat& out, bool& alphaOnly) const
			{
				alphaOnly = false;
				switch (format) {
				case PF_RGBA8888:	out = VK_FORMAT_R8G8B8A8_UNORM; break;
				case PF_R8:			out = VK_FORMAT_R8_UNORM; break;
				case PF_RG8:		out = VK_FORMAT_R8G8_UNORM; break;
				case PF_R16F:		out = VK_FORMAT_R16_SFLOAT; break;
				case PF_RGBA16F:	out = VK_FORMAT_R16G16B16A16_SFLOAT; break;
				case PF_A8:
					if (!m_impl.componentSwizzle)
						return false;
					out = VK_FORMAT_R8_UNORM;
					alphaOnly = true;
					break;
				// The packed 16-bit formats' bit layouts differ from OpenGL's
				// or are optional: they are widened.
				default:			return false;
				}
				VkFormatProperties props;
				vkGetPhysicalDeviceFormatProperties(m_impl.info.physicalDevice, out, &props);
				return (props.optimalTilingFeatures & VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT) != 0;
			}

			void setSource(const std::string& filename)
			{
				m_filename = filename;
				m_image_format = DF_PNG;
			}

			void update(const void* data, size_t size, unsigned int width, unsigned int height, PixelFormat format) override
			{
				init(data, size, width, height, format);
			}

			void updateRegion(const void* data, size_t size, unsigned int width, unsigned int height, PixelFormat format,
				unsigned int x, unsigned int y, unsigned int regionWidth, unsigned int regionHeight) override
			{
				if (!data || !regionWidth || !regionHeight || x >= width || y >= height ||
					regionWidth > width - x || regionHeight > height - y)
					return;
				const bool widen = format == PF_A8 && m_format == PF_RGBA8888;
				// Copies execute before the host's entire render pass. Keep a
				// separate image for draws that already reference this version.
				if (boundThisFrame() || static_cast<float>(width) != m_size.width || static_cast<float>(height) != m_size.height ||
					(format != m_format && !widen))
				{
					update(data, size, width, height, format);
					return;
				}

				const size_t bpp = bytesPerPixel(format);
				const size_t stride = width * bpp;
				if (size && size < stride * height)
					return;
				const size_t rowBytes = regionWidth * bpp;
				std::vector<uint8_t> pixels(rowBytes * regionHeight);
				for (unsigned int row = 0; row < regionHeight; ++row)
				{
					const auto* src = static_cast<const uint8_t*>(data) + (y + row) * stride + x * bpp;
					memcpy(pixels.data() + row * rowBytes, src, rowBytes);
				}
				if (widen)
				{
					std::vector<uint8_t> rgba;
					if (!platform_common::convertToRGBA8(pixels.data(), pixels.size(), regionWidth, regionHeight, format, rgba))
						return;
					pixels.swap(rgba);
				}
				m_impl.enqueue(m_res.image, false, std::move(pixels), x, y, regionWidth, regionHeight);
			}

			VkDescriptorSet descriptorSet() const { return m_res.set; }
			VkDescriptorSet bind()
			{
				m_res.lastUse = m_impl.frameSerial;
				return m_res.set;
			}

			static void destroy(RenderDeviceVulkan::Impl& m, ImageResources& r)
			{
				VkDevice dev = m.device();
				if (r.set) vkFreeDescriptorSets(dev, r.pool, 1, &r.set);
				if (r.view) vkDestroyImageView(dev, r.view, m.alloc());
				if (r.image) vkDestroyImage(dev, r.image, m.alloc());
				if (r.memory) vkFreeMemory(dev, r.memory, m.alloc());
				r = ImageResources();
			}

		private:
			bool boundThisFrame() const { return m_impl.cmd && m_res.lastUse == m_impl.frameSerial; }

			void release()
			{
				if (!m_res.image)
					return;
				RenderDeviceVulkan::Impl* m = &m_impl;
				if (!boundThisFrame())
				{
					auto& pending = m->uploads;
					const auto obsolete = [image = m_res.image](const auto& upload) { return upload.image == image; };
					pending.erase(std::remove_if(pending.begin(), pending.end(), obsolete), pending.end());
				}
				ImageResources old = m_res;
				m_res = ImageResources();
				m->retire([m, old]() mutable { destroy(*m, old); });
			}

			RenderDeviceVulkan::Impl& m_impl;
			ImageResources m_res;
		};

		VkDescriptorSet RenderDeviceVulkan::Impl::captureGlass(const platform_common::GlassRegion& region)
		{
			if (!target.image || !target.framebuffer || !target.loadPass || target.format == VK_FORMAT_UNDEFINED || info.subpass != 0 || !region.width || !region.height)
				return VK_NULL_HANDLE;

			// Each slot owns its copy until that frame's fence signals. Reuse
			// it for all overlapping windows within the frame, in draw order.
			auto& fs = slots[slot];
			const bool fresh = !fs.glass.image || fs.glassExtent.width != extent.width || fs.glassExtent.height != extent.height || fs.glassFormat != target.format;
			if (fresh)
			{
				VkImageFormatProperties props;
				if (vkGetPhysicalDeviceImageFormatProperties(info.physicalDevice, target.format, VK_IMAGE_TYPE_2D, VK_IMAGE_TILING_OPTIMAL,
						VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT, 0, &props) != VK_SUCCESS)
					return VK_NULL_HANDLE;
				TextureVulkan::destroy(*this, fs.glass);
				ImageResources image;
				if (!TextureVulkan::createImage(*this, image, extent.width, extent.height, target.format, false))
					return VK_NULL_HANDLE;
				fs.glass = image;
				fs.glassExtent = extent;
				fs.glassFormat = target.format;
			}

			vkCmdEndRenderPass(cmd);
			VkImageMemoryBarrier barriers[2] = {};
			for (auto& barrier : barriers)
			{
				barrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
				barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
				barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
				barrier.subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
			}
			auto& src = barriers[0];
			auto& dst = barriers[1];
			src.image = target.image;
			src.oldLayout = target.finalLayout;
			src.newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
			src.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
			src.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
			dst.image = fs.glass.image;
			dst.oldLayout = fresh ? VK_IMAGE_LAYOUT_UNDEFINED : VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
			dst.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
			dst.srcAccessMask = fresh ? 0 : VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT;
			dst.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
			const VkPipelineStageFlags drawStages = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
			vkCmdPipelineBarrier(cmd, drawStages | VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 2, barriers);

			VkImageCopy copy = {};
			copy.srcSubresource = copy.dstSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 };
			copy.srcOffset = copy.dstOffset = { (int32_t)region.x, (int32_t)region.y, 0 };
			copy.extent = { region.width, region.height, 1 };
			vkCmdCopyImage(cmd, src.image, src.newLayout, dst.image, dst.newLayout, 1, &copy);

			src.oldLayout = src.newLayout;
			src.newLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
			src.srcAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
			src.dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
			dst.oldLayout = dst.newLayout;
			dst.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
			dst.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
			dst.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
			vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, drawStages, 0, 0, nullptr, 0, nullptr, 2, barriers);

			VkRenderPassBeginInfo rp = { VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO };
			rp.renderPass = target.loadPass;
			rp.framebuffer = target.framebuffer;
			rp.renderArea.extent = extent;
			vkCmdBeginRenderPass(cmd, &rp, VK_SUBPASS_CONTENTS_INLINE);
			stateDirty = true;
			return fs.glass.set;
		}

		void RenderDeviceVulkan::Impl::bindState(const RenderDevice& owner, bool additive, VkDescriptorSet set)
		{
			if (stateDirty)
				setFrameState();

			VkPipeline pipeline = additive ? pipelineAdditive : pipelineAlpha;
			if (pipeline != boundPipeline) {
				vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline);
				boundPipeline = pipeline;
			}

			const RenderDevice::ViewPort& vp = owner.getViewport();
			const point pointer = owner.getGlassPointer();
			PushConstants pc = { { (float)vp.w, (float)vp.h }, owner.getGlassBlur(), owner.getGlassReflection(),
				{ pointer.x, pointer.y }, 1.f / RenderDevice::glassLightRadius };
			vkCmdPushConstants(cmd, pipelineLayout, VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(pc), &pc);

			vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipelineLayout, 0, 1, &set, 0, nullptr);
		}

		RenderDeviceVulkan::RenderDeviceVulkan(filesystem_ptr fs, const VulkanInitInfo& info)
			: m_filesystem(fs)
			, m_impl(new Impl)
		{
			viewport.x = viewport.y = 0;
			viewport.w = 1024;
			viewport.h = 768;

			Impl& m = *m_impl;
			m.info = info;
			if (!m.info.framesInFlight)
				m.info.framesInFlight = 1;
			m.slots.resize(m.info.framesInFlight);

			if (!info.physicalDevice || !info.device || !info.queue || !info.renderPass) {
				printf("[VULKAN ERROR] VulkanInitInfo is missing a handle; nothing will be drawn.\n");
				return;
			}

			uint32_t familyCount = 0;
			vkGetPhysicalDeviceQueueFamilyProperties(info.physicalDevice, &familyCount, nullptr);
			std::vector<VkQueueFamilyProperties> families(familyCount);
			vkGetPhysicalDeviceQueueFamilyProperties(info.physicalDevice, &familyCount, families.data());
			if (info.queueFamily >= familyCount || !(families[info.queueFamily].queueFlags & VK_QUEUE_GRAPHICS_BIT))
			{
				printf("[VULKAN ERROR] GUI uploads require the graphics queue used for rendering.\n");
				return;
			}
			vkGetPhysicalDeviceMemoryProperties(info.physicalDevice, &m.memoryProperties);

			// A portability device (MoltenVK) has VK_KHR_portability_subset
			// enabled whenever it offers it, and allows swizzled views only
			// when the application enabled imageViewFormatSwizzle.
			uint32_t extCount = 0;
			vkEnumerateDeviceExtensionProperties(info.physicalDevice, nullptr, &extCount, nullptr);
			std::vector<VkExtensionProperties> exts(extCount);
			vkEnumerateDeviceExtensionProperties(info.physicalDevice, nullptr, &extCount, exts.data());
			for (const VkExtensionProperties& e : exts)
				if (!strcmp(e.extensionName, "VK_KHR_portability_subset"))
					m.componentSwizzle = info.portabilitySwizzle;

			VkSamplerCreateInfo sci = { VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO };
			sci.magFilter = VK_FILTER_NEAREST;
			sci.minFilter = VK_FILTER_NEAREST;
			sci.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
			sci.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
			sci.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
			sci.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
			sci.maxLod = 0.f;

			const size_t indexBytes = (size_t)platform_common::MAX_QUADS_PER_DRAW * platform_common::INDICES_PER_QUAD * sizeof(uint16_t);
			const bool ok = check(vkCreateSampler(info.device, &sci, info.allocator, &m.sampler), "vkCreateSampler")
				&& m.createPipelines()
				&& m.createUploadContext()
				&& m.createBuffer(indexBytes, VK_BUFFER_USAGE_INDEX_BUFFER_BIT, m.indexBuffer);

			if (!ok) {
				printf("[VULKAN ERROR] The GUI pipeline could not be set up; nothing will be drawn.\n");
				return;
			}

			platform_common::fillQuadIndices((uint16_t*)m.indexBuffer.mapped, platform_common::MAX_QUADS_PER_DRAW);
		}

		RenderDeviceVulkan::~RenderDeviceVulkan()
		{
			Impl& m = *m_impl;
			VkDevice dev = m.info.device;
			if (!dev)
				return;

			vkDeviceWaitIdle(dev);
			for (auto& fs : m.slots) {
				m.flush(fs);
				TextureVulkan::destroy(m, fs.glass);
				m.destroyBuffer(fs.vertices);
				m.destroyBuffer(fs.staging);
			}
			m.destroyBuffer(m.indexBuffer);

			const VkAllocationCallbacks* a = m.info.allocator;
			for (VkDescriptorPool pool : m.descriptorPools)
				vkDestroyDescriptorPool(dev, pool, a);
			if (m.uploadPool) vkDestroyCommandPool(dev, m.uploadPool, a);
			if (m.pipelineAlpha) vkDestroyPipeline(dev, m.pipelineAlpha, a);
			if (m.pipelineAdditive) vkDestroyPipeline(dev, m.pipelineAdditive, a);
			if (m.pipelineLayout) vkDestroyPipelineLayout(dev, m.pipelineLayout, a);
			if (m.setLayout) vkDestroyDescriptorSetLayout(dev, m.setLayout, a);
			if (m.sampler) vkDestroySampler(dev, m.sampler, a);
		}

		bool RenderDeviceVulkan::isValid() const
		{
			return m_impl->indexBuffer.buffer != VK_NULL_HANDLE && !m_impl->uploadFailed;
		}

		void RenderDeviceVulkan::beginFrame(VkCommandBuffer cmd, uint32_t frame_index, VkExtent2D extent)
		{
			Impl& m = *m_impl;
			m.slot = frame_index % (uint32_t)m.slots.size();
			++m.frameSerial;
			// The application waited for the frame that last used this slot.
			m.flush(m.slots[m.slot]);
			m.slots[m.slot].used = 0;

			m.cmd = cmd;
			m.extent = extent;
			m.target = {};
			m.stateDirty = true;
		}

		void RenderDeviceVulkan::setGlassTarget(VkImage image, VkFormat format, VkFramebuffer framebuffer, VkRenderPass loadPass, VkImageLayout finalLayout)
		{
			if (m_impl->cmd && !m_impl->target.image)
				m_impl->target = { image, format, framebuffer, loadPass, finalLayout };
		}

		void RenderDeviceVulkan::endFrame()
		{
			Impl& m = *m_impl;
			if (m.cmd && !m.uploadFailed && !m.submitUploads(m.slots[m.slot]))
				m.uploadFailed = true;
			m.cmd = VK_NULL_HANDLE;
		}

		RenderDeviceVulkan::UploadStats RenderDeviceVulkan::uploadStats() const
		{
			return m_impl->stats;
		}

		VkCommandBuffer RenderDeviceVulkan::currentCommandBuffer() const
		{
			return m_impl->cmd;
		}

		TexturePtr RenderDeviceVulkan::createTexture(const void* data, size_t size, unsigned int width, unsigned int height, Texture::PixelFormat format)
		{
			if (!isValid())
				return TexturePtr();
			auto texture = std::make_shared<TextureVulkan>(*this, *m_impl);
			if (!texture->init(data, size, width, height, format))
				return TexturePtr();
			return texture;
		}

		TexturePtr RenderDeviceVulkan::createTexture(const std::string& filename)
		{
			if (!isValid() || !m_filesystem)
				return TexturePtr();

			std::vector<uint8_t> rgba;
			unsigned int width = 0, height = 0;
			if (!platform_common::loadImageFile(*m_filesystem, filename, rgba, width, height))
				return TexturePtr();

			auto texture = std::make_shared<TextureVulkan>(*this, *m_impl);
			if (!texture->upload(std::move(rgba), width, height, Texture::PF_RGBA8888))
				return TexturePtr();
			texture->setSource(filename);
			return texture;
		}

		void RenderDeviceVulkan::renderImmediate(const QuadInfo& q, Texture* texture, bool isAdditive)
		{
			Impl& m = *m_impl;
			if (!m.cmd || !isValid() || !texture || !static_cast<TextureVulkan*>(texture)->descriptorSet())
				return;

			QuadVertex vertices[platform_common::VERTICES_PER_QUAD];
			QuadVertex* v = vertices;
			platform_common::fillQuadVertices(q, v, 1.f, 1.f, m_pixelScale);

			m.bindState(*this, isAdditive, static_cast<TextureVulkan*>(texture)->bind());
			if (m.pushVertices(vertices, platform_common::VERTICES_PER_QUAD))
				m.draw(1);
		}

		void RenderDeviceVulkan::render(const Batches& batches, const Quads& quads, size_t num_batches, Size scale)
		{
			Impl& m = *m_impl;
			const unsigned version = takeFrameVersion();
			if (!m.cmd || !isValid() || !num_batches)
				return;

			// The same frame as when this slot last filled its vertices: draw
			// them again. Only from the start of the slot's buffer, so a
			// second render() in a frame fills its own.
			Impl::FrameSlot& fs = m.slots[m.slot];
			const bool first = fs.used == 0;
			bool reuse = first && fs.vertices.buffer && fs.kept.matches(version, scale.width, scale.height, m_pixelScale);
			// filling from the slot's start: what it fills may be kept
			const bool recording = first && !reuse;
			if (reuse)
				fs.used = fs.keptEnd;
			else if (recording)
				fs.drawOffsets.clear();
			fs.reallocated = false;
			size_t draw = 0;
			VkDescriptorSet glass = VK_NULL_HANDLE;

			for (size_t b = 0; b < num_batches; ++b)
			{
				const BatchInfo& batch = batches[b];
				if (batch.captureGlass)
					glass = m.captureGlass(platform_common::glassRegion(batch, *this, scale, m.extent.width, m.extent.height));
				if (batch.texture && batch.numQuads && static_cast<TextureVulkan*>(batch.texture)->descriptorSet())
				{
					const auto set = batch.sampleGlass && glass ? glass : static_cast<TextureVulkan*>(batch.texture)->bind();
					m.bindState(*this, batch.isAdditiveBlend, set);

					const QuadInfo* quad = &quads[batch.startQuad];
					size_t remaining = batch.numQuads;
					while (remaining > 0)
					{
						const size_t count = remaining < (size_t)platform_common::MAX_QUADS_PER_DRAW
							? remaining : (size_t)platform_common::MAX_QUADS_PER_DRAW;

						if (reuse && draw < fs.drawOffsets.size())
						{
							vkCmdBindVertexBuffers(m.cmd, 0, 1, &fs.vertices.buffer, &fs.drawOffsets[draw]);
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

							VkDeviceSize at = 0;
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

				if (batch.callbackInfo.window && batch.callbackInfo.afterRenderCallback)
				{
					batch.callbackInfo.afterRenderCallback(batch.callbackInfo.window, batch.callbackInfo.dest, batch.callbackInfo.clip);
					// The callback may have changed the command buffer's state.
					m.stateDirty = true;
				}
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
