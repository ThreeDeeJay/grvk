#include "mantle_internal.h"
#include "amdilc.h"

#define SETS_PER_POOL   (32)

typedef enum _DirtyFlags {
    FLAG_DIRTY_DESCRIPTOR_SETS      = 1u << 0,
    FLAG_DIRTY_FRAMEBUFFER          = 1u << 1,
    FLAG_DIRTY_RENDER_PASS          = 1u << 2,
    FLAG_DIRTY_PIPELINE             = 1u << 3,
    FLAG_DIRTY_DYNAMIC_OFFSET       = 1u << 4,
} DirtyFlags;

static VkRenderPass addRenderPass(
    GrDevice* grDevice,
    VkRenderPass newRenderPass,
    const VkFormat* vkFormats,
    const bool* attachmentUsed,
    const VkImageLayout* vkImageLayouts,
    unsigned attachmentCount,
    VkSampleCountFlags sampleCountFlags)
{
    VkRenderPass foundPass = VK_NULL_HANDLE;
    EnterCriticalSection(&grDevice->renderPassPool.renderPassMutex);
    for (unsigned i = 0; i < grDevice->renderPassPool.renderPassCount; ++i) {
        if (attachmentCount == grDevice->renderPassPool.renderPasses[i].attachmentCount &&
            sampleCountFlags == grDevice->renderPassPool.renderPasses[i].sampleCountFlags &&
            memcmp(grDevice->renderPassPool.renderPasses[i].attachmentFormats, vkFormats, sizeof(VkFormat) * attachmentCount) == 0 &&
            memcmp(grDevice->renderPassPool.renderPasses[i].attachmentUsed, attachmentUsed, sizeof(bool) * attachmentCount) == 0 &&
            memcmp(grDevice->renderPassPool.renderPasses[i].attachmentLayouts, vkImageLayouts, sizeof(VkImageLayout) * attachmentCount) == 0) {
            foundPass = grDevice->renderPassPool.renderPasses[i].renderPass;
            break;
        }
    }
    if (foundPass == VK_NULL_HANDLE) {
        foundPass = newRenderPass;
        grDevice->renderPassPool.renderPassCount++;
        grDevice->renderPassPool.renderPasses = realloc(grDevice->renderPassPool.renderPasses,
                                                                               sizeof(GrRenderPassState) * grDevice->renderPassPool.renderPassCount);
        grDevice->renderPassPool.renderPasses[grDevice->renderPassPool.renderPassCount - 1] = (GrRenderPassState) {
            .renderPass = newRenderPass,
            .attachmentFormats = {},
            .attachmentUsed = {},
            .attachmentLayouts = {},
            .attachmentCount = attachmentCount,
            .sampleCountFlags = sampleCountFlags,
        };
        memcpy(grDevice->renderPassPool.renderPasses[grDevice->renderPassPool.renderPassCount - 1].attachmentFormats, vkFormats, attachmentCount * sizeof(VkFormat));
        memcpy(grDevice->renderPassPool.renderPasses[grDevice->renderPassPool.renderPassCount - 1].attachmentUsed, attachmentUsed, attachmentCount * sizeof(bool));
        memcpy(grDevice->renderPassPool.renderPasses[grDevice->renderPassPool.renderPassCount - 1].attachmentLayouts, vkImageLayouts, attachmentCount * sizeof(VkImageLayout));
    }
    LeaveCriticalSection(&grDevice->renderPassPool.renderPassMutex);
    return foundPass;
}

static VkRenderPass findRenderPass(
    GrDevice* grDevice,
    const VkFormat* vkFormats,
    const bool* attachmentUsed,
    const VkImageLayout* vkImageLayouts,
    unsigned attachmentCount,
    VkSampleCountFlags sampleCountFlags)
{
    VkRenderPass foundPass = VK_NULL_HANDLE;
    EnterCriticalSection(&grDevice->renderPassPool.renderPassMutex);
    for (unsigned i = 0; i < grDevice->renderPassPool.renderPassCount; ++i) {
        if (attachmentCount == grDevice->renderPassPool.renderPasses[i].attachmentCount &&
            sampleCountFlags == grDevice->renderPassPool.renderPasses[i].sampleCountFlags &&
            memcmp(grDevice->renderPassPool.renderPasses[i].attachmentFormats, vkFormats, sizeof(VkFormat) * attachmentCount) == 0 &&
            memcmp(grDevice->renderPassPool.renderPasses[i].attachmentUsed, attachmentUsed, sizeof(bool) * attachmentCount) == 0 &&
            memcmp(grDevice->renderPassPool.renderPasses[i].attachmentLayouts, vkImageLayouts, sizeof(VkImageLayout) * attachmentCount) == 0) {
            foundPass = grDevice->renderPassPool.renderPasses[i].renderPass;
            break;
        }
    }
    LeaveCriticalSection(&grDevice->renderPassPool.renderPassMutex);
    return foundPass;
}

static VkRenderPass getVkRenderPass(
    GrDevice* grDevice,
    const VkFormat* vkFormats,
    const bool* attachmentUsed,
    const VkImageLayout* vkImageLayouts,
    unsigned attachmentCount,
    VkSampleCountFlags sampleCountFlags)
{
    LOGT("%p %p %d %d\n", grDevice, vkFormats, attachmentCount, sampleCountFlags);
    VkRenderPass renderPass = findRenderPass(grDevice, vkFormats, attachmentUsed, vkImageLayouts, attachmentCount, sampleCountFlags);
    if (renderPass != VK_NULL_HANDLE) {
        LOGT("found existing render pass %p\n", renderPass);
        return renderPass;
    }
    VkAttachmentDescription descriptions[GR_MAX_COLOR_TARGETS + 1];
    VkAttachmentReference colorReferences[GR_MAX_COLOR_TARGETS];
    VkAttachmentReference depthStencilReference;
    unsigned descriptionCount = 0;
    unsigned colorReferenceCount = 0;
    bool hasDepthStencil = false;

    for (int i = 0; i < attachmentCount; i++) {
        if (!attachmentUsed[i]) {
            continue;
        }
        VkFormat vkFormat = vkFormats[i];
        bool hasDepth = isVkFormatDepth(vkFormat);
        bool hasStencil = isVkFormatStencil(vkFormat);
        hasDepthStencil = hasStencil || hasDepth;
        if (hasDepth || hasStencil) {
            descriptions[descriptionCount] = (VkAttachmentDescription) {
                .flags = 0,
                .format = vkFormat,
                .samples = sampleCountFlags,
                .loadOp = attachmentUsed[i] && hasDepth ? VK_ATTACHMENT_LOAD_OP_LOAD : VK_ATTACHMENT_LOAD_OP_DONT_CARE,
                .storeOp = attachmentUsed[i] && hasDepth ? VK_ATTACHMENT_STORE_OP_STORE : VK_ATTACHMENT_STORE_OP_DONT_CARE,
                .stencilLoadOp = attachmentUsed[i] && hasStencil ?
                VK_ATTACHMENT_LOAD_OP_LOAD : VK_ATTACHMENT_LOAD_OP_DONT_CARE,
                .stencilStoreOp = attachmentUsed[i] && hasStencil ?
                VK_ATTACHMENT_STORE_OP_STORE : VK_ATTACHMENT_STORE_OP_DONT_CARE,
                .initialLayout = vkImageLayouts[i],
                .finalLayout = vkImageLayouts[i],
            };

            depthStencilReference = (VkAttachmentReference) {
                .attachment = descriptionCount,
                .layout = vkImageLayouts[i],
            };

            descriptionCount++;
        } else {
            descriptions[descriptionCount] = (VkAttachmentDescription) {
                .flags = 0,
                .format = vkFormat,
                .samples = sampleCountFlags,
                .loadOp = VK_ATTACHMENT_LOAD_OP_LOAD,
                .storeOp = attachmentUsed[i] ? VK_ATTACHMENT_STORE_OP_STORE : VK_ATTACHMENT_STORE_OP_DONT_CARE,
                .stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE,
                .stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE,
                .initialLayout = vkImageLayouts[i],
                .finalLayout = vkImageLayouts[i],
            };

            colorReferences[colorReferenceCount] = (VkAttachmentReference) {
                .attachment = descriptionCount,// attachmentUsed[i] ? descriptionCount : VK_ATTACHMENT_UNUSED,
                .layout = vkImageLayouts[i],
            };

            descriptionCount++;
            colorReferenceCount++;
        }
    }

    const VkSubpassDescription subpass = {
        .flags = 0,
        .pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS,
        .inputAttachmentCount = 0,
        .pInputAttachments = NULL,
        .colorAttachmentCount = colorReferenceCount,
        .pColorAttachments = colorReferences,
        .pResolveAttachments = NULL,
        .pDepthStencilAttachment = hasDepthStencil ? &depthStencilReference : NULL,
        .preserveAttachmentCount = 0,
        .pPreserveAttachments = NULL,
    };

    const VkRenderPassCreateInfo renderPassCreateInfo = {
        .sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO,
        .pNext = NULL,
        .flags = 0,
        .attachmentCount = descriptionCount,
        .pAttachments = descriptions,
        .subpassCount = 1,
        .pSubpasses = &subpass,
        .dependencyCount = 0,
        .pDependencies = NULL,
    };

    LOGT("creating render pass with %d\n", descriptionCount);
    VkResult res = VKD.vkCreateRenderPass(grDevice->device, &renderPassCreateInfo, NULL,
                                          &renderPass);
    if (res != VK_SUCCESS) {
        LOGE("vkCreateRenderPass failed (%d)\n", res);
        return VK_NULL_HANDLE;
    }

    VkRenderPass allocatedRenderPass = addRenderPass(grDevice, renderPass, vkFormats, attachmentUsed, vkImageLayouts, attachmentCount, sampleCountFlags);
    if (allocatedRenderPass != renderPass) {
        LOGT("got conflict while render pass slot allocation\n");
        VKD.vkDestroyRenderPass(grDevice->device, renderPass, NULL);
    }
    return allocatedRenderPass;
}

static VkFramebuffer getVkFramebuffer(
    const GrDevice* grDevice,
    VkRenderPass renderPass,
    unsigned attachmentCount,
    const VkImageView* attachments,
    VkExtent3D extent)
{
    VkFramebuffer framebuffer = VK_NULL_HANDLE;

    const VkFramebufferCreateInfo framebufferCreateInfo = {
        .sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO,
        .pNext = NULL,
        .flags = 0,
        .renderPass = renderPass,
        .attachmentCount = attachmentCount,
        .pAttachments = attachments,
        .width = extent.width,
        .height = extent.height,
        .layers = extent.depth,
    };

    if (VKD.vkCreateFramebuffer(grDevice->device, &framebufferCreateInfo, NULL,
                                &framebuffer) != VK_SUCCESS) {
        LOGE("vkCreateFramebuffer failed\n");
        return VK_NULL_HANDLE;
    }

    return framebuffer;
}

static VkImageLayout getDepthStencilVkImageLayout(
    GR_IMAGE_STATE depthState,
    GR_IMAGE_STATE stencilState)
{
    switch (depthState) {
    case GR_IMAGE_STATE_TARGET_RENDER_ACCESS_OPTIMAL:
        switch (stencilState) {
        case GR_IMAGE_STATE_UNINITIALIZED:
            // don't know why bf4 uses this layout here
            //return VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL;
        case GR_IMAGE_STATE_TARGET_RENDER_ACCESS_OPTIMAL:
            return VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
        case GR_IMAGE_STATE_TARGET_SHADER_ACCESS_OPTIMAL:
            return VK_IMAGE_LAYOUT_GENERAL;
        case GR_IMAGE_STATE_TARGET_AND_SHADER_READ_ONLY:
            return VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_STENCIL_READ_ONLY_OPTIMAL;
        default:
            break;
        }
        break;
    case GR_IMAGE_STATE_TARGET_SHADER_ACCESS_OPTIMAL:
        return VK_IMAGE_LAYOUT_GENERAL;
    case GR_IMAGE_STATE_TARGET_AND_SHADER_READ_ONLY:
        switch (stencilState) {
        case GR_IMAGE_STATE_TARGET_RENDER_ACCESS_OPTIMAL:
            return VK_IMAGE_LAYOUT_DEPTH_READ_ONLY_STENCIL_ATTACHMENT_OPTIMAL;
        case GR_IMAGE_STATE_TARGET_SHADER_ACCESS_OPTIMAL:
            return VK_IMAGE_LAYOUT_GENERAL;
        case GR_IMAGE_STATE_TARGET_AND_SHADER_READ_ONLY:
        case GR_IMAGE_STATE_UNINITIALIZED:
            return VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL;
        default:
            break;
        }
        default:
            break;
    }
    LOGW("unhandled depthStencil state combination %d %d\n", depthState, stencilState);
    return VK_IMAGE_LAYOUT_GENERAL;
}

