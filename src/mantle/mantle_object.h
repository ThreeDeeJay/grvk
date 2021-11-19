#ifndef GR_OBJECT_H_
#define GR_OBJECT_H_

#include <stdbool.h>
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include "vulkan_loader.h"
#include "mantle/mantle.h"
#include "amdilc.h"
#include "mantle_shader_mapping.h"
#include "lfq.h"

#define MAX_STAGE_COUNT     5 // VS, HS, DS, GS, PS
#define MSAA_LEVEL_COUNT    5 // 1, 2, 4, 8, 16x

#define UNIVERSAL_ATOMIC_COUNTERS_COUNT (512)
#define COMPUTE_ATOMIC_COUNTERS_COUNT   (1024)

#define MUTABLE_DESCRIPTOR_BASE_BINDING_ID 0
#define MUTABLE_DESCRIPTOR_BUFFER_VIEW_BINDING_ID 1
// until mutable samplers will be implemented by RADV, this will remain
#define MUTABLE_DESCRIPTOR_SAMPLER_BINDING_ID 2

#define GET_OBJ_TYPE(obj) \
    (((GrBaseObject*)(obj))->grObjType)

#define GET_OBJ_DEVICE(obj) \
    (((GrObject*)(obj))->grDevice)

typedef enum _GrObjectType {
    GR_OBJ_TYPE_BORDER_COLOR_PALETTE,
    GR_OBJ_TYPE_COMMAND_BUFFER,
    GR_OBJ_TYPE_COLOR_BLEND_STATE_OBJECT,
    GR_OBJ_TYPE_COLOR_TARGET_VIEW,
    GR_OBJ_TYPE_DEPTH_STENCIL_STATE_OBJECT,
    GR_OBJ_TYPE_DEPTH_STENCIL_VIEW,
    GR_OBJ_TYPE_DESCRIPTOR_SET,
    GR_OBJ_TYPE_DEVICE,
    GR_OBJ_TYPE_EVENT,
    GR_OBJ_TYPE_FENCE,
    GR_OBJ_TYPE_GPU_MEMORY,
    GR_OBJ_TYPE_IMAGE,
    GR_OBJ_TYPE_IMAGE_VIEW,
    GR_OBJ_TYPE_MSAA_STATE_OBJECT,
    GR_OBJ_TYPE_PHYSICAL_GPU,
    GR_OBJ_TYPE_PIPELINE,
    GR_OBJ_TYPE_QUERY_POOL,
    GR_OBJ_TYPE_QUEUE,
    GR_OBJ_TYPE_QUEUE_SEMAPHORE,
    GR_OBJ_TYPE_RASTER_STATE_OBJECT,
    GR_OBJ_TYPE_SAMPLER,
    GR_OBJ_TYPE_SHADER,
    GR_OBJ_TYPE_VIEWPORT_STATE_OBJECT,
    GR_OBJ_TYPE_WSI_WIN_DISPLAY,
} GrObjectType;

typedef enum _DescriptorSetSlotType
{
    SLOT_TYPE_NONE,
    SLOT_TYPE_SAMPLER,
    SLOT_TYPE_IMAGE,
    SLOT_TYPE_BUFFER,
    SLOT_TYPE_NESTED,
} DescriptorSetSlotType;

typedef struct _GrColorBlendStateObject GrColorBlendStateObject;
typedef struct _GrDepthStencilStateObject GrDepthStencilStateObject;
typedef struct _GrDescriptorSet GrDescriptorSet;
typedef struct _GrDevice GrDevice;
typedef struct _GrFence GrFence;
typedef struct _GrGpuMemory GrGpuMemory;
typedef struct _GrMsaaStateObject GrMsaaStateObject;
typedef struct _GrPipeline GrPipeline;
typedef struct _GrRasterStateObject GrRasterStateObject;
typedef struct _GrViewportStateObject GrViewportStateObject;

typedef struct _DescriptorSetSlot
{
    DescriptorSetSlotType type;
    // slot index in big descriptor set
    unsigned slotIndex;
    union {
        struct {
            VkDescriptorImageInfo imageInfo;
        } image;
        struct {
            VkBufferView bufferView;
            VkDescriptorBufferInfo bufferInfo;
            VkDeviceSize stride;
        } buffer;
        struct {
            const GrDescriptorSet* nextSet;
            unsigned slotOffset;
        } nested;
    };
} DescriptorSetSlot;

typedef struct _BindPoint
{
    uint32_t dirtyFlags;
    GrPipeline* grPipeline;
    GrDescriptorSet* grDescriptorSet;
    unsigned slotOffset;
    DescriptorSetSlot dynamicMemoryView;
    VkDeviceSize dynamicOffset;
    VkDescriptorSet descriptorSets[MAX_STAGE_COUNT];
} BindPoint;

