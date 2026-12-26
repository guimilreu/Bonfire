/* Smoke test of the Vulkan path (winevulkan on MoltenVK), in 64 and 32 bits: lists what DXVK needs, draws the left half
   of a swapchain image in a new color each frame, reads the pixels back, presents, and checks them. Exits with 0 if right.
   Usage: probe.exe [frames] */
#define VK_USE_PLATFORM_WIN32_KHR
#define VK_NO_PROTOTYPES
#include <windows.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <vulkan/vulkan.h>
#include "triangle.vert.h"
#include "triangle.frag.h"

#define WIDTH 320
#define HEIGHT 240
#define IMAGES 4

static PFN_vkGetInstanceProcAddr get_proc;
static VkInstance instance;
static VkPhysicalDevice gpu;

#define LOAD(name) PFN_##name name = (PFN_##name)get_proc(instance, #name)
#define CHECK(call) do { VkResult r_ = (call); if (r_ < 0) { printf("FAILED %s: %d\n", #call, r_); return 1; } } while (0)

static int find_memory(uint32_t bits, VkMemoryPropertyFlags flags)
{
    LOAD(vkGetPhysicalDeviceMemoryProperties);
    VkPhysicalDeviceMemoryProperties props;
    vkGetPhysicalDeviceMemoryProperties(gpu, &props);
    for (uint32_t i = 0; i < props.memoryTypeCount; i++)
        if ((bits >> i & 1) && (props.memoryTypes[i].propertyFlags & flags) == flags) return i;
    return -1;
}

static void report(void)
{
    LOAD(vkGetPhysicalDeviceProperties2);
    LOAD(vkGetPhysicalDeviceFeatures2);
    LOAD(vkEnumerateDeviceExtensionProperties);

    VkPhysicalDeviceDriverProperties driver = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DRIVER_PROPERTIES};
    VkPhysicalDeviceProperties2 props = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, &driver};
    vkGetPhysicalDeviceProperties2(gpu, &props);
    uint32_t v = props.properties.apiVersion;
    printf("%d-bit, %s, Vulkan %u.%u.%u, %s %s\n", (int)sizeof(void *) * 8, props.properties.deviceName,
           VK_VERSION_MAJOR(v), VK_VERSION_MINOR(v), VK_VERSION_PATCH(v), driver.driverName, driver.driverInfo);

    VkPhysicalDeviceRobustness2FeaturesEXT robust = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ROBUSTNESS_2_FEATURES_EXT};
    VkPhysicalDeviceTransformFeedbackFeaturesEXT xfb = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_TRANSFORM_FEEDBACK_FEATURES_EXT, &robust};
    VkPhysicalDeviceVulkan13Features vk13 = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES, &xfb};
    VkPhysicalDeviceVulkan12Features vk12 = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES, &vk13};
    VkPhysicalDeviceFeatures2 f = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, &vk12};
    vkGetPhysicalDeviceFeatures2(gpu, &f);
