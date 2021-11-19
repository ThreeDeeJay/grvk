#include <stdio.h>
#include "mantle_internal.h"
#include <intrin.h>

#define NVIDIA_VENDOR_ID 0x10de

static char* getGrvkEngineName(
    const GR_CHAR* engineName)
{
    size_t engineNameLen = (engineName != NULL ? strlen(engineName) : 0);
    size_t grvkEngineNameLen = engineNameLen + 64;
    char* grvkEngineName = malloc(sizeof(char) * grvkEngineNameLen);

    if (engineName == NULL) {
        snprintf(grvkEngineName, grvkEngineNameLen, "[GRVK %s]", GRVK_VERSION);
    } else {
        snprintf(grvkEngineName, grvkEngineNameLen, "[GRVK %s] %s", GRVK_VERSION, engineName);
    }

    return grvkEngineName;
}

static VkBuffer allocateAtomicCounterBuffer(
    const GrDevice* grDevice,
    unsigned slotCount)
{
    VkDeviceMemory vkMemory = VK_NULL_HANDLE;
    VkBuffer vkBuffer = VK_NULL_HANDLE;
    VkResult vkRes;

    unsigned memoryTypeIndex = 0;

    for (unsigned i = 0; i < grDevice->memoryProperties.memoryTypeCount; i++) {
        if (grDevice->memoryProperties.memoryTypes[i].propertyFlags &
            VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT) {
            memoryTypeIndex = i;
            break;
        }
    }

    const VkMemoryAllocateInfo allocateInfo = {
        .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
        .pNext = NULL,
        .allocationSize = slotCount * sizeof(uint32_t),
        .memoryTypeIndex = memoryTypeIndex,
    };

    vkRes = VKD.vkAllocateMemory(grDevice->device, &allocateInfo, NULL, &vkMemory);
    if (vkRes != VK_SUCCESS) {
        LOGE("vkAllocateMemory failed (%d)\n", vkRes);
        return VK_NULL_HANDLE;
    }

    const VkBufferCreateInfo bufferCreateInfo = {
        .sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO,
        .pNext = NULL,
        .flags = 0,
        .size = allocateInfo.allocationSize,
        .usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT |
                 VK_BUFFER_USAGE_TRANSFER_DST_BIT |
                 VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
        .sharingMode = VK_SHARING_MODE_EXCLUSIVE,
        .queueFamilyIndexCount = 0,
        .pQueueFamilyIndices = NULL,
    };

    vkRes = VKD.vkCreateBuffer(grDevice->device, &bufferCreateInfo, NULL, &vkBuffer);
    if (vkRes != VK_SUCCESS) {
        LOGE("vkCreateBuffer failed (%d)\n", vkRes);
        return VK_NULL_HANDLE;
    }

    vkRes = VKD.vkBindBufferMemory(grDevice->device, vkBuffer, vkMemory, 0);
    if (vkRes != VK_SUCCESS) {
        LOGE("vkBindBufferMemory failed (%d)\n", vkRes);
        return VK_NULL_HANDLE;
    }

    return vkBuffer;
}

static uint32_t getVirtualDescriptorSetBufferMemoryTypes(const VkPhysicalDeviceMemoryProperties *memoryProps) {
    uint32_t memoryTypeMask = 0;
    for (int i = 0; i < memoryProps->memoryTypeCount; ++i) {
        if (((VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT) &
            memoryProps->memoryTypes[i].propertyFlags) == (VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT)) {
            memoryTypeMask |= (1 << i);
        }
    }
    return memoryTypeMask;
}

// Exported functions

GR_RESULT grDeviceGetQueueFamilyIndex(
    const GrDevice* grDevice,
    GR_QUEUE_TYPE queueType,
    unsigned *pQueueFamilyIndex,
    unsigned *pQueueIndex)
{
    switch (queueType) {
    case GR_QUEUE_UNIVERSAL:
        if (pQueueFamilyIndex != NULL) {
            *pQueueFamilyIndex = grDevice->universalQueueFamilyIndex;
        }
        if (pQueueIndex != NULL) {
            *pQueueIndex = 0;
        }
        return GR_SUCCESS;
    case GR_QUEUE_COMPUTE:
        if (pQueueFamilyIndex != NULL) {
            *pQueueFamilyIndex = grDevice->computeQueueFamilyIndex;
        }
        if (pQueueIndex != NULL) {
            *pQueueIndex = grDevice->computeQueueOffset;
        }
        return GR_SUCCESS;
    }

    switch ((GR_EXT_QUEUE_TYPE)queueType) {
    case GR_EXT_QUEUE_DMA:
        if (pQueueFamilyIndex != NULL) {
            *pQueueFamilyIndex = grDevice->dmaQueueFamilyIndex;
        }
        if (pQueueIndex != NULL) {
            *pQueueIndex = grDevice->dmaQueueOffset;
        }
        return GR_SUCCESS;
    case GR_EXT_QUEUE_TIMER:
        break; // TODO implement
    }

    LOGE("invalid queue type %d\n", queueType);
    return GR_ERROR_INVALID_QUEUE_TYPE;
}

CRITICAL_SECTION* grDeviceGetQueueMutex(
    GrDevice* grDevice,
    GR_QUEUE_TYPE queueType)
{
    switch (queueType) {
    case GR_QUEUE_UNIVERSAL:
        return &grDevice->universalQueueMutex;
    case GR_QUEUE_COMPUTE:
        // Fall back to universal queue if not available
        if (grDevice->computeQueueFamilyIndex == grDevice->universalQueueFamilyIndex && grDevice->computeQueueOffset == 0) {
            return &grDevice->universalQueueMutex;
        } else {
            return &grDevice->computeQueueMutex;
        }
    }

    switch ((GR_EXT_QUEUE_TYPE)queueType) {
    case GR_EXT_QUEUE_DMA:
        // Fall back to universal or compute queue if not available
        if (grDevice->universalQueueFamilyIndex == grDevice->dmaQueueFamilyIndex && grDevice->dmaQueueOffset == 0) {
            return &grDevice->universalQueueMutex;
        } else if (grDevice->computeQueueFamilyIndex == grDevice->dmaQueueFamilyIndex && grDevice->computeQueueOffset == grDevice->dmaQueueOffset) {
            return &grDevice->computeQueueMutex;
        } else {
            return &grDevice->dmaQueueMutex;
        }
    case GR_EXT_QUEUE_TIMER:
        break; // TODO implement
    }

    LOGE("invalid queue type %d\n", queueType);
    return NULL;
}

// Initialization and Device Functions