static VkDescriptorPool getVkDescriptorPool(
    const GrDevice* grDevice,
    unsigned stageCount,
    unsigned descriptorTypeCountSize,
    const unsigned* descriptorTypeCounts)
{
    VkDescriptorPool descriptorPool = VK_NULL_HANDLE;

    // Create pool sizes
    unsigned descriptorPoolSizeCount = 0;
    VkDescriptorPoolSize* descriptorPoolSizes = NULL;
    for (unsigned i = 0; i < descriptorTypeCountSize; i++) {
        if (descriptorTypeCounts[i] > 0) {
            descriptorPoolSizeCount++;
            descriptorPoolSizes = realloc(descriptorPoolSizes,
                                          descriptorPoolSizeCount * sizeof(VkDescriptorPoolSize));
            descriptorPoolSizes[descriptorPoolSizeCount - 1] = (VkDescriptorPoolSize) {
                .type = i,
                .descriptorCount = SETS_PER_POOL * descriptorTypeCounts[i],
            };
        }
    }

    const VkDescriptorPoolCreateInfo createInfo = {
        .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
        .pNext = NULL,
        .flags = 0,
        .maxSets = SETS_PER_POOL * stageCount,
        .poolSizeCount = descriptorPoolSizeCount,
        .pPoolSizes = descriptorPoolSizes,
    };

    VkResult res = VKD.vkCreateDescriptorPool(grDevice->device, &createInfo, NULL, &descriptorPool);
    if (res != VK_SUCCESS) {
        LOGE("vkCreateDescriptorPool failed (%d)\n", res);
        assert(false);
    }

    free(descriptorPoolSizes);
    return descriptorPool;
}

static void allocateAtomicCounterMemory(
    const GrDevice* grDevice,
    GrCmdBuffer* grCmdBuffer,
    VkPipelineBindPoint bindPoint)
{
    LOGT("%p %p %d\n", grDevice, grCmdBuffer, bindPoint);
    unsigned heapCount = 0;
    grGetMemoryHeapCount((GR_DEVICE)grDevice, &heapCount);

    GR_MEMORY_HEAP_PROPERTIES heapProps = {};
    GR_SIZE heapPropsSize = sizeof(heapProps);
    GR_UINT suitableHeap = 0;

    for (int i = 0; i < heapCount; i++) {
        grGetMemoryHeapInfo((GR_DEVICE)grDevice, i, GR_INFO_TYPE_MEMORY_HEAP_PROPERTIES, &heapPropsSize, &heapProps);

        if (heapProps.heapMemoryType == GR_HEAP_MEMORY_LOCAL) {
            suitableHeap = i;
            break;
        }
    }
    GR_RESULT heapResult = grGetMemoryHeapInfo((GR_DEVICE)grDevice, suitableHeap, GR_INFO_TYPE_MEMORY_HEAP_PROPERTIES, &heapPropsSize, &heapProps);
    assert(heapResult == GR_SUCCESS);

    VkPhysicalDeviceProperties deviceProperties;
    vki.vkGetPhysicalDeviceProperties(grDevice->physicalDevice, &deviceProperties);
    GR_MEMORY_ALLOC_INFO allocInfo = {};
    //TODO: move this to grDevice init
    unsigned stride = max(sizeof(int), deviceProperties.limits.minStorageBufferOffsetAlignment);
    unsigned allocSize = MAX_UAV_COUNTERS * stride;
    allocInfo.size = (1 + allocSize / heapProps.pageSize) * heapProps.pageSize;
    allocInfo.alignment = 0;
    allocInfo.memPriority = GR_MEMORY_PRIORITY_HIGH;
    allocInfo.heapCount = 1;
    allocInfo.heaps[0] = suitableHeap;
    GR_RESULT allocResult = grAllocMemory((GR_DEVICE)grDevice, &allocInfo, &grCmdBuffer->bindPoint[bindPoint].atomicCounterMemory);
    assert(allocResult == GR_SUCCESS);
    grGpuMemoryBindBuffer(grCmdBuffer->bindPoint[bindPoint].atomicCounterMemory);
    GrGpuMemory* grGpuMemory = (GrGpuMemory*)grCmdBuffer->bindPoint[bindPoint].atomicCounterMemory;
    grCmdBuffer->bindPoint[bindPoint].atomicCounterSlot = (DescriptorSetSlot) {
        .type = SLOT_TYPE_MEMORY_VIEW,
        .memoryView = {
            .vkBuffer = grGpuMemory->buffer,
            .vkFormat = VK_FORMAT_UNDEFINED,
            .offset = 0,
            .range = allocSize,
            .stride = stride,
        },
    };

}


static void fillDescriptorSetSlots(
    GrCmdBuffer* grCmdBuffer,
    const GrDescriptorSet* grDescriptorSet,
    unsigned slotOffset,
    VkPipelineLayout vkPipelineLayout,
    const GrDescriptorSetMapping* pipelineDescriptorSetInfo,
    unsigned* pDescriptorWriteCount,
    VkWriteDescriptorSet* descriptorWrites,
    VkDescriptorImageInfo* imageInfos,
    VkDescriptorBufferInfo* bufferInfos,
    VkBufferView* bufferViews);

static void fillDescriptorSetSlot(
    GrCmdBuffer* grCmdBuffer,
    const DescriptorSetSlot* slot,
    bool isDynamicSlot,
    VkPipelineLayout vkPipelineLayout,
    const GrPipelineDescriptorSlotInfo* descriptorSlotInfo,
    unsigned* pDescriptorWriteCount,
    VkWriteDescriptorSet* descriptorWrites,
    VkDescriptorImageInfo* imageInfos,
    VkDescriptorBufferInfo* bufferInfos,
    VkBufferView* bufferViews)
{
    LOGT("%p %p %p %p %p %p %p %p %p\n",
         grCmdBuffer,
         slot,
         vkPipelineLayout,
         descriptorSlotInfo,
         pDescriptorWriteCount,
         descriptorWrites,
         imageInfos,
         bufferInfos,
         bufferViews);
    VkResult vkRes;
    GrDevice* grDevice = GET_OBJ_DEVICE(grCmdBuffer);
    if (descriptorSlotInfo->slotObjectType == GR_SLOT_UNUSED) {
        return;
    } else if (descriptorSlotInfo->slotObjectType == GR_SLOT_NEXT_DESCRIPTOR_SET) {
        fillDescriptorSetSlots(grCmdBuffer,
                               slot->nested.nextSet,
                               slot->nested.slotOffset,
                               vkPipelineLayout,
                               descriptorSlotInfo->pNextLevelSet,
                               pDescriptorWriteCount,
                               descriptorWrites,
                               imageInfos,
                               bufferInfos,
                               bufferViews);
        return;
    }
    unsigned descriptorWriteSlot = *pDescriptorWriteCount;
    descriptorWrites[descriptorWriteSlot] = (VkWriteDescriptorSet) {
        .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
        .pNext = NULL,
        .dstSet = VK_NULL_HANDLE,// set outside of this function
        .dstBinding = descriptorSlotInfo->bindingIndex,
        .dstArrayElement = 0,
        .descriptorCount = 1,
        .descriptorType = descriptorSlotInfo->descriptorType,
        .pImageInfo = NULL, // Set below
        .pBufferInfo = NULL, // Set below
        .pTexelBufferView = NULL, // Set below
    };
    if (descriptorSlotInfo->descriptorType == VK_DESCRIPTOR_TYPE_SAMPLER) {
        if (slot->type != SLOT_TYPE_SAMPLER) {
            LOGE("unexpected slot type %d for descriptor type %d, binding index %d, descriptor index %d\n",
                 slot->type, descriptorSlotInfo->descriptorType, descriptorSlotInfo->bindingIndex, descriptorSlotInfo->descriptorSlotIndex);
            assert(false);
        }

        imageInfos[descriptorWriteSlot] = (VkDescriptorImageInfo) {
            .sampler = slot->sampler.vkSampler,
            .imageView = VK_NULL_HANDLE,
            .imageLayout = VK_IMAGE_LAYOUT_UNDEFINED,
        };
        descriptorWrites[descriptorWriteSlot].pImageInfo = &imageInfos[descriptorWriteSlot];
    } else if (descriptorSlotInfo->descriptorType == VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE ||
               descriptorSlotInfo->descriptorType == VK_DESCRIPTOR_TYPE_STORAGE_IMAGE) {
        if (slot->type != SLOT_TYPE_IMAGE_VIEW) {
            LOGE("unexpected slot type %d for descriptor type %d, binding index %d, descriptor index %d\n",
                 slot->type, descriptorSlotInfo->descriptorType, descriptorSlotInfo->bindingIndex, descriptorSlotInfo->descriptorSlotIndex);
            assert(false);
        }

        imageInfos[descriptorWriteSlot] = (VkDescriptorImageInfo) {
            .sampler = VK_NULL_HANDLE,
            .imageView = slot->imageView.vkImageView,
            .imageLayout = slot->imageView.vkImageLayout,
        };
        descriptorWrites[descriptorWriteSlot].pImageInfo = &imageInfos[descriptorWriteSlot];
    } else if (descriptorSlotInfo->descriptorType == VK_DESCRIPTOR_TYPE_UNIFORM_TEXEL_BUFFER ||
               descriptorSlotInfo->descriptorType == VK_DESCRIPTOR_TYPE_STORAGE_TEXEL_BUFFER) {
        if (slot->type != SLOT_TYPE_MEMORY_VIEW) {
            LOGE("unexpected slot type %d for descriptor type %d, binding index %d, descriptor index %d\n",
                 slot->type, descriptorSlotInfo->descriptorType, descriptorSlotInfo->bindingIndex, descriptorSlotInfo->descriptorSlotIndex);
            assert(false);
        }

        VkBufferView bufferView = VK_NULL_HANDLE;

        const VkBufferViewCreateInfo createInfo = {
            .sType = VK_STRUCTURE_TYPE_BUFFER_VIEW_CREATE_INFO,
            .pNext = NULL,
            .flags = 0,
            .buffer = slot->memoryView.vkBuffer,
            .format = slot->memoryView.vkFormat,
            .offset = slot->memoryView.offset,
            .range = slot->memoryView.range,
        };

        vkRes = VKD.vkCreateBufferView(grDevice->device, &createInfo, NULL, &bufferView);
        if (vkRes != VK_SUCCESS) {
            LOGE("vkCreateBufferView failed (%d)\n", vkRes);
        }

        // Track buffer view
        grCmdBuffer->bufferViewCount++;
        grCmdBuffer->bufferViews = realloc(grCmdBuffer->bufferViews,
                                           grCmdBuffer->bufferViewCount * sizeof(VkBufferView));
        grCmdBuffer->bufferViews[grCmdBuffer->bufferViewCount - 1] = bufferView;

        bufferViews[descriptorWriteSlot] = bufferView;
        descriptorWrites[descriptorWriteSlot].pTexelBufferView = &bufferViews[descriptorWriteSlot];
    } else if (descriptorSlotInfo->descriptorType == VK_DESCRIPTOR_TYPE_STORAGE_BUFFER) {
        if (slot->type != SLOT_TYPE_MEMORY_VIEW) {
            LOGE("unexpected slot type %d for descriptor type %d, binding index %d, descriptor index %d\n",
                 slot->type, descriptorSlotInfo->descriptorType, descriptorSlotInfo->bindingIndex, descriptorSlotInfo->descriptorSlotIndex);
            assert(false);
        }
        bufferInfos[descriptorWriteSlot] = (VkDescriptorBufferInfo) {
            .buffer = slot->memoryView.vkBuffer,
            .offset = slot->memoryView.offset,
            .range = slot->memoryView.range,
        };
        descriptorWrites[descriptorWriteSlot].pBufferInfo = &bufferInfos[descriptorWriteSlot];
        if (isDynamicSlot) {
            // Buffer offset is passed during descriptor set binding
            descriptorWrites[descriptorWriteSlot].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER_DYNAMIC;
            bufferInfos[descriptorWriteSlot].offset = 0;
        }
        if (descriptorSlotInfo->strideIndex >= 0) {
            LOGT("pushing constants to %d\n", descriptorSlotInfo->strideIndex);
            // Pass memory view stride through push constants
            uint32_t stride = slot->memoryView.stride;
            VKD.vkCmdPushConstants(grCmdBuffer->commandBuffer, vkPipelineLayout,
                                   VK_SHADER_STAGE_VERTEX_BIT,
                                   descriptorSlotInfo->strideIndex * sizeof(uint32_t),
                                   sizeof(uint32_t), &stride);
        }
    } else {
        LOGE("unhandled descriptor type %d\n", descriptorSlotInfo->descriptorType);
        assert(false);
    }
    (*pDescriptorWriteCount)++;
}