#define SHOW(s, name) printf("  %-34s %s\n", #name, (s).name ? "yes" : "NO")
    SHOW(f.features, geometryShader);
    SHOW(f.features, shaderClipDistance);
    SHOW(f.features, shaderCullDistance);
    SHOW(f.features, depthClamp);
    SHOW(f.features, depthBiasClamp);
    SHOW(f.features, fillModeNonSolid);
    SHOW(f.features, dualSrcBlend);
    SHOW(f.features, textureCompressionBC);
    SHOW(f.features, occlusionQueryPrecise);
    SHOW(f.features, robustBufferAccess);
    SHOW(f.features, vertexPipelineStoresAndAtomics);
    SHOW(vk12, timelineSemaphore);
    SHOW(vk12, bufferDeviceAddress);
    SHOW(vk12, descriptorIndexing);
    SHOW(vk12, vulkanMemoryModel);
    SHOW(vk13, dynamicRendering);
    SHOW(vk13, synchronization2);
    SHOW(vk13, shaderDemoteToHelperInvocation);
    SHOW(robust, robustBufferAccess2);
    SHOW(robust, nullDescriptor);
    SHOW(xfb, transformFeedback);

    static const char *const wanted[] = {
        "VK_EXT_custom_border_color", "VK_EXT_depth_clip_enable", "VK_EXT_extended_dynamic_state3",
        "VK_EXT_external_memory_host", "VK_EXT_graphics_pipeline_library", "VK_EXT_map_memory_placed",
        "VK_EXT_vertex_attribute_divisor", "VK_KHR_load_store_op_none", "VK_KHR_maintenance5",
        "VK_KHR_maintenance6", "VK_KHR_pipeline_library", "VK_KHR_present_wait",
    };
    uint32_t count = 0;
    vkEnumerateDeviceExtensionProperties(gpu, NULL, &count, NULL);
    VkExtensionProperties *ext = calloc(count, sizeof(*ext));
    vkEnumerateDeviceExtensionProperties(gpu, NULL, &count, ext);
    printf("  %u device extensions\n", count);
    for (int i = 0; i < ARRAYSIZE(wanted); i++)
    {
        uint32_t j = 0;
        while (j < count && strcmp(ext[j].extensionName, wanted[i])) j++;
        printf("  %-34s %s\n", wanted[i], j < count ? "yes" : "NO");
    }
    free(ext);
}

static VkShaderModule shader(VkDevice dev, const uint32_t *code, size_t size)
{
    LOAD(vkCreateShaderModule);
    VkShaderModuleCreateInfo info = {VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO, .codeSize = size, .pCode = code};
    VkShaderModule module = VK_NULL_HANDLE;
    vkCreateShaderModule(dev, &info, NULL, &module);
    return module;
}