typedef struct _PipelineCreateInfo
{
    VkPipelineCreateFlags createFlags;
    unsigned stageCount;
    VkPipelineShaderStageCreateInfo stageCreateInfos[MAX_STAGE_COUNT];
    VkPrimitiveTopology topology;
    uint32_t patchControlPoints;
    bool depthAttachmentEnable;
    bool depthClipEnable;
    bool alphaToCoverageEnable;
    bool logicOpEnable;
    VkLogicOp logicOp;
    VkColorComponentFlags colorWriteMasks[GR_MAX_COLOR_TARGETS];
} PipelineCreateInfo;

typedef struct _PipelineSlot
{
    VkPipeline pipeline;
    VkRenderPass renderPass;
    // TODO keep track of individual parameters to minimize pipeline count
    const GrColorBlendStateObject* grColorBlendState;
    const GrMsaaStateObject* grMsaaState;
    const GrRasterStateObject* grRasterState;
    VkFormat attachmentFormats[GR_MAX_COLOR_TARGETS + 1];
    unsigned attachmentCount;
} PipelineSlot;

// Base object
typedef struct _GrBaseObject {
    GrObjectType grObjType;
} GrBaseObject;

// Device-bound object
typedef struct _GrObject {
    GrObjectType grObjType;
    GrDevice* grDevice;
    GrGpuMemory* grGpuMemory;
} GrObject;

typedef struct _GrBorderColorPalette {
    GrObject grObj;
    unsigned size;
    float* data;
} GrBorderColorPalette;

typedef struct _GrCmdFramebufferState {
    VkRenderPass renderPass;
    VkFramebuffer framebuffer;
} GrCmdFramebufferState;

typedef struct _GrCmdBuffer {
    GrObject grObj;
    VkCommandPool commandPool;
    VkCommandBuffer commandBuffer;
    GR_QUEUE_TYPE grQueueType;
    VkBuffer atomicCounterBuffer;
    VkDescriptorSet atomicDescriptorSet;
    bool isBuilding;
    // Graphics and compute bind points
    BindPoint bindPoints[2];
    // Graphics dynamic state
    GrViewportStateObject* grViewportState;
    GrRasterStateObject* grRasterState;
    GrMsaaStateObject* grMsaaState;
    GrDepthStencilStateObject* grDepthStencilState;
    GrColorBlendStateObject* grColorBlendState;
    // Render pass
    GrCmdFramebufferState framebufferState;
    unsigned attachmentCount;
    VkImageView attachments[GR_MAX_COLOR_TARGETS + 1]; // Extra depth target
    VkFormat attachmentFormats[GR_MAX_COLOR_TARGETS + 1];
    VkImageLayout attachmentLayouts[GR_MAX_COLOR_TARGETS + 1];
    VkExtent3D minExtent;
    bool hasActiveRenderPass;
    // Resource tracking
    unsigned descriptorPoolIndex;
    unsigned descriptorPoolCount;
    VkDescriptorPool* descriptorPools;
    unsigned clearImageViewCount;
    VkImageView *clearImageViews;
    unsigned framebufferCount;
    VkFramebuffer* framebuffers;
    GrFence* submitFence;
} GrCmdBuffer;

typedef struct _GrColorBlendStateObject {
    GrObject grObj;
    VkPipelineColorBlendAttachmentState states[GR_MAX_COLOR_TARGETS];
    float blendConstants[4];
} GrColorBlendStateObject;

typedef struct _GrImage GrImage;

typedef struct _GrColorTargetView {
    GrObject grObj;
    GrImage* grParentImage;
    VkImageView imageView;
    VkFormat format;
    VkExtent3D extent;
    VkImageSubresourceRange subresourceRange;
} GrColorTargetView;

typedef struct _GrDepthStencilStateObject {
    GrObject grObj;
    VkBool32 depthTestEnable;
    VkBool32 depthWriteEnable;
    VkCompareOp depthCompareOp;
    VkBool32 depthBoundsTestEnable;
    VkBool32 stencilTestEnable;
    VkStencilOpState front;
    VkStencilOpState back;
    float minDepthBounds;
    float maxDepthBounds;
} GrDepthStencilStateObject;

typedef struct _GrDepthStencilView {
    GrObject grObj;
    GrImage* grParentImage;
    VkImageView imageView;
    VkFormat format;
    VkExtent3D extent;
    VkImageSubresourceRange subresourceRange;
} GrDepthStencilView;

typedef struct _GrDescriptorSet {
    GrObject grObj;
    unsigned slotCount;
    DescriptorSetSlot* slots;
    VkDescriptorPool hostDescriptorPool;
    VkDescriptorSet hostDescriptorSet;
    //TODO: use VK_DESCRIPTOR_BINDING_VARIABLE_DESCRIPTOR_COUNT_BIT_EXT and move this layout to the device
    VkDescriptorSetLayout descriptorSetLayout;
    VkBuffer descriptorIndexBuffer;
    uint64_t* descriptorMemoryPtr;
    VkDeviceAddress descriptorSetAddress;
} GrDescriptorSet;