static void fillDescriptorSetSlots(
    GrCmdBuffer* grCmdBuffer,
    const GrDescriptorSet* grDescriptorSet,
    unsigned slotOffset,
    VkPipelineLayout vkPipelineLayout,
    const GrDescriptorSetMapping* pipelineDescriptorSetInfo,
    unsigned* pDescriptorWriteCount,
    VkWriteDescriptorSet* descriptorWrites,
    VkDescriptorImageInfo* imageInfos,
    VkDescriptorBufferInfo* bufferInfos,
    VkBufferView* bufferViews)
{
    for (unsigned i = 0; i < pipelineDescriptorSetInfo->descriptorSlotCount; i++) {
        const GrPipelineDescriptorSlotInfo* descriptorSlotInfo = &pipelineDescriptorSetInfo->pDescriptorInfo[i];
        const DescriptorSetSlot* slot = &grDescriptorSet->slots[slotOffset + descriptorSlotInfo->descriptorSlotIndex];
        if (descriptorSlotInfo->slotObjectType == GR_SLOT_NEXT_DESCRIPTOR_SET) {
            LOGT("filling nested descriptor slot %d\n", descriptorSlotInfo->descriptorSlotIndex);
        } else {
            LOGT("filling descriptor slot %d, binding %d, type %d\n", descriptorSlotInfo->descriptorSlotIndex, pipelineDescriptorSetInfo->pDescriptorInfo[i].bindingIndex, pipelineDescriptorSetInfo->pDescriptorInfo[i].descriptorType);
        }
        fillDescriptorSetSlot(
            grCmdBuffer,
            slot,
            false,
            vkPipelineLayout,
            descriptorSlotInfo,
            pDescriptorWriteCount,
            descriptorWrites,
            imageInfos,
            bufferInfos,
            bufferViews);
    }
}

static void updateVkDescriptorSet(
    const GrDevice* grDevice,
    GrCmdBuffer* grCmdBuffer,
    VkPipelineBindPoint bindPoint,
    VkDescriptorSet vkDescriptorSet,
    VkPipelineLayout vkPipelineLayout,
    unsigned slotOffset,
    const GrPipelineShaderInfo* shaderInfo,
    const GrDescriptorSet* grDescriptorSet,
    const DescriptorSetSlot* dynamicMemoryView)
{
    if (shaderInfo == NULL || !shaderInfo->hasShaderAttached) {
        // Nothing to update
        return;
    }
    const GrDynamicMemoryViewSlot* dynamicMapping = &shaderInfo->dynamicMemoryViewMapping;
    unsigned bindingCount = shaderInfo->descriptorBindingCount[0] + (shaderInfo->atomicCounterInfo.atomicCounterBufferUsed ? 1 : 0) +
        (dynamicMapping->slotObjectType != GR_SLOT_UNUSED ? 1 : 0);
    if (bindingCount == 0) {
        return;
    }
    VkDescriptorImageInfo* imageInfos = malloc(bindingCount *
                                               sizeof(VkDescriptorImageInfo));
    VkDescriptorBufferInfo* bufferInfos = malloc(bindingCount *
                                                 sizeof(VkDescriptorBufferInfo));
    VkBufferView* bufferViews = malloc(bindingCount * sizeof(VkBufferView));
    VkWriteDescriptorSet* writes = malloc(bindingCount * sizeof(VkWriteDescriptorSet));

    unsigned descriptorWriteCount = 0;
    fillDescriptorSetSlots(
        grCmdBuffer,
        grDescriptorSet,
        slotOffset,
        vkPipelineLayout,
        &shaderInfo->descriptorSetMapping[0],
        &descriptorWriteCount,
        writes,
        imageInfos,
        bufferInfos,
        bufferViews);
    if (dynamicMapping->slotObjectType != GR_SLOT_UNUSED) {
        if (dynamicMemoryView == NULL) {
            LOGE("dynamic memory view is not set despite the fact it's needed\n");
            assert(false);
        }
        LOGT("filling in dynamic memory view\n");
        GrPipelineDescriptorSlotInfo dynamicDescriptorInfo = {
            .descriptorSlotIndex = 0,
            .slotObjectType = dynamicMapping->slotObjectType,
            .descriptorType = dynamicMapping->descriptorType,
            .bindingIndex = dynamicMapping->bindingIndex,
            .strideIndex = dynamicMapping->strideIndex,
        };
        fillDescriptorSetSlot(
            grCmdBuffer,
            dynamicMemoryView,
            true,
            vkPipelineLayout,
            &dynamicDescriptorInfo,
            &descriptorWriteCount,
            writes,
            imageInfos,
            bufferInfos,
            bufferViews);
    }
    if (shaderInfo->atomicCounterInfo.atomicCounterBufferUsed) {
        if (grCmdBuffer->bindPoint[bindPoint].atomicCounterSlot.type == SLOT_TYPE_NONE) {
            allocateAtomicCounterMemory(grDevice, grCmdBuffer, bindPoint);
        }
        GrPipelineDescriptorSlotInfo atomicCounterDescriptorInfo = {
            .descriptorSlotIndex = 0xFFFF,
            .slotObjectType = GR_SLOT_SHADER_UAV,
            .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
            .bindingIndex = shaderInfo->atomicCounterInfo.bindingIndex,
            .strideIndex = -1,
        };
        fillDescriptorSetSlot(
            grCmdBuffer,
            &grCmdBuffer->bindPoint[bindPoint].atomicCounterSlot,
            false,
            vkPipelineLayout,
            &atomicCounterDescriptorInfo,
            &descriptorWriteCount,
            writes,
            imageInfos,
            bufferInfos,
            bufferViews);
    }
    for (unsigned i = 0; i < descriptorWriteCount; ++i) {
        writes[i].dstSet = vkDescriptorSet;
    }
    VKD.vkUpdateDescriptorSets(grDevice->device, descriptorWriteCount, writes, 0, NULL);

    free(imageInfos);
    free(bufferInfos);
    free(bufferViews);
    free(writes);
}

static void grCmdBufferBeginRenderPass(
    GrCmdBuffer* grCmdBuffer)
{
    const GrDevice* grDevice = GET_OBJ_DEVICE(grCmdBuffer);

    if (grCmdBuffer->hasActiveRenderPass) {
        return;
    }

    const VkRenderPassBeginInfo beginInfo = {
        .sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO,
        .pNext = NULL,
        .renderPass = grCmdBuffer->framebufferState.renderPass,
        .framebuffer = grCmdBuffer->framebufferState.framebuffer,
        .renderArea = (VkRect2D) {
            .offset = { 0, 0 },
            .extent = { grCmdBuffer->minExtent.width, grCmdBuffer->minExtent.height },
        },
        .clearValueCount = 0,
        .pClearValues = NULL,
    };

    VKD.vkCmdBeginRenderPass(grCmdBuffer->commandBuffer, &beginInfo, VK_SUBPASS_CONTENTS_INLINE);
    grCmdBuffer->hasActiveRenderPass = true;
}

void grCmdBufferEndRenderPass(
    GrCmdBuffer* grCmdBuffer)
{
    const GrDevice* grDevice = GET_OBJ_DEVICE(grCmdBuffer);

    if (!grCmdBuffer->hasActiveRenderPass) {
        return;
    }

    VKD.vkCmdEndRenderPass(grCmdBuffer->commandBuffer);
    grCmdBuffer->hasActiveRenderPass = false;
}

static void grCmdBufferUpdateDescriptorSets(
    GrCmdBuffer* grCmdBuffer,
    VkPipelineBindPoint bindPoint)
{
    const GrDevice* grDevice = GET_OBJ_DEVICE(grCmdBuffer);
    GrPipeline* grPipeline = grCmdBuffer->bindPoint[bindPoint].grPipeline;
    VkResult vkRes;

    for (unsigned i = 0; i < 2; i++) {
        if (grCmdBuffer->bindPoint[bindPoint].descriptorPool != VK_NULL_HANDLE) {
            const VkDescriptorSetAllocateInfo descSetAllocateInfo = {
                .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
                .pNext = NULL,
                .descriptorPool = grCmdBuffer->bindPoint[bindPoint].descriptorPool,
                .descriptorSetCount = grPipeline->stageCount, // TODO optimize
                .pSetLayouts = grPipeline->descriptorSetLayouts,
            };

            vkRes = VKD.vkAllocateDescriptorSets(grDevice->device, &descSetAllocateInfo,
                                                 grCmdBuffer->bindPoint[bindPoint].descriptorSets);
            if (vkRes == VK_SUCCESS) {
                break;
            } else if (vkRes != VK_ERROR_OUT_OF_POOL_MEMORY) {
                LOGE("vkAllocateDescriptorSets failed (%d)\n", vkRes);
                break;
            } else if (i > 0) {
                LOGE("descriptor set allocation failed with a new pool\n");
                assert(false);
            }
        }

        // Need a new pool
        grCmdBuffer->bindPoint[bindPoint].descriptorPool =
            getVkDescriptorPool(grDevice, grPipeline->stageCount,
                                COUNT_OF(grPipeline->descriptorTypeCounts),
                                grPipeline->descriptorTypeCounts);

        // Track descriptor pool
        grCmdBuffer->descriptorPoolCount++;
        grCmdBuffer->descriptorPools = realloc(grCmdBuffer->descriptorPools,
                                               grCmdBuffer->descriptorPoolCount *
                                               sizeof(VkDescriptorPool));
        grCmdBuffer->descriptorPools[grCmdBuffer->descriptorPoolCount - 1] =
            grCmdBuffer->bindPoint[bindPoint].descriptorPool;
    }

    for (unsigned i = 0; i < grPipeline->stageCount; i++) {
        updateVkDescriptorSet(grDevice, grCmdBuffer, bindPoint,
                              grCmdBuffer->bindPoint[bindPoint].descriptorSets[i],
                              grPipeline->pipelineLayout,
                              grCmdBuffer->bindPoint[bindPoint].slotOffset,
                              &grPipeline->shaderInfos[i],
                              grCmdBuffer->bindPoint[bindPoint].grDescriptorSet,
                              &grCmdBuffer->bindPoint[bindPoint].dynamicMemoryView);
    }
}

