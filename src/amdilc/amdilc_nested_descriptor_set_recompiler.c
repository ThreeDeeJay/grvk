#include "amdilc_spirv.h"
#include "amdilc_internal.h"
#include "mantle_shader_mapping.h"

typedef struct {
    unsigned bindingIndex;
    IlcSpvId resourceArrayVarId;
    IlcSpvId indexVarId;
    IlcSpvId resourceTypeId;
    IlcSpvId resourcePtrTypeId;
    SpvStorageClass storageClass;
    bool countersHandled;
} IlcStaticResource;

typedef struct {
    IlcSpvModule* module;
    bool useMutableBindings;
    unsigned resourceArrayLength;
    IlcSpvId entryPointId;
    SpvExecutionModel execModel;
    const char* entryPointName;
    IlcSpvId* interfaces;
    unsigned interfaceCount;
    IlcStaticResource* staticResources;
    unsigned staticResourceCount;
    IlcSpvId floatId;
    IlcSpvId float4Id;
    IlcSpvId intId;
    IlcSpvId uintId;
    IlcSpvId uint64Id;
    IlcSpvId pushConstantsVarId;
    struct {
        IlcSpvId strideResourceId;
        IlcSpvId indexArrayVarId;
        IlcSpvId indexPtrTypeId;
        IlcSpvId strideResourcePtrTypeId;
    } strideArray;
    struct {
        IlcSpvId typeId;
        IlcSpvId ptrTypeId;
    } virtualDescriptorSets;
    bool isInFunction;
    bool isAfterReturn;
} IlcRecompiler;

IlcStaticResource* findStaticResource(
    IlcSpvId resourceId,
    IlcStaticResource* staticResources,
    unsigned resourceCount)
{
    for (unsigned i = 0; i < resourceCount; ++i) {
        if (staticResources[i].resourceArrayVarId == resourceId) {
            return &staticResources[i];
        }
    }
    return NULL;
}

IlcStaticResource* findStaticResourceByBinding(
    unsigned bindingId,
    IlcStaticResource* staticResources,
    unsigned resourceCount)
{
    for (unsigned i = 0; i < resourceCount; ++i) {
        if (staticResources[i].bindingIndex == bindingId) {
            return &staticResources[i];
        }
    }
    return NULL;
}