GR_RESULT GR_STDCALL grInitAndEnumerateGpus(
    const GR_APPLICATION_INFO* pAppInfo,
    const GR_ALLOC_CALLBACKS* pAllocCb,
    GR_UINT* pGpuCount,
    GR_PHYSICAL_GPU gpus[GR_MAX_PHYSICAL_GPUS])
{
    LOGT("%p %p %p\n", pAppInfo, pAllocCb, pGpuCount);
    VkInstance vkInstance = VK_NULL_HANDLE;
    VkResult vkRes;

    vulkanLoaderLibraryInit(&vkl);

    LOGI("app \"%s\" (%08X), engine \"%s\" (%08X), api %08X\n",
         pAppInfo->pAppName, pAppInfo->appVersion,
         pAppInfo->pEngineName, pAppInfo->engineVersion,
         pAppInfo->apiVersion);

    quirkInit(pAppInfo);

    if (pAllocCb != NULL) {
        LOGW("unhandled alloc callbacks\n");
    }

    char* grvkEngineName = getGrvkEngineName(pAppInfo->pEngineName);

    const VkApplicationInfo appInfo = {
        .sType = VK_STRUCTURE_TYPE_APPLICATION_INFO,
        .pNext = NULL,
        .pApplicationName = pAppInfo->pAppName,
        .applicationVersion = pAppInfo->appVersion,
        .pEngineName = grvkEngineName,
        .engineVersion = pAppInfo->engineVersion,
        .apiVersion = VK_API_VERSION_1_2,
    };

    const char *instanceExtensions[] = {
        VK_KHR_SURFACE_EXTENSION_NAME,
        VK_KHR_WIN32_SURFACE_EXTENSION_NAME,
    };

    const VkInstanceCreateInfo createInfo = {
        .sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO,
        .pNext = NULL,
        .flags = 0,
        .pApplicationInfo = &appInfo,
        .enabledLayerCount = 0,
        .ppEnabledLayerNames = NULL,
        .enabledExtensionCount = COUNT_OF(instanceExtensions),
        .ppEnabledExtensionNames = instanceExtensions,
    };

    vkRes = vkl.vkCreateInstance(&createInfo, NULL, &vkInstance);
    free(grvkEngineName);

    if (vkRes != VK_SUCCESS) {
        LOGE("vkCreateInstance failed (%d)\n", vkRes);

        if (vkRes == VK_ERROR_INCOMPATIBLE_DRIVER) {
            LOGE("incompatible driver detected. Vulkan 1.2 support is required\n");
        }

        return GR_ERROR_INITIALIZATION_FAILED;
    }

    vulkanLoaderInstanceInit(&vki, vkInstance);

    uint32_t vkPhysicalDeviceCount = 0;
    vki.vkEnumeratePhysicalDevices(vkInstance, &vkPhysicalDeviceCount, NULL);
    if (vkPhysicalDeviceCount > GR_MAX_PHYSICAL_GPUS) {
        vkPhysicalDeviceCount = GR_MAX_PHYSICAL_GPUS;
    }

    VkPhysicalDevice physicalDevices[GR_MAX_PHYSICAL_GPUS];
    vki.vkEnumeratePhysicalDevices(vkInstance, &vkPhysicalDeviceCount, physicalDevices);

    *pGpuCount = vkPhysicalDeviceCount;
    for (int i = 0; i < *pGpuCount; i++) {
        GrPhysicalGpu* grPhysicalGpu = malloc(sizeof(GrPhysicalGpu));
        *grPhysicalGpu = (GrPhysicalGpu) {
            .grBaseObj = { GR_OBJ_TYPE_PHYSICAL_GPU },
            .physicalDevice = physicalDevices[i],
            .physicalDeviceProps = { 0 }, // Initialized below
        };

        vki.vkGetPhysicalDeviceProperties(physicalDevices[i], &grPhysicalGpu->physicalDeviceProps);

        gpus[i] = (GR_PHYSICAL_GPU)grPhysicalGpu;
    }

    return GR_SUCCESS;
}