static void grCmdBufferBindDescriptorSets(
    GrCmdBuffer* grCmdBuffer,
    VkPipelineBindPoint bindPoint)
{
    const GrDevice* grDevice = GET_OBJ_DEVICE(grCmdBuffer);
    GrPipeline* grPipeline = grCmdBuffer->bindPoint[bindPoint].grPipeline;

    uint32_t dynamicOffsetCount = 0;
    uint32_t dynamicOffsets[MAX_STAGE_COUNT];

    // Find dynamic offsets used in this pipeline
    // TODO move out of hot path
    for (unsigned i = 0; i < grPipeline->stageCount; i++) {
        if (!grPipeline->shaderInfos[i].hasShaderAttached) {
            continue;
        }

        const GrDynamicMemoryViewSlot* dynamicMapping  = &grPipeline->shaderInfos[i].dynamicMemoryViewMapping;

        if (dynamicMapping->slotObjectType == GR_SLOT_UNUSED) {
            continue;
        }

        dynamicOffsets[dynamicOffsetCount] =
            grCmdBuffer->bindPoint[bindPoint].dynamicMemoryView.memoryView.offset;
        dynamicOffsetCount++;
    }

    VKD.vkCmdBindDescriptorSets(grCmdBuffer->commandBuffer, bindPoint, grPipeline->pipelineLayout,
                                0, grPipeline->stageCount,
                                grCmdBuffer->bindPoint[bindPoint].descriptorSets,
                                dynamicOffsetCount, dynamicOffsets);
}

static void grCmdBufferUpdateResources(
    GrCmdBuffer* grCmdBuffer,
    VkPipelineBindPoint bindPoint)
{
    GrDevice* grDevice = GET_OBJ_DEVICE(grCmdBuffer);
    GrPipeline* grPipeline = grCmdBuffer->bindPoint[bindPoint].grPipeline;
    uint32_t dirtyFlags = grCmdBuffer->bindPoint[bindPoint].dirtyFlags;

    if (dirtyFlags & FLAG_DIRTY_DESCRIPTOR_SETS) {
        grCmdBufferUpdateDescriptorSets(grCmdBuffer, bindPoint);
    }

    if (dirtyFlags & (FLAG_DIRTY_DESCRIPTOR_SETS | FLAG_DIRTY_DYNAMIC_OFFSET)) {
        grCmdBufferBindDescriptorSets(grCmdBuffer, bindPoint);
    }

    if (dirtyFlags & FLAG_DIRTY_RENDER_PASS) {
        bool attachmentUsed[GR_MAX_COLOR_TARGETS + 1];
        for (unsigned i = 0; i < grCmdBuffer->attachmentCount; ++i) {
            VkFormat vkFormat = grCmdBuffer->attachmentFormats[i];
            bool hasDepthStencil = vkFormat == VK_FORMAT_S8_UINT ||
                vkFormat == VK_FORMAT_D16_UNORM ||
                vkFormat == VK_FORMAT_D32_SFLOAT ||
                vkFormat == VK_FORMAT_D16_UNORM_S8_UINT ||
                vkFormat == VK_FORMAT_D32_SFLOAT_S8_UINT;
            if (hasDepthStencil) {
                attachmentUsed[i] = quirkHas(QUIRK_MISSING_DEPTH_STENCIL_TARGET) || grPipeline->createInfo->depthAttachmentEnable;
                // since depthstencil attachment comes last, just break
                break;
            } else {
                attachmentUsed[i] = (grPipeline->createInfo->colorWriteMasks[i] != ~0u);
            }
        }
        VkRenderPass renderPass = getVkRenderPass(grDevice,
                                                  grCmdBuffer->attachmentFormats,
                                                  attachmentUsed,
                                                  grCmdBuffer->attachmentLayouts,
                                                  grCmdBuffer->attachmentCount,
                                                  1 << grCmdBuffer->grMsaaState->renderPassIndex);
        if (renderPass != grCmdBuffer->framebufferState.renderPass) {
            grCmdBuffer->framebufferState.renderPass = renderPass;
            dirtyFlags |= FLAG_DIRTY_FRAMEBUFFER;
        }
    }

    if (dirtyFlags & FLAG_DIRTY_FRAMEBUFFER) {
        grCmdBufferEndRenderPass(grCmdBuffer);

        unsigned fboAttachments = 0;
        VkImageView vkImageViews[COUNT_OF(grCmdBuffer->attachments)];
        for (unsigned i = 0; i < grCmdBuffer->attachmentCount; ++i) {
            VkFormat vkFormat = grCmdBuffer->attachmentFormats[i];
            bool hasDepthStencil = vkFormat == VK_FORMAT_S8_UINT ||
                vkFormat == VK_FORMAT_D16_UNORM ||
                vkFormat == VK_FORMAT_D32_SFLOAT ||
                vkFormat == VK_FORMAT_D16_UNORM_S8_UINT ||
                vkFormat == VK_FORMAT_D32_SFLOAT_S8_UINT;
            if (hasDepthStencil) {
                if (quirkHas(QUIRK_MISSING_DEPTH_STENCIL_TARGET) || grPipeline->createInfo->depthAttachmentEnable) {
                    vkImageViews[fboAttachments++] = grCmdBuffer->attachments[i];
                }
                // since depthstencil attachment comes last, just break
                break;
            } else if (grPipeline->createInfo->colorWriteMasks[i] != ~0u) {
                vkImageViews[fboAttachments++] = grCmdBuffer->attachments[i];
            }
        }
        VkFramebuffer framebuffer = getVkFramebuffer(grDevice, grCmdBuffer->framebufferState.renderPass,
                                                     //grCmdBuffer->attachmentCount,
                                                     fboAttachments,
                                                     vkImageViews,//grCmdBuffer->attachments,
                                                     grCmdBuffer->minExtent);
        grCmdBuffer->framebufferState.framebuffer = framebuffer;

        // Track framebuffer
        grCmdBuffer->framebufferCount++;
        grCmdBuffer->framebuffers =
            realloc(grCmdBuffer->framebuffers,
                    grCmdBuffer->framebufferCount * sizeof(VkFramebuffer));
        grCmdBuffer->framebuffers[grCmdBuffer->framebufferCount - 1] = framebuffer;
    }

    if (dirtyFlags & FLAG_DIRTY_PIPELINE) {
        VkPipeline vkPipeline =
            grPipelineFindOrCreateVkPipeline(grCmdBuffer->framebufferState.renderPass,
                                             grPipeline,
                                             grCmdBuffer->grColorBlendState,
                                             grCmdBuffer->grMsaaState,
                                             grCmdBuffer->grRasterState,
                                             grCmdBuffer->attachmentFormats,
                                             grCmdBuffer->attachmentCount);

        VKD.vkCmdBindPipeline(grCmdBuffer->commandBuffer, bindPoint, vkPipeline);
    }

    grCmdBuffer->bindPoint[bindPoint].dirtyFlags = 0;
}

// Command Buffer Building Functions

GR_VOID GR_STDCALL grCmdBindPipeline(
    GR_CMD_BUFFER cmdBuffer,
    GR_ENUM pipelineBindPoint,
    GR_PIPELINE pipeline)
{
    LOGT("%p 0x%X %p\n", cmdBuffer, pipelineBindPoint, pipeline);
    GrCmdBuffer* grCmdBuffer = (GrCmdBuffer*)cmdBuffer;
    const GrDevice* grDevice = GET_OBJ_DEVICE(grCmdBuffer);
    GrPipeline* grPipeline = (GrPipeline*)pipeline;
    VkPipelineBindPoint vkBindPoint = getVkPipelineBindPoint(pipelineBindPoint);

    if (grPipeline == grCmdBuffer->bindPoint[vkBindPoint].grPipeline) {
        return;
    }

    grCmdBuffer->bindPoint[vkBindPoint].grPipeline = grPipeline;

    if (vkBindPoint == VK_PIPELINE_BIND_POINT_GRAPHICS) {
        grCmdBuffer->bindPoint[vkBindPoint].dirtyFlags |= FLAG_DIRTY_DESCRIPTOR_SETS |
                                                          FLAG_DIRTY_RENDER_PASS |
                                                          FLAG_DIRTY_PIPELINE;
    } else {
        // Pipeline creation isn't deferred for compute, bind now
        VKD.vkCmdBindPipeline(grCmdBuffer->commandBuffer, vkBindPoint,
                              grPipelineFindOrCreateVkPipeline(VK_NULL_HANDLE, grPipeline, NULL, NULL, NULL, NULL, 0));

        grCmdBuffer->bindPoint[vkBindPoint].dirtyFlags |= FLAG_DIRTY_DESCRIPTOR_SETS;
    }
}

GR_VOID GR_STDCALL grCmdBindStateObject(
    GR_CMD_BUFFER cmdBuffer,
    GR_ENUM stateBindPoint,
    GR_STATE_OBJECT state)
{
    LOGT("%p 0x%X %p\n", cmdBuffer, stateBindPoint, state);
    GrCmdBuffer* grCmdBuffer = (GrCmdBuffer*)cmdBuffer;
    GrDevice* grDevice = GET_OBJ_DEVICE(grCmdBuffer);
    VkPipelineBindPoint vkBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;

    // TODO compare objects instead of just pointers

    switch ((GR_STATE_BIND_POINT)stateBindPoint) {
    case GR_STATE_BIND_VIEWPORT: {
        GrViewportStateObject* viewportState = (GrViewportStateObject*)state;
        if (viewportState == grCmdBuffer->grViewportState) {
            break;
        }

        VKD.vkCmdSetViewportWithCountEXT(grCmdBuffer->commandBuffer,
                                         viewportState->viewportCount, viewportState->viewports);
        VKD.vkCmdSetScissorWithCountEXT(grCmdBuffer->commandBuffer, viewportState->scissorCount,
                                        viewportState->scissors);
        grCmdBuffer->grViewportState = viewportState;
    }   break;
    case GR_STATE_BIND_RASTER: {
        GrRasterStateObject* rasterState = (GrRasterStateObject*)state;
        if (rasterState == grCmdBuffer->grRasterState) {
            break;
        }

        VKD.vkCmdSetCullModeEXT(grCmdBuffer->commandBuffer, rasterState->cullMode);
        VKD.vkCmdSetFrontFaceEXT(grCmdBuffer->commandBuffer, rasterState->frontFace);
        VKD.vkCmdSetDepthBias(grCmdBuffer->commandBuffer, rasterState->depthBiasConstantFactor,
                              rasterState->depthBiasClamp, rasterState->depthBiasSlopeFactor);
        grCmdBuffer->grRasterState = rasterState;
        grCmdBuffer->bindPoint[vkBindPoint].dirtyFlags |= FLAG_DIRTY_PIPELINE;
    }   break;
    case GR_STATE_BIND_DEPTH_STENCIL: {
        GrDepthStencilStateObject* depthStencilState = (GrDepthStencilStateObject*)state;
        if (depthStencilState == grCmdBuffer->grDepthStencilState) {
            break;
        }

        VKD.vkCmdSetDepthTestEnableEXT(grCmdBuffer->commandBuffer,
                                       depthStencilState->depthTestEnable);
        VKD.vkCmdSetDepthWriteEnableEXT(grCmdBuffer->commandBuffer,
                                        depthStencilState->depthWriteEnable);
        VKD.vkCmdSetDepthCompareOpEXT(grCmdBuffer->commandBuffer,
                                      depthStencilState->depthCompareOp);
        VKD.vkCmdSetDepthBoundsTestEnableEXT(grCmdBuffer->commandBuffer,
                                             depthStencilState->depthBoundsTestEnable);
        VKD.vkCmdSetStencilTestEnableEXT(grCmdBuffer->commandBuffer,
                                         depthStencilState->stencilTestEnable);
        VKD.vkCmdSetStencilOpEXT(grCmdBuffer->commandBuffer, VK_STENCIL_FACE_FRONT_BIT,
                                 depthStencilState->front.failOp,
                                 depthStencilState->front.passOp,
                                 depthStencilState->front.depthFailOp,
                                 depthStencilState->front.compareOp);
        VKD.vkCmdSetStencilCompareMask(grCmdBuffer->commandBuffer, VK_STENCIL_FACE_FRONT_BIT,
                                       depthStencilState->front.compareMask);
        VKD.vkCmdSetStencilWriteMask(grCmdBuffer->commandBuffer, VK_STENCIL_FACE_FRONT_BIT,
                                     depthStencilState->front.writeMask);
        VKD.vkCmdSetStencilReference(grCmdBuffer->commandBuffer, VK_STENCIL_FACE_FRONT_BIT,
                                     depthStencilState->front.reference);
        VKD.vkCmdSetStencilOpEXT(grCmdBuffer->commandBuffer, VK_STENCIL_FACE_BACK_BIT,
                                 depthStencilState->back.failOp,
                                 depthStencilState->back.passOp,
                                 depthStencilState->back.depthFailOp,
                                 depthStencilState->back.compareOp);
        VKD.vkCmdSetStencilCompareMask(grCmdBuffer->commandBuffer, VK_STENCIL_FACE_BACK_BIT,
                                       depthStencilState->back.compareMask);
        VKD.vkCmdSetStencilWriteMask(grCmdBuffer->commandBuffer, VK_STENCIL_FACE_BACK_BIT,
                                     depthStencilState->back.writeMask);
        VKD.vkCmdSetStencilReference(grCmdBuffer->commandBuffer, VK_STENCIL_FACE_BACK_BIT,
                                     depthStencilState->back.reference);
        VKD.vkCmdSetDepthBounds(grCmdBuffer->commandBuffer,
                                depthStencilState->minDepthBounds, depthStencilState->maxDepthBounds);
        grCmdBuffer->grDepthStencilState = depthStencilState;
    }   break;
    case GR_STATE_BIND_COLOR_BLEND: {
        GrColorBlendStateObject* colorBlendState = (GrColorBlendStateObject*)state;
        if (colorBlendState == grCmdBuffer->grColorBlendState) {
            break;
        }

        VKD.vkCmdSetBlendConstants(grCmdBuffer->commandBuffer, colorBlendState->blendConstants);
        grCmdBuffer->grColorBlendState = colorBlendState;
        grCmdBuffer->bindPoint[vkBindPoint].dirtyFlags |= FLAG_DIRTY_PIPELINE;
    }   break;
    case GR_STATE_BIND_MSAA: {
        GrMsaaStateObject* msaaState = (GrMsaaStateObject*)state;
        if (msaaState == grCmdBuffer->grMsaaState) {
            break;
        }

        grCmdBuffer->grMsaaState = msaaState;
        grCmdBuffer->bindPoint[vkBindPoint].dirtyFlags |= FLAG_DIRTY_RENDER_PASS |
                                                          FLAG_DIRTY_PIPELINE;
    }   break;
    }
}