static void readResourceIndex(
    IlcRecompiler* recompiler,
    IlcSpvId indexVarId,
    int strideIndex,
    IlcSpvWord* nestedDescriptorAccesses,
    unsigned nestedDescriptorAccessCount)
{
    assert(nestedDescriptorAccessCount > 1);
    assert(recompiler->pushConstantsVarId != 0);
    if (recompiler->uint64Id == 0) {
        recompiler->uint64Id = ilcSpvPutIntTypeWidth(recompiler->module, 64, false);
    }
    if (recompiler->uintId == 0) {
        recompiler->uintId = ilcSpvPutIntType(recompiler->module, false);
    }
    if (recompiler->intId == 0) {
        recompiler->intId = ilcSpvPutIntType(recompiler->module, true);
    }
    if (recompiler->virtualDescriptorSets.typeId == 0) {
        recompiler->virtualDescriptorSets.typeId = ilcSpvAllocId(recompiler->module);
        ilcSpvPutForwardPointer(recompiler->module, recompiler->virtualDescriptorSets.typeId, SpvStorageClassPhysicalStorageBuffer);
        IlcSpvId runtimeArrTypeId = ilcSpvPutRuntimeArrayType(recompiler->module, recompiler->virtualDescriptorSets.typeId, false);
        IlcSpvWord stride = sizeof(uint64_t);
        ilcSpvPutDecoration(recompiler->module, runtimeArrTypeId, SpvDecorationArrayStride, 1, &stride);
        IlcSpvId structTypeId = ilcSpvPutStructType(recompiler->module, 1, &runtimeArrTypeId);
        ilcSpvPutName(recompiler->module, structTypeId, "VirtualDescriptorSet");
        ilcSpvPutPointerTypeWithResult(recompiler->module, recompiler->virtualDescriptorSets.typeId, SpvStorageClassPhysicalStorageBuffer, structTypeId);
        recompiler->virtualDescriptorSets.ptrTypeId = ilcSpvPutPointerType(recompiler->module, SpvStorageClassPhysicalStorageBuffer, recompiler->virtualDescriptorSets.typeId);

        ilcSpvPutDecoration(recompiler->module, structTypeId, SpvDecorationBlock, 0, NULL);
        IlcSpvWord offset = 0;
        ilcSpvPutMemberDecoration(recompiler->module, structTypeId, 0, SpvDecorationOffset,
                                  1, &offset);
        ilcSpvPutMemberDecoration(recompiler->module, structTypeId, 0, SpvDecorationNonWritable,
                                  0, NULL);
    }

    IlcSpvId uintPtrId = ilcSpvPutPointerType(recompiler->module, SpvStorageClassPrivate, recompiler->uintId);
    IlcSpvId uint64PconstPtrId = ilcSpvPutPointerType(recompiler->module, SpvStorageClassPushConstant, recompiler->uint64Id);
    ilcSpvPutVariableWithResult(recompiler->module, uintPtrId, indexVarId, SpvStorageClassPrivate);
    // add this as an interface
    recompiler->interfaceCount++;
    recompiler->interfaces = realloc(recompiler->interfaces, sizeof(IlcSpvId) * recompiler->interfaceCount);
    recompiler->interfaces[recompiler->interfaceCount - 1] = indexVarId;

    IlcSpvId accessAddress[2] = { ilcSpvPutConstant(recompiler->module, recompiler->intId, 0), ilcSpvPutConstant(recompiler->module, recompiler->intId, nestedDescriptorAccesses[0]) };

    IlcSpvId ptrId = ilcSpvPutAccessChain(recompiler->module, uint64PconstPtrId, recompiler->pushConstantsVarId, 2, accessAddress);
    IlcSpvId valueId = ilcSpvPutLoad(recompiler->module, recompiler->uint64Id, ptrId);
    IlcSpvId indexPtrId = ilcSpvPutOp1(recompiler->module, SpvOpConvertUToPtr, recompiler->virtualDescriptorSets.typeId, valueId);
    for (unsigned i = 1; i < nestedDescriptorAccessCount; ++i) {
        accessAddress[1] = ilcSpvPutConstant(recompiler->module, recompiler->intId, nestedDescriptorAccesses[i]);
        ptrId = ilcSpvPutAccessChain(recompiler->module, recompiler->virtualDescriptorSets.ptrTypeId, indexPtrId, 2, accessAddress);
        IlcSpvWord alignment = 8;
        indexPtrId = ilcSpvPutLoadWithMemoryOperands(recompiler->module, recompiler->virtualDescriptorSets.typeId, ptrId, SpvMemoryAccessAlignedMask, 1, &alignment);
    }
    valueId = ilcSpvPutOp1(recompiler->module, SpvOpConvertPtrToU, recompiler->uint64Id, indexPtrId);
    valueId = ilcSpvPutOp1(recompiler->module, SpvOpUConvert, recompiler->uintId, valueId);
    ilcSpvPutStore(recompiler->module, indexVarId, valueId);
    if (strideIndex >= 0) {
        if (recompiler->strideArray.indexPtrTypeId == 0) {
            recompiler->strideArray.indexPtrTypeId = ilcSpvPutPointerType(recompiler->module, SpvStorageClassPrivate, recompiler->intId);
        }
        IlcSpvId strideId = ilcSpvPutConstant(recompiler->module, recompiler->intId, strideIndex);
        IlcSpvId stridePtrId = ilcSpvPutAccessChain(recompiler->module, recompiler->strideArray.indexPtrTypeId,
                                                    recompiler->strideArray.indexArrayVarId, 1, &strideId);
        IlcSpvId valueIntId = ilcSpvPutOp1(recompiler->module, SpvOpBitcast, recompiler->intId, valueId);
        ilcSpvPutStore(recompiler->module, stridePtrId, valueIntId);
    }
}