GR_RESULT GR_STDCALL grGetGpuInfo(
    GR_PHYSICAL_GPU gpu,
    GR_ENUM infoType,
    GR_SIZE* pDataSize,
    GR_VOID* pData)
{
    LOGT("%p 0x%X %p %p\n", gpu, infoType, pDataSize, pData);
    GrPhysicalGpu* grPhysicalGpu = (GrPhysicalGpu*)gpu;

    if (grPhysicalGpu == NULL) {
        return GR_ERROR_INVALID_HANDLE;
    } else if (GET_OBJ_TYPE(grPhysicalGpu) != GR_OBJ_TYPE_PHYSICAL_GPU) {
        return GR_ERROR_INVALID_OBJECT_TYPE;
    } else if (pDataSize == NULL) {
        return GR_ERROR_INVALID_POINTER;
    }

    const VkPhysicalDeviceProperties* props = &grPhysicalGpu->physicalDeviceProps;
    unsigned expectedSize = 0;

    switch (infoType) {
    case GR_INFO_TYPE_PHYSICAL_GPU_PROPERTIES:
        expectedSize = sizeof(GR_PHYSICAL_GPU_PROPERTIES);

        if (pData == NULL) {
            break;
        } else if (*pDataSize < expectedSize) {
            LOGW("can't write GR_PHYSICAL_GPU_PROPERTIES, got size %d, expected %d\n",
                 *pDataSize, expectedSize);
            return GR_ERROR_INVALID_MEMORY_SIZE;
        }

        GR_PHYSICAL_GPU_PROPERTIES* gpuProps = (GR_PHYSICAL_GPU_PROPERTIES*)pData;
        *gpuProps = (GR_PHYSICAL_GPU_PROPERTIES) {
            .apiVersion = 0x19000, // 19.4.3
            .driverVersion = 0x49C00000, // 19.4.3
            .vendorId = props->vendorID,
            .deviceId = props->deviceID,
            .gpuType = getGrPhysicalGpuType(props->deviceType),
            .gpuName = "", // Initialized below
            .maxMemRefsPerSubmission = 16384, // 19.4.3
            .reserved = 4200043, // 19.4.3
            .maxInlineMemoryUpdateSize = 32768, // 19.4.3
            .maxBoundDescriptorSets = 2, // 19.4.3
            .maxThreadGroupSize = props->limits.maxComputeWorkGroupSize[0],
            .timestampFrequency = 1000000000.f / props->limits.timestampPeriod,
            .multiColorTargetClears = true, // 19.4.3
        };
        strncpy(gpuProps->gpuName, props->deviceName, GR_MAX_PHYSICAL_GPU_NAME);
        break;
    case GR_INFO_TYPE_PHYSICAL_GPU_PERFORMANCE:
        expectedSize = sizeof(GR_PHYSICAL_GPU_PERFORMANCE);

        if (pData == NULL) {
            break;
        } else if (*pDataSize < expectedSize) {
            LOGW("can't write GR_PHYSICAL_GPU_PERFORMANCE, got size %d, expected %d\n",
                 *pDataSize, expectedSize);
            return GR_ERROR_INVALID_MEMORY_SIZE;
        }

        *(GR_PHYSICAL_GPU_PERFORMANCE*)pData = (GR_PHYSICAL_GPU_PERFORMANCE) {
            .maxGpuClock = 1000.f,
            .aluPerClock = 16.f, // 19.4.3
            .texPerClock = 16.f, // 19.4.3
            .primsPerClock = 2.f, // 19.4.3
            .pixelsPerClock = 16.f, // 19.4.3
        };
        break;
    case GR_INFO_TYPE_PHYSICAL_GPU_QUEUE_PROPERTIES:
        expectedSize = 4 * sizeof(GR_PHYSICAL_GPU_QUEUE_PROPERTIES);

        if (pData == NULL) {
            break;
        } else if (*pDataSize < expectedSize) {
            LOGW("can't write GR_PHYSICAL_GPU_QUEUE_PROPERTIES, got size %d, expected %d\n",
                 *pDataSize, expectedSize);
            return GR_ERROR_INVALID_MEMORY_SIZE;
        }

        // Values from 19.4.3 driver
        ((GR_PHYSICAL_GPU_QUEUE_PROPERTIES*)pData)[0] = (GR_PHYSICAL_GPU_QUEUE_PROPERTIES) {
            .queueType = GR_QUEUE_UNIVERSAL,
            .queueCount = 1,
            .maxAtomicCounters = UNIVERSAL_ATOMIC_COUNTERS_COUNT,
            .supportsTimestamps = false, // TODO implement timestamps
        };
        ((GR_PHYSICAL_GPU_QUEUE_PROPERTIES*)pData)[1] = (GR_PHYSICAL_GPU_QUEUE_PROPERTIES) {
            .queueType = GR_QUEUE_COMPUTE,
            .queueCount = 1,
            .maxAtomicCounters = COMPUTE_ATOMIC_COUNTERS_COUNT,
            .supportsTimestamps = false, // TODO implement timestamps
        };
        ((GR_PHYSICAL_GPU_QUEUE_PROPERTIES*)pData)[2] = (GR_PHYSICAL_GPU_QUEUE_PROPERTIES) {
            .queueType = GR_EXT_QUEUE_DMA,
            .queueCount = 1,
            .maxAtomicCounters = 0,
            .supportsTimestamps = false, // TODO implement timestamps
        };
        ((GR_PHYSICAL_GPU_QUEUE_PROPERTIES*)pData)[3] = (GR_PHYSICAL_GPU_QUEUE_PROPERTIES) {
            .queueType = GR_EXT_QUEUE_TIMER,
            .queueCount = 0, // TODO implement
            .maxAtomicCounters = 0,
            .supportsTimestamps = false,
        };
        break;
    case GR_INFO_TYPE_PHYSICAL_GPU_MEMORY_PROPERTIES:
        expectedSize = sizeof(GR_PHYSICAL_GPU_MEMORY_PROPERTIES);

        if (pData == NULL) {
            break;
        } else if (*pDataSize < expectedSize) {
            LOGW("can't write GR_PHYSICAL_GPU_MEMORY_PROPERTIES, got size %d, expected %d\n",
                 *pDataSize, expectedSize);
            return GR_ERROR_INVALID_MEMORY_SIZE;
        }

        // TODO don't expose unsupported features?
        *(GR_PHYSICAL_GPU_MEMORY_PROPERTIES*)pData = (GR_PHYSICAL_GPU_MEMORY_PROPERTIES) {
            .flags = GR_MEMORY_VIRTUAL_REMAPPING_SUPPORT | // 19.4.3
                     GR_MEMORY_PINNING_SUPPORT | // 19.4.3
                     GR_MEMORY_PREFER_GLOBAL_REFS, // 19.4.3
            .virtualMemPageSize = 4096, // 19.4.3
            .maxVirtualMemSize = 1086626725888ull, // 19.4.3
            .maxPhysicalMemSize = 10354294784ull, // 19.4.3
        };
        break;
    case GR_INFO_TYPE_PHYSICAL_GPU_IMAGE_PROPERTIES:
        expectedSize = sizeof(GR_PHYSICAL_GPU_IMAGE_PROPERTIES);

        if (pData == NULL) {
            break;
        } else if (*pDataSize < expectedSize) {
            LOGW("can't write GR_PHYSICAL_GPU_IMAGE_PROPERTIES, got size %d, expected %d\n",
                 *pDataSize, expectedSize);
            return GR_ERROR_INVALID_MEMORY_SIZE;
        }

        *(GR_PHYSICAL_GPU_IMAGE_PROPERTIES*)pData = (GR_PHYSICAL_GPU_IMAGE_PROPERTIES) {
            .maxSliceWidth = props->limits.maxImageDimension1D,
            .maxSliceHeight = props->limits.maxImageDimension2D,
            .maxDepth = props->limits.maxImageDimension3D,
            .maxArraySlices = props->limits.maxImageArrayLayers,
            .reserved1 = 0, // 19.4.3
            .reserved2 = 0, // 19.4.3
            .maxMemoryAlignment = 262144, // 19.4.3
            .sparseImageSupportLevel = 0, // 19.4.3
            .flags = 0x0, // 19.4.3
        };
        break;
    case GR_EXT_INFO_TYPE_PHYSICAL_GPU_SUPPORTED_AXL_VERSION:
        expectedSize = sizeof(GR_PHYSICAL_GPU_SUPPORTED_AXL_VERSION);

        if (pData == NULL) {
            break;
        } else if (*pDataSize < expectedSize) {
            LOGW("can't write GR_PHYSICAL_GPU_SUPPORTED_AXL_VERSION, got size %d, expected %d\n",
                 *pDataSize, expectedSize);
            return GR_ERROR_INVALID_MEMORY_SIZE;
        }

        *(GR_PHYSICAL_GPU_SUPPORTED_AXL_VERSION*)pData = (GR_PHYSICAL_GPU_SUPPORTED_AXL_VERSION) {
            .minVersion = 0,
            .maxVersion = UINT32_MAX,
        };
        break;
    default:
        LOGE("unsupported info type 0x%X\n", infoType);
        return GR_ERROR_INVALID_VALUE;
    }

    assert(expectedSize != 0);
    *pDataSize = expectedSize;

    return GR_SUCCESS;
}