GR_VOID GR_STDCALL grCmdBindDescriptorSet(
    GR_CMD_BUFFER cmdBuffer,
    GR_ENUM pipelineBindPoint,
    GR_UINT index,
    GR_DESCRIPTOR_SET descriptorSet,
    GR_UINT slotOffset)
{
    LOGT("%p 0x%X %u %p %u\n", cmdBuffer, pipelineBindPoint, index,  descriptorSet, slotOffset);
    GrCmdBuffer* grCmdBuffer = (GrCmdBuffer*)cmdBuffer;
    GrDescriptorSet* grDescriptorSet = (GrDescriptorSet*)descriptorSet;
    VkPipelineBindPoint vkBindPoint = getVkPipelineBindPoint(pipelineBindPoint);

    if (index != 0) {
        LOGW("unsupported index %u\n", index);
    }

    if (grDescriptorSet == grCmdBuffer->bindPoint[vkBindPoint].grDescriptorSet &&
        slotOffset == grCmdBuffer->bindPoint[vkBindPoint].slotOffset) {
        return;
    }

    grCmdBuffer->bindPoint[vkBindPoint].grDescriptorSet = grDescriptorSet;
    grCmdBuffer->bindPoint[vkBindPoint].slotOffset = slotOffset;

    grCmdBuffer->bindPoint[vkBindPoint].dirtyFlags |= FLAG_DIRTY_DESCRIPTOR_SETS;
}

GR_VOID GR_STDCALL grCmdBindDynamicMemoryView(
    GR_CMD_BUFFER cmdBuffer,
    GR_ENUM pipelineBindPoint,
    const GR_MEMORY_VIEW_ATTACH_INFO* pMemView)
{
    LOGT("%p 0x%X %p\n", cmdBuffer, pipelineBindPoint, pMemView);
    GrCmdBuffer* grCmdBuffer = (GrCmdBuffer*)cmdBuffer;
    const GrGpuMemory* grGpuMemory = (GrGpuMemory*)pMemView->mem;
    VkPipelineBindPoint vkBindPoint = getVkPipelineBindPoint(pipelineBindPoint);
    DescriptorSetSlot* dynamicSlot = &grCmdBuffer->bindPoint[vkBindPoint].dynamicMemoryView;

    // FIXME what is pMemView->state for?

    bool dirtySlot = grGpuMemory->buffer != dynamicSlot->memoryView.vkBuffer ||
                     pMemView->range != dynamicSlot->memoryView.range ||
                     pMemView->stride != dynamicSlot->memoryView.stride;
    bool dirtyOffset = pMemView->offset != dynamicSlot->memoryView.offset;

    if (!dirtySlot && !dirtyOffset) {
        return;
    }

    grCmdBuffer->bindPoint[vkBindPoint].dynamicMemoryView = (DescriptorSetSlot) {
        .type = SLOT_TYPE_MEMORY_VIEW,
        .memoryView = {
            .vkBuffer = grGpuMemory->buffer,
            .vkFormat = VK_FORMAT_UNDEFINED, // Only untyped buffers are allowed
            .offset = pMemView->offset,
            .range = pMemView->range,
            .stride = pMemView->stride,
        },
    };

    grCmdBuffer->bindPoint[vkBindPoint].dirtyFlags |=
        (dirtySlot ? FLAG_DIRTY_DESCRIPTOR_SETS : 0) |
        (dirtyOffset ? FLAG_DIRTY_DYNAMIC_OFFSET : 0);
}

GR_VOID GR_STDCALL grCmdBindIndexData(
    GR_CMD_BUFFER cmdBuffer,
    GR_GPU_MEMORY mem,
    GR_GPU_SIZE offset,
    GR_ENUM indexType)
{
    LOGT("%p %p %u 0x%X\n", cmdBuffer, mem, offset, indexType);
    const GrCmdBuffer* grCmdBuffer = (GrCmdBuffer*)cmdBuffer;
    const GrDevice* grDevice = GET_OBJ_DEVICE(grCmdBuffer);
    GrGpuMemory* grGpuMemory = (GrGpuMemory*)mem;

    grGpuMemoryBindBuffer(grGpuMemory);

    VKD.vkCmdBindIndexBuffer(grCmdBuffer->commandBuffer, grGpuMemory->buffer, offset,
                             getVkIndexType(indexType));
}

GR_VOID GR_STDCALL grCmdPrepareMemoryRegions(
    GR_CMD_BUFFER cmdBuffer,
    GR_UINT transitionCount,
    const GR_MEMORY_STATE_TRANSITION* pStateTransitions)
{
    LOGT("%p %u %p\n", cmdBuffer, transitionCount, pStateTransitions);
    GrCmdBuffer* grCmdBuffer = (GrCmdBuffer*)cmdBuffer;
    const GrDevice* grDevice = GET_OBJ_DEVICE(grCmdBuffer);

    grCmdBufferEndRenderPass(grCmdBuffer);

    VkBufferMemoryBarrier* barriers = malloc(transitionCount * sizeof(VkBufferMemoryBarrier));
    VkPipelineStageFlags srcStageFlags = 0;
    VkPipelineStageFlags dstStageFlags = 0;
    for (unsigned i = 0; i < transitionCount; i++) {
        const GR_MEMORY_STATE_TRANSITION* stateTransition = &pStateTransitions[i];
        GrGpuMemory* grGpuMemory = (GrGpuMemory*)stateTransition->mem;

        grGpuMemoryBindBuffer(grGpuMemory);

        srcStageFlags |= getVkPipelineStageFlagsMemory(stateTransition->oldState);
        dstStageFlags |= getVkPipelineStageFlagsMemory(stateTransition->newState);

        barriers[i] = (VkBufferMemoryBarrier) {
            .sType = VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER,
            .pNext = NULL,
            .srcAccessMask = getVkAccessFlagsMemory(stateTransition->oldState),
            .dstAccessMask = getVkAccessFlagsMemory(stateTransition->newState),
            .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
            .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
            .buffer = grGpuMemory->buffer,
            .offset = stateTransition->offset,
            .size = stateTransition->regionSize > 0 ? stateTransition->regionSize : VK_WHOLE_SIZE,
        };
    }

    VKD.vkCmdPipelineBarrier(grCmdBuffer->commandBuffer,
                             srcStageFlags,
                             dstStageFlags,
                             0, 0, NULL, transitionCount, barriers, 0, NULL);
    free(barriers);
}

// FIXME what are target states for?
GR_VOID GR_STDCALL grCmdBindTargets(
    GR_CMD_BUFFER cmdBuffer,
    GR_UINT colorTargetCount,
    const GR_COLOR_TARGET_BIND_INFO* pColorTargets,
    const GR_DEPTH_STENCIL_BIND_INFO* pDepthTarget)
{
    LOGT("%p %u %p %p\n", cmdBuffer, colorTargetCount, pColorTargets, pDepthTarget);
    GrCmdBuffer* grCmdBuffer = (GrCmdBuffer*)cmdBuffer;
    VkPipelineBindPoint vkBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;

    assert(colorTargetCount <= GR_MAX_COLOR_TARGETS);

    // Find minimum extent
    VkExtent3D minExtent = { UINT32_MAX, UINT32_MAX, UINT32_MAX };
    for (unsigned i = 0; i < colorTargetCount; i++) {
        const GrColorTargetView* grColorTargetView = (GrColorTargetView*)pColorTargets[i].view;

        if (grColorTargetView != NULL) {
            minExtent.width = MIN(minExtent.width, grColorTargetView->extent.width);
            minExtent.height = MIN(minExtent.height, grColorTargetView->extent.height);
            minExtent.depth = MIN(minExtent.depth, grColorTargetView->extent.depth);
        }
    }
    if (pDepthTarget != NULL) {
        const GrDepthStencilView* grDepthStencilView = (GrDepthStencilView*)pDepthTarget->view;

        if (grDepthStencilView != NULL) {
            minExtent.width = MIN(minExtent.width, grDepthStencilView->extent.width);
            minExtent.height = MIN(minExtent.height, grDepthStencilView->extent.height);
            minExtent.depth = MIN(minExtent.depth, grDepthStencilView->extent.depth);
        }
    }

    // Copy attachments
    unsigned attachmentCount = 0;
    VkImageView attachments[COUNT_OF(grCmdBuffer->attachments)];
    VkFormat vkFormats[COUNT_OF(grCmdBuffer->attachmentFormats)];
    VkImageLayout vkImageLayouts[COUNT_OF(grCmdBuffer->attachmentLayouts)];
    for (unsigned i = 0; i < colorTargetCount; i++) {
        const GrColorTargetView* grColorTargetView = (GrColorTargetView*)pColorTargets[i].view;

        if (grColorTargetView != NULL) {
            attachments[attachmentCount] = grColorTargetView->imageView;
            vkFormats[attachmentCount] = grColorTargetView->format;
            vkImageLayouts[attachmentCount] = getVkImageLayout(pColorTargets[i].colorTargetState, false);
            attachmentCount++;
        }
    }
    if (pDepthTarget != NULL) {
        const GrDepthStencilView* grDepthStencilView = (GrDepthStencilView*)pDepthTarget->view;

        if (grDepthStencilView != NULL) {
            attachments[attachmentCount] = grDepthStencilView->imageView;
            vkFormats[attachmentCount] = grDepthStencilView->format;
            vkImageLayouts[attachmentCount] = getDepthStencilVkImageLayout(pDepthTarget->depthState, pDepthTarget->stencilState);
            attachmentCount++;
        }
    }

    if (memcmp(&minExtent, &grCmdBuffer->minExtent, sizeof(minExtent)) != 0 ||
        attachmentCount != grCmdBuffer->attachmentCount ||
        memcmp(vkImageLayouts, grCmdBuffer->attachmentLayouts, attachmentCount * sizeof(VkImageLayout)) != 0 ||
        memcmp(attachments, grCmdBuffer->attachments, attachmentCount * sizeof(VkImageView)) != 0) {
        // Targets have changed
        grCmdBuffer->minExtent = minExtent;
        grCmdBuffer->attachmentCount = attachmentCount;
        memcpy(grCmdBuffer->attachments, attachments, attachmentCount * sizeof(VkImageView));
        memcpy(grCmdBuffer->attachmentFormats, vkFormats, attachmentCount * sizeof(VkFormat));
        memcpy(grCmdBuffer->attachmentLayouts, vkImageLayouts, attachmentCount * sizeof(VkImageLayout));
        grCmdBuffer->bindPoint[vkBindPoint].dirtyFlags |= FLAG_DIRTY_RENDER_PASS | FLAG_DIRTY_FRAMEBUFFER;
    }
}

