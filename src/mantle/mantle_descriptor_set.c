#include "mantle_internal.h"

inline static void releaseSlot(
    const GrDevice* grDevice,
    DescriptorSetSlot* slot)
{
    if (slot->type == SLOT_TYPE_BUFFER) {
        VKD.vkDestroyBufferView(grDevice->device, slot->buffer.bufferView, NULL);
    }
}

// Descriptor Set Functions

static VkResult createHostDescriptorSetObjects(
    GR_DEVICE device,
    unsigned slotCount,
    VkDescriptorSetLayout* pDescriptorSetLayout,
    VkDescriptorPool* pHostDescriptorPool,
    VkDescriptorSet* pHostDescriptorSet)
{
    GrDevice* grDevice = (GrDevice*)device;
    VkDescriptorType mutableDescriptorTypes[] = {
        VK_DESCRIPTOR_TYPE_STORAGE_TEXEL_BUFFER,
        VK_DESCRIPTOR_TYPE_UNIFORM_TEXEL_BUFFER,
        VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,
        VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE,
        VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
        VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,
    };
    VkMutableDescriptorTypeListVALVE descriptorTypeLists[] = {
        {
            .pDescriptorTypes = &mutableDescriptorTypes[2],
            .descriptorTypeCount = COUNT_OF(mutableDescriptorTypes) - 2,
        },
        {
            .pDescriptorTypes = mutableDescriptorTypes,
            .descriptorTypeCount = 2,
        },
        {
            .pDescriptorTypes = NULL,
            .descriptorTypeCount = 0,
        },
    };
    VkDescriptorSetLayoutBinding bindings[] = {
        {
            // for anything but buffer views and samplers
            .binding = MUTABLE_DESCRIPTOR_BASE_BINDING_ID,
            .descriptorType = VK_DESCRIPTOR_TYPE_MUTABLE_VALVE,
            .descriptorCount = slotCount,
            .stageFlags = VK_SHADER_STAGE_ALL,
            .pImmutableSamplers = NULL,
        },{
            // for VkBufferView
            .binding = MUTABLE_DESCRIPTOR_BUFFER_VIEW_BINDING_ID,
            .descriptorType = VK_DESCRIPTOR_TYPE_MUTABLE_VALVE,
            .descriptorCount = slotCount,
            .stageFlags = VK_SHADER_STAGE_ALL,
            .pImmutableSamplers = NULL,
        },{
            .binding = MUTABLE_DESCRIPTOR_SAMPLER_BINDING_ID,
            .descriptorType = VK_DESCRIPTOR_TYPE_SAMPLER,
            .descriptorCount = slotCount,
            .stageFlags = VK_SHADER_STAGE_ALL,
            .pImmutableSamplers = NULL,
        }
    };
    VkDescriptorBindingFlags bindingFlags[] = {
        VK_DESCRIPTOR_BINDING_PARTIALLY_BOUND_BIT,
        VK_DESCRIPTOR_BINDING_PARTIALLY_BOUND_BIT,
        VK_DESCRIPTOR_BINDING_PARTIALLY_BOUND_BIT,
    };
    VkDescriptorSetLayoutBindingFlagsCreateInfo flagsCreateInfo = {
        .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_BINDING_FLAGS_CREATE_INFO,
        .pNext = NULL,
        .bindingCount = COUNT_OF(bindingFlags),
        .pBindingFlags = bindingFlags,
    };
    VkMutableDescriptorTypeCreateInfoVALVE mutableDescriptorTypeCreateInfo = {
        .sType = VK_STRUCTURE_TYPE_MUTABLE_DESCRIPTOR_TYPE_CREATE_INFO_VALVE,
        .pNext = &flagsCreateInfo,
        .mutableDescriptorTypeListCount = COUNT_OF(descriptorTypeLists),
        .pMutableDescriptorTypeLists = descriptorTypeLists,
    };
    VkDescriptorSetLayoutCreateInfo layoutCreateInfo = {
        .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
        .pNext = &mutableDescriptorTypeCreateInfo,
        .bindingCount = COUNT_OF(bindings),
        .pBindings = bindings,
        .flags = VK_DESCRIPTOR_SET_LAYOUT_CREATE_HOST_ONLY_POOL_BIT_VALVE,
    };
    VkResult vkRes = VKD.vkCreateDescriptorSetLayout(grDevice->device, &layoutCreateInfo, NULL, pDescriptorSetLayout);
    if (vkRes != VK_SUCCESS) {
        return vkRes;
    }

    // reset reference to binding flags
    mutableDescriptorTypeCreateInfo.pNext = NULL;
    VkDescriptorPoolSize poolSizes[] = {
        {
            .type = VK_DESCRIPTOR_TYPE_MUTABLE_VALVE,
            .descriptorCount = slotCount,
        },
        {
            .type = VK_DESCRIPTOR_TYPE_MUTABLE_VALVE,
            .descriptorCount = slotCount,
        },
        {
            .type = VK_DESCRIPTOR_TYPE_SAMPLER,
            .descriptorCount = slotCount,
        }
    };
    VkDescriptorPoolCreateInfo poolCreateInfo = {
        .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
        .pNext = &mutableDescriptorTypeCreateInfo,
        .maxSets = 1,
        .poolSizeCount = COUNT_OF(poolSizes),
        .pPoolSizes = poolSizes,
        .flags = VK_DESCRIPTOR_POOL_CREATE_HOST_ONLY_BIT_VALVE,
    };
    vkRes = VKD.vkCreateDescriptorPool(grDevice->device, &poolCreateInfo, NULL, pHostDescriptorPool);
    if (vkRes != VK_SUCCESS) {
        return vkRes;
    }
    VkDescriptorSetAllocateInfo allocInfo = {
        .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
        .pNext = NULL,
        .descriptorPool = *pHostDescriptorPool,
        .descriptorSetCount = 1,
        .pSetLayouts = pDescriptorSetLayout,
    };
    vkRes = VKD.vkAllocateDescriptorSets(grDevice->device, &allocInfo, pHostDescriptorSet);
    return vkRes;
}