typedef struct _GrRenderPassState {
    VkRenderPass renderPass;
    VkFormat attachmentFormats[GR_MAX_COLOR_TARGETS + 1];
    VkImageLayout attachmentLayouts[GR_MAX_COLOR_TARGETS + 1];
    bool attachmentUsed[GR_MAX_COLOR_TARGETS + 1];
    unsigned attachmentCount;
    VkSampleCountFlags sampleCountFlags;
} GrRenderPassState;

typedef struct _GrClearRenderPassEntry {
    VkRenderPass renderPass;
    VkFormat format;
    VkImageAspectFlags aspectFlags;
    VkSampleCountFlags sampleCountFlags;
} GrClearRenderPassEntry;

// TODO: implement hash map (just like in dxvk)
typedef struct _GrRenderPassPool {
    GrRenderPassState* renderPasses;
    unsigned renderPassCount;
    SRWLOCK renderPassLock;
    GrClearRenderPassEntry* clearRenderPasses;
    unsigned clearRenderPassCount;
    SRWLOCK clearRenderPassLock;
} GrRenderPassPool;

typedef struct _GrGlobalDescriptorSet {
    VkDescriptorSetLayout descriptorTableLayout;
    VkDescriptorSetLayout atomicBufferLayout;
    VkDescriptorSetLayout graphicsDynamicMemoryLayout;
    VkDescriptorSetLayout computeDynamicMemoryLayout;
    VkDescriptorPool descriptorPool;
    VkDescriptorSet descriptorTable;
    VkDescriptorSet universalQueueAtomicCounterSet;
    VkDescriptorSet computeQueueAtomicCounterSet;
    queue_t samplerSlots;
    queue_t imageSlots;
    queue_t bufferSlots;
    unsigned descriptorCount;
    unsigned vDescriptorSetMemoryTypes;
    CRITICAL_SECTION globalMutex;
} GrGlobalDescriptorSet;

typedef struct _GrGlobalPipelineLayouts {
    VkPipelineLayout graphicsPipelineLayout;
    VkPipelineLayout computePipelineLayout;
} GrGlobalPipelineLayouts;

typedef struct _GrDevice {
    GrBaseObject grBaseObj;
    VULKAN_DEVICE vkd;
    VkDevice device;
    VkPhysicalDevice physicalDevice;
    VkPhysicalDeviceMemoryProperties memoryProperties;
    unsigned universalQueueFamilyIndex;
    unsigned computeQueueFamilyIndex;
    unsigned dmaQueueFamilyIndex;
    // universal queue offset is nonexistent
    unsigned computeQueueOffset;
    unsigned dmaQueueOffset;
    CRITICAL_SECTION universalQueueMutex;
    CRITICAL_SECTION computeQueueMutex;
    CRITICAL_SECTION dmaQueueMutex;
    VkBuffer universalAtomicCounterBuffer;
    VkBuffer computeAtomicCounterBuffer;
    GrBorderColorPalette* grBorderColorPalette;
    GrRenderPassPool renderPassPool;
    GrGlobalDescriptorSet globalDescriptorSet;
    GrGlobalPipelineLayouts globalPipelineLayouts;
    bool mutableDescriptorsSupported;
    bool mutableSamplerDescriptorSupported;
    bool bigDescriptorSetSupported;
    bool bigMutableDescriptorSetSupported;
    bool pushDescriptorSetSupported;
} GrDevice;

typedef struct _GrEvent {
    GrObject grObj;
    VkEvent event;
} GrEvent;

typedef struct _GrFence {
    GrObject grObj;
    VkFence fence;
    bool submitted;
} GrFence;

typedef struct _GrGpuMemory {
    GrObject grObj; // FIXME base object?
    VkDeviceMemory deviceMemory;
    VkDeviceSize deviceSize;
    VkBuffer buffer;
    void* contextMappedPtr;
    unsigned boundObjectCount;
    GrObject** boundObjects;
    CRITICAL_SECTION boundObjectsMutex;
    unsigned selectedMemoryTypeIndex;
} GrGpuMemory;

typedef struct _GrImage {
    GrObject grObj;
    VkImage image;
    VkBuffer buffer;
    VkImageType imageType;
    VkExtent3D extent;
    unsigned arrayLayers;
    VkFormat format;
    VkImageUsageFlags usage;
    VkSampleCountFlags sampleCountFlags;
    bool needInitialDataTransferState;
    bool isCube;
} GrImage;

typedef struct _GrImageView {
    GrObject grObj;
    GrImage* grParentImage;
    VkImageView imageView;
    VkFormat format;
    bool isStorageImage;
} GrImageView;