GR_VOID GR_STDCALL grCmdPrepareImages(
    GR_CMD_BUFFER cmdBuffer,
    GR_UINT transitionCount,
    const GR_IMAGE_STATE_TRANSITION* pStateTransitions)
{
    LOGT("%p %u %p\n", cmdBuffer, transitionCount, pStateTransitions);
    GrCmdBuffer* grCmdBuffer = (GrCmdBuffer*)cmdBuffer;
    const GrDevice* grDevice = GET_OBJ_DEVICE(grCmdBuffer);

    grCmdBufferEndRenderPass(grCmdBuffer);

    VkPipelineStageFlags srcStageFlags = 0;
    VkPipelineStageFlags dstStageFlags = 0;

    VkImageMemoryBarrier* barriers = malloc(transitionCount * sizeof(VkImageMemoryBarrier));
    for (unsigned i = 0; i < transitionCount; i++) {
        const GR_IMAGE_STATE_TRANSITION* stateTransition = &pStateTransitions[i];
        GrImage* grImage = (GrImage*)stateTransition->image;
        bool multiplyCubeLayers = quirkHas(QUIRK_CUBEMAP_LAYER_DIV_6) && grImage->isCube;
        bool isFormatDepthStencil = isVkFormatDepthStencil(grImage->format);

        srcStageFlags |= getVkPipelineStageFlagsImage(stateTransition->oldState);
        dstStageFlags |= getVkPipelineStageFlagsImage(stateTransition->newState);
        barriers[i] = (VkImageMemoryBarrier) {
            .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
            .pNext = NULL,
            .srcAccessMask = getVkAccessFlagsImage(stateTransition->oldState, isFormatDepthStencil),
            .dstAccessMask = getVkAccessFlagsImage(stateTransition->newState, isFormatDepthStencil),
            .oldLayout = getVkImageLayout(stateTransition->oldState, isFormatDepthStencil),
            .newLayout = getVkImageLayout(stateTransition->newState, isFormatDepthStencil),
            .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
            .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
            .image = grImage->image,
            .subresourceRange = getVkImageSubresourceRange(stateTransition->subresourceRange,
                                                           multiplyCubeLayers),
        };
    }

    VKD.vkCmdPipelineBarrier(grCmdBuffer->commandBuffer,
                             srcStageFlags,
                             dstStageFlags,
                             0, 0, NULL, 0, NULL, transitionCount, barriers);
    free(barriers);
}

GR_VOID GR_STDCALL grCmdDraw(
    GR_CMD_BUFFER cmdBuffer,
    GR_UINT firstVertex,
    GR_UINT vertexCount,
    GR_UINT firstInstance,
    GR_UINT instanceCount)
{
    LOGT("%p %u %u %u %u\n", cmdBuffer, firstVertex, vertexCount, firstInstance, instanceCount);
    GrCmdBuffer* grCmdBuffer = (GrCmdBuffer*)cmdBuffer;
    const GrDevice* grDevice = GET_OBJ_DEVICE(grCmdBuffer);

    grCmdBufferUpdateResources(grCmdBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS);
    grCmdBufferBeginRenderPass(grCmdBuffer);

    VKD.vkCmdDraw(grCmdBuffer->commandBuffer,
                  vertexCount, instanceCount, firstVertex, firstInstance);
}

GR_VOID GR_STDCALL grCmdDrawIndexed(
    GR_CMD_BUFFER cmdBuffer,
    GR_UINT firstIndex,
    GR_UINT indexCount,
    GR_INT vertexOffset,
    GR_UINT firstInstance,
    GR_UINT instanceCount)
{
    LOGT("%p %u %u %d %u %u\n",
         cmdBuffer, firstIndex, indexCount, vertexOffset, firstInstance, instanceCount);
    GrCmdBuffer* grCmdBuffer = (GrCmdBuffer*)cmdBuffer;
    const GrDevice* grDevice = GET_OBJ_DEVICE(grCmdBuffer);

    grCmdBufferUpdateResources(grCmdBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS);
    grCmdBufferBeginRenderPass(grCmdBuffer);

    VKD.vkCmdDrawIndexed(grCmdBuffer->commandBuffer,
                         indexCount, instanceCount, firstIndex, vertexOffset, firstInstance);
}

GR_VOID GR_STDCALL grCmdDrawIndirect(
    GR_CMD_BUFFER cmdBuffer,
    GR_GPU_MEMORY mem,
    GR_GPU_SIZE offset)
{
    LOGT("%p %p %u\n", cmdBuffer, mem, offset);
    GrCmdBuffer* grCmdBuffer = (GrCmdBuffer*)cmdBuffer;
    const GrDevice* grDevice = GET_OBJ_DEVICE(grCmdBuffer);
    GrGpuMemory* grGpuMemory = (GrGpuMemory*)mem;

    grCmdBufferUpdateResources(grCmdBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS);
    grCmdBufferBeginRenderPass(grCmdBuffer);

    VKD.vkCmdDrawIndirect(grCmdBuffer->commandBuffer, grGpuMemory->buffer, offset, 1, 0);
}

GR_VOID GR_STDCALL grCmdDrawIndexedIndirect(
    GR_CMD_BUFFER cmdBuffer,
    GR_GPU_MEMORY mem,
    GR_GPU_SIZE offset)
{
    LOGT("%p %p %u\n", cmdBuffer, mem, offset);
    GrCmdBuffer* grCmdBuffer = (GrCmdBuffer*)cmdBuffer;
    const GrDevice* grDevice = GET_OBJ_DEVICE(grCmdBuffer);
    GrGpuMemory* grGpuMemory = (GrGpuMemory*)mem;

    grCmdBufferUpdateResources(grCmdBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS);
    grCmdBufferBeginRenderPass(grCmdBuffer);

    VKD.vkCmdDrawIndexedIndirect(grCmdBuffer->commandBuffer, grGpuMemory->buffer, offset, 1, 0);
}

GR_VOID GR_STDCALL grCmdDispatch(
    GR_CMD_BUFFER cmdBuffer,
    GR_UINT x,
    GR_UINT y,
    GR_UINT z)
{
    LOGT("%p %u %u %u\n", cmdBuffer, x, y, z);
    GrCmdBuffer* grCmdBuffer = (GrCmdBuffer*)cmdBuffer;
    const GrDevice* grDevice = GET_OBJ_DEVICE(grCmdBuffer);

    grCmdBufferUpdateResources(grCmdBuffer, VK_PIPELINE_BIND_POINT_COMPUTE);
    grCmdBufferEndRenderPass(grCmdBuffer);

    VKD.vkCmdDispatch(grCmdBuffer->commandBuffer, x, y, z);
}

GR_VOID GR_STDCALL grCmdDispatchIndirect(
    GR_CMD_BUFFER cmdBuffer,
    GR_GPU_MEMORY mem,
    GR_GPU_SIZE offset)
{
    LOGT("%p %p %u\n", cmdBuffer, mem, offset);
    GrCmdBuffer* grCmdBuffer = (GrCmdBuffer*)cmdBuffer;
    const GrDevice* grDevice = GET_OBJ_DEVICE(grCmdBuffer);
    GrGpuMemory* grGpuMemory = (GrGpuMemory*)mem;

    grCmdBufferUpdateResources(grCmdBuffer, VK_PIPELINE_BIND_POINT_COMPUTE);
    grCmdBufferEndRenderPass(grCmdBuffer);
    grGpuMemoryBindBuffer(grGpuMemory);

    VKD.vkCmdDispatchIndirect(grCmdBuffer->commandBuffer, grGpuMemory->buffer, offset);
}

GR_VOID GR_STDCALL grCmdCopyMemory(
    GR_CMD_BUFFER cmdBuffer,
    GR_GPU_MEMORY srcMem,
    GR_GPU_MEMORY destMem,
    GR_UINT regionCount,
    const GR_MEMORY_COPY* pRegions)
{
    LOGT("%p %p %p %u %p\n", cmdBuffer, srcMem, destMem, regionCount, pRegions);
    GrCmdBuffer* grCmdBuffer = (GrCmdBuffer*)cmdBuffer;
    const GrDevice* grDevice = GET_OBJ_DEVICE(grCmdBuffer);
    GrGpuMemory* grSrcGpuMemory = (GrGpuMemory*)srcMem;
    GrGpuMemory* grDstGpuMemory = (GrGpuMemory*)destMem;

    grCmdBufferEndRenderPass(grCmdBuffer);
    grGpuMemoryBindBuffer(grSrcGpuMemory);
    grGpuMemoryBindBuffer(grDstGpuMemory);

    VkBufferCopy* vkRegions = malloc(regionCount * sizeof(VkBufferCopy));
    for (unsigned i = 0; i < regionCount; i++) {
        const GR_MEMORY_COPY* region = &pRegions[i];

        vkRegions[i] = (VkBufferCopy) {
            .srcOffset = region->srcOffset,
            .dstOffset = region->destOffset,
            .size = region->copySize,
        };
    }

    VKD.vkCmdCopyBuffer(grCmdBuffer->commandBuffer, grSrcGpuMemory->buffer, grDstGpuMemory->buffer,
                        regionCount, vkRegions);

    free(vkRegions);
}