GR_RESULT GR_STDCALL grCreateDescriptorSet(
    GR_DEVICE device,
    const GR_DESCRIPTOR_SET_CREATE_INFO* pCreateInfo,
    GR_DESCRIPTOR_SET* pDescriptorSet)
{
    LOGT("%p %p %p\n", device, pCreateInfo, pDescriptorSet);
    GrDevice* grDevice = (GrDevice*)device;

    if (grDevice == NULL) {
        return GR_ERROR_INVALID_HANDLE;
    } else if (GET_OBJ_TYPE(grDevice) != GR_OBJ_TYPE_DEVICE) {
        return GR_ERROR_INVALID_OBJECT_TYPE;
    } else if (pCreateInfo == NULL || pDescriptorSet == NULL) {
        return GR_ERROR_INVALID_POINTER;
    }

    VkDescriptorPool hostDescriptorPool = VK_NULL_HANDLE;
    VkDescriptorSetLayout descriptorSetLayout = VK_NULL_HANDLE;
    VkDescriptorSet descriptorSet = VK_NULL_HANDLE;

    GR_RESULT res = GR_SUCCESS;

    if (grDevice->mutableDescriptorsSupported) {
        VkResult vkRes = createHostDescriptorSetObjects(device, pCreateInfo->slots, &descriptorSetLayout, &hostDescriptorPool, &descriptorSet);
        if (vkRes != VK_SUCCESS) {
            res = getGrResult(vkRes);
            goto bail;
        }
    }
    GrDescriptorSet* grDescriptorSet = malloc(sizeof(GrDescriptorSet));
    *grDescriptorSet = (GrDescriptorSet) {
        .grObj = { GR_OBJ_TYPE_DESCRIPTOR_SET, grDevice },
        .slotCount = pCreateInfo->slots,
        .slots = calloc(pCreateInfo->slots, sizeof(DescriptorSetSlot)),
        .hostDescriptorPool = hostDescriptorPool,
        .hostDescriptorSet = descriptorSet,
        .descriptorSetLayout = descriptorSetLayout,
    };
    *pDescriptorSet = (GR_DESCRIPTOR_SET)grDescriptorSet;
bail:
    if (res != GR_SUCCESS) {
        if (hostDescriptorPool != VK_NULL_HANDLE) {
            VKD.vkDestroyDescriptorPool(grDevice->device, hostDescriptorPool, NULL);
        }
        if (descriptorSetLayout != VK_NULL_HANDLE) {
            VKD.vkDestroyDescriptorSetLayout(grDevice->device, descriptorSetLayout, NULL);
        }
    }
    return res;
}

GR_VOID GR_STDCALL grBeginDescriptorSetUpdate(
    GR_DESCRIPTOR_SET descriptorSet)
{
    LOGT("%p\n", descriptorSet);

    // No-op
}

GR_VOID GR_STDCALL grEndDescriptorSetUpdate(
    GR_DESCRIPTOR_SET descriptorSet)
{
    LOGT("%p\n", descriptorSet);

    // No-op
}