GR_RESULT GR_STDCALL grCreateDevice(
    GR_PHYSICAL_GPU gpu,
    const GR_DEVICE_CREATE_INFO* pCreateInfo,
    GR_DEVICE* pDevice)
{
    LOGT("%p %p %p\n", gpu, pCreateInfo, pDevice);
    GR_RESULT res = GR_SUCCESS;
    VkResult vkRes;
    GrPhysicalGpu* grPhysicalGpu = (GrPhysicalGpu*)gpu;
    VULKAN_DEVICE vkd;
    VkDevice vkDevice = VK_NULL_HANDLE;
    unsigned universalQueueFamilyIndex = INVALID_QUEUE_INDEX;
    unsigned computeQueueFamilyIndex = INVALID_QUEUE_INDEX;
    unsigned computeQueueOffset = 0;
    unsigned dmaQueueFamilyIndex = INVALID_QUEUE_INDEX;
    unsigned dmaQueueOffset = 0;
    uint32_t driverVersion;

    const VkPhysicalDeviceProperties* props = &grPhysicalGpu->physicalDeviceProps;

    if (props->vendorID == NVIDIA_VENDOR_ID) {
        // Fix up driver version
        driverVersion = VK_MAKE_VERSION(
            VK_VERSION_MAJOR(props->driverVersion),
            VK_VERSION_MINOR(props->driverVersion >> 0) >> 2,
            VK_VERSION_PATCH(props->driverVersion >> 2) >> 4);
    } else {
        driverVersion = props->driverVersion;
    }

    LOGI("%04X:%04X \"%s\" (Vulkan %d.%d.%d, driver %d.%d.%d)\n",
         props->vendorID, props->deviceID, props->deviceName,
         VK_VERSION_MAJOR(props->apiVersion),
         VK_VERSION_MINOR(props->apiVersion),
         VK_VERSION_PATCH(props->apiVersion),
         VK_VERSION_MAJOR(driverVersion),
         VK_VERSION_MINOR(driverVersion),
         VK_VERSION_PATCH(driverVersion));

    uint32_t vkQueueFamilyPropertyCount = 0;
    vki.vkGetPhysicalDeviceQueueFamilyProperties(grPhysicalGpu->physicalDevice,
                                                 &vkQueueFamilyPropertyCount, NULL);

    VkQueueFamilyProperties* queueFamilyProperties =
        malloc(sizeof(VkQueueFamilyProperties) * vkQueueFamilyPropertyCount);
    vki.vkGetPhysicalDeviceQueueFamilyProperties(grPhysicalGpu->physicalDevice,
                                                 &vkQueueFamilyPropertyCount,
                                                 queueFamilyProperties);

    for (int i = 0; i < vkQueueFamilyPropertyCount; i++) {
        const VkQueueFamilyProperties* queueFamilyProperty = &queueFamilyProperties[i];

        if (universalQueueFamilyIndex == INVALID_QUEUE_INDEX &&
            (queueFamilyProperty->queueFlags & (VK_QUEUE_GRAPHICS_BIT | VK_QUEUE_COMPUTE_BIT)) ==
            (VK_QUEUE_GRAPHICS_BIT | VK_QUEUE_COMPUTE_BIT)) {
            universalQueueFamilyIndex = i;
        }
        if (queueFamilyProperty->queueFlags & VK_QUEUE_COMPUTE_BIT &&
            (computeQueueFamilyIndex == INVALID_QUEUE_INDEX || __popcnt(queueFamilyProperty->queueFlags) < __popcnt(queueFamilyProperties[computeQueueFamilyIndex].queueFlags))) {
            computeQueueFamilyIndex = i;
        }
        if (queueFamilyProperty->queueFlags & VK_QUEUE_TRANSFER_BIT &&
            (dmaQueueFamilyIndex == INVALID_QUEUE_INDEX || __popcnt(queueFamilyProperty->queueFlags) < __popcnt(queueFamilyProperties[dmaQueueFamilyIndex].queueFlags))) {
            dmaQueueFamilyIndex = i;
        }
    }

    unsigned queueCreateInfoCount = 0;
    VkDeviceQueueCreateInfo queueCreateInfos[4] = {};
    for (unsigned i = 0; i < vkQueueFamilyPropertyCount; ++i) {
        unsigned queueCount = 0;
        if (universalQueueFamilyIndex == i) {
            const GR_DEVICE_QUEUE_CREATE_INFO* universalQueueInfo = NULL;
            for (int j = 0; j < pCreateInfo->queueRecordCount; j++) {
                const GR_DEVICE_QUEUE_CREATE_INFO* requestedQueue = &pCreateInfo->pRequestedQueues[j];
                if (requestedQueue->queueType == GR_QUEUE_UNIVERSAL) {
                    universalQueueInfo = requestedQueue;
                    break;
                }
            }
            if (universalQueueInfo != NULL) {
                queueCount += universalQueueInfo->queueCount;
            }
        }
        if (computeQueueFamilyIndex == i) {
            const GR_DEVICE_QUEUE_CREATE_INFO* computeQueueInfo = NULL;
            for (int j = 0; j < pCreateInfo->queueRecordCount; j++) {
                const GR_DEVICE_QUEUE_CREATE_INFO* requestedQueue = &pCreateInfo->pRequestedQueues[j];
                if (requestedQueue->queueType == GR_QUEUE_COMPUTE) {
                    computeQueueInfo = requestedQueue;
                    break;
                }
            }
            if (computeQueueInfo != NULL) {
                computeQueueOffset = MIN(queueCount, queueFamilyProperties[i].queueCount - 1);
                queueCount = MIN(queueCount + computeQueueInfo->queueCount, queueFamilyProperties[i].queueCount);
            }
        }
        if (dmaQueueFamilyIndex == i) {
            const GR_DEVICE_QUEUE_CREATE_INFO* dmaQueueInfo = NULL;
            for (int j = 0; j < pCreateInfo->queueRecordCount; j++) {
                const GR_DEVICE_QUEUE_CREATE_INFO* requestedQueue = &pCreateInfo->pRequestedQueues[j];
                if (requestedQueue->queueType == GR_EXT_QUEUE_DMA) {
                    dmaQueueInfo = requestedQueue;
                    break;
                }
            }
            if (dmaQueueInfo != NULL) {
                dmaQueueOffset = MIN(queueCount, queueFamilyProperties[i].queueCount - 1);
                queueCount = MIN(queueCount + dmaQueueInfo->queueCount, queueFamilyProperties[i].queueCount);
            }
        }
        if (queueCount > 0) {
            float* queuePriorities = malloc(sizeof(float) * queueCount);
            if (queuePriorities == NULL) {
                res = GR_ERROR_INITIALIZATION_FAILED;
                goto bail;
            }
            for (int j = 0; j < queueCount; j++) {
                queuePriorities[j] = 1.0f; // Max priority
            }
            //TODO: bail if failed to malloc
            queueCreateInfos[queueCreateInfoCount] = (VkDeviceQueueCreateInfo) {
                .sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO,
                .pNext = NULL,
                .flags = 0,
                .queueFamilyIndex = i,
                .queueCount = queueCount,
                .pQueuePriorities = queuePriorities,
            };
            queueCreateInfoCount++;
            if (queueCreateInfoCount >= 4) {
                // shouldn't happen since we're using three queue families
                LOGW("using more than 4 queue families which is invalid behaviour\n");
                break;
            }
        }
    }

    unsigned extensionCount = 0;
    VkExtensionProperties* extensionProperties = NULL;
    if (vki.vkEnumerateDeviceExtensionProperties(grPhysicalGpu->physicalDevice, NULL, &extensionCount, NULL) != VK_SUCCESS) {
        LOGE("vkEnumerateDeviceExtensionProperties failed\n");
        res = GR_ERROR_INITIALIZATION_FAILED;
        goto bail;
    }
    extensionProperties = (VkExtensionProperties*)malloc(sizeof(VkExtensionProperties) * extensionCount);
    if (extensionProperties == NULL) {
        res = GR_ERROR_INITIALIZATION_FAILED;
        goto bail;
    }
    if (vki.vkEnumerateDeviceExtensionProperties(grPhysicalGpu->physicalDevice, NULL, &extensionCount, extensionProperties) != VK_SUCCESS) {
        LOGE("vkEnumerateDeviceExtensionProperties failed\n");
        res = GR_ERROR_INITIALIZATION_FAILED;
        goto bail;
    }

    const char *deviceExtensions[] = {
        VK_EXT_CUSTOM_BORDER_COLOR_EXTENSION_NAME,
        VK_EXT_EXTENDED_DYNAMIC_STATE_EXTENSION_NAME,
        VK_EXT_SHADER_DEMOTE_TO_HELPER_INVOCATION_EXTENSION_NAME,
        VK_KHR_SWAPCHAIN_EXTENSION_NAME,
        NULL,
        NULL,
        NULL,
        NULL,
    };

    bool mutableDescriptorsExtensionSupported = false;
    bool descriptorIndexingSupported = false;
    bool inlineUniformBlockSupported = false;
    bool pushDescriptorSetSupported = false;
    unsigned enabledDeviceExtensionCount = COUNT_OF(deviceExtensions) - 4;
    for (unsigned i = 0; i < extensionCount; ++i) {
        if (strcmp(extensionProperties[i].extensionName, VK_VALVE_MUTABLE_DESCRIPTOR_TYPE_EXTENSION_NAME) == 0) {
            mutableDescriptorsExtensionSupported = true;
        } else if (strcmp(extensionProperties[i].extensionName, VK_EXT_DESCRIPTOR_INDEXING_EXTENSION_NAME) == 0) {
            descriptorIndexingSupported = true;
        } else if (strcmp(extensionProperties[i].extensionName, VK_KHR_PUSH_DESCRIPTOR_EXTENSION_NAME) == 0) {
            pushDescriptorSetSupported = true;
        } else if (strcmp(extensionProperties[i].extensionName, VK_EXT_INLINE_UNIFORM_BLOCK_EXTENSION_NAME) == 0) {
            inlineUniformBlockSupported = true;
        }
    }
    VkPhysicalDeviceMutableDescriptorTypeFeaturesVALVE queriedMutableDescriptorTypeFeatures = {
        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MUTABLE_DESCRIPTOR_TYPE_FEATURES_VALVE,
        .pNext = NULL,
    };
    VkPhysicalDeviceInlineUniformBlockFeaturesEXT queriedInlineBlockFeatures = {
        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_INLINE_UNIFORM_BLOCK_FEATURES_EXT,
        .pNext = &queriedMutableDescriptorTypeFeatures,
    };
    VkPhysicalDeviceVulkan12Features queriedVulkan12DeviceFeatures = {
        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES,
        .pNext = &queriedInlineBlockFeatures,
    };
    VkPhysicalDeviceFeatures2 queriedVulkan2DeviceFeatures = {
        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2,
        .pNext = &queriedVulkan12DeviceFeatures,
    };
    vki.vkGetPhysicalDeviceFeatures2(grPhysicalGpu->physicalDevice, &queriedVulkan2DeviceFeatures);
    VkPhysicalDeviceInlineUniformBlockPropertiesEXT queriedInlineUniformBlocksProperties = {
        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_INLINE_UNIFORM_BLOCK_PROPERTIES_EXT,
        .pNext = NULL,
    };
    VkPhysicalDeviceVulkan12Properties queriedVulkan12Properties = {
        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_PROPERTIES,
        .pNext = &queriedInlineUniformBlocksProperties,
    };
    VkPhysicalDeviceProperties2 queriedVulkan2DeviceProperties = {
        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2,
        .pNext = &queriedVulkan12Properties,
    };
    vki.vkGetPhysicalDeviceProperties2(grPhysicalGpu->physicalDevice, &queriedVulkan2DeviceProperties);
    bool mutableDescriptorsSupported = mutableDescriptorsExtensionSupported && descriptorIndexingSupported &&
        queriedVulkan12DeviceFeatures.descriptorIndexing &&
        queriedVulkan12DeviceFeatures.descriptorBindingPartiallyBound &&
        queriedMutableDescriptorTypeFeatures.mutableDescriptorType;

    VkPhysicalDeviceMemoryProperties memoryProperties;
    vki.vkGetPhysicalDeviceMemoryProperties(grPhysicalGpu->physicalDevice, &memoryProperties);

    unsigned virtualDescriptorSetMemoryTypeMask = getVirtualDescriptorSetBufferMemoryTypes(&memoryProperties);
    bool bigDescriptorSetSupported = inlineUniformBlockSupported && descriptorIndexingSupported && (virtualDescriptorSetMemoryTypeMask >= 0) &&
        queriedVulkan12DeviceFeatures.bufferDeviceAddressCaptureReplay &&
        queriedVulkan12DeviceFeatures.bufferDeviceAddress &&
        queriedVulkan12DeviceFeatures.descriptorIndexing &&
        queriedVulkan12DeviceFeatures.descriptorBindingPartiallyBound &&
        queriedVulkan12DeviceFeatures.descriptorBindingUpdateUnusedWhilePending &&
        queriedVulkan12DeviceFeatures.descriptorBindingUniformBufferUpdateAfterBind &&
        queriedVulkan12DeviceFeatures.descriptorBindingSampledImageUpdateAfterBind &&
        queriedVulkan12DeviceFeatures.descriptorBindingStorageImageUpdateAfterBind &&
        queriedVulkan12DeviceFeatures.descriptorBindingStorageBufferUpdateAfterBind &&
        queriedVulkan12DeviceFeatures.descriptorBindingUniformTexelBufferUpdateAfterBind &&
        queriedVulkan12DeviceFeatures.descriptorBindingStorageTexelBufferUpdateAfterBind &&
        queriedVulkan12DeviceFeatures.shaderUniformTexelBufferArrayDynamicIndexing &&
        queriedVulkan12DeviceFeatures.shaderStorageTexelBufferArrayDynamicIndexing &&
        queriedVulkan2DeviceFeatures.features.shaderUniformBufferArrayDynamicIndexing &&
        queriedVulkan2DeviceFeatures.features.shaderSampledImageArrayDynamicIndexing &&
        queriedVulkan2DeviceFeatures.features.shaderStorageBufferArrayDynamicIndexing &&
        queriedVulkan2DeviceFeatures.features.shaderStorageImageArrayDynamicIndexing &&
        queriedVulkan12DeviceFeatures.uniformBufferStandardLayout &&
        queriedInlineBlockFeatures.inlineUniformBlock &&
        queriedInlineBlockFeatures.descriptorBindingInlineUniformBlockUpdateAfterBind &&
        queriedInlineUniformBlocksProperties.maxPerStageDescriptorUpdateAfterBindInlineUniformBlocks >= BIG_DESCRIPTOR_SET_SIZE * sizeof(uint64_t) &&
        queriedVulkan12Properties.maxPerStageDescriptorUpdateAfterBindSamplers >= BIG_DESCRIPTOR_SET_SIZE &&
        queriedVulkan12Properties.maxPerStageDescriptorUpdateAfterBindStorageBuffers >= BIG_DESCRIPTOR_SET_SIZE &&
        queriedVulkan12Properties.maxPerStageDescriptorUpdateAfterBindSampledImages >= BIG_DESCRIPTOR_SET_SIZE &&
        queriedVulkan12Properties.maxPerStageDescriptorUpdateAfterBindStorageImages >= BIG_DESCRIPTOR_SET_SIZE;
    if (mutableDescriptorsSupported || bigDescriptorSetSupported) {
        deviceExtensions[enabledDeviceExtensionCount++] = VK_EXT_DESCRIPTOR_INDEXING_EXTENSION_NAME;
    }
    if (bigDescriptorSetSupported) {
        deviceExtensions[enabledDeviceExtensionCount++] = VK_EXT_INLINE_UNIFORM_BLOCK_EXTENSION_NAME;
    }
    if (mutableDescriptorsSupported) {
        deviceExtensions[enabledDeviceExtensionCount++] = VK_VALVE_MUTABLE_DESCRIPTOR_TYPE_EXTENSION_NAME;
    }
    if (pushDescriptorSetSupported) {
        deviceExtensions[enabledDeviceExtensionCount++] = VK_KHR_PUSH_DESCRIPTOR_EXTENSION_NAME;
    }
    VkPhysicalDeviceMutableDescriptorTypeFeaturesVALVE mutableDescriptorTypeFeatures = {
        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MUTABLE_DESCRIPTOR_TYPE_FEATURES_VALVE,
        .pNext = NULL,
        .mutableDescriptorType = mutableDescriptorsSupported ? VK_TRUE : VK_FALSE,
    };
    VkPhysicalDeviceCustomBorderColorFeaturesEXT customBorderColor = {
        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_CUSTOM_BORDER_COLOR_FEATURES_EXT,
        .pNext = &mutableDescriptorTypeFeatures,
        .customBorderColors = VK_TRUE,
        .customBorderColorWithoutFormat = VK_TRUE,
    };
    VkPhysicalDeviceExtendedDynamicStateFeaturesEXT extendedDynamicState = {
        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_EXTENDED_DYNAMIC_STATE_FEATURES_EXT,
        .pNext = &customBorderColor,
        .extendedDynamicState = VK_TRUE,
    };
    VkPhysicalDeviceShaderDemoteToHelperInvocationFeaturesEXT demoteToHelperInvocation = {
        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_DEMOTE_TO_HELPER_INVOCATION_FEATURES_EXT,
        .pNext = &extendedDynamicState,
        .shaderDemoteToHelperInvocation = VK_TRUE,
    };
    VkPhysicalDeviceInlineUniformBlockFeaturesEXT inlineUniformBlock = {
        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_INLINE_UNIFORM_BLOCK_FEATURES_EXT,
        .pNext = &demoteToHelperInvocation,
        .inlineUniformBlock = bigDescriptorSetSupported ? VK_TRUE : VK_FALSE,
        .descriptorBindingInlineUniformBlockUpdateAfterBind = bigDescriptorSetSupported ? VK_TRUE : VK_FALSE,
    };
    VkPhysicalDeviceVulkan12Features vulkan12DeviceFeatures = {
        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES,
        .pNext = &inlineUniformBlock,
        .bufferDeviceAddressCaptureReplay = bigDescriptorSetSupported ? VK_TRUE : VK_FALSE,
        .bufferDeviceAddress = bigDescriptorSetSupported ? VK_TRUE : VK_FALSE,
        .descriptorIndexing = bigDescriptorSetSupported || mutableDescriptorsSupported ? VK_TRUE : VK_FALSE,
        .descriptorBindingPartiallyBound = bigDescriptorSetSupported || mutableDescriptorsSupported ? VK_TRUE : VK_FALSE,
        .descriptorBindingUpdateUnusedWhilePending = bigDescriptorSetSupported ? VK_TRUE : VK_FALSE,
        .descriptorBindingUniformBufferUpdateAfterBind = bigDescriptorSetSupported ? VK_TRUE : VK_FALSE,
        .descriptorBindingSampledImageUpdateAfterBind = bigDescriptorSetSupported ? VK_TRUE : VK_FALSE,
        .descriptorBindingStorageImageUpdateAfterBind = bigDescriptorSetSupported ? VK_TRUE : VK_FALSE,
        .descriptorBindingStorageBufferUpdateAfterBind = bigDescriptorSetSupported ? VK_TRUE : VK_FALSE,
        .descriptorBindingUniformTexelBufferUpdateAfterBind = bigDescriptorSetSupported ? VK_TRUE : VK_FALSE,
        .descriptorBindingStorageTexelBufferUpdateAfterBind = bigDescriptorSetSupported ? VK_TRUE : VK_FALSE,
        .shaderUniformTexelBufferArrayDynamicIndexing = bigDescriptorSetSupported ? VK_TRUE : VK_FALSE,
        .shaderStorageTexelBufferArrayDynamicIndexing = bigDescriptorSetSupported ? VK_TRUE : VK_FALSE,
        .uniformBufferStandardLayout = bigDescriptorSetSupported ? VK_TRUE : VK_FALSE,
        .samplerMirrorClampToEdge = VK_TRUE,
        .separateDepthStencilLayouts = VK_TRUE,
    };
    VkPhysicalDeviceFeatures2 deviceFeatures = {
        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2,
        .pNext = &vulkan12DeviceFeatures,
        .features = {
            .imageCubeArray = VK_TRUE,
            .independentBlend = VK_TRUE,
            .geometryShader = VK_TRUE,
            .tessellationShader = VK_TRUE,
            .sampleRateShading = VK_TRUE,
            .dualSrcBlend = VK_TRUE,
            .logicOp = VK_TRUE,
            .depthClamp = VK_TRUE,
            .fillModeNonSolid = VK_TRUE,
            .multiViewport = VK_TRUE,
            .samplerAnisotropy = VK_TRUE,
            .fragmentStoresAndAtomics = VK_TRUE,
            .shaderStorageImageReadWithoutFormat = VK_TRUE,
            .shaderStorageImageWriteWithoutFormat = VK_TRUE,
            .occlusionQueryPrecise = VK_TRUE,
            .pipelineStatisticsQuery = VK_TRUE,
            .fragmentStoresAndAtomics = VK_TRUE,
            .shaderInt64 = VK_TRUE,//TODO: try to fallback to 32 bit version if not present or if big descriptors aren't supported
            .shaderUniformBufferArrayDynamicIndexing = bigDescriptorSetSupported ? VK_TRUE : VK_FALSE,
            .shaderSampledImageArrayDynamicIndexing = bigDescriptorSetSupported ? VK_TRUE : VK_FALSE,
            .shaderStorageBufferArrayDynamicIndexing = bigDescriptorSetSupported ? VK_TRUE : VK_FALSE,
            .shaderStorageImageArrayDynamicIndexing = bigDescriptorSetSupported ? VK_TRUE : VK_FALSE,
        },
    };

    const VkDeviceCreateInfo createInfo = {
        .sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO,
        .pNext = &deviceFeatures,
        .flags = 0,
        .queueCreateInfoCount = queueCreateInfoCount,
        .pQueueCreateInfos = queueCreateInfos,
        .enabledLayerCount = 0,
        .ppEnabledLayerNames = NULL,
        .enabledExtensionCount = enabledDeviceExtensionCount,
        .ppEnabledExtensionNames = deviceExtensions,
        .pEnabledFeatures = NULL,
    };

    vkRes = vki.vkCreateDevice(grPhysicalGpu->physicalDevice, &createInfo, NULL, &vkDevice);

    if (vkRes != VK_SUCCESS) {
        LOGE("vkCreateDevice failed (%d)\n", vkRes);

        if (vkRes == VK_ERROR_EXTENSION_NOT_PRESENT) {
            LOGE("missing extension. make sure your Vulkan driver supports:\n");
            for (unsigned i = 0; i < COUNT_OF(deviceExtensions); i++) {
                LOGE("- %s\n", deviceExtensions[i]);
            }
        }

        res = GR_ERROR_INITIALIZATION_FAILED;
        goto bail;
    }

    vulkanLoaderDeviceInit(&vkd, vkDevice);

    GrDevice* grDevice = NULL;
    grDevice = malloc(sizeof(GrDevice));
    if (grDevice == NULL) {
        res = GR_ERROR_INITIALIZATION_FAILED;
        goto bail;
    }
    *grDevice = (GrDevice) {
        .grBaseObj = { GR_OBJ_TYPE_DEVICE },
        .vkd = vkd,
        .device = vkDevice,
        .physicalDevice = grPhysicalGpu->physicalDevice,
        .memoryProperties = memoryProperties,
        .universalQueueFamilyIndex = universalQueueFamilyIndex,
        .computeQueueFamilyIndex = computeQueueFamilyIndex,
        .dmaQueueFamilyIndex = dmaQueueFamilyIndex,
        .computeQueueOffset = computeQueueOffset,
        .dmaQueueOffset = dmaQueueOffset,
        .universalQueueMutex = { 0 }, // Initialized below
        .computeQueueMutex = { 0 }, // Initialized below
        .dmaQueueMutex = { 0 }, // Initialized below
        .universalAtomicCounterBuffer = VK_NULL_HANDLE, // Initialized below
        .computeAtomicCounterBuffer = VK_NULL_HANDLE, // Initialized below
        .grBorderColorPalette = NULL,
        .renderPassPool = {
            .renderPasses = NULL,
            .renderPassCount = 0,
            .renderPassLock = SRWLOCK_INIT,
            .clearRenderPasses = NULL,
            .clearRenderPassCount = 0,
            .clearRenderPassLock = SRWLOCK_INIT,
        },
        .globalDescriptorSet = {
            .descriptorCount = BIG_DESCRIPTOR_SET_SIZE,
            .vDescriptorSetMemoryTypes = virtualDescriptorSetMemoryTypeMask,
        },
        .globalPipelineLayouts = {},
        .mutableDescriptorsSupported = mutableDescriptorsSupported,
        .mutableSamplerDescriptorSupported = false,// initialized below
        .bigDescriptorSetSupported = bigDescriptorSetSupported,
        .bigMutableDescriptorSetSupported = false, // initialized below
        .pushDescriptorSetSupported = pushDescriptorSetSupported,
    };

    // Allow queue muxing when the driver doesn't expose certain queue types
    InitializeCriticalSectionAndSpinCount(&grDevice->universalQueueMutex, 0);
    InitializeCriticalSectionAndSpinCount(&grDevice->computeQueueMutex, 0);
    InitializeCriticalSectionAndSpinCount(&grDevice->dmaQueueMutex, 0);

    grDevice->universalAtomicCounterBuffer =
        allocateAtomicCounterBuffer(grDevice, UNIVERSAL_ATOMIC_COUNTERS_COUNT);
    grDevice->computeAtomicCounterBuffer =
        allocateAtomicCounterBuffer(grDevice, COMPUTE_ATOMIC_COUNTERS_COUNT);

    if (mutableDescriptorsSupported) {
        VkDescriptorType mutableDescriptorTypes[] = {
            VK_DESCRIPTOR_TYPE_STORAGE_TEXEL_BUFFER,
            VK_DESCRIPTOR_TYPE_UNIFORM_TEXEL_BUFFER,
            VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,
            VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE,
            VK_DESCRIPTOR_TYPE_SAMPLER,
            VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
        };
        VkMutableDescriptorTypeListVALVE descriptorTypeList = {
            .pDescriptorTypes = mutableDescriptorTypes,
            .descriptorTypeCount = COUNT_OF(mutableDescriptorTypes),
        };
        VkDescriptorBindingFlags bindingFlag = VK_DESCRIPTOR_BINDING_PARTIALLY_BOUND_BIT;
        VkDescriptorSetLayoutBindingFlagsCreateInfo flagsCreateInfo = {
            .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_BINDING_FLAGS_CREATE_INFO,
            .pNext = NULL,
            .bindingCount = 1,
            .pBindingFlags = &bindingFlag,
        };
        VkMutableDescriptorTypeCreateInfoVALVE mutableDescriptorTypeCreateInfo = {
            .sType = VK_STRUCTURE_TYPE_MUTABLE_DESCRIPTOR_TYPE_CREATE_INFO_VALVE,
            .pNext = &flagsCreateInfo,
            .mutableDescriptorTypeListCount = 1,
            .pMutableDescriptorTypeLists = &descriptorTypeList,
        };
        VkDescriptorSetLayoutBinding binding = {
            // for anything but buffer views and samplers
            .binding = 0,
            .descriptorType = VK_DESCRIPTOR_TYPE_MUTABLE_VALVE,
            .descriptorCount = 1,
            .stageFlags = VK_SHADER_STAGE_ALL,
            .pImmutableSamplers = NULL,
        };
        VkDescriptorSetLayoutCreateInfo layoutCreateInfo = {
            .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
            .pNext = &mutableDescriptorTypeCreateInfo,
            .bindingCount = 1,
            .pBindings = &binding,
            .flags = VK_DESCRIPTOR_SET_LAYOUT_CREATE_HOST_ONLY_POOL_BIT_VALVE,
        };
        VkDescriptorSetLayoutSupport descriptorSupport = {
            .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_SUPPORT,
            .pNext = NULL,
            .supported = VK_FALSE,
        };
        VKD.vkGetDescriptorSetLayoutSupport(grDevice->device, &layoutCreateInfo, &descriptorSupport);
        grDevice->mutableSamplerDescriptorSupported = descriptorSupport.supported;
        grDevice->bigMutableDescriptorSetSupported = grDevice->bigDescriptorSetSupported && descriptorSupport.supported &&
            queriedInlineUniformBlocksProperties.maxPerStageDescriptorUpdateAfterBindInlineUniformBlocks >= BIG_MUTABLE_DESCRIPTOR_SET_SIZE * sizeof(uint64_t) &&
            queriedVulkan12Properties.maxPerStageDescriptorUpdateAfterBindSamplers >= BIG_MUTABLE_DESCRIPTOR_SET_SIZE &&
            queriedVulkan12Properties.maxPerStageDescriptorUpdateAfterBindStorageBuffers >= BIG_MUTABLE_DESCRIPTOR_SET_SIZE &&
            queriedVulkan12Properties.maxPerStageDescriptorUpdateAfterBindSampledImages >= BIG_MUTABLE_DESCRIPTOR_SET_SIZE &&
            queriedVulkan12Properties.maxPerStageDescriptorUpdateAfterBindStorageImages >= BIG_MUTABLE_DESCRIPTOR_SET_SIZE;
        if (grDevice->bigMutableDescriptorSetSupported) {
            grDevice->globalDescriptorSet.descriptorCount = BIG_MUTABLE_DESCRIPTOR_SET_SIZE;
        }
    }
    if (bigDescriptorSetSupported) {
        vkRes = grInitializeGlobalDescriptorSet(grDevice);
        if (vkRes != VK_SUCCESS) {
            res = GR_ERROR_INITIALIZATION_FAILED;
            goto bail;
        }
        vkRes = grInitializePipelineLayouts(grDevice);
        if (vkRes != VK_SUCCESS) {
            res = GR_ERROR_INITIALIZATION_FAILED;
            goto bail;
        }
    }

    *pDevice = (GR_DEVICE)grDevice;

bail:
    if (extensionProperties != NULL) {
        free(extensionProperties);
    }
    for (int i = 0; i < queueCreateInfoCount; i++) {
        free((void*)queueCreateInfos[i].pQueuePriorities);
    }

    if (res != GR_SUCCESS) {
        if (grDevice != NULL) {
            grResetPipelineLayouts(grDevice);
            grResetGlobalDescriptorSet(grDevice);
            free(grDevice);
        }

        vkd.vkDestroyDevice(vkDevice, NULL);
    }

    return res;
}