static void putBindingDecoration(
    IlcRecompiler* recompiler,
    const GrPipelineDescriptorSlotInfo* slotInfo,
    IlcSpvId resourceVarId)
{
    IlcSpvWord bindingIndex;
    IlcSpvWord descriptorSetIndex = 0;
    if (recompiler->useMutableBindings) {
        bindingIndex = BIG_MUTABLE_DESCRIPTOR_BINDING_ID;
    } else {
        switch (slotInfo->descriptorType) {
        case VK_DESCRIPTOR_TYPE_STORAGE_BUFFER_DYNAMIC:
            LOGW("unhandled dynamic ssbo descriptor type\n");
        case VK_DESCRIPTOR_TYPE_STORAGE_BUFFER:
            bindingIndex = BIG_DESCRIPTOR_STORAGE_BUFFER_ID;
            break;
        case VK_DESCRIPTOR_TYPE_UNIFORM_TEXEL_BUFFER:
            bindingIndex = BIG_DESCRIPTOR_UNIFORM_BUFFER_VIEW_ID;
            break;
        case VK_DESCRIPTOR_TYPE_STORAGE_TEXEL_BUFFER:
            bindingIndex = BIG_DESCRIPTOR_STORAGE_BUFFER_VIEW_ID;
            break;
        case VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE:
            bindingIndex = BIG_DESCRIPTOR_SAMPLED_IMAGE_ID;
            break;
        case VK_DESCRIPTOR_TYPE_STORAGE_IMAGE:
            bindingIndex = BIG_DESCRIPTOR_STORAGE_IMAGE_ID;
            break;
        case VK_DESCRIPTOR_TYPE_SAMPLER:
            bindingIndex = BIG_DESCRIPTOR_SAMPLER_ID;
            break;
        default:
            LOGE("unhandled descriptor type %d\n", slotInfo->descriptorType);
            assert(false);
            break;
        }
    }
    ilcSpvPutDecoration(recompiler->module, resourceVarId, SpvDecorationBinding, 1, &bindingIndex);
    ilcSpvPutDecoration(recompiler->module, resourceVarId, SpvDecorationDescriptorSet, 1, &descriptorSetIndex);
}

static void handleDescriptorBindingIndex(
    IlcRecompiler* recompiler,
    const GrDescriptorSetMapping* descriptorMapping,
    unsigned depth,
    unsigned maxDepth,
    IlcSpvWord* descriptorIndices)
{
    for (unsigned i = 0; i < descriptorMapping->descriptorSlotCount; ++i) {
        const GrPipelineDescriptorSlotInfo* slotInfo = &descriptorMapping->pDescriptorInfo[i];
        if (slotInfo->slotObjectType == GR_SLOT_UNUSED) {
            continue;
        }
        descriptorIndices[depth] = slotInfo->descriptorSlotIndex;
        if (slotInfo->slotObjectType == GR_SLOT_NEXT_DESCRIPTOR_SET) {
            if (depth == (maxDepth - 1)) {
                LOGE("descriptor set nesting overflow %d is too much\n", maxDepth);
                assert(false);
            }
            handleDescriptorBindingIndex(recompiler, slotInfo->pNextLevelSet, depth + 1, maxDepth, descriptorIndices);
        } else {
            // iterate through resources
            IlcStaticResource* staticResource = findStaticResourceByBinding(slotInfo->bindingIndex, recompiler->staticResources, recompiler->staticResourceCount);
            if (staticResource != NULL) {
                if (staticResource->countersHandled) {
                    LOGE("found descriptor duplicate for binding %d\n", slotInfo->bindingIndex);
                    assert(false);
                }
                staticResource->countersHandled = true;
                readResourceIndex(
                    recompiler,
                    staticResource->indexVarId,
                    slotInfo->strideIndex,
                    descriptorIndices,
                    depth + 1);
                putBindingDecoration(recompiler, slotInfo, staticResource->resourceArrayVarId);
            }
        }
    }
}