GR_VOID GR_STDCALL grCmdCopyImage(
    GR_CMD_BUFFER cmdBuffer,
    GR_IMAGE srcImage,
    GR_IMAGE destImage,
    GR_UINT regionCount,
    const GR_IMAGE_COPY* pRegions)
{
    LOGT("%p %p %p %u %p\n", cmdBuffer, srcImage, destImage, regionCount, pRegions);
    GrCmdBuffer* grCmdBuffer = (GrCmdBuffer*)cmdBuffer;
    const GrDevice* grDevice = GET_OBJ_DEVICE(grCmdBuffer);
    GrImage* grSrcImage = (GrImage*)srcImage;
    GrImage* grDstImage = (GrImage*)destImage;
    unsigned srcTileSize = getVkFormatTileSize(grSrcImage->format);
    unsigned dstTileSize = getVkFormatTileSize(grDstImage->format);
    unsigned extentTileSize = srcTileSize > dstTileSize ? dstTileSize : srcTileSize;

    if (quirkHas(QUIRK_COMPRESSED_IMAGE_COPY_IN_TEXELS)) {
        srcTileSize = 1;
        dstTileSize = 1;
        extentTileSize = 1;
    }

    grCmdBufferEndRenderPass(grCmdBuffer);

    if (grSrcImage->image != VK_NULL_HANDLE) {
        VkImageCopy* vkRegions = malloc(regionCount * sizeof(VkImageCopy));
        for (unsigned i = 0; i < regionCount; i++) {
            const GR_IMAGE_COPY* region = &pRegions[i];

            vkRegions[i] = (VkImageCopy) {
                .srcSubresource = getVkImageSubresourceLayers(region->srcSubresource),
                .srcOffset = {
                    region->srcOffset.x * srcTileSize,
                    region->srcOffset.y * srcTileSize,
                    region->srcOffset.z,
                },
                .dstSubresource = getVkImageSubresourceLayers(region->destSubresource),
                .dstOffset = {
                    region->destOffset.x * dstTileSize,
                    region->destOffset.y * dstTileSize,
                    region->destOffset.z,
                },
                .extent = {
                    region->extent.width * extentTileSize,
                    region->extent.height * extentTileSize,
                    region->extent.depth,
                },
            };
        }

        VKD.vkCmdCopyImage(grCmdBuffer->commandBuffer,
                           grSrcImage->image, getVkImageLayout(GR_IMAGE_STATE_DATA_TRANSFER, false),
                           grDstImage->image, getVkImageLayout(GR_IMAGE_STATE_DATA_TRANSFER, false),// image format isn't used
                           regionCount, vkRegions);

        free(vkRegions);
    } else {
        VkBufferImageCopy* vkRegions = malloc(regionCount * sizeof(VkBufferImageCopy));
        for (unsigned i = 0; i < regionCount; i++) {
            const GR_IMAGE_COPY* region = &pRegions[i];

            if (region->srcSubresource.aspect != GR_IMAGE_ASPECT_COLOR) {
                LOGW("unhandled non-color aspect 0x%X\n", region->srcSubresource.aspect);
            }
            if (region->srcOffset.x != 0 || region->srcOffset.y != 0 || region->srcOffset.z != 0) {
                LOGW("unhandled region offset %u %u %u for buffer\n",
                     region->srcOffset.x, region->srcOffset.y, region->srcOffset.z);
            }

            const VkExtent3D srcTexelExtent = {
                grSrcImage->extent.width * srcTileSize,
                grSrcImage->extent.height * srcTileSize,
                grSrcImage->extent.depth,
            };

            vkRegions[i] = (VkBufferImageCopy) {
                .bufferOffset = grImageGetBufferOffset(srcTexelExtent, grSrcImage->format,
                                                       region->srcSubresource.arraySlice,
                                                       grSrcImage->arrayLayers,
                                                       region->srcSubresource.mipLevel),
                .bufferRowLength = 0,
                .bufferImageHeight = 0,
                .imageSubresource = getVkImageSubresourceLayers(region->destSubresource),
                .imageOffset = {
                    region->destOffset.x * dstTileSize,
                    region->destOffset.y * dstTileSize,
                    region->destOffset.z,
                },
                .imageExtent = {
                    region->extent.width * dstTileSize,
                    region->extent.height * dstTileSize,
                    region->extent.depth,
                },
            };
        }

        VKD.vkCmdCopyBufferToImage(grCmdBuffer->commandBuffer,
                                   grSrcImage->buffer, grDstImage->image,
                                   getVkImageLayout(GR_IMAGE_STATE_DATA_TRANSFER, false),
                                   regionCount, vkRegions);

        free(vkRegions);
    }
}

GR_VOID GR_STDCALL grCmdCopyMemoryToImage(
    GR_CMD_BUFFER cmdBuffer,
    GR_GPU_MEMORY srcMem,
    GR_IMAGE destImage,
    GR_UINT regionCount,
    const GR_MEMORY_IMAGE_COPY* pRegions)
{
    LOGT("%p %p %p %u %p\n", cmdBuffer, srcMem, destImage, regionCount, pRegions);
    GrCmdBuffer* grCmdBuffer = (GrCmdBuffer*)cmdBuffer;
    const GrDevice* grDevice = GET_OBJ_DEVICE(grCmdBuffer);
    GrGpuMemory* grSrcGpuMemory = (GrGpuMemory*)srcMem;
    GrImage* grDstImage = (GrImage*)destImage;
    unsigned dstTileSize = getVkFormatTileSize(grDstImage->format);

    if (quirkHas(QUIRK_COMPRESSED_IMAGE_COPY_IN_TEXELS)) {
        dstTileSize = 1;
    }

    grCmdBufferEndRenderPass(grCmdBuffer);
    grGpuMemoryBindBuffer(grSrcGpuMemory);

    VkBufferImageCopy* vkRegions = malloc(regionCount * sizeof(VkBufferImageCopy));
    for (unsigned i = 0; i < regionCount; i++) {
        const GR_MEMORY_IMAGE_COPY* region = &pRegions[i];

        vkRegions[i] = (VkBufferImageCopy) {
            .bufferOffset = region->memOffset,
            .bufferRowLength = 0,
            .bufferImageHeight = 0,
            .imageSubresource = getVkImageSubresourceLayers(region->imageSubresource),
            .imageOffset = {
                region->imageOffset.x * dstTileSize,
                region->imageOffset.y * dstTileSize,
                region->imageOffset.z
            },
            .imageExtent = {
                MIN(region->imageExtent.width * dstTileSize,
                    MIP(grDstImage->extent.width, region->imageSubresource.mipLevel)),
                MIN(region->imageExtent.height * dstTileSize,
                    MIP(grDstImage->extent.height, region->imageSubresource.mipLevel)),
                region->imageExtent.depth,
            },
        };
    }

    VKD.vkCmdCopyBufferToImage(grCmdBuffer->commandBuffer, grSrcGpuMemory->buffer,
                               grDstImage->image, getVkImageLayout(GR_IMAGE_STATE_DATA_TRANSFER, false),
                               regionCount, vkRegions);

    free(vkRegions);
}

GR_VOID GR_STDCALL grCmdCopyImageToMemory(
    GR_CMD_BUFFER cmdBuffer,
    GR_IMAGE srcImage,
    GR_GPU_MEMORY destMem,
    GR_UINT regionCount,
    const GR_MEMORY_IMAGE_COPY* pRegions)
{
    LOGT("%p %p %p %u %p\n", cmdBuffer, srcImage, destMem, regionCount, pRegions);
    GrCmdBuffer* grCmdBuffer = (GrCmdBuffer*)cmdBuffer;
    const GrDevice* grDevice = GET_OBJ_DEVICE(grCmdBuffer);
    GrImage* grSrcImage = (GrImage*)srcImage;
    GrGpuMemory* grDstGpuMemory = (GrGpuMemory*)destMem;
    unsigned srcTileSize = getVkFormatTileSize(grSrcImage->format);

    if (quirkHas(QUIRK_COMPRESSED_IMAGE_COPY_IN_TEXELS)) {
        srcTileSize = 1;
    }

    grCmdBufferEndRenderPass(grCmdBuffer);
    grGpuMemoryBindBuffer(grDstGpuMemory);

    VkBufferImageCopy* vkRegions = malloc(regionCount * sizeof(VkBufferImageCopy));
    for (unsigned i = 0; i < regionCount; i++) {
        const GR_MEMORY_IMAGE_COPY* region = &pRegions[i];

        vkRegions[i] = (VkBufferImageCopy) {
            .bufferOffset = region->memOffset,
            .bufferRowLength = 0,
            .bufferImageHeight = 0,
            .imageSubresource = getVkImageSubresourceLayers(region->imageSubresource),
            .imageOffset = {
                region->imageOffset.x * srcTileSize,
                region->imageOffset.y * srcTileSize,
                region->imageOffset.z
            },
            .imageExtent = {
                MIN(region->imageExtent.width * srcTileSize,
                    MIP(grSrcImage->extent.width, region->imageSubresource.mipLevel)),
                MIN(region->imageExtent.height * srcTileSize,
                    MIP(grSrcImage->extent.height, region->imageSubresource.mipLevel)),
                region->imageExtent.depth,
            },
        };
    }

    VKD.vkCmdCopyImageToBuffer(grCmdBuffer->commandBuffer, grSrcImage->image,
                               getVkImageLayout(GR_IMAGE_STATE_DATA_TRANSFER, false),
                               grDstGpuMemory->buffer, regionCount, vkRegions);

    free(vkRegions);
}

GR_VOID GR_STDCALL grCmdUpdateMemory(
    GR_CMD_BUFFER cmdBuffer,
    GR_GPU_MEMORY destMem,
    GR_GPU_SIZE destOffset,
    GR_GPU_SIZE dataSize,
    const GR_UINT32* pData)
{
    LOGT("%p %p %u %u %p\n", cmdBuffer, destMem, destOffset, dataSize, pData);
    GrCmdBuffer* grCmdBuffer = (GrCmdBuffer*)cmdBuffer;
    const GrDevice* grDevice = GET_OBJ_DEVICE(grCmdBuffer);
    GrGpuMemory* grDstGpuMemory = (GrGpuMemory*)destMem;

    grCmdBufferEndRenderPass(grCmdBuffer);
    grGpuMemoryBindBuffer(grDstGpuMemory);

    VKD.vkCmdUpdateBuffer(grCmdBuffer->commandBuffer, grDstGpuMemory->buffer, destOffset,
                          dataSize, pData);
}

GR_VOID GR_STDCALL grCmdFillMemory(
    GR_CMD_BUFFER cmdBuffer,
    GR_GPU_MEMORY destMem,
    GR_GPU_SIZE destOffset,
    GR_GPU_SIZE fillSize,
    GR_UINT32 data)
{
    LOGT("%p %p %u %u %u\n", cmdBuffer, destMem, destOffset, fillSize, data);
    GrCmdBuffer* grCmdBuffer = (GrCmdBuffer*)cmdBuffer;
    const GrDevice* grDevice = GET_OBJ_DEVICE(grCmdBuffer);
    GrGpuMemory* grDstGpuMemory = (GrGpuMemory*)destMem;

    grCmdBufferEndRenderPass(grCmdBuffer);
    grGpuMemoryBindBuffer(grDstGpuMemory);

    VKD.vkCmdFillBuffer(grCmdBuffer->commandBuffer, grDstGpuMemory->buffer, destOffset,
                        fillSize, data);
}

GR_VOID GR_STDCALL grCmdClearColorImage(
    GR_CMD_BUFFER cmdBuffer,
    GR_IMAGE image,
    const GR_FLOAT color[4],
    GR_UINT rangeCount,
    const GR_IMAGE_SUBRESOURCE_RANGE* pRanges)
{
    LOGT("%p %p %g %g %g %g %u %p\n",
         cmdBuffer, image, color[0], color[1], color[2], color[3], rangeCount, pRanges);
    GrCmdBuffer* grCmdBuffer = (GrCmdBuffer*)cmdBuffer;
    const GrDevice* grDevice = GET_OBJ_DEVICE(grCmdBuffer);
    GrImage* grImage = (GrImage*)image;

    grCmdBufferEndRenderPass(grCmdBuffer);

    const VkClearColorValue vkColor = {
        .float32 = { color[0], color[1], color[2], color[3] },
    };

    VkImageSubresourceRange* vkRanges = malloc(rangeCount * sizeof(VkImageSubresourceRange));
    for (int i = 0; i < rangeCount; i++) {
        bool multiplyCubeLayers = quirkHas(QUIRK_CUBEMAP_LAYER_DIV_6) && grImage->isCube;

        vkRanges[i] = getVkImageSubresourceRange(pRanges[i], multiplyCubeLayers);
    }

    VKD.vkCmdClearColorImage(grCmdBuffer->commandBuffer, grImage->image,
                             getVkImageLayout(GR_IMAGE_STATE_CLEAR, false),
                             &vkColor, rangeCount, vkRanges);

    free(vkRanges);
}

GR_VOID GR_STDCALL grCmdClearColorImageRaw(
    GR_CMD_BUFFER cmdBuffer,
    GR_IMAGE image,
    const GR_UINT32 color[4],
    GR_UINT rangeCount,
    const GR_IMAGE_SUBRESOURCE_RANGE* pRanges)
{
    LOGT("%p %p %u %u %u %u %u %p\n",
         cmdBuffer, image, color[0], color[1], color[2], color[3], rangeCount, pRanges);
    GrCmdBuffer* grCmdBuffer = (GrCmdBuffer*)cmdBuffer;
    const GrDevice* grDevice = GET_OBJ_DEVICE(grCmdBuffer);
    GrImage* grImage = (GrImage*)image;

    grCmdBufferEndRenderPass(grCmdBuffer);

    const VkClearColorValue vkColor = {
        .uint32 = { color[0], color[1], color[2], color[3] },
    };

    VkImageSubresourceRange* vkRanges = malloc(rangeCount * sizeof(VkImageSubresourceRange));
    for (int i = 0; i < rangeCount; i++) {
        bool multiplyCubeLayers = quirkHas(QUIRK_CUBEMAP_LAYER_DIV_6) && grImage->isCube;

        vkRanges[i] = getVkImageSubresourceRange(pRanges[i], multiplyCubeLayers);
    }

    VKD.vkCmdClearColorImage(grCmdBuffer->commandBuffer, grImage->image,
                             getVkImageLayout(GR_IMAGE_STATE_CLEAR, false),
                             &vkColor, rangeCount, vkRanges);

    free(vkRanges);
}

