#ifndef AMDILC_MANTLE_SHADER_MAPPING_H_
#define AMDILC_MANTLE_SHADER_MAPPING_H_

#include "mantle/mantle.h"
#include <stdbool.h>

#define BIG_DESCRIPTOR_SET_SIZE (64 * 1024 * 5)
#define BIG_MUTABLE_DESCRIPTOR_SET_SIZE (64 * 1024 * 10)
// big global descriptor set
#define BIG_DESCRIPTOR_SAMPLED_IMAGE_ID (0)
#define BIG_DESCRIPTOR_STORAGE_IMAGE_ID (1)
#define BIG_DESCRIPTOR_UNIFORM_BUFFER_VIEW_ID (2)
#define BIG_DESCRIPTOR_STORAGE_BUFFER_VIEW_ID (3)
#define BIG_DESCRIPTOR_STORAGE_BUFFER_ID (4)
#define BIG_DESCRIPTOR_BUFFER_STRIDE_ID (5)
#define BIG_DESCRIPTOR_SAMPLER_ID (6)

#define BIG_MUTABLE_DESCRIPTOR_BINDING_ID (0)
#define BIG_MUTABLE_DESCRIPTOR_BUFFER_STRIDE_ID (1)

#define BIG_DESCRIPTOR_ATOMIC_BUFFER_BINDING_ID (0)
#define BIG_DESCRIPTOR_DYNAMIC_BUFFER_BINDING_ID (0)
#define BIG_DESCRIPTOR_ATOMIC_DESCRIPTOR_SET_INDEX (1)
#define BIG_DESCRIPTOR_DYNAMIC_DESCRIPTOR_SET_INDEX (2)
typedef struct _GrDescriptorSetMapping GrDescriptorSetMapping;

typedef struct  _GrPipelineDescriptorSlotInfo {
    unsigned descriptorSlotIndex;
    GR_ENUM slotObjectType;
    VkDescriptorType descriptorType;
    union
    {
        struct {
            GR_UINT bindingIndex;
            GR_INT strideIndex;
        };
        const GrDescriptorSetMapping* pNextLevelSet;
    };
} GrPipelineDescriptorSlotInfo;

typedef struct _GrDescriptorSetMapping {
    unsigned descriptorSlotCount;
    const GrPipelineDescriptorSlotInfo* pDescriptorInfo;
} GrDescriptorSetMapping;

typedef struct {
    GR_ENUM slotObjectType;
    VkDescriptorType descriptorType;
    unsigned bindingIndex;
    GR_INT strideIndex;
} GrDynamicMemoryViewSlot;

typedef struct _GrPipelineShaderInfo {
    bool hasShaderAttached;
    unsigned descriptorBindingCount[GR_MAX_DESCRIPTOR_SETS];
    GrDescriptorSetMapping descriptorSetMapping[GR_MAX_DESCRIPTOR_SETS];
    unsigned linkConstBufferCount;
    const GR_LINK_CONST_BUFFER* pLinkConstBufferInfo;
    GrDynamicMemoryViewSlot dynamicMemoryViewMapping;
    struct {
        bool atomicCounterBufferUsed;
        unsigned bindingIndex;
    } atomicCounterInfo;
} GrPipelineShaderInfo;

#endif