GR_VOID GR_STDCALL grAttachSamplerDescriptors(
    GR_DESCRIPTOR_SET descriptorSet,
    GR_UINT startSlot,
    GR_UINT slotCount,
    const GR_SAMPLER* pSamplers)
{
    LOGT("%p %u %u %p\n", descriptorSet, startSlot, slotCount, pSamplers);
    GrDescriptorSet* grDescriptorSet = (GrDescriptorSet*)descriptorSet;
    const GrDevice* grDevice = GET_OBJ_DEVICE(grDescriptorSet);

    VkWriteDescriptorSet descriptorSetWrite;

    const bool mutableDescriptorsSupported = grDevice->mutableDescriptorsSupported;

    for (unsigned i = 0; i < slotCount; i++) {
        unsigned slotIndex = startSlot + i;
        DescriptorSetSlot* slot = &grDescriptorSet->slots[slotIndex];
        const GrSampler* grSampler = (GrSampler*)pSamplers[i];

        releaseSlot(grDevice, slot);

        *slot = (DescriptorSetSlot) {
            .type = SLOT_TYPE_SAMPLER,
            .image = {
                .imageInfo = {
                    .sampler = grSampler->sampler,
                    .imageView = VK_NULL_HANDLE,
                    .imageLayout = VK_IMAGE_LAYOUT_UNDEFINED,
                },
            },
        };

        if (mutableDescriptorsSupported) {
            descriptorSetWrite = (VkWriteDescriptorSet) {
                .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
                .pNext = NULL,
                .dstSet = grDescriptorSet->hostDescriptorSet,
                .dstBinding = MUTABLE_DESCRIPTOR_SAMPLER_BINDING_ID,
                .dstArrayElement = slotIndex,
                .descriptorCount = 1,
                .descriptorType = VK_DESCRIPTOR_TYPE_SAMPLER,
                .pImageInfo = &slot->image.imageInfo,
                .pBufferInfo = NULL,
                .pTexelBufferView = NULL,
            };
            VKD.vkUpdateDescriptorSets(grDevice->device, 1, &descriptorSetWrite, 0, NULL);
        }
    }
}

GR_VOID GR_STDCALL grAttachImageViewDescriptors(
    GR_DESCRIPTOR_SET descriptorSet,
    GR_UINT startSlot,
    GR_UINT slotCount,
    const GR_IMAGE_VIEW_ATTACH_INFO* pImageViews)
{
    LOGT("%p %u %u %p\n", descriptorSet, startSlot, slotCount, pImageViews);
    GrDescriptorSet* grDescriptorSet = (GrDescriptorSet*)descriptorSet;
    const GrDevice* grDevice = GET_OBJ_DEVICE(grDescriptorSet);

    VkWriteDescriptorSet descriptorSetWrite;

    const bool mutableDescriptorsSupported = grDevice->mutableDescriptorsSupported;

    for (unsigned i = 0; i < slotCount; i++) {
        unsigned slotIndex = startSlot + i;
        DescriptorSetSlot* slot = &grDescriptorSet->slots[slotIndex];
        const GR_IMAGE_VIEW_ATTACH_INFO* info = &pImageViews[i];
        const GrImageView* grImageView = (GrImageView*)info->view;

        releaseSlot(grDevice, slot);

        *slot = (DescriptorSetSlot) {
            .type = SLOT_TYPE_IMAGE,
            .image = {
                .imageInfo = {
                    .sampler = VK_NULL_HANDLE,
                    .imageView = grImageView->imageView,
                    .imageLayout = getVkImageLayout(info->state, isVkFormatDepthStencil(grImageView->format)),
                },
            },
        };
        if (mutableDescriptorsSupported) {
            descriptorSetWrite = (VkWriteDescriptorSet) {
                .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
                .pNext = NULL,
                .dstSet = grDescriptorSet->hostDescriptorSet,
                .dstBinding = MUTABLE_DESCRIPTOR_BASE_BINDING_ID,
                .dstArrayElement = slotIndex,
                .descriptorCount = 1,
                .descriptorType = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE,
                .pImageInfo = &slot->image.imageInfo,
                .pBufferInfo = NULL,
                .pTexelBufferView = NULL,
            };
            VKD.vkUpdateDescriptorSets(grDevice->device, 1, &descriptorSetWrite, 0, NULL);
        }
    }
}