static void initializeStrideIndices(
    IlcRecompiler* recompiler)
{
    if (recompiler->intId == 0) {
        recompiler->intId = ilcSpvPutIntType(recompiler->module, true);
    }
    // initialize private mapping array (bindingIndex -> resourceIndex)
    IlcSpvId lengthId = ilcSpvPutConstant(recompiler->module, recompiler->intId, ILC_MAX_STRIDE_CONSTANTS);
    IlcSpvId strideArrayTypeId = ilcSpvPutArrayType(recompiler->module, recompiler->intId, lengthId);
    IlcSpvId strideArrayPtrTypeId = ilcSpvPutPointerType(recompiler->module, SpvStorageClassPrivate, strideArrayTypeId);
    ilcSpvPutVariableWithResult(recompiler->module, strideArrayPtrTypeId, recompiler->strideArray.indexArrayVarId, SpvStorageClassPrivate);
    // initialize uniform buffer with strides
    IlcSpvWord arrayOffset = 0;
    IlcSpvWord stride = sizeof(uint32_t);
    IlcSpvId resourceLengthId = ilcSpvPutConstant(recompiler->module, recompiler->intId, recompiler->resourceArrayLength);
    IlcSpvId resourceArrayTypeId = ilcSpvPutArrayType(recompiler->module, recompiler->intId, resourceLengthId);
    ilcSpvPutDecoration(recompiler->module, resourceArrayTypeId, SpvDecorationArrayStride, 1, &stride);
    IlcSpvId structTypeId = ilcSpvPutStructType(recompiler->module, 1, &resourceArrayTypeId);
    ilcSpvPutMemberDecoration(recompiler->module, structTypeId, 0, SpvDecorationOffset, 1, &arrayOffset);
    ilcSpvPutDecoration(recompiler->module, structTypeId, SpvDecorationBlock, 0, NULL);
    IlcSpvId resourcePtrTypeId = ilcSpvPutPointerType(recompiler->module, SpvStorageClassUniform, structTypeId);
    ilcSpvPutVariableWithResult(recompiler->module, resourcePtrTypeId, recompiler->strideArray.strideResourceId, SpvStorageClassUniform);

    IlcSpvWord bindingIndex = recompiler->useMutableBindings ? BIG_MUTABLE_DESCRIPTOR_BUFFER_STRIDE_ID : BIG_DESCRIPTOR_BUFFER_STRIDE_ID;
    IlcSpvWord descriptorSetIndex = 0;
    ilcSpvPutDecoration(recompiler->module, recompiler->strideArray.strideResourceId, SpvDecorationBinding, 1, &bindingIndex);
    ilcSpvPutDecoration(recompiler->module, recompiler->strideArray.strideResourceId, SpvDecorationDescriptorSet, 1, &descriptorSetIndex);

    recompiler->interfaceCount += 2;
    recompiler->interfaces = realloc(recompiler->interfaces, recompiler->interfaceCount * sizeof(IlcSpvId));
    recompiler->interfaces[recompiler->interfaceCount - 2] = recompiler->strideArray.indexArrayVarId;
    recompiler->interfaces[recompiler->interfaceCount - 1] = recompiler->strideArray.strideResourceId;
}

static void initializeResourceCounters(
    IlcRecompiler* recompiler,
    const GrPipelineShaderInfo* shaderInfo)
{
    initializeStrideIndices(recompiler);
    IlcSpvWord descriptorIndices[128];
    for (unsigned i = 0; i < GR_MAX_DESCRIPTOR_SETS; ++i) {
        descriptorIndices[0] = i;
        handleDescriptorBindingIndex(recompiler, &shaderInfo->descriptorSetMapping[i], 1, 128, descriptorIndices);
    }
    // initialize stride for dynamic resource
    if (shaderInfo->dynamicMemoryViewMapping.slotObjectType != GR_SLOT_UNUSED && shaderInfo->dynamicMemoryViewMapping.strideIndex >= 0) {
        if (recompiler->strideArray.indexPtrTypeId == 0) {
            recompiler->strideArray.indexPtrTypeId = ilcSpvPutPointerType(recompiler->module, SpvStorageClassPrivate, recompiler->intId);
        }
        IlcSpvId pushConstIntPtrId = ilcSpvPutPointerType(recompiler->module, SpvStorageClassPushConstant, recompiler->intId);
        IlcSpvId indexIds[] = { ilcSpvPutConstant(recompiler->module, recompiler->intId, 1), ilcSpvPutConstant(recompiler->module, recompiler->intId, 0) };
        IlcSpvId pushConstStridePtrId = ilcSpvPutAccessChain(recompiler->module, pushConstIntPtrId, recompiler->pushConstantsVarId, 2, indexIds);
        IlcSpvId strideValueId = ilcSpvPutLoad(recompiler->module, recompiler->intId, pushConstStridePtrId);
        IlcSpvId strideId = ilcSpvPutConstant(recompiler->module, recompiler->intId, shaderInfo->dynamicMemoryViewMapping.strideIndex);
        IlcSpvId stridePtrId = ilcSpvPutAccessChain(recompiler->module, recompiler->strideArray.indexPtrTypeId,
                                                    recompiler->strideArray.indexArrayVarId, 1, &strideId);
        ilcSpvPutStore(recompiler->module, stridePtrId, strideValueId);
    }
}