GR_RESULT GR_STDCALL grDestroyDevice(
    GR_DEVICE device)
{
    LOGT("%p\n", device);
    GrDevice* grDevice = (GrDevice*)device;

    if (grDevice == NULL) {
        return GR_ERROR_INVALID_HANDLE;
    } else if (GET_OBJ_TYPE(grDevice) != GR_OBJ_TYPE_DEVICE) {
        return GR_ERROR_INVALID_OBJECT_TYPE;
    }

    // handle render pass context
    AcquireSRWLockExclusive(&grDevice->renderPassPool.renderPassLock);
    for (unsigned i = 0; i < grDevice->renderPassPool.renderPassCount; ++i) {
        VKD.vkDestroyRenderPass(grDevice->device, grDevice->renderPassPool.renderPasses[i].renderPass, NULL);
    }
    free(grDevice->renderPassPool.renderPasses);
    ReleaseSRWLockExclusive(&grDevice->renderPassPool.renderPassLock);

    // handle render pass context
    AcquireSRWLockExclusive(&grDevice->renderPassPool.clearRenderPassLock);
    for (unsigned i = 0; i < grDevice->renderPassPool.clearRenderPassCount; ++i) {
        VKD.vkDestroyRenderPass(grDevice->device, grDevice->renderPassPool.clearRenderPasses[i].renderPass, NULL);
    }
    free(grDevice->renderPassPool.clearRenderPasses);
    ReleaseSRWLockExclusive(&grDevice->renderPassPool.clearRenderPassLock);

    grResetPipelineLayouts(grDevice);
    grResetGlobalDescriptorSet(grDevice);

    VKD.vkDestroyDevice(grDevice->device, NULL);
    free(grDevice);

    return GR_SUCCESS;
}