GR_VOID GR_STDCALL grAttachMemoryViewDescriptors(
    GR_DESCRIPTOR_SET descriptorSet,
    GR_UINT startSlot,
    GR_UINT slotCount,
    const GR_MEMORY_VIEW_ATTACH_INFO* pMemViews)
{
    LOGT("%p %u %u %p\n", descriptorSet, startSlot, slotCount, pMemViews);
    GrDescriptorSet* grDescriptorSet = (GrDescriptorSet*)descriptorSet;
    const GrDevice* grDevice = GET_OBJ_DEVICE(grDescriptorSet);
    VkResult vkRes;

    VkWriteDescriptorSet descriptorSetWrites[2];

    const bool mutableDescriptorsSupported = grDevice->mutableDescriptorsSupported;

    for (unsigned i = 0; i < slotCount; i++) {
        unsigned slotIndex = startSlot + i;
        DescriptorSetSlot* slot = &grDescriptorSet->slots[slotIndex];
        const GR_MEMORY_VIEW_ATTACH_INFO* info = &pMemViews[i];
        GrGpuMemory* grGpuMemory = (GrGpuMemory*)info->mem;
        VkFormat vkFormat = getVkFormat(info->format);
        VkBufferView vkBufferView = VK_NULL_HANDLE;

        releaseSlot(grDevice, slot);

        if (vkFormat != VK_FORMAT_UNDEFINED) {
            // Create buffer view for typed buffers
            const VkBufferViewCreateInfo createInfo = {
                .sType = VK_STRUCTURE_TYPE_BUFFER_VIEW_CREATE_INFO,
                .pNext = NULL,
                .flags = 0,
                .buffer = grGpuMemory->buffer,
                .format = vkFormat,
                .offset = info->offset,
                .range = info->range,
            };

            vkRes = VKD.vkCreateBufferView(grDevice->device, &createInfo, NULL, &vkBufferView);
            if (vkRes != VK_SUCCESS) {
                LOGE("vkCreateBufferView failed (%d)\n", vkRes);
            }
        }

        *slot = (DescriptorSetSlot) {
            .type = SLOT_TYPE_BUFFER,
            .buffer = {
                .bufferView = vkBufferView,
                .bufferInfo = {
                    .buffer = grGpuMemory->buffer,
                    .offset = info->offset,
                    .range = info->range,
                },
                .stride = info->stride,
            },
        };
        if (mutableDescriptorsSupported) {
            unsigned mutableWriteCount = 1;
            descriptorSetWrites[0] = (VkWriteDescriptorSet) {
                .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
                .pNext = NULL,
                .dstSet = grDescriptorSet->hostDescriptorSet,
                .dstBinding = MUTABLE_DESCRIPTOR_BASE_BINDING_ID,
                .dstArrayElement = slotIndex,
                .descriptorCount = 1,
                .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
                .pImageInfo = NULL,
                .pBufferInfo = &slot->buffer.bufferInfo,
                .pTexelBufferView = NULL,
            };
            if (vkBufferView != VK_NULL_HANDLE) {
                // allocate new descriptor set write to avoid null descirptors
                descriptorSetWrites[mutableWriteCount++] = (VkWriteDescriptorSet) {
                    .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
                    .pNext = NULL,
                    .dstSet = grDescriptorSet->hostDescriptorSet,
                    .dstBinding = MUTABLE_DESCRIPTOR_BUFFER_VIEW_BINDING_ID,
                    .dstArrayElement = slotIndex,
                    .descriptorCount = 1,
                    .descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_TEXEL_BUFFER,
                    .pImageInfo = NULL,
                    .pBufferInfo = NULL,
                    .pTexelBufferView = &slot->buffer.bufferView,
                };
            }
            VKD.vkUpdateDescriptorSets(grDevice->device, mutableWriteCount, descriptorSetWrites, 0, NULL);
        }
    }
}

GR_VOID GR_STDCALL grAttachNestedDescriptors(
    GR_DESCRIPTOR_SET descriptorSet,
    GR_UINT startSlot,
    GR_UINT slotCount,
    const GR_DESCRIPTOR_SET_ATTACH_INFO* pNestedDescriptorSets)
{
    LOGT("%p %u %u %p\n", descriptorSet, startSlot, slotCount, pNestedDescriptorSets);
    GrDescriptorSet* grDescriptorSet = (GrDescriptorSet*)descriptorSet;
    const GrDevice* grDevice = GET_OBJ_DEVICE(grDescriptorSet);

    for (unsigned i = 0; i < slotCount; i++) {
        DescriptorSetSlot* slot = &grDescriptorSet->slots[startSlot + i];
        const GR_DESCRIPTOR_SET_ATTACH_INFO* info = &pNestedDescriptorSets[i];

        releaseSlot(grDevice, slot);

        *slot = (DescriptorSetSlot) {
            .type = SLOT_TYPE_NESTED,
            .nested = {
                .nextSet = (GrDescriptorSet*)info->descriptorSet,
                .slotOffset = info->slotOffset,
            },
        };
    }
}

GR_VOID GR_STDCALL grClearDescriptorSetSlots(
    GR_DESCRIPTOR_SET descriptorSet,
    GR_UINT startSlot,
    GR_UINT slotCount)
{
    LOGT("%p %u %u\n", descriptorSet, startSlot, slotCount);
    GrDescriptorSet* grDescriptorSet = (GrDescriptorSet*)descriptorSet;
    const GrDevice* grDevice = GET_OBJ_DEVICE(grDescriptorSet);

    for (unsigned i = 0; i < slotCount; i++) {
        DescriptorSetSlot* slot = &grDescriptorSet->slots[startSlot + i];

        releaseSlot(grDevice, slot);

        slot->type = SLOT_TYPE_NONE;
    }
}