int main(int argc, char **argv)
{
    int frames = argc > 1 ? atoi(argv[1]) : 60;
    HMODULE lib = LoadLibraryA("vulkan-1.dll");
    if (!lib || !(get_proc = (void *)GetProcAddress(lib, "vkGetInstanceProcAddr"))) { printf("FAILED: no vulkan-1.dll\n"); return 1; }

    LOAD(vkCreateInstance);
    const char *instance_ext[] = {VK_KHR_SURFACE_EXTENSION_NAME, VK_KHR_WIN32_SURFACE_EXTENSION_NAME};
    VkApplicationInfo app = {VK_STRUCTURE_TYPE_APPLICATION_INFO, .apiVersion = VK_API_VERSION_1_3};
    VkInstanceCreateInfo ici = {VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO, .pApplicationInfo = &app,
                                .enabledExtensionCount = 2, .ppEnabledExtensionNames = instance_ext};
    CHECK(vkCreateInstance(&ici, NULL, &instance));

    LOAD(vkEnumeratePhysicalDevices);
    uint32_t one = 1;
    CHECK(vkEnumeratePhysicalDevices(instance, &one, &gpu));
    if (!one) { printf("FAILED: no Vulkan device\n"); return 1; }
    report();

    const char *device_ext[] = {VK_KHR_SWAPCHAIN_EXTENSION_NAME};
    float priority = 1.0f;
    VkDeviceQueueCreateInfo qci = {VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO, .queueCount = 1, .pQueuePriorities = &priority};
    VkPhysicalDeviceVulkan13Features on = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES,
                                           .dynamicRendering = VK_TRUE, .synchronization2 = VK_TRUE};
    VkDeviceCreateInfo dci = {VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO, &on, .queueCreateInfoCount = 1, .pQueueCreateInfos = &qci,
                              .enabledExtensionCount = 1, .ppEnabledExtensionNames = device_ext};
    VkDevice dev;
    LOAD(vkCreateDevice);
    CHECK(vkCreateDevice(gpu, &dci, NULL, &dev));
    VkQueue queue;
    LOAD(vkGetDeviceQueue);
    vkGetDeviceQueue(dev, 0, 0, &queue);

    WNDCLASSA wc = {.lpfnWndProc = DefWindowProcA, .hInstance = GetModuleHandleA(NULL), .lpszClassName = "BonfireVulkanProbe"};
    RegisterClassA(&wc);
    HWND hwnd = CreateWindowA(wc.lpszClassName, "Bonfire Vulkan probe", WS_POPUP | WS_VISIBLE, 80, 80, WIDTH, HEIGHT,
                              NULL, NULL, wc.hInstance, NULL);
    VkSurfaceKHR surface;
    LOAD(vkCreateWin32SurfaceKHR);
    VkWin32SurfaceCreateInfoKHR wsci = {VK_STRUCTURE_TYPE_WIN32_SURFACE_CREATE_INFO_KHR, .hinstance = wc.hInstance, .hwnd = hwnd};
    CHECK(vkCreateWin32SurfaceKHR(instance, &wsci, NULL, &surface));

    LOAD(vkGetPhysicalDeviceSurfaceCapabilitiesKHR);
    LOAD(vkGetPhysicalDeviceSurfacePresentModesKHR);
    LOAD(vkGetPhysicalDeviceSurfaceSupportKHR);
    VkSurfaceCapabilitiesKHR caps;
    VkPresentModeKHR modes[8];
    uint32_t mode_count = ARRAYSIZE(modes);
    VkBool32 supported = VK_FALSE;
    vkGetPhysicalDeviceSurfaceSupportKHR(gpu, 0, surface, &supported);
    if (!supported) { printf("FAILED: queue 0 cannot present\n"); return 1; }
    CHECK(vkGetPhysicalDeviceSurfaceCapabilitiesKHR(gpu, surface, &caps));
    CHECK(vkGetPhysicalDeviceSurfacePresentModesKHR(gpu, surface, &mode_count, modes));
    printf("  surface %ux%u, %u to %u images, present modes:", caps.currentExtent.width, caps.currentExtent.height,
           caps.minImageCount, caps.maxImageCount);
    for (uint32_t i = 0; i < mode_count; i++) printf(" %d", modes[i]);
    printf("\n");

    const VkFormat format = VK_FORMAT_B8G8R8A8_UNORM;
    VkSwapchainCreateInfoKHR sci = {VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR, .surface = surface,
        .minImageCount = caps.minImageCount, .imageFormat = format, .imageColorSpace = VK_COLOR_SPACE_SRGB_NONLINEAR_KHR,
        .imageExtent = caps.currentExtent, .imageArrayLayers = 1,
        .imageUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT,
        .preTransform = caps.currentTransform, .compositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR,
        .presentMode = VK_PRESENT_MODE_FIFO_KHR, .clipped = VK_TRUE};
    VkSwapchainKHR swapchain;
    VkImage images[IMAGES];
    VkImageView views[IMAGES];
    uint32_t image_count = IMAGES;
    LOAD(vkCreateSwapchainKHR);
    LOAD(vkGetSwapchainImagesKHR);
    LOAD(vkCreateImageView);
    CHECK(vkCreateSwapchainKHR(dev, &sci, NULL, &swapchain));
    CHECK(vkGetSwapchainImagesKHR(dev, swapchain, &image_count, images));
    const VkImageSubresourceRange whole = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    for (uint32_t i = 0; i < image_count; i++)
    {
        VkImageViewCreateInfo ivci = {VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO, .image = images[i],
                                      .viewType = VK_IMAGE_VIEW_TYPE_2D, .format = format, .subresourceRange = whole};
        CHECK(vkCreateImageView(dev, &ivci, NULL, &views[i]));
    }
    const uint32_t width = caps.currentExtent.width, height = caps.currentExtent.height;

    /* Mapped memory is what goes wrong first in a 32-bit program: the pointer has to fit below 4 GB. */
    VkBuffer readback;
    VkDeviceMemory memory;
    VkMemoryRequirements req;
    const uint32_t *pixels;
    LOAD(vkCreateBuffer);
    LOAD(vkGetBufferMemoryRequirements);
    LOAD(vkAllocateMemory);
    LOAD(vkBindBufferMemory);
    LOAD(vkMapMemory);
    VkBufferCreateInfo bci = {VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, .size = width * height * 4, .usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT};
    CHECK(vkCreateBuffer(dev, &bci, NULL, &readback));
    vkGetBufferMemoryRequirements(dev, readback, &req);
    VkMemoryAllocateInfo mai = {VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .allocationSize = req.size,
        .memoryTypeIndex = find_memory(req.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT)};
    CHECK(vkAllocateMemory(dev, &mai, NULL, &memory));
    CHECK(vkBindBufferMemory(dev, readback, memory, 0));
    CHECK(vkMapMemory(dev, memory, 0, VK_WHOLE_SIZE, 0, (void **)&pixels));

    VkPipelineLayout layout;
    VkPipeline pipeline;
    LOAD(vkCreatePipelineLayout);
    LOAD(vkCreateGraphicsPipelines);
    VkPushConstantRange push = {VK_SHADER_STAGE_VERTEX_BIT, 0, 16};
    VkPipelineLayoutCreateInfo plci = {VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, .pushConstantRangeCount = 1, .pPushConstantRanges = &push};
    CHECK(vkCreatePipelineLayout(dev, &plci, NULL, &layout));
    VkPipelineShaderStageCreateInfo stages[] = {
        {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_VERTEX_BIT, .pName = "main",
         .module = shader(dev, triangle_vert, sizeof(triangle_vert))},
        {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_FRAGMENT_BIT, .pName = "main",
         .module = shader(dev, triangle_frag, sizeof(triangle_frag))},
    };
    VkViewport viewport = {0, 0, width / 2, height, 0, 1};
    VkRect2D scissor = {{0, 0}, {width, height}};
    VkPipelineVertexInputStateCreateInfo vi = {VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
    VkPipelineInputAssemblyStateCreateInfo ia = {VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO, .topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP};
    VkPipelineViewportStateCreateInfo vp = {VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO, .viewportCount = 1, .pViewports = &viewport, .scissorCount = 1, .pScissors = &scissor};
    VkPipelineRasterizationStateCreateInfo rs = {VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO, .lineWidth = 1};
    VkPipelineMultisampleStateCreateInfo ms = {VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO, .rasterizationSamples = VK_SAMPLE_COUNT_1_BIT};
    VkPipelineColorBlendAttachmentState blend = {.colorWriteMask = 0xf};
    VkPipelineColorBlendStateCreateInfo cb = {VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO, .attachmentCount = 1, .pAttachments = &blend};
    VkPipelineRenderingCreateInfo rendering = {VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO, .colorAttachmentCount = 1, .pColorAttachmentFormats = &format};
    VkGraphicsPipelineCreateInfo gpci = {VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO, &rendering, .stageCount = 2, .pStages = stages,
        .pVertexInputState = &vi, .pInputAssemblyState = &ia, .pViewportState = &vp, .pRasterizationState = &rs,
        .pMultisampleState = &ms, .pColorBlendState = &cb, .layout = layout};
    CHECK(vkCreateGraphicsPipelines(dev, VK_NULL_HANDLE, 1, &gpci, NULL, &pipeline));

    VkCommandPool pool;
    VkCommandBuffer cmd;
    VkFence fence;
    VkSemaphore acquired, rendered[IMAGES];
    LOAD(vkCreateCommandPool);
    LOAD(vkAllocateCommandBuffers);
    LOAD(vkCreateFence);
    LOAD(vkCreateSemaphore);
    VkCommandPoolCreateInfo cpci = {VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO, .flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT};
    CHECK(vkCreateCommandPool(dev, &cpci, NULL, &pool));
    VkCommandBufferAllocateInfo cbai = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, .commandPool = pool, .commandBufferCount = 1};
    CHECK(vkAllocateCommandBuffers(dev, &cbai, &cmd));
    VkFenceCreateInfo fci = {VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
    CHECK(vkCreateFence(dev, &fci, NULL, &fence));
    VkSemaphoreCreateInfo semci = {VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
    CHECK(vkCreateSemaphore(dev, &semci, NULL, &acquired));
    for (uint32_t i = 0; i < image_count; i++) CHECK(vkCreateSemaphore(dev, &semci, NULL, &rendered[i]));

    LOAD(vkAcquireNextImageKHR);
    LOAD(vkBeginCommandBuffer);
    LOAD(vkCmdPipelineBarrier);
    LOAD(vkCmdBeginRendering);
    LOAD(vkCmdBindPipeline);
    LOAD(vkCmdPushConstants);
    LOAD(vkCmdDraw);
    LOAD(vkCmdEndRendering);
    LOAD(vkCmdCopyImageToBuffer);
    LOAD(vkEndCommandBuffer);
    LOAD(vkQueueSubmit);
    LOAD(vkQueuePresentKHR);
    LOAD(vkWaitForFences);
    LOAD(vkResetFences);

    int wrong = 0;
    for (int frame = 0; frame < frames; frame++)
    {
        MSG msg;
        while (PeekMessageA(&msg, NULL, 0, 0, PM_REMOVE)) DispatchMessageA(&msg);

        uint32_t image;
        CHECK(vkAcquireNextImageKHR(dev, swapchain, UINT64_MAX, acquired, VK_NULL_HANDLE, &image));
        VkCommandBufferBeginInfo begin = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO, .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT};
        CHECK(vkBeginCommandBuffer(cmd, &begin));
        VkImageMemoryBarrier barrier = {VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER, .dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
            .newLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, .image = images[image], .subresourceRange = whole};
        vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, 0, 0, NULL, 0, NULL, 1, &barrier);
        VkRenderingAttachmentInfo color = {VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO, .imageView = views[image],
            .imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, .loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR, .storeOp = VK_ATTACHMENT_STORE_OP_STORE,
            .clearValue.color.float32 = {0, 0, 1, 1}};
        VkRenderingInfo ri = {VK_STRUCTURE_TYPE_RENDERING_INFO, .renderArea = scissor, .layerCount = 1, .colorAttachmentCount = 1, .pColorAttachments = &color};
        vkCmdBeginRendering(cmd, &ri);
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline);
        const float drawn[4] = {1, (frame % 6) / 5.0f, 0, 1};
        vkCmdPushConstants(cmd, layout, VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(drawn), drawn);
        vkCmdDraw(cmd, 4, 1, 0, 0);
        vkCmdEndRendering(cmd);
        barrier.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
        barrier.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
        barrier.oldLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        barrier.newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
        vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, NULL, 0, NULL, 1, &barrier);
        VkBufferImageCopy copy = {.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, .imageExtent = {width, height, 1}};
        vkCmdCopyImageToBuffer(cmd, images[image], VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, readback, 1, &copy);
        barrier.srcAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
        barrier.dstAccessMask = 0;
        barrier.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
        barrier.newLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
        vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, 0, 0, NULL, 0, NULL, 1, &barrier);
        CHECK(vkEndCommandBuffer(cmd));

        VkPipelineStageFlags wait_stage = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
        VkSubmitInfo submit = {VK_STRUCTURE_TYPE_SUBMIT_INFO, .waitSemaphoreCount = 1, .pWaitSemaphores = &acquired, .pWaitDstStageMask = &wait_stage,
            .commandBufferCount = 1, .pCommandBuffers = &cmd, .signalSemaphoreCount = 1, .pSignalSemaphores = &rendered[image]};
        CHECK(vkQueueSubmit(queue, 1, &submit, fence));
        VkPresentInfoKHR present = {VK_STRUCTURE_TYPE_PRESENT_INFO_KHR, .waitSemaphoreCount = 1, .pWaitSemaphores = &rendered[image],
            .swapchainCount = 1, .pSwapchains = &swapchain, .pImageIndices = &image};
        CHECK(vkQueuePresentKHR(queue, &present));
        CHECK(vkWaitForFences(dev, 1, &fence, VK_TRUE, UINT64_MAX));
        CHECK(vkResetFences(dev, 1, &fence));

        const uint32_t left = pixels[height / 2 * width + width / 4], right = pixels[height / 2 * width + width * 3 / 4];
        const uint32_t expected = 0xffff0000 | (frame % 6 * 51) << 8;
        if (left != expected || right != 0xff0000ff)
            if (!wrong++) printf("frame %d: got %08x and %08x, expected %08x and ff0000ff\n", frame, (unsigned)left, (unsigned)right, (unsigned)expected);
    }
    printf("%s: %d of %d frames right\n", wrong ? "FAILED" : "OK", frames - wrong, frames);
    return wrong != 0;
}