GR_VOID GR_STDCALL grCmdClearDepthStencil(
    GR_CMD_BUFFER cmdBuffer,
    GR_IMAGE image,
    GR_FLOAT depth,
    GR_UINT8 stencil,
    GR_UINT rangeCount,
    const GR_IMAGE_SUBRESOURCE_RANGE* pRanges)
{
    LOGT("%p %p %g %u %u %p\n", cmdBuffer, image, depth, stencil, rangeCount, pRanges);
    GrCmdBuffer* grCmdBuffer = (GrCmdBuffer*)cmdBuffer;
    const GrDevice* grDevice = GET_OBJ_DEVICE(grCmdBuffer);
    GrImage* grImage = (GrImage*)image;

    grCmdBufferEndRenderPass(grCmdBuffer);

    const VkClearDepthStencilValue depthStencilValue = {
        .depth = depth,
        .stencil = stencil,
    };

    VkImageSubresourceRange* vkRanges = malloc(rangeCount * sizeof(VkImageSubresourceRange));
    for (int i = 0; i < rangeCount; i++) {
        bool multiplyCubeLayers = quirkHas(QUIRK_CUBEMAP_LAYER_DIV_6) && grImage->isCube;

        vkRanges[i] = getVkImageSubresourceRange(pRanges[i], multiplyCubeLayers);
    }

    VKD.vkCmdClearDepthStencilImage(grCmdBuffer->commandBuffer, grImage->image,
                                    getVkImageLayout(GR_IMAGE_STATE_CLEAR, false), &depthStencilValue,
                                    rangeCount, vkRanges);

    free(vkRanges);
}

GR_VOID GR_STDCALL grCmdSetEvent(
    GR_CMD_BUFFER cmdBuffer,
    GR_EVENT event)
{
    LOGT("%p %p\n", cmdBuffer, event);
    GrCmdBuffer* grCmdBuffer = (GrCmdBuffer*)cmdBuffer;
    const GrDevice* grDevice = GET_OBJ_DEVICE(grCmdBuffer);
    GrEvent* grEvent = (GrEvent*)event;

    grCmdBufferEndRenderPass(grCmdBuffer);

    VKD.vkCmdSetEvent(grCmdBuffer->commandBuffer, grEvent->event,
                      VK_PIPELINE_STAGE_ALL_COMMANDS_BIT);
}

GR_VOID GR_STDCALL grCmdResetEvent(
    GR_CMD_BUFFER cmdBuffer,
    GR_EVENT event)
{
    LOGT("%p %p\n", cmdBuffer, event);
    GrCmdBuffer* grCmdBuffer = (GrCmdBuffer*)cmdBuffer;
    const GrDevice* grDevice = GET_OBJ_DEVICE(grCmdBuffer);
    GrEvent* grEvent = (GrEvent*)event;

    grCmdBufferEndRenderPass(grCmdBuffer);

    VKD.vkCmdResetEvent(grCmdBuffer->commandBuffer, grEvent->event,
                        VK_PIPELINE_STAGE_ALL_COMMANDS_BIT);
}

GR_VOID GR_STDCALL grCmdInitAtomicCounters(
    GR_CMD_BUFFER cmdBuffer,
    GR_ENUM pipelineBindPoint,
    GR_UINT startCounter,
    GR_UINT counterCount,
    const GR_UINT32* pData)
{
    LOGT("%p %d %d %d %p\n", cmdBuffer, pipelineBindPoint, startCounter, counterCount, pData);
    GrCmdBuffer* grCmdBuffer = (GrCmdBuffer*)cmdBuffer;
    const GrDevice* grDevice = GET_OBJ_DEVICE(grCmdBuffer);

    grCmdBufferEndRenderPass(grCmdBuffer);

    VkPipelineBindPoint vkBindPoint = getVkPipelineBindPoint(pipelineBindPoint);
    if (grCmdBuffer->bindPoint[vkBindPoint].atomicCounterMemory == GR_NULL_HANDLE) {
        allocateAtomicCounterMemory(grDevice, grCmdBuffer, vkBindPoint);
    }

    unsigned offset = startCounter * grCmdBuffer->bindPoint[vkBindPoint].atomicCounterSlot.memoryView.stride;
    unsigned size = counterCount * sizeof(GR_UINT32);

    VkBufferMemoryBarrier preTransferBarrier = {
        .sType = VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER,
        .pNext = NULL,
        .srcAccessMask = VK_ACCESS_UNIFORM_READ_BIT |
        VK_ACCESS_SHADER_READ_BIT |
        VK_ACCESS_SHADER_WRITE_BIT,
        .dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT,
        .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
        .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
        .buffer = grCmdBuffer->bindPoint[vkBindPoint].atomicCounterSlot.memoryView.vkBuffer,
        .offset = offset,
        .size = size,
    };

    VKD.vkCmdPipelineBarrier(grCmdBuffer->commandBuffer,
                             VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, // TODO optimize
                             VK_PIPELINE_STAGE_TRANSFER_BIT,
                             0, 0, NULL, 1, &preTransferBarrier, 0, NULL);
    //TODO: handle strides which are more than 4
    grCmdUpdateMemory(
        cmdBuffer,
        grCmdBuffer->bindPoint[vkBindPoint].atomicCounterMemory,
        offset,
        size,
        pData);

    VkBufferMemoryBarrier postTransferBarrier = {
        .sType = VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER,
        .pNext = NULL,
        .srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT,
        .dstAccessMask = VK_ACCESS_UNIFORM_READ_BIT |
               VK_ACCESS_SHADER_READ_BIT |
               VK_ACCESS_SHADER_WRITE_BIT,
        .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
        .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
        .buffer = grCmdBuffer->bindPoint[vkBindPoint].atomicCounterSlot.memoryView.vkBuffer,
        .offset = offset,
        .size = size,
    };

    VKD.vkCmdPipelineBarrier(grCmdBuffer->commandBuffer,
                             VK_PIPELINE_STAGE_TRANSFER_BIT,
                             VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, // TODO optimize
                             0, 0, NULL, 1, &postTransferBarrier, 0, NULL);
}

GR_VOID GR_STDCALL grCmdSaveAtomicCounters(
    GR_CMD_BUFFER cmdBuffer,
    GR_ENUM pipelineBindPoint,
    GR_UINT startCounter,
    GR_UINT counterCount,
    GR_GPU_MEMORY destMem,
    GR_GPU_SIZE destOffset)
{
    LOGT("%p %d %d %d %p %d\n", cmdBuffer, pipelineBindPoint, startCounter, counterCount, destMem, destOffset);

    GrCmdBuffer* grCmdBuffer = (GrCmdBuffer*)cmdBuffer;
    const GrDevice* grDevice = GET_OBJ_DEVICE(grCmdBuffer);

    grCmdBufferEndRenderPass(grCmdBuffer);

    VkPipelineBindPoint vkBindPoint = getVkPipelineBindPoint(pipelineBindPoint);

    if (grCmdBuffer->bindPoint[vkBindPoint].atomicCounterMemory == GR_NULL_HANDLE) {
        LOGW("trying to save atomic counters when no counters were initialized\n");
        allocateAtomicCounterMemory(grDevice, grCmdBuffer, vkBindPoint);
    }

    GR_MEMORY_COPY copyRegion = {
        .srcOffset = startCounter * grCmdBuffer->bindPoint[vkBindPoint].atomicCounterSlot.memoryView.stride,
        .copySize = counterCount * sizeof(GR_UINT32),
        .destOffset = destOffset,
    };

    VkBufferMemoryBarrier preTransferBarrier = {
        .sType = VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER,
        .pNext = NULL,
        .srcAccessMask = VK_ACCESS_UNIFORM_READ_BIT |
               VK_ACCESS_SHADER_READ_BIT |
               VK_ACCESS_SHADER_WRITE_BIT,
        .dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT,
        .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
        .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
        .buffer = grCmdBuffer->bindPoint[vkBindPoint].atomicCounterSlot.memoryView.vkBuffer,
        .offset = copyRegion.srcOffset,
        .size = copyRegion.copySize,
    };

    VKD.vkCmdPipelineBarrier(grCmdBuffer->commandBuffer,
                             VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, // TODO optimize
                             VK_PIPELINE_STAGE_TRANSFER_BIT,
                             0, 0, NULL, 1, &preTransferBarrier, 0, NULL);

    grCmdCopyMemory(
        cmdBuffer,
        grCmdBuffer->bindPoint[vkBindPoint].atomicCounterMemory,
        destMem,
        1, &copyRegion);

    VkBufferMemoryBarrier postTransferBarrier = {
        .sType = VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER,
        .pNext = NULL,
        .srcAccessMask = VK_ACCESS_TRANSFER_READ_BIT,
        .dstAccessMask = VK_ACCESS_UNIFORM_READ_BIT |
               VK_ACCESS_SHADER_READ_BIT |
               VK_ACCESS_SHADER_WRITE_BIT,
        .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
        .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
        .buffer = grCmdBuffer->bindPoint[vkBindPoint].atomicCounterSlot.memoryView.vkBuffer,
        .offset = copyRegion.srcOffset,
        .size = copyRegion.copySize,
    };
    VKD.vkCmdPipelineBarrier(grCmdBuffer->commandBuffer,
                             VK_PIPELINE_STAGE_TRANSFER_BIT,
                             VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, // TODO optimize
                             0, 0, NULL, 1, &postTransferBarrier, 0, NULL);
}


GR_VOID GR_STDCALL grCmdBeginQuery(
    GR_CMD_BUFFER cmdBuffer,
    GR_QUERY_POOL queryPool,
    GR_UINT slot,
    GR_FLAGS flags)
{
    LOGT("%p %p %d %d\n", cmdBuffer, queryPool, slot, flags);

    GrCmdBuffer* grCmdBuffer = (GrCmdBuffer*)cmdBuffer;
    GrQueryPool* grQueryPool = (GrQueryPool*)queryPool;
    const GrDevice* grDevice = GET_OBJ_DEVICE(grCmdBuffer);

    VKD.vkCmdBeginQuery(grCmdBuffer->commandBuffer, grQueryPool->queryPool, slot,
                        flags == GR_QUERY_IMPRECISE_DATA ? 0 : VK_QUERY_CONTROL_PRECISE_BIT);
}

GR_VOID GR_STDCALL grCmdEndQuery(
    GR_CMD_BUFFER cmdBuffer,
    GR_QUERY_POOL queryPool,
    GR_UINT slot)
{
    LOGT("%p %p %d\n", cmdBuffer, queryPool, slot);

    GrCmdBuffer* grCmdBuffer = (GrCmdBuffer*)cmdBuffer;
    GrQueryPool* grQueryPool = (GrQueryPool*)queryPool;
    const GrDevice* grDevice = GET_OBJ_DEVICE(grCmdBuffer);

    VKD.vkCmdEndQuery(grCmdBuffer->commandBuffer, grQueryPool->queryPool, slot);
}

GR_VOID GR_STDCALL grCmdResetQueryPool(
    GR_CMD_BUFFER cmdBuffer,
    GR_QUERY_POOL queryPool,
    GR_UINT startQuery,
    GR_UINT queryCount)
{
    LOGT("%p %p %d %d\n", cmdBuffer, queryPool, startQuery, queryCount);

    GrCmdBuffer* grCmdBuffer = (GrCmdBuffer*)cmdBuffer;
    GrQueryPool* grQueryPool = (GrQueryPool*)queryPool;
    const GrDevice* grDevice = GET_OBJ_DEVICE(grCmdBuffer);

    VKD.vkCmdResetQueryPool(grCmdBuffer->commandBuffer, grQueryPool->queryPool, startQuery, queryCount);
}
