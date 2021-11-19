#include "mantle_internal.h"

inline static void releaseSlot(
    const GrDevice* grDevice,
    DescriptorSetSlot* slot,
    bool releaseGlobalSlot)
{
    if (slot->type == SLOT_TYPE_BUFFER) {
        VKD.vkDestroyBufferView(grDevice->device, slot->buffer.bufferView, NULL);
    }
    if (releaseGlobalSlot && grDevice->bigDescriptorSetSupported && !grDevice->bigMutableDescriptorSetSupported) {
        if (slot->type == SLOT_TYPE_BUFFER) {
            queue_enqueue(grDevice->globalDescriptorSet.bufferSlots, (void*)((size_t)slot->slotIndex + 1));
        } else if (slot->type == SLOT_TYPE_SAMPLER) {
            queue_enqueue(grDevice->globalDescriptorSet.samplerSlots, (void*)((size_t)slot->slotIndex + 1));
        } else if (slot->type == SLOT_TYPE_IMAGE) {
            queue_enqueue(grDevice->globalDescriptorSet.imageSlots, (void*)((size_t)slot->slotIndex + 1));
        }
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
        VK_DESCRIPTOR_TYPE_SAMPLER,
    };
    VkMutableDescriptorTypeListVALVE descriptorTypeLists[] = {
        {
            .pDescriptorTypes = &mutableDescriptorTypes[2],
            .descriptorTypeCount = COUNT_OF(mutableDescriptorTypes) - 2 - (grDevice->mutableSamplerDescriptorSupported ? 0 : 1),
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
        .bindingCount = COUNT_OF(bindingFlags) - (grDevice->mutableSamplerDescriptorSupported ? 1 : 0),
        .pBindingFlags = bindingFlags,
    };
    VkMutableDescriptorTypeCreateInfoVALVE mutableDescriptorTypeCreateInfo = {
        .sType = VK_STRUCTURE_TYPE_MUTABLE_DESCRIPTOR_TYPE_CREATE_INFO_VALVE,
        .pNext = &flagsCreateInfo,
        .mutableDescriptorTypeListCount = COUNT_OF(descriptorTypeLists) - (grDevice->mutableSamplerDescriptorSupported ? 1 : 0),
        .pMutableDescriptorTypeLists = descriptorTypeLists,
    };
    VkDescriptorSetLayoutCreateInfo layoutCreateInfo = {
        .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
        .pNext = &mutableDescriptorTypeCreateInfo,
        .bindingCount = COUNT_OF(bindings) - (grDevice->mutableSamplerDescriptorSupported ? 1 : 0),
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
        .poolSizeCount = COUNT_OF(poolSizes) - (grDevice->mutableSamplerDescriptorSupported ? 1 : 0),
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

void grDestroyDescriptorSet(
    GrDescriptorSet* grDescriptorSet)
{
    const GrDevice* grDevice = GET_OBJ_DEVICE(grDescriptorSet);

    grClearDescriptorSetSlots(grDescriptorSet, 0, grDescriptorSet->slotCount);
    if (grDevice->bigMutableDescriptorSetSupported) {
        for (unsigned i = 0; i < grDescriptorSet->slotCount; ++i) {
            queue_enqueue(grDevice->globalDescriptorSet.bufferSlots, (void*)((size_t)grDescriptorSet->slots[i].slotIndex + 1));
        }
    }
    free(grDescriptorSet->slots);
    if (grDescriptorSet->hostDescriptorPool != VK_NULL_HANDLE) {
        VKD.vkDestroyDescriptorPool(grDevice->device, grDescriptorSet->hostDescriptorPool, NULL);
    }
    if (grDescriptorSet->descriptorSetLayout != VK_NULL_HANDLE) {
        VKD.vkDestroyDescriptorSetLayout(grDevice->device, grDescriptorSet->descriptorSetLayout, NULL);
    }
    if (grDescriptorSet->descriptorIndexBuffer != VK_NULL_HANDLE) {
        VKD.vkDestroyBuffer(grDevice->device, grDescriptorSet->descriptorIndexBuffer, NULL);
    }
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

    if (!grDevice->bigDescriptorSetSupported && grDevice->mutableDescriptorsSupported) {
        VkResult vkRes = createHostDescriptorSetObjects(device, pCreateInfo->slots, &descriptorSetLayout, &hostDescriptorPool, &descriptorSet);
        if (vkRes != VK_SUCCESS) {
            res = getGrResult(vkRes);
            goto bail;
        }
    }

    VkBuffer descriptorIndexBuffer = VK_NULL_HANDLE;
    if (grDevice->bigDescriptorSetSupported) {
        VkBufferCreateInfo bufferCreateInfo = (VkBufferCreateInfo) {
            .sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO,
            .pNext = NULL,
            .flags = VK_BUFFER_CREATE_DEVICE_ADDRESS_CAPTURE_REPLAY_BIT,
            .size = pCreateInfo->slots * sizeof(uint64_t),
            .usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT,
            .sharingMode = VK_SHARING_MODE_EXCLUSIVE,
            .queueFamilyIndexCount = 0,
            .pQueueFamilyIndices = NULL,
        };
        VkResult vkRes = VKD.vkCreateBuffer(grDevice->device, &bufferCreateInfo, NULL, &descriptorIndexBuffer);
        if (vkRes != VK_SUCCESS) {
            LOGE("vkCreateBuffer failed (%d)\n", vkRes);
            res = getGrResult(vkRes);
            goto bail;
        }
    }

    GrDescriptorSet* grDescriptorSet = malloc(sizeof(GrDescriptorSet));
    DescriptorSetSlot* innerSlots = calloc(pCreateInfo->slots, sizeof(DescriptorSetSlot));
    if (innerSlots == NULL || grDescriptorSet == NULL) {
        res = GR_ERROR_OUT_OF_MEMORY;
        goto bail;
    }
    for (unsigned i = 0; i < pCreateInfo->slots; ++i) {
        innerSlots[i].slotIndex = (unsigned)queue_dequeue(grDevice->globalDescriptorSet.bufferSlots);
        if (innerSlots[i].slotIndex == 0 || innerSlots[i].slotIndex > grDevice->globalDescriptorSet.descriptorCount) {
            LOGE("failed to allocate global descriptor set slot\n");
            res = GR_ERROR_OUT_OF_MEMORY;
            goto bail;
        }
        innerSlots[i].slotIndex -= 1;
    }
    *grDescriptorSet = (GrDescriptorSet) {
        .grObj = { GR_OBJ_TYPE_DESCRIPTOR_SET, grDevice },
        .slotCount = pCreateInfo->slots,
        .slots = innerSlots,
        .hostDescriptorPool = hostDescriptorPool,
        .hostDescriptorSet = descriptorSet,
        .descriptorSetLayout = descriptorSetLayout,
        .descriptorIndexBuffer = descriptorIndexBuffer,
        .descriptorMemoryPtr = NULL,// initialized on bind
        .descriptorSetAddress = 0,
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
        if (descriptorIndexBuffer != VK_NULL_HANDLE) {
            VKD.vkDestroyBuffer(grDevice->device, descriptorIndexBuffer, NULL);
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

    const bool mutableDescriptorsSupported = !grDevice->bigDescriptorSetSupported && grDevice->mutableDescriptorsSupported;
    const bool bigDescriptorSetSupported = grDevice->bigDescriptorSetSupported && !grDevice->bigMutableDescriptorSetSupported;
    const bool bigMutableDescriptorSetSupported = grDevice->bigMutableDescriptorSetSupported;

    for (unsigned i = 0; i < slotCount; i++) {
        unsigned slotIndex = startSlot + i;
        DescriptorSetSlot* slot = &grDescriptorSet->slots[slotIndex];
        const GrSampler* grSampler = (GrSampler*)pSamplers[i];

        bool allocNewSlot = slot->type != SLOT_TYPE_SAMPLER;
        releaseSlot(grDevice, slot, allocNewSlot);

        unsigned bigSlotIndex = 0xFFFFFFFF;
        if (bigDescriptorSetSupported || bigMutableDescriptorSetSupported) {
            if (allocNewSlot && !bigMutableDescriptorSetSupported) {
                bigSlotIndex = (unsigned)queue_dequeue(grDevice->globalDescriptorSet.samplerSlots) - 1;
                grDescriptorSet->descriptorMemoryPtr[slotIndex] = bigSlotIndex; 
            } else {
                bigSlotIndex = slot->slotIndex;
                if (bigMutableDescriptorSetSupported || slot->type == SLOT_TYPE_NESTED) {
                    grDescriptorSet->descriptorMemoryPtr[slotIndex] = bigSlotIndex;
                }
            }
        }

        *slot = (DescriptorSetSlot) {
            .type = SLOT_TYPE_SAMPLER,
            .slotIndex = bigSlotIndex,
            .image = {
                .imageInfo = {
                    .sampler = grSampler->sampler,
                    .imageView = VK_NULL_HANDLE,
                    .imageLayout = VK_IMAGE_LAYOUT_UNDEFINED,
                },
            },
        };

        if (bigDescriptorSetSupported || bigMutableDescriptorSetSupported) {
            assert(bigSlotIndex < grDevice->globalDescriptorSet.descriptorCount);
            descriptorSetWrite = (VkWriteDescriptorSet) {
                .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
                .pNext = NULL,
                .dstSet = grDevice->globalDescriptorSet.descriptorTable,
                .dstBinding = bigMutableDescriptorSetSupported ? BIG_MUTABLE_DESCRIPTOR_BINDING_ID : BIG_DESCRIPTOR_SAMPLER_ID,
                .dstArrayElement = bigSlotIndex,
                .descriptorCount = 1,
                .descriptorType = VK_DESCRIPTOR_TYPE_SAMPLER,
                .pImageInfo = &slot->image.imageInfo,
                .pBufferInfo = NULL,
                .pTexelBufferView = NULL,
            };
            VKD.vkUpdateDescriptorSets(grDevice->device, 1, &descriptorSetWrite, 0, NULL);
        }
        if (mutableDescriptorsSupported) {
            descriptorSetWrite = (VkWriteDescriptorSet) {
                .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
                .pNext = NULL,
                .dstSet = grDescriptorSet->hostDescriptorSet,
                .dstBinding = grDevice->mutableSamplerDescriptorSupported ? MUTABLE_DESCRIPTOR_BASE_BINDING_ID : MUTABLE_DESCRIPTOR_SAMPLER_BINDING_ID,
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

    VkWriteDescriptorSet descriptorSetWrites[2];

    const bool mutableDescriptorsSupported = !grDevice->bigDescriptorSetSupported && grDevice->mutableDescriptorsSupported;
    const bool bigDescriptorSetSupported = grDevice->bigDescriptorSetSupported && !grDevice->bigMutableDescriptorSetSupported;
    const bool bigMutableDescriptorSetSupported = grDevice->bigMutableDescriptorSetSupported;

    for (unsigned i = 0; i < slotCount; i++) {
        unsigned slotIndex = startSlot + i;
        DescriptorSetSlot* slot = &grDescriptorSet->slots[slotIndex];
        const GR_IMAGE_VIEW_ATTACH_INFO* info = &pImageViews[i];
        GrObjectType imageObjType = GET_OBJ_TYPE(info->view);
        const GrImageView* grImageView = (GrImageView*)info->view;

        bool allocNewSlot = slot->type != SLOT_TYPE_IMAGE;
        releaseSlot(grDevice, slot, allocNewSlot);

        unsigned bigSlotIndex = 0xFFFFFFFF;
        if (bigDescriptorSetSupported || bigMutableDescriptorSetSupported) {
            if (allocNewSlot && !bigMutableDescriptorSetSupported) {
                bigSlotIndex = (unsigned)queue_dequeue(grDevice->globalDescriptorSet.imageSlots) - 1;
                grDescriptorSet->descriptorMemoryPtr[slotIndex] = bigSlotIndex;
            } else {
                bigSlotIndex = slot->slotIndex;
                if (bigMutableDescriptorSetSupported || slot->type == SLOT_TYPE_NESTED) {
                    grDescriptorSet->descriptorMemoryPtr[slotIndex] = bigSlotIndex;
                }
            }
        }
        *slot = (DescriptorSetSlot) {
            .type = SLOT_TYPE_IMAGE,
            .slotIndex = bigSlotIndex,
            .image = {
                .imageInfo = {
                    .sampler = VK_NULL_HANDLE,
                    .imageView = grImageView->imageView,
                    .imageLayout = getVkImageLayout(info->state, isVkFormatDepthStencil(grImageView->format)),
                },
            },
        };
        if (bigDescriptorSetSupported) {
            assert(bigSlotIndex < grDevice->globalDescriptorSet.descriptorCount);
            unsigned writeCount = 0;
            descriptorSetWrites[writeCount++] = (VkWriteDescriptorSet) {
                .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
                .pNext = NULL,
                .dstSet = grDevice->globalDescriptorSet.descriptorTable,
                .dstBinding = BIG_DESCRIPTOR_SAMPLED_IMAGE_ID,
                .dstArrayElement = bigSlotIndex,
                .descriptorCount = 1,
                .descriptorType = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE,
                .pImageInfo = &slot->image.imageInfo,
                .pBufferInfo = NULL,
                .pTexelBufferView = NULL,
            };
            if (imageObjType == GR_OBJ_TYPE_IMAGE_VIEW && grImageView->isStorageImage && slot->image.imageInfo.imageLayout == VK_IMAGE_LAYOUT_GENERAL) {
                descriptorSetWrites[writeCount++] = (VkWriteDescriptorSet) {
                    .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
                    .pNext = NULL,
                    .dstSet = grDevice->globalDescriptorSet.descriptorTable,
                    .dstBinding = BIG_DESCRIPTOR_STORAGE_IMAGE_ID,
                    .dstArrayElement = bigSlotIndex,
                    .descriptorCount = 1,
                    .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,
                    .pImageInfo = &slot->image.imageInfo,
                    .pBufferInfo = NULL,
                    .pTexelBufferView = NULL,
                };
            }
            VKD.vkUpdateDescriptorSets(grDevice->device, writeCount, descriptorSetWrites, 0, NULL);
        }
        if (mutableDescriptorsSupported) {
            descriptorSetWrites[0] = (VkWriteDescriptorSet) {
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
            VKD.vkUpdateDescriptorSets(grDevice->device, 1, descriptorSetWrites, 0, NULL);
        }
        if (bigMutableDescriptorSetSupported) {
            if (bigSlotIndex >= grDevice->globalDescriptorSet.descriptorCount) {
                LOGE("index overflow %d %d\n", bigSlotIndex, grDevice->globalDescriptorSet.descriptorCount);
                assert(false);
            }
            descriptorSetWrites[0] = (VkWriteDescriptorSet) {
                .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
                .pNext = NULL,
                .dstSet = grDevice->globalDescriptorSet.descriptorTable,
                .dstBinding = BIG_MUTABLE_DESCRIPTOR_BINDING_ID,
                .dstArrayElement = bigSlotIndex,
                .descriptorCount = 1,
                .descriptorType = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE,
                .pImageInfo = &slot->image.imageInfo,
                .pBufferInfo = NULL,
                .pTexelBufferView = NULL,
            };
            VKD.vkUpdateDescriptorSets(grDevice->device, 1, descriptorSetWrites, 0, NULL);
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

    VkWriteDescriptorSet descriptorSetWrites[4];
    VkWriteDescriptorSetInlineUniformBlockEXT strideWrite;

    const bool mutableDescriptorsSupported = !grDevice->bigDescriptorSetSupported && grDevice->mutableDescriptorsSupported;
    const bool bigDescriptorSetSupported = grDevice->bigDescriptorSetSupported && !grDevice->bigMutableDescriptorSetSupported;
    const bool bigMutableDescriptorSetSupported = grDevice->bigMutableDescriptorSetSupported;

    for (unsigned i = 0; i < slotCount; i++) {
        unsigned slotIndex = startSlot + i;
        DescriptorSetSlot* slot = &grDescriptorSet->slots[slotIndex];
        const GR_MEMORY_VIEW_ATTACH_INFO* info = &pMemViews[i];
        GrGpuMemory* grGpuMemory = (GrGpuMemory*)info->mem;
        VkFormat vkFormat = getVkFormat(info->format);
        VkBufferView vkBufferView = VK_NULL_HANDLE;

        bool writeStorageTBO = false;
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
            VkFormatProperties vkFormatProps;
            vki.vkGetPhysicalDeviceFormatProperties(grDevice->physicalDevice, vkFormat, &vkFormatProps);
            writeStorageTBO = (bool)(vkFormatProps.bufferFeatures & VK_FORMAT_FEATURE_STORAGE_TEXEL_BUFFER_BIT);
        }

        bool allocNewSlot = slot->type != SLOT_TYPE_BUFFER;
        releaseSlot(grDevice, slot, allocNewSlot);

        unsigned bigSlotIndex = 0xFFFFFFFF;
        if (bigDescriptorSetSupported || bigMutableDescriptorSetSupported) {
            if (allocNewSlot && !bigMutableDescriptorSetSupported) {
                bigSlotIndex = (unsigned)queue_dequeue(grDevice->globalDescriptorSet.bufferSlots) - 1;
                grDescriptorSet->descriptorMemoryPtr[slotIndex] = bigSlotIndex;
            } else {
                bigSlotIndex = slot->slotIndex;
                if (bigMutableDescriptorSetSupported || slot->type == SLOT_TYPE_NESTED) {
                    grDescriptorSet->descriptorMemoryPtr[slotIndex] = bigSlotIndex;
                }
            }
        }

        *slot = (DescriptorSetSlot) {
            .type = SLOT_TYPE_BUFFER,
            .slotIndex = bigSlotIndex,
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
        if (bigMutableDescriptorSetSupported) {
            if (bigSlotIndex >= grDevice->globalDescriptorSet.descriptorCount) {
                LOGW("index overflow %d %d\n", bigSlotIndex, grDevice->globalDescriptorSet.descriptorCount);
                assert(false);
            }

            if (vkBufferView != VK_NULL_HANDLE) {
                descriptorSetWrites[0] = (VkWriteDescriptorSet) {
                    .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
                    .pNext = NULL,
                    .dstSet = grDevice->globalDescriptorSet.descriptorTable,
                    .dstBinding = BIG_MUTABLE_DESCRIPTOR_BINDING_ID,
                    .dstArrayElement = bigSlotIndex,
                    .descriptorCount = 1,
                    .descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_TEXEL_BUFFER,
                    .pImageInfo = NULL,
                    .pBufferInfo = NULL,
                    .pTexelBufferView = &slot->buffer.bufferView,
                };
            } else {
                descriptorSetWrites[0] = (VkWriteDescriptorSet) {
                    .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
                    .pNext = NULL,
                    .dstSet = grDevice->globalDescriptorSet.descriptorTable,
                    .dstBinding = BIG_MUTABLE_DESCRIPTOR_BINDING_ID,
                    .dstArrayElement = bigSlotIndex,
                    .descriptorCount = 1,
                    .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
                    .pImageInfo = NULL,
                    .pBufferInfo = &slot->buffer.bufferInfo,
                    .pTexelBufferView = NULL,
                };
            }
            strideWrite = (VkWriteDescriptorSetInlineUniformBlockEXT) {
                .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET_INLINE_UNIFORM_BLOCK_EXT,
                .pNext = NULL,
                .dataSize = sizeof(uint32_t),
                .pData = &info->stride,
            };
            descriptorSetWrites[1] = (VkWriteDescriptorSet) {
                .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
                .pNext = &strideWrite,
                .dstSet = grDevice->globalDescriptorSet.descriptorTable,
                .dstBinding = BIG_MUTABLE_DESCRIPTOR_BUFFER_STRIDE_ID,
                .dstArrayElement = bigSlotIndex * sizeof(uint32_t),
                .descriptorCount = sizeof(uint32_t),
                .descriptorType = VK_DESCRIPTOR_TYPE_INLINE_UNIFORM_BLOCK_EXT,
                .pImageInfo = NULL,
                .pBufferInfo = NULL,
                .pTexelBufferView = NULL,
            };
            VKD.vkUpdateDescriptorSets(grDevice->device, 2, descriptorSetWrites, 0, NULL);
        }
        if (bigDescriptorSetSupported) {
            assert(bigSlotIndex < grDevice->globalDescriptorSet.descriptorCount);
            unsigned bigDescriptorWriteCount = 0;
            if (vkBufferView != VK_NULL_HANDLE) {
                descriptorSetWrites[bigDescriptorWriteCount++] = (VkWriteDescriptorSet) {
                    .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
                    .pNext = NULL,
                    .dstSet = grDevice->globalDescriptorSet.descriptorTable,
                    .dstBinding = BIG_DESCRIPTOR_UNIFORM_BUFFER_VIEW_ID,
                    .dstArrayElement = bigSlotIndex,
                    .descriptorCount = 1,
                    .descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_TEXEL_BUFFER,
                    .pImageInfo = NULL,
                    .pBufferInfo = NULL,
                    .pTexelBufferView = &slot->buffer.bufferView,
                };
                if (writeStorageTBO) {
                    descriptorSetWrites[bigDescriptorWriteCount++] = (VkWriteDescriptorSet) {
                        .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
                        .pNext = NULL,
                        .dstSet = grDevice->globalDescriptorSet.descriptorTable,
                        .dstBinding = BIG_DESCRIPTOR_STORAGE_BUFFER_VIEW_ID,
                        .dstArrayElement = bigSlotIndex,
                        .descriptorCount = 1,
                        .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_TEXEL_BUFFER,
                        .pImageInfo = NULL,
                        .pBufferInfo = NULL,
                        .pTexelBufferView = &slot->buffer.bufferView,
                    };
                }
            }
            descriptorSetWrites[bigDescriptorWriteCount++] = (VkWriteDescriptorSet) {
                .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
                .pNext = NULL,
                .dstSet = grDevice->globalDescriptorSet.descriptorTable,
                .dstBinding = BIG_DESCRIPTOR_STORAGE_BUFFER_ID,
                .dstArrayElement = bigSlotIndex,
                .descriptorCount = 1,
                .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
                .pImageInfo = NULL,
                .pBufferInfo = &slot->buffer.bufferInfo,
                .pTexelBufferView = NULL,
            };
            strideWrite = (VkWriteDescriptorSetInlineUniformBlockEXT) {
                .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET_INLINE_UNIFORM_BLOCK_EXT,
                .pNext = NULL,
                .dataSize = sizeof(uint32_t),
                .pData = &info->stride,
            };
            descriptorSetWrites[bigDescriptorWriteCount++] = (VkWriteDescriptorSet) {
                .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
                .pNext = &strideWrite,
                .dstSet = grDevice->globalDescriptorSet.descriptorTable,
                .dstBinding = BIG_DESCRIPTOR_BUFFER_STRIDE_ID,
                .dstArrayElement = bigSlotIndex * sizeof(uint32_t),
                .descriptorCount = sizeof(uint32_t),
                .descriptorType = VK_DESCRIPTOR_TYPE_INLINE_UNIFORM_BLOCK_EXT,
                .pImageInfo = NULL,
                .pBufferInfo = NULL,
                .pTexelBufferView = NULL,
            };
            VKD.vkUpdateDescriptorSets(grDevice->device, bigDescriptorWriteCount, descriptorSetWrites, 0, NULL);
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
    const bool bigDescriptorSetSupported = grDevice->bigDescriptorSetSupported;

    for (unsigned i = 0; i < slotCount; i++) {
        unsigned slotIndex = startSlot + i;
        DescriptorSetSlot* slot = &grDescriptorSet->slots[slotIndex];
        const GR_DESCRIPTOR_SET_ATTACH_INFO* info = &pNestedDescriptorSets[i];
        releaseSlot(grDevice, slot, true);
        if (bigDescriptorSetSupported) {
            grDescriptorSet->descriptorMemoryPtr[slotIndex] = ((GrDescriptorSet*)info->descriptorSet)->descriptorSetAddress + (VkDeviceAddress)(info->slotOffset * sizeof(uint64_t));
        }
        // preserve the slot
        unsigned bigSlotIndex = slot->slotIndex;
        *slot = (DescriptorSetSlot) {
            .type = SLOT_TYPE_NESTED,
            .slotIndex = bigSlotIndex,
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

        releaseSlot(grDevice, slot, true);

        if (grDevice->bigMutableDescriptorSetSupported && slot->type == SLOT_TYPE_NESTED) {
            grDescriptorSet->descriptorMemoryPtr[startSlot + i] = slot->slotIndex;
        }

        slot->type = SLOT_TYPE_NONE;
    }
}

VkResult grInitializeGlobalDescriptorSet(
    GrDevice* grDevice)
{
    unsigned slotCount = grDevice->globalDescriptorSet.descriptorCount;
    VkDescriptorSetLayoutBinding bindings[] = {
        {
            // for anything but buffer views and samplers
            .binding = BIG_DESCRIPTOR_SAMPLED_IMAGE_ID,
            .descriptorType = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE,
            .descriptorCount = slotCount,
            .stageFlags = VK_SHADER_STAGE_ALL,
            .pImmutableSamplers = NULL,
        },{
            // for anything but buffer views and samplers
            .binding = BIG_DESCRIPTOR_STORAGE_IMAGE_ID,
            .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,
            .descriptorCount = slotCount,
            .stageFlags = VK_SHADER_STAGE_ALL,
            .pImmutableSamplers = NULL,
        },{
            // for anything but buffer views and samplers
            .binding = BIG_DESCRIPTOR_UNIFORM_BUFFER_VIEW_ID,
            .descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_TEXEL_BUFFER,
            .descriptorCount = slotCount,
            .stageFlags = VK_SHADER_STAGE_ALL,
            .pImmutableSamplers = NULL,
        },{
            // for anything but buffer views and samplers
            .binding = BIG_DESCRIPTOR_STORAGE_BUFFER_VIEW_ID,
            .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_TEXEL_BUFFER,
            .descriptorCount = slotCount,
            .stageFlags = VK_SHADER_STAGE_ALL,
            .pImmutableSamplers = NULL,
        },{
            // for VkBufferView
            .binding = BIG_DESCRIPTOR_STORAGE_BUFFER_ID,
            .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
            .descriptorCount = slotCount,
            .stageFlags = VK_SHADER_STAGE_ALL,
            .pImmutableSamplers = NULL,
        },{
            // for VkBufferView
            .binding = BIG_DESCRIPTOR_BUFFER_STRIDE_ID,
            .descriptorType = VK_DESCRIPTOR_TYPE_INLINE_UNIFORM_BLOCK_EXT,
            .descriptorCount = slotCount * sizeof(uint32_t),
            .stageFlags = VK_SHADER_STAGE_ALL,
            .pImmutableSamplers = NULL,
        },{
            .binding = BIG_DESCRIPTOR_SAMPLER_ID,
            .descriptorType = VK_DESCRIPTOR_TYPE_SAMPLER,
            .descriptorCount = slotCount,
            .stageFlags = VK_SHADER_STAGE_ALL,
            .pImmutableSamplers = NULL,
        }
    };
    VkDescriptorSetLayoutBinding mutableBindings[] = {
        {
            // for anything but buffer views and samplers
            .binding = BIG_MUTABLE_DESCRIPTOR_BINDING_ID,
            .descriptorType = VK_DESCRIPTOR_TYPE_MUTABLE_VALVE,
            .descriptorCount = slotCount,
            .stageFlags = VK_SHADER_STAGE_ALL,
            .pImmutableSamplers = NULL,
        },{
            .binding = BIG_MUTABLE_DESCRIPTOR_BUFFER_STRIDE_ID,
            .descriptorType = VK_DESCRIPTOR_TYPE_INLINE_UNIFORM_BLOCK_EXT,
            .descriptorCount = slotCount * sizeof(uint32_t),
            .stageFlags = VK_SHADER_STAGE_ALL,
            .pImmutableSamplers = NULL,
        }
    };
    VkDescriptorType mutableDescriptorTypes[] = {
        VK_DESCRIPTOR_TYPE_STORAGE_TEXEL_BUFFER,
        VK_DESCRIPTOR_TYPE_UNIFORM_TEXEL_BUFFER,
        VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,
        VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE,
        VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
        VK_DESCRIPTOR_TYPE_SAMPLER,
    };
    VkMutableDescriptorTypeListVALVE descriptorTypeLists[] = {
        {
            .pDescriptorTypes = mutableDescriptorTypes,
            .descriptorTypeCount = COUNT_OF(mutableDescriptorTypes),
        },
        {
            .pDescriptorTypes = NULL,
            .descriptorTypeCount = 0,
        },
        {
            .pDescriptorTypes = NULL,
            .descriptorTypeCount = 0,
        },
    };
    VkMutableDescriptorTypeCreateInfoVALVE mutableDescriptorTypeCreateInfo = {
        .sType = VK_STRUCTURE_TYPE_MUTABLE_DESCRIPTOR_TYPE_CREATE_INFO_VALVE,
        .pNext = NULL,
        .mutableDescriptorTypeListCount = COUNT_OF(descriptorTypeLists) - 1,// use only 2, 3 will be used for pool
        .pMutableDescriptorTypeLists = descriptorTypeLists,
    };

    VkDescriptorBindingFlags bindingFlags[] = {
        VK_DESCRIPTOR_BINDING_UPDATE_AFTER_BIND_BIT | VK_DESCRIPTOR_BINDING_UPDATE_UNUSED_WHILE_PENDING_BIT | VK_DESCRIPTOR_BINDING_PARTIALLY_BOUND_BIT,
        VK_DESCRIPTOR_BINDING_UPDATE_AFTER_BIND_BIT | VK_DESCRIPTOR_BINDING_UPDATE_UNUSED_WHILE_PENDING_BIT | VK_DESCRIPTOR_BINDING_PARTIALLY_BOUND_BIT,
        VK_DESCRIPTOR_BINDING_UPDATE_AFTER_BIND_BIT | VK_DESCRIPTOR_BINDING_UPDATE_UNUSED_WHILE_PENDING_BIT | VK_DESCRIPTOR_BINDING_PARTIALLY_BOUND_BIT,
        VK_DESCRIPTOR_BINDING_UPDATE_AFTER_BIND_BIT | VK_DESCRIPTOR_BINDING_UPDATE_UNUSED_WHILE_PENDING_BIT | VK_DESCRIPTOR_BINDING_PARTIALLY_BOUND_BIT,
        VK_DESCRIPTOR_BINDING_UPDATE_AFTER_BIND_BIT | VK_DESCRIPTOR_BINDING_UPDATE_UNUSED_WHILE_PENDING_BIT | VK_DESCRIPTOR_BINDING_PARTIALLY_BOUND_BIT,
        VK_DESCRIPTOR_BINDING_UPDATE_AFTER_BIND_BIT | VK_DESCRIPTOR_BINDING_UPDATE_UNUSED_WHILE_PENDING_BIT | VK_DESCRIPTOR_BINDING_PARTIALLY_BOUND_BIT,
        VK_DESCRIPTOR_BINDING_UPDATE_AFTER_BIND_BIT | VK_DESCRIPTOR_BINDING_UPDATE_UNUSED_WHILE_PENDING_BIT | VK_DESCRIPTOR_BINDING_PARTIALLY_BOUND_BIT,
    };
    VkDescriptorSetLayoutBindingFlagsCreateInfo flagsCreateInfo = {
        .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_BINDING_FLAGS_CREATE_INFO,
        .pNext = grDevice->bigMutableDescriptorSetSupported ? &mutableDescriptorTypeCreateInfo : NULL,
        .bindingCount = grDevice->bigMutableDescriptorSetSupported ? COUNT_OF(mutableBindings) : COUNT_OF(bindingFlags),
        .pBindingFlags = bindingFlags,
    };
    VkDescriptorSetLayoutCreateInfo layoutCreateInfo = {
        .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
        .pNext = &flagsCreateInfo,
        .bindingCount = grDevice->bigMutableDescriptorSetSupported ? COUNT_OF(mutableBindings) : COUNT_OF(bindings),
        .pBindings = grDevice->bigMutableDescriptorSetSupported ? mutableBindings : bindings,
        .flags = VK_DESCRIPTOR_SET_LAYOUT_CREATE_UPDATE_AFTER_BIND_POOL_BIT,
    };
    VkResult vkRes = VKD.vkCreateDescriptorSetLayout(grDevice->device, &layoutCreateInfo, NULL, &grDevice->globalDescriptorSet.descriptorTableLayout);
    if (vkRes != VK_SUCCESS) {
        return vkRes;
    }
    VkDescriptorSetLayoutBinding computeDynamicBinding = {
        .binding = BIG_DESCRIPTOR_DYNAMIC_BUFFER_BINDING_ID,
        .descriptorType = grDevice->pushDescriptorSetSupported ? VK_DESCRIPTOR_TYPE_STORAGE_BUFFER : VK_DESCRIPTOR_TYPE_STORAGE_BUFFER_DYNAMIC,
        .descriptorCount = 1,
        .stageFlags = VK_SHADER_STAGE_COMPUTE_BIT,
        .pImmutableSamplers = NULL,
    };
    VkDescriptorSetLayoutCreateInfo dynamicComputeLayoutCreateInfo = {
        .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
        .pNext = NULL,
        .bindingCount = 1,
        .pBindings = &computeDynamicBinding,
        .flags = grDevice->pushDescriptorSetSupported ? VK_DESCRIPTOR_SET_LAYOUT_CREATE_PUSH_DESCRIPTOR_BIT_KHR : 0,
    };
    vkRes = VKD.vkCreateDescriptorSetLayout(grDevice->device, &dynamicComputeLayoutCreateInfo, NULL, &grDevice->globalDescriptorSet.computeDynamicMemoryLayout);
    if (vkRes != VK_SUCCESS) {
        return vkRes;
    }
    VkDescriptorSetLayoutBinding graphicsDynamicBinding = {
        .binding = BIG_DESCRIPTOR_DYNAMIC_BUFFER_BINDING_ID,
        .descriptorType = grDevice->pushDescriptorSetSupported ? VK_DESCRIPTOR_TYPE_STORAGE_BUFFER : VK_DESCRIPTOR_TYPE_STORAGE_BUFFER_DYNAMIC,
        .descriptorCount = 1,
        .stageFlags = VK_SHADER_STAGE_ALL_GRAPHICS,
        .pImmutableSamplers = NULL,
    };
    VkDescriptorSetLayoutCreateInfo dynamicGraphicsLayoutCreateInfo = {
        .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
        .pNext = NULL,
        .bindingCount = 1,
        .pBindings = &graphicsDynamicBinding,
        .flags = grDevice->pushDescriptorSetSupported ? VK_DESCRIPTOR_SET_LAYOUT_CREATE_PUSH_DESCRIPTOR_BIT_KHR : 0,
    };
    vkRes = VKD.vkCreateDescriptorSetLayout(grDevice->device, &dynamicGraphicsLayoutCreateInfo, NULL, &grDevice->globalDescriptorSet.graphicsDynamicMemoryLayout);
    if (vkRes != VK_SUCCESS) {
        return vkRes;
    }
    VkDescriptorSetLayoutBinding atomicDynamicBinding = {
        .binding = BIG_DESCRIPTOR_ATOMIC_BUFFER_BINDING_ID,
        .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
        .descriptorCount = 1,
        .stageFlags = VK_SHADER_STAGE_ALL,
        .pImmutableSamplers = NULL,
    };
    VkDescriptorSetLayoutCreateInfo dynamicAtomicLayoutCreateInfo = {
        .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
        .pNext = NULL,
        .bindingCount = 1,
        .pBindings = &atomicDynamicBinding,
        .flags = 0,
    };
    vkRes = VKD.vkCreateDescriptorSetLayout(grDevice->device, &dynamicAtomicLayoutCreateInfo, NULL, &grDevice->globalDescriptorSet.atomicBufferLayout);
    if (vkRes != VK_SUCCESS) {
        return vkRes;
    }

    VkDescriptorPoolSize poolSizes[] = {
        {
            .type = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE,
            .descriptorCount = slotCount,
        },
        {
            .type = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,
            .descriptorCount = slotCount,
        },
        {
            .type = VK_DESCRIPTOR_TYPE_UNIFORM_TEXEL_BUFFER,
            .descriptorCount = slotCount,
        },
        {
            .type = VK_DESCRIPTOR_TYPE_STORAGE_TEXEL_BUFFER,
            .descriptorCount = slotCount,
        },
        {
            .type = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
            .descriptorCount = slotCount + 2,// 2 for two different queues
        },
        {
            .type = VK_DESCRIPTOR_TYPE_INLINE_UNIFORM_BLOCK_EXT,
            .descriptorCount = slotCount * sizeof(uint32_t),
        },
        {
            .type = VK_DESCRIPTOR_TYPE_SAMPLER,
            .descriptorCount = slotCount,
        }
    };
    VkDescriptorPoolSize mutablePoolSizes[] = {
        {
            .type = VK_DESCRIPTOR_TYPE_MUTABLE_VALVE,
            .descriptorCount = slotCount,
        },
        {
            .type = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
            .descriptorCount = 2,// 2 for two different queues
        },
        {
            .type = VK_DESCRIPTOR_TYPE_INLINE_UNIFORM_BLOCK_EXT,
            .descriptorCount = slotCount * sizeof(uint32_t),
        },
    };
    mutableDescriptorTypeCreateInfo.mutableDescriptorTypeListCount = COUNT_OF(descriptorTypeLists);
    VkDescriptorPoolInlineUniformBlockCreateInfoEXT descriptorPoolInlineUniformBlockCreateInfo = {
        .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_INLINE_UNIFORM_BLOCK_CREATE_INFO_EXT,
        .pNext = grDevice->bigMutableDescriptorSetSupported ? &mutableDescriptorTypeCreateInfo : NULL,
        .maxInlineUniformBlockBindings = 1,
    };
    VkDescriptorPoolCreateInfo poolCreateInfo = {
        .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
        .pNext = &descriptorPoolInlineUniformBlockCreateInfo,
        .maxSets = 3,
        .poolSizeCount = grDevice->bigMutableDescriptorSetSupported ? COUNT_OF(mutablePoolSizes) : COUNT_OF(poolSizes),
        .pPoolSizes = grDevice->bigMutableDescriptorSetSupported ? mutablePoolSizes : poolSizes,
        .flags = VK_DESCRIPTOR_POOL_CREATE_UPDATE_AFTER_BIND_BIT,
    };
    vkRes = VKD.vkCreateDescriptorPool(grDevice->device, &poolCreateInfo, NULL, &grDevice->globalDescriptorSet.descriptorPool);
    if (vkRes != VK_SUCCESS) {
        return vkRes;
    }
    VkDescriptorSetLayout descriptorSetLayouts[] = {
        grDevice->globalDescriptorSet.descriptorTableLayout,
        grDevice->globalDescriptorSet.atomicBufferLayout,
        grDevice->globalDescriptorSet.atomicBufferLayout,
    };
    VkDescriptorSet descriptorSets[3];
    VkDescriptorSetAllocateInfo allocInfo = {
        .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
        .pNext = NULL,
        .descriptorPool = grDevice->globalDescriptorSet.descriptorPool,
        .descriptorSetCount = 3,
        .pSetLayouts = descriptorSetLayouts,
    };
    vkRes = VKD.vkAllocateDescriptorSets(grDevice->device, &allocInfo, descriptorSets);
    if (vkRes != VK_SUCCESS) {
        return vkRes;
    }
    // set descriptor sets into context
    grDevice->globalDescriptorSet.descriptorTable = descriptorSets[0];
    grDevice->globalDescriptorSet.universalQueueAtomicCounterSet = descriptorSets[1];
    grDevice->globalDescriptorSet.computeQueueAtomicCounterSet = descriptorSets[2];
    // write atomic buffer into sets
    VkDescriptorBufferInfo bufferInfos[] = {
        {
            .buffer = grDevice->universalAtomicCounterBuffer,
            .offset = 0,
            .range = VK_WHOLE_SIZE,
        },
        {
            .buffer = grDevice->computeAtomicCounterBuffer,
            .offset = 0,
            .range = VK_WHOLE_SIZE,
        }
    };
    VkWriteDescriptorSet writeAtomicBufferInfo[] = {
        {
            .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
            .pNext = NULL,
            .dstSet = grDevice->globalDescriptorSet.universalQueueAtomicCounterSet,
            .dstBinding = BIG_DESCRIPTOR_ATOMIC_BUFFER_BINDING_ID,
            .dstArrayElement = 0,
            .descriptorCount = 1,
            .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
            .pImageInfo = NULL,
            .pBufferInfo = &bufferInfos[0],
            .pTexelBufferView = NULL,
        },
        {
            .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
            .pNext = NULL,
            .dstSet = grDevice->globalDescriptorSet.computeQueueAtomicCounterSet,
            .dstBinding = BIG_DESCRIPTOR_ATOMIC_BUFFER_BINDING_ID,
            .dstArrayElement = 0,
            .descriptorCount = 1,
            .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
            .pImageInfo = NULL,
            .pBufferInfo = &bufferInfos[1],
            .pTexelBufferView = NULL,
        }
    };
    VKD.vkUpdateDescriptorSets(grDevice->device, COUNT_OF(writeAtomicBufferInfo), writeAtomicBufferInfo, 0, NULL);
    // create queues for global descriptor set slot handling
    grDevice->globalDescriptorSet.samplerSlots = queue_create(grDevice->globalDescriptorSet.descriptorCount);
    grDevice->globalDescriptorSet.bufferSlots = queue_create(grDevice->globalDescriptorSet.descriptorCount);
    grDevice->globalDescriptorSet.imageSlots = queue_create(grDevice->globalDescriptorSet.descriptorCount);
    if (grDevice->globalDescriptorSet.samplerSlots == NULL ||
        grDevice->globalDescriptorSet.bufferSlots == NULL ||
        grDevice->globalDescriptorSet.imageSlots == NULL) {
        return VK_ERROR_OUT_OF_HOST_MEMORY;
    }
    // will be placing (slotIndex + 1) for now, since zeros are excluded
    for (size_t i = 1; i <= grDevice->globalDescriptorSet.descriptorCount; ++i) {
        void* iPtrValue = (void*)i;
        queue_enqueue(grDevice->globalDescriptorSet.samplerSlots, iPtrValue);
        queue_enqueue(grDevice->globalDescriptorSet.imageSlots, iPtrValue);
        queue_enqueue(grDevice->globalDescriptorSet.bufferSlots, iPtrValue);
    }
    return vkRes;
}

void grResetGlobalDescriptorSet(
    GrDevice* grDevice)
{
    if (grDevice->globalDescriptorSet.descriptorPool != VK_NULL_HANDLE) {
        VKD.vkDestroyDescriptorPool(grDevice->device, grDevice->globalDescriptorSet.descriptorPool, NULL);
    }
    if (grDevice->globalDescriptorSet.descriptorTableLayout != VK_NULL_HANDLE) {
        VKD.vkDestroyDescriptorSetLayout(grDevice->device, grDevice->globalDescriptorSet.descriptorTableLayout, NULL);
    }
    if (grDevice->globalDescriptorSet.graphicsDynamicMemoryLayout != VK_NULL_HANDLE) {
        VKD.vkDestroyDescriptorSetLayout(grDevice->device, grDevice->globalDescriptorSet.graphicsDynamicMemoryLayout, NULL);
    }
    if (grDevice->globalDescriptorSet.computeDynamicMemoryLayout != VK_NULL_HANDLE) {
        VKD.vkDestroyDescriptorSetLayout(grDevice->device, grDevice->globalDescriptorSet.computeDynamicMemoryLayout, NULL);
    }
    if (grDevice->globalDescriptorSet.atomicBufferLayout != VK_NULL_HANDLE) {
        VKD.vkDestroyDescriptorSetLayout(grDevice->device, grDevice->globalDescriptorSet.atomicBufferLayout, NULL);
    }
    queue_destroy(grDevice->globalDescriptorSet.samplerSlots);
    queue_destroy(grDevice->globalDescriptorSet.bufferSlots);
    queue_destroy(grDevice->globalDescriptorSet.imageSlots);
}