void ilcCreateStaticResource(
    IlcRecompiler* recompiler,
    IlcStaticResource* staticResource)
{
    // creates static resource
    staticResource->resourceTypeId = ilcSpvFindTypeIdByPointer(recompiler->module, staticResource->resourcePtrTypeId);
    if (recompiler->intId == 0) {
        recompiler->intId = ilcSpvPutIntType(recompiler->module, true);
    }

    IlcSpvId lengthId = ilcSpvPutConstant(recompiler->module, recompiler->intId, recompiler->resourceArrayLength);
    IlcSpvId arrayId = ilcSpvPutArrayType(recompiler->module, staticResource->resourceTypeId, lengthId);

    IlcSpvId arrayPtrId = ilcSpvPutPointerType(recompiler->module, staticResource->storageClass, arrayId);
    ilcSpvPutVariableWithResult(recompiler->module, arrayPtrId, staticResource->resourceArrayVarId, staticResource->storageClass);
}

IlcRecompiledShader ilcRecompileKernelNestedSets(
    const IlcSpvWord* spirvWords,
    unsigned wordCount,
    bool useMutableBindings,
    const GrPipelineShaderInfo* shaderInfo)
{
    IlcSpvModule module;
    module.currentId = 0;
    for (int i = 0; i < ID_MAX; i++) {
        module.buffer[i] = (IlcSpvBuffer) { 0, NULL };
    }
    // HACK: just add offset to avoid collision
    module.currentId = 65536 * 2; // HACK: tessellation has 65536, so here it gets multiplied by 2

    IlcRecompiler recompiler = (IlcRecompiler) {
        .module = &module,
        .useMutableBindings = useMutableBindings,
        .resourceArrayLength = useMutableBindings ? BIG_MUTABLE_DESCRIPTOR_SET_SIZE : BIG_DESCRIPTOR_SET_SIZE,
        .entryPointId = 0,
        .execModel = 0,
        .entryPointName = NULL,
        .interfaces = NULL,
        .interfaceCount = 0,
        .staticResources = NULL,
        .staticResourceCount = 0,
        .floatId = 0,
        .float4Id = 0,
        .intId = 0,
        .uintId = 0,
        .uint64Id = 0,
        .pushConstantsVarId = 0,
        .strideArray = {
            .strideResourceId = ilcSpvAllocId(recompiler.module),
            .indexArrayVarId = ilcSpvAllocId(recompiler.module),// alloc these two earlier, it will be initialized alongside with counters
            .indexPtrTypeId = 0,// created later
            .strideResourcePtrTypeId = 0,
        },
        .isInFunction = false,
        .isAfterReturn = false,
    };
    //header will be inserted at finish
    unsigned bufferIndex = ID_CAPABILITIES;
    unsigned bufferStart = 5;

    bool indicesEmitted = false;
    for (unsigned i = 5; i < wordCount;) {
        SpvOp opCode = spirvWords[i] & SpvOpCodeMask;
        unsigned instrWordCount = spirvWords[i] >> SpvWordCountShift;
        assert(instrWordCount > 0);
        unsigned newBufferIndex = getBufferIndex(opCode);
        if (newBufferIndex != bufferIndex) {
            if (bufferIndex != ID_MEMORY_MODEL && bufferIndex != ID_ENTRY_POINTS && bufferIndex != ID_CODE && bufferIndex != ID_VARIABLES && bufferIndex != ID_DECORATIONS) {
                // skip the entry point as it will be rewritten
                ilcSpvUnwrapBuffer(&module.buffer[bufferIndex], &spirvWords[bufferStart], i - bufferStart);
            }
            bufferIndex = newBufferIndex;
            bufferStart = i;
        }
        switch (bufferIndex) {
        case ID_MEMORY_MODEL:
            ilcSpvPutMemoryModel(&module, SpvAddressingModelPhysicalStorageBuffer64, SpvMemoryModelGLSL450);
            break;
        case ID_TYPES:
        case ID_TYPES_WITH_CONSTANTS:
            if (opCode == SpvOpTypeFloat && spirvWords[i + 2] == 32) {
                recompiler.floatId = spirvWords[i + 1];
            } else if (opCode == SpvOpTypeVector && spirvWords[i + 2] == recompiler.floatId && spirvWords[i + 3] == 4) {
                recompiler.float4Id = spirvWords[i + 1];
            } else if (opCode == SpvOpTypeInt && spirvWords[i + 2] == 32) {
                if (spirvWords[i + 3]) {
                    recompiler.intId = spirvWords[i + 1];
                } else {
                    recompiler.uintId = spirvWords[i + 1];
                }
            } else if (opCode == SpvOpTypeInt && spirvWords[i + 2] == 64 && !spirvWords[i + 3]) {
                recompiler.uint64Id = spirvWords[i + 1];
            }
            module.currentId = module.currentId < spirvWords[i + 1] ? spirvWords[i + 1] : module.currentId;
            break;
        case ID_ENTRY_POINTS:
            if (opCode == SpvOpEntryPoint) {
                recompiler.execModel = spirvWords[i + 1];
                recompiler.entryPointId = spirvWords[i + 2];
                recompiler.entryPointName = (const char*)&spirvWords[i + 3];
                unsigned nameLength = (strlen(recompiler.entryPointName) + 4) / sizeof(IlcSpvWord);
                recompiler.interfaceCount = instrWordCount - nameLength - 3;
                recompiler.interfaces = malloc(recompiler.interfaceCount * sizeof(IlcSpvWord));
                memcpy(recompiler.interfaces, &spirvWords[i + 3 + nameLength], recompiler.interfaceCount * sizeof(IlcSpvWord));
            }
            break;
        case ID_DECORATIONS:
            if (opCode == SpvOpDecorate && spirvWords[i + 2] == SpvDecorationBinding) {
                if (spirvWords[i + 3] == shaderInfo->atomicCounterInfo.bindingIndex) {
                    IlcSpvId binding = BIG_DESCRIPTOR_ATOMIC_BUFFER_BINDING_ID;
                    IlcSpvId descSetIndex = BIG_DESCRIPTOR_ATOMIC_DESCRIPTOR_SET_INDEX;
                    ilcSpvPutDecoration(recompiler.module, spirvWords[i + 1], SpvDecorationBinding, 1, &binding);
                    ilcSpvPutDecoration(recompiler.module, spirvWords[i + 1], SpvDecorationDescriptorSet, 1, &descSetIndex);
                } else if (shaderInfo->dynamicMemoryViewMapping.slotObjectType != GR_SLOT_UNUSED &&
                           spirvWords[i + 3] == shaderInfo->dynamicMemoryViewMapping.bindingIndex) {
                    IlcSpvId binding = BIG_DESCRIPTOR_DYNAMIC_BUFFER_BINDING_ID;
                    IlcSpvId descSetIndex = BIG_DESCRIPTOR_DYNAMIC_DESCRIPTOR_SET_INDEX;
                    ilcSpvPutDecoration(recompiler.module, spirvWords[i + 1], SpvDecorationBinding, 1, &binding);
                    ilcSpvPutDecoration(recompiler.module, spirvWords[i + 1], SpvDecorationDescriptorSet, 1, &descSetIndex);
                } else {
                    // in other case it is static resource, so add it
                    IlcStaticResource* staticResource = findStaticResource(
                        spirvWords[i + 1],
                        recompiler.staticResources,
                        recompiler.staticResourceCount);
                    if (staticResource == NULL) {
                        // just add the resource and nothing else
                        recompiler.staticResourceCount++;
                        recompiler.staticResources = realloc(recompiler.staticResources, sizeof(IlcStaticResource) * recompiler.staticResourceCount);
                        recompiler.staticResources[recompiler.staticResourceCount - 1] = (IlcStaticResource) {
                            .bindingIndex = spirvWords[i + 3],
                            .resourceArrayVarId = spirvWords[i + 1],
                            .indexVarId = ilcSpvAllocId(recompiler.module),
                            .resourceTypeId = 0, // don't know this here yet
                            .resourcePtrTypeId = 0, // don't know this here yet
                            .storageClass = 0, // don't know this here yet
                            .countersHandled = false,
                        };
                        char resourceIndexName[64];
                        snprintf(resourceIndexName, sizeof(resourceIndexName), "resourceIndex%u", recompiler.staticResources[recompiler.staticResourceCount - 1].bindingIndex);
                        ilcSpvPutName(recompiler.module, recompiler.staticResources[recompiler.staticResourceCount - 1].indexVarId,
                                      resourceIndexName);
                    } else {
                        LOGW("static resource decoration is handled after variable\n");
                        staticResource->bindingIndex = spirvWords[i + 3];
                    }
                }
            } else if ((opCode == SpvOpDecorate && spirvWords[i + 2] != SpvDecorationDescriptorSet) || opCode != SpvOpDecorate) {
                ilcSpvUnwrapBuffer(&module.buffer[bufferIndex], &spirvWords[i], instrWordCount);
            }
            break;
        case ID_VARIABLES:
            if (opCode == SpvOpVariable) {
                if (spirvWords[i + 3] == SpvStorageClassUniformConstant ||
                    spirvWords[i + 3] == SpvStorageClassStorageBuffer ||
                    spirvWords[i + 3] == SpvStorageClassUniform) {
                    // decorations should be dealt with
                    IlcStaticResource* staticResource = findStaticResource(
                        spirvWords[i + 2],
                        recompiler.staticResources,
                        recompiler.staticResourceCount);
                    if (staticResource != NULL) {
                        staticResource->resourcePtrTypeId = spirvWords[i + 1];
                        staticResource->resourceArrayVarId = spirvWords[i + 2];
                        staticResource->storageClass = spirvWords[i + 3];

                        ilcCreateStaticResource(&recompiler, staticResource);
                    } else {
                        ilcSpvUnwrapBuffer(&module.buffer[ID_CODE], &spirvWords[i], instrWordCount);
                    }
                } else if (spirvWords[i + 3] == SpvStorageClassPushConstant) {
                    recompiler.pushConstantsVarId = spirvWords[i + 2];
                    ilcSpvUnwrapBuffer(&module.buffer[ID_CODE], &spirvWords[i], instrWordCount);
                } else {
                    ilcSpvUnwrapBuffer(&module.buffer[ID_CODE], &spirvWords[i], instrWordCount);
                }
            }
            break;
        case ID_CODE:
            if (opCode == SpvOpFunction && spirvWords[i + 2] == recompiler.entryPointId) {
                recompiler.isInFunction = true;
                ilcSpvUnwrapBuffer(&module.buffer[ID_CODE], &spirvWords[i], instrWordCount);
            } else if (opCode == SpvOpLabel && recompiler.isInFunction && !indicesEmitted) {
                indicesEmitted = true;
                ilcSpvUnwrapBuffer(&module.buffer[ID_CODE], &spirvWords[i], instrWordCount);
                initializeResourceCounters(&recompiler, shaderInfo);
                ilcSpvPutCapability(&module, SpvCapabilityPhysicalStorageBufferAddresses);
                ilcSpvPutCapability(&module, SpvCapabilityUniformTexelBufferArrayDynamicIndexing);
            } else if (opCode == SpvOpStore) {
                ilcSpvUnwrapBuffer(&module.buffer[ID_CODE], &spirvWords[i], instrWordCount);
            } else if (opCode == SpvOpLoad) {
                const IlcStaticResource* staticResource = findStaticResource(
                    spirvWords[i + 3],
                    recompiler.staticResources,
                    recompiler.staticResourceCount);
                if (staticResource != NULL) {
                    if (recompiler.uintId == 0) {
                        ilcSpvPutIntType(&module, false);
                    }
                    IlcSpvId indexId = ilcSpvPutLoad(&module, recompiler.uintId, staticResource->indexVarId);
                    IlcSpvId ptrId = ilcSpvPutAccessChain(&module, staticResource->resourcePtrTypeId, staticResource->resourceArrayVarId, 1, &indexId);
                    ilcSpvPutLoadWithResult(&module, spirvWords[i + 1], spirvWords[i + 2], ptrId);
                } else {
                    ilcSpvUnwrapBuffer(&module.buffer[ID_CODE], &spirvWords[i], instrWordCount);
                }
            } else if (opCode == SpvOpAccessChain) {
                bool isReadingFromStrideBuffer = spirvWords[i + 3] == recompiler.pushConstantsVarId && instrWordCount > 5;
                const IlcStaticResource* staticResource = isReadingFromStrideBuffer ? NULL : findStaticResource(
                    spirvWords[i + 3],
                    recompiler.staticResources,
                    recompiler.staticResourceCount);
                if (staticResource != NULL) {
                    if (recompiler.uintId == 0) {
                        ilcSpvPutIntType(&module, false);
                    }
                    IlcSpvId nestedIds[64];
                    nestedIds[0] = ilcSpvPutLoad(&module, recompiler.uintId, staticResource->indexVarId);
                    memcpy(&nestedIds[1], &spirvWords[i + 4], sizeof(IlcSpvId) * (instrWordCount - 4));
                    ilcSpvPutAccessChainWithResult(&module, spirvWords[i + 1], spirvWords[i + 2], spirvWords[i + 3], instrWordCount - 4 + 1, nestedIds);
                } else if (isReadingFromStrideBuffer) {
                    if (recompiler.strideArray.indexPtrTypeId == 0) {
                        recompiler.strideArray.indexPtrTypeId = ilcSpvPutPointerType(recompiler.module, SpvStorageClassPrivate, recompiler.intId);
                    }
                    if (recompiler.strideArray.strideResourcePtrTypeId == 0) {
                        recompiler.strideArray.strideResourcePtrTypeId = ilcSpvPutPointerType(recompiler.module, SpvStorageClassUniform, recompiler.intId);
                    }
                    // copy stride index which was indexing the push constant
                    IlcSpvId strideIndexId = spirvWords[i + 5];
                    IlcSpvId resourceIndexPtrId = ilcSpvPutAccessChain(recompiler.module, recompiler.strideArray.indexPtrTypeId, recompiler.strideArray.indexArrayVarId, 1, &strideIndexId);
                    IlcSpvId resourceIndexValueId = ilcSpvPutLoad(recompiler.module, recompiler.intId, resourceIndexPtrId);
                    // now access the resource
                    IlcSpvId nestedIds[2];
                    nestedIds[0] = ilcSpvPutConstant(&module, recompiler.intId, 0);
                    nestedIds[1] = resourceIndexValueId;
                    ilcSpvPutAccessChainWithResult(&module, recompiler.strideArray.strideResourcePtrTypeId,
                                                   spirvWords[i + 2], // stride ptrId
                                                   recompiler.strideArray.strideResourceId, 2, nestedIds);
                } else {
                    ilcSpvUnwrapBuffer(&module.buffer[ID_CODE], &spirvWords[i], instrWordCount);
                }
            } else if (opCode == SpvOpImageTexelPointer) {
                const IlcStaticResource* staticResource = findStaticResource(
                    spirvWords[i + 3],
                    recompiler.staticResources,
                    recompiler.staticResourceCount);
                if (staticResource != NULL) {
                    if (recompiler.uintId == 0) {
                        ilcSpvPutIntType(&module, false);
                    }
                    IlcSpvId indexId = ilcSpvPutLoad(&module, recompiler.uintId, staticResource->indexVarId);
                    IlcSpvId ptrId = ilcSpvPutAccessChain(&module, staticResource->resourcePtrTypeId, staticResource->resourceArrayVarId, 1, &indexId);
                    ilcSpvPutImageTexelPointerWithResult(&module, spirvWords[i + 1], spirvWords[i + 2], ptrId, spirvWords[i + 4], spirvWords[i + 5]);
                } else {
                    ilcSpvUnwrapBuffer(&module.buffer[ID_CODE], &spirvWords[i], instrWordCount);
                }
            } else {
                // copy the code over
                ilcSpvUnwrapBuffer(&module.buffer[ID_CODE], &spirvWords[i], instrWordCount);
            }
            break;
        }
        i += instrWordCount;
    }
    recompiler.isInFunction = false;
    ilcSpvPutEntryPoint(&module, recompiler.entryPointId, recompiler.execModel, recompiler.entryPointName,
                        recompiler.interfaceCount, recompiler.interfaces);
    //inject some code
    ilcSpvFinish(&module);
    free(recompiler.interfaces);

    return (IlcRecompiledShader) {
        .codeSize = sizeof(IlcSpvWord) * module.buffer[ID_MAIN].wordCount,
        .code = module.buffer[ID_MAIN].words,
    };
}