typedef struct _GrMsaaStateObject {
    GrObject grObj;
    VkSampleCountFlags sampleCountFlags;
    VkSampleMask sampleMask;
} GrMsaaStateObject;

typedef struct _GrPhysicalGpu {
    GrBaseObject grBaseObj;
    VkPhysicalDevice physicalDevice;
    VkPhysicalDeviceProperties physicalDeviceProps;
} GrPhysicalGpu;


typedef struct _GrPipeline {
    GrObject grObj;
    PipelineCreateInfo* createInfo;
    unsigned pipelineSlotCount;
    PipelineSlot* pipelineSlots;
    SRWLOCK pipelineSlotsLock;
    VkPipelineLayout pipelineLayout;
    unsigned stageCount;
    VkDescriptorSetLayout descriptorSetLayouts[MAX_STAGE_COUNT];
    GrPipelineShaderInfo shaderInfos[MAX_STAGE_COUNT];
    unsigned dynamicOffsetCount;
    VkShaderModule tessellationModule;
    VkShaderModule patchedGeometryModule;
    VkShaderModule nestedPatchedModules[MAX_STAGE_COUNT];
} GrPipeline;

typedef struct _GrQueueSemaphore {
    GrObject grObj;
    VkSemaphore semaphore;
    unsigned currentCount;
} GrQueueSemaphore;

typedef struct _GrRasterStateObject {
    GrObject grObj;
    VkPolygonMode polygonMode;
    VkCullModeFlags cullMode;
    VkFrontFace frontFace;
    float depthBiasConstantFactor;
    float depthBiasClamp;
    float depthBiasSlopeFactor;
} GrRasterStateObject;

typedef struct _GrSampler {
    GrObject grObj;
    VkSampler sampler;
} GrSampler;

typedef struct _GrShader {
    GrObject grObj;
    VkShaderModule shaderModule;
    uint32_t* code;
    unsigned codeSize;
    unsigned bindingCount;
    IlcBinding* bindings;
    unsigned inputCount;
    IlcInput* inputs;
    unsigned outputCount;
    uint32_t* outputLocations;
    char* name;
} GrShader;

typedef struct _GrQueryPool {
    GrObject grObj;
    VkQueryPool queryPool;
    VkQueryType queryType;
} GrQueryPool;

typedef struct _GrQueue {
    GrObject grObj; // FIXME base object?
    VkQueue queue;
    unsigned queueFamilyIndex;
    unsigned globalMemRefCount;
    GR_MEMORY_REF* globalMemRefs;
    CRITICAL_SECTION* mutex;
} GrQueue;

typedef struct _GrViewportStateObject {
    GrObject grObj;
    VkViewport* viewports;
    unsigned viewportCount;
    VkRect2D* scissors;
    unsigned scissorCount;
} GrViewportStateObject;

typedef struct _GrWsiWinDisplay {
    GrObject grObj;
} GrWsiWinDisplay;

void grCmdBufferEndRenderPass(
    GrCmdBuffer* grCmdBuffer);

void grCmdBufferResetState(
    GrCmdBuffer* grCmdBuffer,
    bool preserveDescriptorPools);

GR_RESULT grDeviceGetQueueFamilyIndex(
    const GrDevice* grDevice,
    GR_QUEUE_TYPE queueType,
    unsigned *pQueueFamilyIndex,
    unsigned *pQueueIndex);

CRITICAL_SECTION* grDeviceGetQueueMutex(
    GrDevice* grDevice,
    GR_QUEUE_TYPE queueType);

unsigned grImageGetBufferOffset(
    VkExtent3D extent,
    VkFormat format,
    unsigned arraySlice,
    unsigned arraySize,
    unsigned mipLevel);

unsigned grImageGetBufferRowPitch(
    VkExtent3D extent,
    VkFormat format,
    unsigned mipLevel);

unsigned grImageGetBufferDepthPitch(
    VkExtent3D extent,
    VkFormat format,
    unsigned mipLevel);

VkPipeline grPipelineFindOrCreateVkPipeline(
    VkRenderPass renderPass,
    GrPipeline* grPipeline,
    const GrColorBlendStateObject* grColorBlendState,
    const GrMsaaStateObject* grMsaaState,
    const GrRasterStateObject* grRasterState,
    const VkFormat* attachmentFormats,
    unsigned attachmentCount);

VkResult grInitializeGlobalDescriptorSet(
    GrDevice* grDevice);

void grResetGlobalDescriptorSet(
    GrDevice* grDevice);

VkResult grInitializePipelineLayouts(
    GrDevice* grDevice);

void grResetPipelineLayouts(
    GrDevice* grDevice);

void grDestroyDescriptorSet(
    GrDescriptorSet* grDescriptorSet);
#endif // GR_OBJECT_H_
