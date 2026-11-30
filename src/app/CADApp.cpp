#include "app/CADApp.h"

#include <android/asset_manager.h>
#include <android/input.h>
#include <android/log.h>

#include <algorithm>
#include <array>
#include <cerrno>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <stdexcept>

#include "imgui.h"
#include "imgui_impl_android.h"
#include "imgui_impl_vulkan.h"
#include "imgui_internal.h"
#include "io/MeshImporter.h"
#include "io/SceneSerializer.h"
#include "utils/math/Mat4.h"

#define LOG_TAG "MobileCAD"
#define LOGI(...) __android_log_print(ANDROID_LOG_INFO, LOG_TAG, __VA_ARGS__)
#define LOGE(...) __android_log_print(ANDROID_LOG_ERROR, LOG_TAG, __VA_ARGS__)

namespace app
{

// Fallback on-screen limits (px) for the floating ImGui windows when the system-bar insets are
// unknown: below the status bar, clear of the side edges, and above the navigation bar (135 px
// 3-button bar on the S23 Ultra) so the bottom resize grip stays reachable.
static constexpr float kWindowTopMargin = 110.0f;
static constexpr float kWindowSideMargin = 20.0f;
static constexpr float kWindowBottomMargin = 150.0f;

static SurfaceMaterial getPresetMaterial(int preset, const utils::math::Vec3f& currentColor)
{
    SurfaceMaterial mat;
    mat.preset = preset;
    mat.color = currentColor;
    switch (preset)
    {
    case 0:  // Default (Multi-Face / Vertex Colors)
        mat.metallic = 0.15f;
        mat.roughness = 0.50f;
        break;
    case 1:  // Brushed Aluminum
        mat.color = {0.83f, 0.85f, 0.88f};
        mat.metallic = 0.85f;
        mat.roughness = 0.35f;
        break;
    case 2:  // Polished Brass / Gold
        mat.color = {0.95f, 0.78f, 0.35f};
        mat.metallic = 0.90f;
        mat.roughness = 0.20f;
        break;
    case 3:  // Anodized Blue
        mat.color = {0.15f, 0.45f, 0.90f};
        mat.metallic = 0.70f;
        mat.roughness = 0.30f;
        break;
    case 4:  // Stainless Steel
        mat.color = {0.75f, 0.76f, 0.78f};
        mat.metallic = 0.92f;
        mat.roughness = 0.25f;
        break;
    case 5:  // Matte Red ABS
        mat.color = {0.88f, 0.18f, 0.18f};
        mat.metallic = 0.05f;
        mat.roughness = 0.70f;
        break;
    case 6:  // Polished Copper
        mat.color = {0.92f, 0.55f, 0.40f};
        mat.metallic = 0.95f;
        mat.roughness = 0.18f;
        break;
    case 7:  // Titanium Gunmetal
        mat.color = {0.45f, 0.48f, 0.52f};
        mat.metallic = 0.80f;
        mat.roughness = 0.38f;
        break;
    case 8:  // Custom Color
    default:
        break;
    }
    return mat;
}

CADApp::CADApp(ANativeWindow* window, const UiConfig& ui) : m_uiConfig(ui)
{
    loadUiPrefs();  // before init(): the first frame already uses the saved UI size
    m_uiScale = m_uiConfig.densityScale * m_uiSize;
    m_camera.m_target = {0.0f, 0.75f, 0.0f};
    m_camera.m_yaw = 0.785398f;    // 45 deg
    m_camera.m_pitch = 0.523599f;  // 30 deg
    m_camera.m_distance = 7.0f;

    init(window);
}

CADApp::~CADApp()
{
    cleanup();
}

void CADApp::init(ANativeWindow* window)
{
    LOGI("CADApp::init: starting");
    try
    {
        LOGI("Creating VulkanContext");
        m_vkContext = std::make_unique<rendering::VulkanContext>(window);
        LOGI("VulkanContext created");

        LOGI("Initializing swapchain");
        initSwapchain();
        LOGI("Swapchain initialized");

        LOGI("Initializing render pass");
        initRenderPass();
        LOGI("Render pass initialized");

        LOGI("Initializing pipeline layout");
        initPipelineLayout();
        LOGI("Pipeline layout initialized");

        LOGI("Initializing graphics pipeline (shader loading & pipeline creation)");
        initGraphicsPipeline();
        LOGI("Graphics pipeline initialized");

        LOGI("Initializing framebuffers");
        initFramebuffers();
        LOGI("Framebuffers initialized");

        LOGI("Initializing scene geometry (grid, XYZ triad, solid block)");
        initSceneGeometry();
        LOGI("Scene geometry initialized");

        LOGI("Initializing Dear ImGui");
        initImGui(window);
        LOGI("Dear ImGui initialized");

        m_initialized = true;
        LOGI("CADApp::init: done");
    }
    catch (const std::exception& e)
    {
        LOGE("CADApp::init failed: %s", e.what());
        throw;
    }
}

void CADApp::initSwapchain()
{
    auto width = m_vkContext->getWidth();
    auto height = m_vkContext->getHeight();
    m_swapchain = std::make_unique<rendering::Swapchain>(
        m_vkContext.get(), static_cast<uint32_t>(width), static_cast<uint32_t>(height), m_vsync);
}

void CADApp::initRenderPass()
{
    auto format = m_swapchain->getImageFormat();

    VkAttachmentDescription colorAttachment{};
    colorAttachment.format = format;
    colorAttachment.samples = VK_SAMPLE_COUNT_1_BIT;
    colorAttachment.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
    colorAttachment.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    colorAttachment.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    colorAttachment.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    colorAttachment.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    colorAttachment.finalLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;

    VkAttachmentReference colorAttachmentRef{};
    colorAttachmentRef.attachment = 0;
    colorAttachmentRef.layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;

    VkAttachmentDescription depthAttachment{};
    depthAttachment.format = m_swapchain->getDepthFormat();
    depthAttachment.samples = VK_SAMPLE_COUNT_1_BIT;
    depthAttachment.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
    depthAttachment.storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    depthAttachment.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    depthAttachment.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    depthAttachment.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    depthAttachment.finalLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;

    VkAttachmentReference depthAttachmentRef{};
    depthAttachmentRef.attachment = 1;
    depthAttachmentRef.layout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;

    VkSubpassDescription subpass{};
    subpass.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
    subpass.colorAttachmentCount = 1;
    subpass.pColorAttachments = &colorAttachmentRef;
    subpass.pDepthStencilAttachment = &depthAttachmentRef;

    VkSubpassDependency dependency{};
    dependency.srcSubpass = VK_SUBPASS_EXTERNAL;
    dependency.dstSubpass = 0;
    dependency.srcStageMask =
        VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT;
    dependency.srcAccessMask = 0;
    dependency.dstStageMask =
        VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT;
    dependency.dstAccessMask =
        VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;

    std::array<VkAttachmentDescription, 2> attachments = {colorAttachment, depthAttachment};

    VkRenderPassCreateInfo renderPassInfo{};
    renderPassInfo.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO;
    renderPassInfo.attachmentCount = static_cast<uint32_t>(attachments.size());
    renderPassInfo.pAttachments = attachments.data();
    renderPassInfo.subpassCount = 1;
    renderPassInfo.pSubpasses = &subpass;
    renderPassInfo.dependencyCount = 1;
    renderPassInfo.pDependencies = &dependency;

    auto device = m_vkContext->getDevice();
    if (vkCreateRenderPass(device, &renderPassInfo, nullptr, &m_renderPass) != VK_SUCCESS)
    {
        throw std::runtime_error("Failed to create render pass");
    }
}

struct PushConstantData
{
    utils::math::Mat4f mvp{};
    float normalRow0[4]{1.0f, 0.0f, 0.0f, 1.0f};
    float normalRow1[4]{0.0f, 1.0f, 0.0f, 1.0f};
    float normalRow2[4]{0.0f, 0.0f, 1.0f, 1.0f};
    float pbrParams[4]{0.0f, 1.0f, 0.0f, 1.0f};
};
static_assert(sizeof(PushConstantData) == 128, "PushConstantData must be 128 bytes");

void CADApp::initPipelineLayout()
{
    VkPushConstantRange pushConstantRange{};
    pushConstantRange.stageFlags = VK_SHADER_STAGE_VERTEX_BIT;
    pushConstantRange.offset = 0;
    pushConstantRange.size = sizeof(PushConstantData);

    VkPipelineLayoutCreateInfo pipelineLayoutInfo{};
    pipelineLayoutInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    pipelineLayoutInfo.setLayoutCount = 0;
    pipelineLayoutInfo.pSetLayouts = nullptr;
    pipelineLayoutInfo.pushConstantRangeCount = 1;
    pipelineLayoutInfo.pPushConstantRanges = &pushConstantRange;

    auto device = m_vkContext->getDevice();
    if (vkCreatePipelineLayout(device, &pipelineLayoutInfo, nullptr, &m_pipelineLayout) !=
        VK_SUCCESS)
    {
        throw std::runtime_error("Failed to create pipeline layout");
    }
}

void CADApp::initGraphicsPipeline()
{
    auto device = m_vkContext->getDevice();

    auto vertShaderCode = rendering::Pipeline::loadShader("shaders/simple.vert.spv");
    auto fragShaderCode = rendering::Pipeline::loadShader("shaders/simple.frag.spv");

    VkShaderModule vertModule = rendering::Pipeline::createShaderModule(device, vertShaderCode);
    VkShaderModule fragModule = rendering::Pipeline::createShaderModule(device, fragShaderCode);

    VkPipelineShaderStageCreateInfo vertStageInfo{};
    vertStageInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    vertStageInfo.stage = VK_SHADER_STAGE_VERTEX_BIT;
    vertStageInfo.module = vertModule;
    vertStageInfo.pName = "main";

    VkPipelineShaderStageCreateInfo fragStageInfo{};
    fragStageInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    fragStageInfo.stage = VK_SHADER_STAGE_FRAGMENT_BIT;
    fragStageInfo.module = fragModule;
    fragStageInfo.pName = "main";

    VkPipelineShaderStageCreateInfo stages[] = {vertStageInfo, fragStageInfo};

    auto bindingDescription = Vertex::getBindingDescription();
    auto attributeDescriptions = Vertex::getAttributeDescriptions();

    VkPipelineVertexInputStateCreateInfo vertexInputInfo{};
    vertexInputInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
    vertexInputInfo.vertexBindingDescriptionCount = 1;
    vertexInputInfo.pVertexBindingDescriptions = &bindingDescription;
    vertexInputInfo.vertexAttributeDescriptionCount =
        static_cast<uint32_t>(attributeDescriptions.size());
    vertexInputInfo.pVertexAttributeDescriptions = attributeDescriptions.data();

    VkPipelineInputAssemblyStateCreateInfo inputAssembly{};
    inputAssembly.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
    inputAssembly.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    inputAssembly.primitiveRestartEnable = VK_FALSE;

    VkViewport viewport{};
    viewport.x = 0.0f;
    viewport.y = 0.0f;
    viewport.width = static_cast<float>(m_swapchain->getExtent().width);
    viewport.height = static_cast<float>(m_swapchain->getExtent().height);
    viewport.minDepth = 0.0f;
    viewport.maxDepth = 1.0f;

    VkRect2D scissor{};
    scissor.offset = {0, 0};
    scissor.extent = m_swapchain->getExtent();

    VkPipelineViewportStateCreateInfo viewportState{};
    viewportState.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO;
    viewportState.viewportCount = 1;
    viewportState.pViewports = &viewport;
    viewportState.scissorCount = 1;
    viewportState.pScissors = &scissor;

    VkPipelineRasterizationStateCreateInfo rasterizer{};
    rasterizer.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
    rasterizer.depthClampEnable = VK_FALSE;
    rasterizer.rasterizerDiscardEnable = VK_FALSE;
    rasterizer.polygonMode = VK_POLYGON_MODE_FILL;
    rasterizer.lineWidth = 1.0f;
    rasterizer.cullMode = VK_CULL_MODE_NONE;
    rasterizer.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
    rasterizer.depthBiasEnable = VK_FALSE;

    VkPipelineMultisampleStateCreateInfo multisampling{};
    multisampling.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
    multisampling.sampleShadingEnable = VK_FALSE;
    multisampling.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;

    VkPipelineColorBlendAttachmentState colorBlendAttachment{};
    colorBlendAttachment.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT |
                                          VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
    colorBlendAttachment.blendEnable = VK_FALSE;

    VkPipelineColorBlendStateCreateInfo colorBlending{};
    colorBlending.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
    colorBlending.logicOpEnable = VK_FALSE;
    colorBlending.attachmentCount = 1;
    colorBlending.pAttachments = &colorBlendAttachment;

    VkPipelineDepthStencilStateCreateInfo depthStencil{};
    depthStencil.sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO;
    depthStencil.depthTestEnable = VK_TRUE;
    depthStencil.depthWriteEnable = VK_TRUE;
    depthStencil.depthCompareOp = VK_COMPARE_OP_LESS_OR_EQUAL;
    depthStencil.depthBoundsTestEnable = VK_FALSE;
    depthStencil.stencilTestEnable = VK_FALSE;

    std::vector<VkDynamicState> dynamicStates = {VK_DYNAMIC_STATE_VIEWPORT,
                                                 VK_DYNAMIC_STATE_SCISSOR};

    VkPipelineDynamicStateCreateInfo dynamicState{};
    dynamicState.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
    dynamicState.dynamicStateCount = static_cast<uint32_t>(dynamicStates.size());
    dynamicState.pDynamicStates = dynamicStates.data();

    VkGraphicsPipelineCreateInfo pipelineInfo{};
    pipelineInfo.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
    pipelineInfo.stageCount = 2;
    pipelineInfo.pStages = stages;
    pipelineInfo.pVertexInputState = &vertexInputInfo;
    pipelineInfo.pInputAssemblyState = &inputAssembly;
    pipelineInfo.pViewportState = &viewportState;
    pipelineInfo.pRasterizationState = &rasterizer;
    pipelineInfo.pMultisampleState = &multisampling;
    pipelineInfo.pDepthStencilState = &depthStencil;
    pipelineInfo.pColorBlendState = &colorBlending;
    pipelineInfo.pDynamicState = &dynamicState;
    pipelineInfo.layout = m_pipelineLayout;
    pipelineInfo.renderPass = m_renderPass;
    pipelineInfo.subpass = 0;
    pipelineInfo.basePipelineHandle = VK_NULL_HANDLE;

    // 1. Create solid triangle pipeline (for opaque +ve 3D solid CAD parts)
    if (vkCreateGraphicsPipelines(device, VK_NULL_HANDLE, 1, &pipelineInfo, nullptr, &m_pipeline) !=
        VK_SUCCESS)
    {
        throw std::runtime_error("Failed to create solid graphics pipeline");
    }

    // 2. Create alpha-blended ghost triangle pipeline (for transparent -ve cutters)
    colorBlendAttachment.blendEnable = VK_TRUE;
    colorBlendAttachment.srcColorBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA;
    colorBlendAttachment.dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
    colorBlendAttachment.colorBlendOp = VK_BLEND_OP_ADD;
    colorBlendAttachment.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
    colorBlendAttachment.dstAlphaBlendFactor = VK_BLEND_FACTOR_ZERO;
    colorBlendAttachment.alphaBlendOp = VK_BLEND_OP_ADD;
    depthStencil.depthTestEnable = VK_TRUE;
    depthStencil.depthWriteEnable = VK_FALSE;

    if (vkCreateGraphicsPipelines(device, VK_NULL_HANDLE, 1, &pipelineInfo, nullptr,
                                  &m_ghostPipeline) != VK_SUCCESS)
    {
        throw std::runtime_error("Failed to create ghost graphics pipeline");
    }

    // Reset color blend & depth write for line pipeline
    colorBlendAttachment.blendEnable = VK_FALSE;
    depthStencil.depthWriteEnable = VK_TRUE;

    // 3. Create line pipeline (for CAD reference grid, XYZ triad, and feature wireframes)
    inputAssembly.topology = VK_PRIMITIVE_TOPOLOGY_LINE_LIST;
    if (vkCreateGraphicsPipelines(device, VK_NULL_HANDLE, 1, &pipelineInfo, nullptr,
                                  &m_linePipeline) != VK_SUCCESS)
    {
        throw std::runtime_error("Failed to create line graphics pipeline");
    }

    vkDestroyShaderModule(device, fragModule, nullptr);
    vkDestroyShaderModule(device, vertModule, nullptr);
}

void CADApp::initFramebuffers()
{
    auto swapchainImages = m_swapchain->getImages();
    m_swapchainFramebuffers.resize(swapchainImages.size());

    for (size_t i = 0; i < swapchainImages.size(); ++i)
    {
        VkImageView attachments[] = {m_swapchain->getImageView(i),
                                     m_swapchain->getDepthImageView()};

        VkFramebufferCreateInfo framebufferInfo{};
        framebufferInfo.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
        framebufferInfo.renderPass = m_renderPass;
        framebufferInfo.attachmentCount = 2;
        framebufferInfo.pAttachments = attachments;
        framebufferInfo.width = m_swapchain->getExtent().width;
        framebufferInfo.height = m_swapchain->getExtent().height;
        framebufferInfo.layers = 1;

        auto device = m_vkContext->getDevice();
        if (vkCreateFramebuffer(device, &framebufferInfo, nullptr, &m_swapchainFramebuffers[i]) !=
            VK_SUCCESS)
        {
            throw std::runtime_error("Failed to create framebuffer");
        }
    }
}

void CADApp::initSceneGeometry()
{
    auto device = m_vkContext->getDevice();
    auto physDevice = m_vkContext->getPhysicalDevice();

    // 1. Grid & XYZ Axes (m_gridMesh, LINE_LIST)
    std::vector<Vertex> gridVertices;
    const float gridMin = -5.0f;
    const float gridMax = 5.0f;
    const float step = 0.5f;
    const float slateGray[3] = {0.32f, 0.38f, 0.48f};
    const float red[3] = {0.95f, 0.25f, 0.25f};
    const float green[3] = {0.25f, 0.90f, 0.35f};
    const float blue[3] = {0.25f, 0.55f, 1.0f};

    // Lines parallel to Z (varying Z at constant X)
    for (float x = gridMin; x <= gridMax + 0.001f; x += step)
    {
        if (std::abs(x) < 0.001f)
        {
            // Negative Z: slate gray
            gridVertices.push_back({{0.0f, 0.0f, gridMin},
                                    {0.0f, 0.0f, 0.0f},
                                    {slateGray[0], slateGray[1], slateGray[2]}});
            gridVertices.push_back({{0.0f, 0.0f, 0.0f},
                                    {0.0f, 0.0f, 0.0f},
                                    {slateGray[0], slateGray[1], slateGray[2]}});
            // Positive Z axis (+Z): bright CAD Blue
            gridVertices.push_back(
                {{0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 0.0f}, {blue[0], blue[1], blue[2]}});
            gridVertices.push_back(
                {{0.0f, 0.0f, gridMax}, {0.0f, 0.0f, 0.0f}, {blue[0], blue[1], blue[2]}});
        }
        else
        {
            gridVertices.push_back({{x, 0.0f, gridMin},
                                    {0.0f, 0.0f, 0.0f},
                                    {slateGray[0], slateGray[1], slateGray[2]}});
            gridVertices.push_back({{x, 0.0f, gridMax},
                                    {0.0f, 0.0f, 0.0f},
                                    {slateGray[0], slateGray[1], slateGray[2]}});
        }
    }

    // Lines parallel to X (varying X at constant Z)
    for (float z = gridMin; z <= gridMax + 0.001f; z += step)
    {
        if (std::abs(z) < 0.001f)
        {
            // Negative X: slate gray
            gridVertices.push_back({{gridMin, 0.0f, 0.0f},
                                    {0.0f, 0.0f, 0.0f},
                                    {slateGray[0], slateGray[1], slateGray[2]}});
            gridVertices.push_back({{0.0f, 0.0f, 0.0f},
                                    {0.0f, 0.0f, 0.0f},
                                    {slateGray[0], slateGray[1], slateGray[2]}});
            // Positive X axis (+X): bright CAD Red
            gridVertices.push_back(
                {{0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 0.0f}, {red[0], red[1], red[2]}});
            gridVertices.push_back(
                {{gridMax, 0.0f, 0.0f}, {0.0f, 0.0f, 0.0f}, {red[0], red[1], red[2]}});
        }
        else
        {
            gridVertices.push_back({{gridMin, 0.0f, z},
                                    {0.0f, 0.0f, 0.0f},
                                    {slateGray[0], slateGray[1], slateGray[2]}});
            gridVertices.push_back({{gridMax, 0.0f, z},
                                    {0.0f, 0.0f, 0.0f},
                                    {slateGray[0], slateGray[1], slateGray[2]}});
        }
    }

    // Vertical +Y axis (0 to +2.5, bright CAD Green)
    gridVertices.push_back(
        {{0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 0.0f}, {green[0], green[1], green[2]}});
    gridVertices.push_back(
        {{0.0f, 2.5f, 0.0f}, {0.0f, 0.0f, 0.0f}, {green[0], green[1], green[2]}});

    m_gridMesh = std::make_unique<rendering::MeshBuffer>(device, physDevice, gridVertices);

    // 2. Initial multi-object scene setup: create Part_1
    m_objects.clear();
    SceneObject initialObj;
    initialObj.name = "Part_1";
    initialObj.primitiveType = PrimitiveType::Box;
    initialObj.isSelected = true;
    initialObj.isNegative = false;
    m_objects.push_back(std::move(initialObj));
    m_selectedIndex = 0;
    rebuildObjectGeometry(0);
    m_dirty = false;  // a fresh default scene has nothing to save
}

void CADApp::rebuildObjectGeometry(size_t index)
{
    if (index >= m_objects.size())
        return;
    m_dirty = true;

    auto device = m_vkContext->getDevice();
    auto physDevice = m_vkContext->getPhysicalDevice();

    vkDeviceWaitIdle(device);

    auto& obj = m_objects[index];
    geometry::Primitives::MeshData data;
    if (obj.params.csgMode == 0)
    {
        switch (obj.primitiveType)
        {
        case PrimitiveType::Box:
            data = geometry::Primitives::createBox(obj.params.width, obj.params.height,
                                                   obj.params.depth);
            obj.localManifold = manifold::Manifold::Cube(
                                    {obj.params.width, obj.params.height, obj.params.depth}, true)
                                    .Translate({0.0, obj.params.height * 0.5, 0.0});
            break;
        case PrimitiveType::Cylinder:
            data = geometry::Primitives::createCylinder(obj.params.radius, obj.params.height,
                                                        static_cast<uint32_t>(obj.params.segments));
            obj.localManifold =
                manifold::Manifold::Cylinder(obj.params.height, obj.params.radius,
                                             obj.params.radius, obj.params.segments, false)
                    .Rotate(-90.0, 0.0, 0.0);
            break;
        case PrimitiveType::Sphere:
            data = geometry::Primitives::createSphere(
                obj.params.radius, static_cast<uint32_t>(obj.params.segments * 3 / 4),
                static_cast<uint32_t>(obj.params.segments));
            obj.localManifold = manifold::Manifold::Sphere(obj.params.radius, obj.params.segments)
                                    .Translate({0.0, obj.params.radius, 0.0});
            break;
        case PrimitiveType::Extrude:
            data = geometry::Primitives::createExtrudedPolygon(
                obj.sketchPoints, obj.params.height, obj.params.bevelWidth,
                obj.params.bevelSegments, &obj.localManifold);
            if (obj.localManifold.IsEmpty() && obj.sketchPoints.size() >= 3)
            {
                manifold::SimplePolygon poly;
                poly.reserve(obj.sketchPoints.size());
                for (const auto& pt : obj.sketchPoints)
                {
                    poly.push_back({pt.x, -pt.z});
                }
                manifold::Polygons polys = {poly};
                obj.localManifold =
                    manifold::Manifold::Extrude(polys, obj.params.height).Rotate(-90.0, 0.0, 0.0);
            }
            break;
        case PrimitiveType::Revolve:
            if (obj.sketchPoints.size() < 3)
            {
                obj.sketchPoints = {{-0.4f, 0.0f, -0.6f},
                                    {0.4f, 0.0f, -0.6f},
                                    {0.4f, 0.0f, 0.6f},
                                    {-0.4f, 0.0f, 0.6f}};
            }
            data = geometry::Primitives::createRevolvedPolygon(
                obj.sketchPoints, obj.params.revolveAngle, obj.params.revolveSegments,
                obj.params.revolveOffset, &obj.localManifold);
            break;
        case PrimitiveType::ArchWall:
            data = geometry::Primitives::createArchWall(obj.params.wallLength,
                                                        obj.params.wallThickness,
                                                        obj.params.wallHeight, &obj.localManifold);
            break;
        case PrimitiveType::ArchDoor:
            data = geometry::Primitives::createArchWallWithDoor(
                obj.params.wallLength, obj.params.wallThickness, obj.params.wallHeight,
                obj.params.doorWidth, obj.params.doorHeight, obj.params.doorSwingAngle,
                &obj.localManifold);
            break;
        case PrimitiveType::ArchWindow:
            data = geometry::Primitives::createArchWallWithWindow(
                obj.params.wallLength, obj.params.wallThickness, obj.params.wallHeight,
                obj.params.windowWidth, obj.params.windowHeight, obj.params.windowSillHeight,
                &obj.localManifold);
            break;
        case PrimitiveType::ArchStair:
            data = geometry::Primitives::createArchStaircase(
                obj.params.stairSteps, obj.params.stairRise, obj.params.stairRun,
                obj.params.stairWidth, &obj.localManifold);
            break;
        case PrimitiveType::ArchRoof:
            data = geometry::Primitives::createArchRoof(
                obj.params.roofWidth, obj.params.roofLength, obj.params.roofRidgeHeight,
                obj.params.roofOverhang, &obj.localManifold);
            break;
        }
    }
    else if (obj.params.csgMode == 1)
    {
        data = geometry::Primitives::createCsgDifference(obj.params.width, obj.params.height,
                                                         obj.params.depth, obj.params.holeRadius,
                                                         obj.params.segments);
        manifold::Manifold box =
            manifold::Manifold::Cube({obj.params.width, obj.params.height, obj.params.depth}, true)
                .Translate({0.0, obj.params.height * 0.5, 0.0});
        manifold::Manifold hole =
            manifold::Manifold::Cylinder(obj.params.height * 1.5, obj.params.holeRadius,
                                         obj.params.holeRadius, obj.params.segments, true)
                .Rotate(-90.0, 0.0, 0.0)
                .Translate({0.0, obj.params.height * 0.5, 0.0});
        obj.localManifold = box - hole;
    }
    else if (obj.params.csgMode == 2)
    {
        data = geometry::Primitives::createCsgUnion(obj.params.width, obj.params.height,
                                                    obj.params.depth, obj.params.radius,
                                                    obj.params.segments);
        float baseH = obj.params.height * 0.4f;
        float bossH = obj.params.height * 0.8f;
        manifold::Manifold base =
            manifold::Manifold::Cube({obj.params.width, baseH, obj.params.depth}, true)
                .Translate({0.0, baseH * 0.5, 0.0});
        manifold::Manifold boss =
            manifold::Manifold::Cylinder(bossH, obj.params.radius, obj.params.radius,
                                         obj.params.segments, false)
                .Rotate(-90.0, 0.0, 0.0)
                .Translate({0.0, baseH * 0.5, 0.0});
        obj.localManifold = base + boss;
    }
    else if (obj.params.csgMode == 3)
    {
        data = geometry::Primitives::createCsgIntersection(obj.params.width, obj.params.height,
                                                           obj.params.depth, obj.params.radius,
                                                           obj.params.segments);
        manifold::Manifold box =
            manifold::Manifold::Cube({obj.params.width, obj.params.height, obj.params.depth}, true)
                .Translate({0.0, obj.params.height * 0.5, 0.0});
        manifold::Manifold sphere =
            manifold::Manifold::Sphere(obj.params.radius, obj.params.segments)
                .Translate({0.0, obj.params.height * 0.5, 0.0});
        obj.localManifold = box ^ sphere;
    }
    else if (obj.params.csgMode == 4)
    {
        data = geometry::Primitives::createHollowCylinder(obj.params.radius, obj.params.holeRadius,
                                                          obj.params.height, obj.params.segments);
        manifold::Manifold outer =
            manifold::Manifold::Cylinder(obj.params.height, obj.params.radius, obj.params.radius,
                                         obj.params.segments, false)
                .Rotate(-90.0, 0.0, 0.0);
        manifold::Manifold inner =
            manifold::Manifold::Cylinder(obj.params.height * 1.5, obj.params.holeRadius,
                                         obj.params.holeRadius, obj.params.segments, true)
                .Rotate(-90.0, 0.0, 0.0)
                .Translate({0.0, obj.params.height * 0.5, 0.0});
        obj.localManifold = outer - inner;
    }
    else if (obj.params.csgMode == -1)
    {
        if (obj.localManifold.NumVert() > 0)
        {
            data = geometry::Primitives::fromManifold(obj.localManifold);
        }
        else
        {
            data = {obj.cpuVertices, obj.cpuIndices};
        }
    }

    if (obj.isNegative)
    {
        for (auto& v : data.first)
        {
            v.color[0] = 0.95f;
            v.color[1] = 0.35f;
            v.color[2] = 0.30f;
        }
    }
    else
    {
        if (obj.materialPreset > 0)
        {
            SurfaceMaterial sm = getPresetMaterial(obj.materialPreset, obj.materialColor);
            for (auto& v : data.first)
            {
                v.color[0] = sm.color.x;
                v.color[1] = sm.color.y;
                v.color[2] = sm.color.z;
                v.pbr[0] = sm.metallic;
                v.pbr[1] = sm.roughness;
            }
        }

        for (size_t sid = 0; sid < obj.surfaceMaterials.size(); ++sid)
        {
            const auto& sm = obj.surfaceMaterials[sid];
            if (sm.preset > 0)
            {
                for (auto& v : data.first)
                {
                    if (static_cast<int>(std::round(v.pbr[2])) == static_cast<int>(sid))
                    {
                        v.color[0] = sm.color.x;
                        v.color[1] = sm.color.y;
                        v.color[2] = sm.color.z;
                        v.pbr[0] = sm.metallic;
                        v.pbr[1] = sm.roughness;
                    }
                }
            }
        }
    }

    obj.cpuVertices = data.first;
    obj.cpuIndices = data.second;
    obj.ensureSurfaceMaterials();
    obj.updateAABB();

    auto wireLines = geometry::Primitives::createWireframeLines(data.first, data.second);

    obj.solidMesh =
        std::make_unique<rendering::MeshBuffer>(device, physDevice, data.first, data.second);
    obj.wireframeMesh = std::make_unique<rendering::MeshBuffer>(device, physDevice, wireLines);

    auto selectedWireLines = wireLines;
    for (auto& v : selectedWireLines)
    {
        v.color[0] = 1.0f;
        v.color[1] = 0.78f;
        v.color[2] = 0.10f;
    }
    obj.selectedWireframeMesh =
        std::make_unique<rendering::MeshBuffer>(device, physDevice, selectedWireLines);
}

void CADApp::applySurfaceMaterial(SceneObject& obj, int targetSurfaceId, const SurfaceMaterial& mat)
{
    m_dirty = true;
    obj.ensureSurfaceMaterials();

    if (targetSurfaceId < 0)
    {
        obj.materialPreset = mat.preset;
        obj.materialColor = mat.color;
        obj.metallic = mat.metallic;
        obj.roughness = mat.roughness;

        for (auto& sm : obj.surfaceMaterials)
        {
            sm = mat;
        }

        for (auto& v : obj.cpuVertices)
        {
            if (mat.preset != 0)
            {
                v.color[0] = mat.color.x;
                v.color[1] = mat.color.y;
                v.color[2] = mat.color.z;
            }
            v.pbr[0] = mat.metallic;
            v.pbr[1] = mat.roughness;
        }
    }
    else
    {
        if (targetSurfaceId < static_cast<int>(obj.surfaceMaterials.size()))
        {
            obj.surfaceMaterials[targetSurfaceId] = mat;
        }

        for (auto& v : obj.cpuVertices)
        {
            int sid = static_cast<int>(std::round(v.pbr[2]));
            if (sid == targetSurfaceId)
            {
                if (mat.preset != 0)
                {
                    v.color[0] = mat.color.x;
                    v.color[1] = mat.color.y;
                    v.color[2] = mat.color.z;
                }
                v.pbr[0] = mat.metallic;
                v.pbr[1] = mat.roughness;
            }
        }
    }

    if (m_vkContext && !obj.cpuVertices.empty())
    {
        auto device = m_vkContext->getDevice();
        auto physDevice = m_vkContext->getPhysicalDevice();
        vkDeviceWaitIdle(device);
        obj.solidMesh = std::make_unique<rendering::MeshBuffer>(device, physDevice, obj.cpuVertices,
                                                                obj.cpuIndices);
    }
}

void CADApp::rebuildGeometry()
{
    for (size_t i = 0; i < m_objects.size(); ++i)
    {
        rebuildObjectGeometry(i);
    }
}

void CADApp::rebuildSketchMesh()
{
    m_dirty = true;  // every sketch point add/undo/clear lands here
    if (m_sketchPoints.empty())
    {
        m_sketchLineMesh.reset();
        return;
    }

    auto device = m_vkContext->getDevice();
    auto physDevice = m_vkContext->getPhysicalDevice();
    vkDeviceWaitIdle(device);

    std::vector<rendering::Vertex> lineVerts;
    size_t n = m_sketchPoints.size();

    // 1. Draw small cross marker at each sketch vertex
    const float crossColor[3] = {1.0f, 1.0f, 1.0f};
    const float r = 0.04f;
    for (const auto& pt : m_sketchPoints)
    {
        lineVerts.push_back({{pt.x - r, 0.006f, pt.z},
                             {0.0f, 0.0f, 0.0f},
                             {crossColor[0], crossColor[1], crossColor[2]}});
        lineVerts.push_back({{pt.x + r, 0.006f, pt.z},
                             {0.0f, 0.0f, 0.0f},
                             {crossColor[0], crossColor[1], crossColor[2]}});
        lineVerts.push_back({{pt.x, 0.006f, pt.z - r},
                             {0.0f, 0.0f, 0.0f},
                             {crossColor[0], crossColor[1], crossColor[2]}});
        lineVerts.push_back({{pt.x, 0.006f, pt.z + r},
                             {0.0f, 0.0f, 0.0f},
                             {crossColor[0], crossColor[1], crossColor[2]}});
    }

    // 2. Line segments connecting consecutive points (spline interpolated for SmoothCurve)
    std::vector<utils::math::Vec3f> renderPts;
    if (m_sketchTool == SketchTool::SmoothCurve && n >= 3)
    {
        renderPts = geometry::Primitives::evaluateClosedCatmullRom(m_sketchPoints, 8);
    }
    else
    {
        renderPts = m_sketchPoints;
    }

    size_t rn = renderPts.size();
    const float cyan[3] = {0.0f, 0.95f, 1.0f};
    for (size_t i = 0; i + 1 < rn; ++i)
    {
        lineVerts.push_back({{renderPts[i].x, 0.006f, renderPts[i].z},
                             {0.0f, 0.0f, 0.0f},
                             {cyan[0], cyan[1], cyan[2]}});
        lineVerts.push_back({{renderPts[i + 1].x, 0.006f, renderPts[i + 1].z},
                             {0.0f, 0.0f, 0.0f},
                             {cyan[0], cyan[1], cyan[2]}});
    }

    // 3. Closing segment in Yellow/Green if >= 3 points
    if (rn >= 3)
    {
        const float yellowGreen[3] = {1.0f, 0.90f, 0.20f};
        lineVerts.push_back({{renderPts[rn - 1].x, 0.006f, renderPts[rn - 1].z},
                             {0.0f, 0.0f, 0.0f},
                             {yellowGreen[0], yellowGreen[1], yellowGreen[2]}});
        lineVerts.push_back({{renderPts[0].x, 0.006f, renderPts[0].z},
                             {0.0f, 0.0f, 0.0f},
                             {yellowGreen[0], yellowGreen[1], yellowGreen[2]}});
    }

    m_sketchLineMesh = std::make_unique<rendering::MeshBuffer>(device, physDevice, lineVerts);
}

void CADApp::undoSketchPoint()
{
    if (!m_sketchPoints.empty())
    {
        m_sketchPoints.pop_back();
        rebuildSketchMesh();
    }
}

void CADApp::clearSketch()
{
    m_sketchPoints.clear();
    m_sketchLineMesh.reset();
}

void CADApp::extrudeSketchToPart()
{
    if (m_sketchPoints.size() < 3 || !m_vkContext)
        return;

    pushUndoState();

    SceneObject newObj;
    newObj.name = "Extrude_" + std::to_string(m_objects.size() + 1);
    newObj.primitiveType = PrimitiveType::Extrude;
    newObj.params.height = m_extrudeHeight;
    newObj.params.bevelWidth = m_bevelWidth;
    newObj.params.bevelSegments = m_bevelSegments;

    if (m_sketchTool == SketchTool::SmoothCurve && m_sketchPoints.size() >= 3)
    {
        newObj.sketchPoints = geometry::Primitives::evaluateClosedCatmullRom(m_sketchPoints, 8);
    }
    else
    {
        newObj.sketchPoints = m_sketchPoints;
    }

    newObj.position = {0.0f, 0.0f, 0.0f};
    newObj.rotationDeg = {0.0f, 0.0f, 0.0f};
    newObj.isSelected = true;
    newObj.isNegative = false;

    m_objects.push_back(std::move(newObj));
    m_selectedIndex = static_cast<int>(m_objects.size() - 1);
    rebuildObjectGeometry(static_cast<size_t>(m_selectedIndex));

    m_sketchPoints.clear();
    m_sketchLineMesh.reset();
    m_sketchMode = false;

    LOGI("Extruded sketch profile to 3D Part: %s (height=%.2f, bevelWidth=%.2f, bevelSteps=%d)",
         m_objects[m_selectedIndex].name.c_str(), m_extrudeHeight, m_bevelWidth, m_bevelSegments);
}

void CADApp::revolveSketchToPart()
{
    if (m_sketchPoints.size() < 3 || !m_vkContext)
        return;

    pushUndoState();

    SceneObject newObj;
    newObj.name = "Revolve_" + std::to_string(m_objects.size() + 1);
    newObj.primitiveType = PrimitiveType::Revolve;
    newObj.params.revolveAngle = m_revolveAngle;
    newObj.params.revolveSegments = m_revolveSegments;
    newObj.params.revolveOffset = m_revolveOffset;

    if (m_sketchTool == SketchTool::SmoothCurve && m_sketchPoints.size() >= 3)
    {
        newObj.sketchPoints = geometry::Primitives::evaluateClosedCatmullRom(m_sketchPoints, 8);
    }
    else
    {
        newObj.sketchPoints = m_sketchPoints;
    }

    newObj.position = {0.0f, 0.0f, 0.0f};
    newObj.rotationDeg = {0.0f, 0.0f, 0.0f};
    newObj.isSelected = true;
    newObj.isNegative = false;

    m_objects.push_back(std::move(newObj));
    m_selectedIndex = static_cast<int>(m_objects.size() - 1);
    rebuildObjectGeometry(static_cast<size_t>(m_selectedIndex));

    m_sketchPoints.clear();
    m_sketchLineMesh.reset();
    m_sketchMode = false;

    LOGI("Revolved sketch profile to 3D Part: %s (angle=%.1f deg, segs=%d, offset=%.2f)",
         m_objects[m_selectedIndex].name.c_str(), m_revolveAngle, m_revolveSegments,
         m_revolveOffset);
}

void CADApp::setPrimitive(PrimitiveType type)
{
    if (m_selectedIndex >= 0 && m_selectedIndex < static_cast<int>(m_objects.size()))
    {
        pushUndoState();
        m_objects[m_selectedIndex].params.csgMode = 0;
        m_objects[m_selectedIndex].primitiveType = type;
        rebuildObjectGeometry(static_cast<size_t>(m_selectedIndex));
    }
}

void CADApp::applyCsgSubtract()
{
    if (m_objects.empty())
    {
        m_csgStatus = "Subtract: Scene is empty";
        return;
    }

    // 1. Identify selected +ve solids
    std::vector<size_t> posIndices;
    for (size_t i = 0; i < m_objects.size(); ++i)
    {
        if (!m_objects[i].isNegative &&
            (m_objects[i].isSelected || static_cast<int>(i) == m_selectedIndex))
        {
            posIndices.push_back(i);
        }
    }
    if (posIndices.empty())
    {
        for (size_t i = 0; i < m_objects.size(); ++i)
        {
            if (!m_objects[i].isNegative)
            {
                posIndices.push_back(i);
                break;
            }
        }
    }

    // 2. Identify cutter -ve objects
    std::vector<size_t> negIndices;
    for (size_t i = 0; i < m_objects.size(); ++i)
    {
        if (m_objects[i].isNegative && m_objects[i].isSelected)
        {
            negIndices.push_back(i);
        }
    }
    // If no -ve cutter was explicitly checked, treat ALL -ve objects in the scene as cutters
    if (negIndices.empty())
    {
        for (size_t i = 0; i < m_objects.size(); ++i)
        {
            if (m_objects[i].isNegative)
            {
                negIndices.push_back(i);
            }
        }
    }

    if (posIndices.empty())
    {
        m_csgStatus = "Subtract: No +ve solid selected";
        return;
    }
    if (negIndices.empty())
    {
        m_csgStatus = "Subtract: No -ve cutter objects in scene";
        return;
    }

    pushUndoState();

    // 3. Union all participating cutters in world space
    manifold::Manifold combinedCutters;
    for (size_t idx : negIndices)
    {
        manifold::Manifold cutterM = m_objects[idx].getWorldManifold();
        if (combinedCutters.IsEmpty())
        {
            combinedCutters = cutterM;
        }
        else
        {
            combinedCutters += cutterM;
        }
    }

    if (combinedCutters.IsEmpty() || combinedCutters.NumVert() == 0)
    {
        m_csgStatus = "Subtract: Cutters produced empty manifold";
        return;
    }

    auto device = m_vkContext->getDevice();
    auto physDevice = m_vkContext->getPhysicalDevice();
    vkDeviceWaitIdle(device);

    // 4. Subtract combinedCutters from each participating +ve solid
    size_t cutCount = 0;
    for (size_t idx : posIndices)
    {
        auto& posObj = m_objects[idx];
        manifold::Manifold worldM = posObj.getWorldManifold();
        manifold::Manifold cutResult = worldM - combinedCutters;

        if (cutResult.Status() == manifold::Manifold::Error::NoError && !cutResult.IsEmpty())
        {
            posObj.localManifold = cutResult;
            posObj.params.csgMode = -1;  // Baked CSG solid
            posObj.position = {0.0f, 0.0f, 0.0f};
            posObj.rotationDeg = {0.0f, 0.0f, 0.0f};
            posObj.scale = {1.0f, 1.0f, 1.0f};

            auto meshData = geometry::Primitives::fromManifold(cutResult);
            posObj.cpuVertices = std::move(meshData.first);
            posObj.cpuIndices = std::move(meshData.second);
            posObj.ensureSurfaceMaterials();
            posObj.updateAABB();

            auto wireLines =
                geometry::Primitives::createWireframeLines(posObj.cpuVertices, posObj.cpuIndices);
            posObj.solidMesh = std::make_unique<rendering::MeshBuffer>(
                device, physDevice, posObj.cpuVertices, posObj.cpuIndices);
            posObj.wireframeMesh =
                std::make_unique<rendering::MeshBuffer>(device, physDevice, wireLines);

            auto selectedWireLines = wireLines;
            for (auto& v : selectedWireLines)
            {
                v.color[0] = 1.0f;
                v.color[1] = 0.78f;
                v.color[2] = 0.10f;
            }
            posObj.selectedWireframeMesh =
                std::make_unique<rendering::MeshBuffer>(device, physDevice, selectedWireLines);

            cutCount++;
        }
    }

    // 5. Remove consumed cutter objects (descending order to preserve indices)
    std::sort(negIndices.rbegin(), negIndices.rend());
    for (size_t idx : negIndices)
    {
        if (idx < m_objects.size())
        {
            m_objects.erase(m_objects.begin() + idx);
        }
    }

    if (m_objects.empty())
    {
        m_selectedIndex = -1;
    }
    else if (m_selectedIndex >= static_cast<int>(m_objects.size()))
    {
        m_selectedIndex = static_cast<int>(m_objects.size() - 1);
    }

    char buf[128];
    snprintf(buf, sizeof(buf), "Subtracted %zu cutter(s) from %zu solid(s)", negIndices.size(),
             cutCount);
    m_csgStatus = buf;
    LOGI("%s", m_csgStatus.c_str());
}

void CADApp::applyUnionOrGroup()
{
    // Collect selected +ve objects
    std::vector<size_t> posIndices;
    for (size_t i = 0; i < m_objects.size(); ++i)
    {
        if (!m_objects[i].isNegative &&
            (m_objects[i].isSelected || static_cast<int>(i) == m_selectedIndex))
        {
            posIndices.push_back(i);
        }
    }

    if (posIndices.size() < 2)
    {
        m_csgStatus = "Union/Group requires at least 2 selected +ve objects";
        return;
    }

    pushUndoState();

    // Check if any pair of selected objects touch or intersect
    bool anyTouching = false;
    for (size_t a = 0; a < posIndices.size() && !anyTouching; ++a)
    {
        for (size_t b = a + 1; b < posIndices.size(); ++b)
        {
            const auto& objA = m_objects[posIndices[a]];
            const auto& objB = m_objects[posIndices[b]];

            auto modelA = objA.getModelMatrix();
            auto modelB = objB.getModelMatrix();

            auto getMinMax = [](const SceneObject& obj, const utils::math::Mat4f& model,
                                utils::math::Vec3f& outMin, utils::math::Vec3f& outMax)
            {
                outMin = {1e30f, 1e30f, 1e30f};
                outMax = {-1e30f, -1e30f, -1e30f};
                const float corners[8][3] = {{obj.aabbMin.x, obj.aabbMin.y, obj.aabbMin.z},
                                             {obj.aabbMax.x, obj.aabbMin.y, obj.aabbMin.z},
                                             {obj.aabbMin.x, obj.aabbMax.y, obj.aabbMin.z},
                                             {obj.aabbMax.x, obj.aabbMax.y, obj.aabbMin.z},
                                             {obj.aabbMin.x, obj.aabbMin.y, obj.aabbMax.z},
                                             {obj.aabbMax.x, obj.aabbMin.y, obj.aabbMax.z},
                                             {obj.aabbMin.x, obj.aabbMax.y, obj.aabbMax.z},
                                             {obj.aabbMax.x, obj.aabbMax.y, obj.aabbMax.z}};
                for (int c = 0; c < 8; ++c)
                {
                    auto w =
                        model * utils::math::Vec3f(corners[c][0], corners[c][1], corners[c][2]);
                    outMin.x = std::min(outMin.x, w.x);
                    outMin.y = std::min(outMin.y, w.y);
                    outMin.z = std::min(outMin.z, w.z);
                    outMax.x = std::max(outMax.x, w.x);
                    outMax.y = std::max(outMax.y, w.y);
                    outMax.z = std::max(outMax.z, w.z);
                }
            };

            utils::math::Vec3f minA, maxA, minB, maxB;
            getMinMax(objA, modelA, minA, maxA);
            getMinMax(objB, modelB, minB, maxB);

            constexpr float eps = 0.02f;
            bool aabbOverlap = (minA.x - eps <= maxB.x && maxA.x + eps >= minB.x) &&
                               (minA.y - eps <= maxB.y && maxA.y + eps >= minB.y) &&
                               (minA.z - eps <= maxB.z && maxA.z + eps >= minB.z);

            if (aabbOverlap)
            {
                manifold::Manifold mA = objA.getWorldManifold();
                manifold::Manifold mB = objB.getWorldManifold();
                manifold::Manifold isect = mA ^ mB;
                if (!isect.IsEmpty() && isect.NumVert() > 0)
                {
                    anyTouching = true;
                    break;
                }
            }
        }
    }

    auto device = m_vkContext->getDevice();
    auto physDevice = m_vkContext->getPhysicalDevice();
    vkDeviceWaitIdle(device);

    SceneObject newObj;
    newObj.position = {0.0f, 0.0f, 0.0f};
    newObj.rotationDeg = {0.0f, 0.0f, 0.0f};
    newObj.scale = {1.0f, 1.0f, 1.0f};
    newObj.isSelected = true;
    newObj.isNegative = false;
    newObj.params.csgMode = -1;

    size_t count = posIndices.size();

    if (anyTouching)
    {
        // 1. Boolean Union
        newObj.name = "Union_Part_" + std::to_string(m_objects.size() + 1);
        manifold::Manifold combined;
        for (size_t idx : posIndices)
        {
            manifold::Manifold wm = m_objects[idx].getWorldManifold();
            if (combined.IsEmpty())
                combined = wm;
            else
                combined += wm;
        }
        newObj.localManifold = combined;

        auto meshData = geometry::Primitives::fromManifold(combined);
        newObj.cpuVertices = std::move(meshData.first);
        newObj.cpuIndices = std::move(meshData.second);
        newObj.ensureSurfaceMaterials();
        newObj.updateAABB();

        auto wireLines =
            geometry::Primitives::createWireframeLines(newObj.cpuVertices, newObj.cpuIndices);
        newObj.solidMesh = std::make_unique<rendering::MeshBuffer>(
            device, physDevice, newObj.cpuVertices, newObj.cpuIndices);
        newObj.wireframeMesh =
            std::make_unique<rendering::MeshBuffer>(device, physDevice, wireLines);

        auto selectedWireLines = wireLines;
        for (auto& v : selectedWireLines)
        {
            v.color[0] = 1.0f;
            v.color[1] = 0.78f;
            v.color[2] = 0.10f;
        }
        newObj.selectedWireframeMesh =
            std::make_unique<rendering::MeshBuffer>(device, physDevice, selectedWireLines);

        char buf[128];
        snprintf(buf, sizeof(buf), "Boolean Union: fused %zu touching parts", count);
        m_csgStatus = buf;
    }
    else
    {
        // 2. Disjoint Grouping
        newObj.name = "Group_Part_" + std::to_string(m_objects.size() + 1);
        manifold::Manifold combined;
        for (size_t idx : posIndices)
        {
            manifold::Manifold wm = m_objects[idx].getWorldManifold();
            if (combined.IsEmpty())
                combined = wm;
            else
                combined += wm;
        }
        newObj.localManifold = combined;

        for (size_t idx : posIndices)
        {
            const auto& src = m_objects[idx];
            auto model = src.getModelMatrix();
            auto normalMat = model.inverted().transposed();
            uint32_t baseIdx = static_cast<uint32_t>(newObj.cpuVertices.size());

            for (const auto& v : src.cpuVertices)
            {
                auto wPos = model * utils::math::Vec3f(v.position[0], v.position[1], v.position[2]);
                auto wNorm = normalMat
                                 .transformDirection(
                                     utils::math::Vec3f(v.normal[0], v.normal[1], v.normal[2]))
                                 .normalized();
                newObj.cpuVertices.push_back({{wPos.x, wPos.y, wPos.z},
                                              {wNorm.x, wNorm.y, wNorm.z},
                                              {v.color[0], v.color[1], v.color[2]}});
            }
            for (uint32_t iv : src.cpuIndices)
            {
                newObj.cpuIndices.push_back(baseIdx + iv);
            }
        }
        newObj.updateAABB();

        newObj.solidMesh = std::make_unique<rendering::MeshBuffer>(
            device, physDevice, newObj.cpuVertices, newObj.cpuIndices);
        auto wireLines =
            geometry::Primitives::createWireframeLines(newObj.cpuVertices, newObj.cpuIndices);
        newObj.wireframeMesh =
            std::make_unique<rendering::MeshBuffer>(device, physDevice, wireLines);

        auto selectedWireLines = wireLines;
        for (auto& v : selectedWireLines)
        {
            v.color[0] = 1.0f;
            v.color[1] = 0.78f;
            v.color[2] = 0.10f;
        }
        newObj.selectedWireframeMesh =
            std::make_unique<rendering::MeshBuffer>(device, physDevice, selectedWireLines);

        char buf[128];
        snprintf(buf, sizeof(buf), "Parts do not touch — grouped %zu parts together", count);
        m_csgStatus = buf;
    }

    // Remove the grouped objects (in reverse order)
    std::sort(posIndices.rbegin(), posIndices.rend());
    for (size_t idx : posIndices)
    {
        if (idx < m_objects.size())
        {
            m_objects.erase(m_objects.begin() + idx);
        }
    }

    m_objects.push_back(std::move(newObj));
    m_selectedIndex = static_cast<int>(m_objects.size() - 1);
    LOGI("%s", m_csgStatus.c_str());
}

bool CADApp::exportSTL()
{
    if (m_objects.empty())
    {
        m_exportStatus = "Export error: No geometry";
        return false;
    }

    std::vector<Vertex> combinedVertices;
    std::vector<uint32_t> combinedIndices;

    for (const auto& obj : m_objects)
    {
        if (obj.cpuVertices.empty() || obj.cpuIndices.size() < 3)
            continue;

        uint32_t baseIndex = static_cast<uint32_t>(combinedVertices.size());
        auto model = obj.getModelMatrix();
        auto normalMatrix = model.inverted().transposed();

        for (const auto& v : obj.cpuVertices)
        {
            Vertex tv = v;
            utils::math::Vec3f pos{v.position[0], v.position[1], v.position[2]};
            auto tPos = model * pos;
            tv.position[0] = tPos.x;
            tv.position[1] = tPos.y;
            tv.position[2] = tPos.z;

            utils::math::Vec3f norm{v.normal[0], v.normal[1], v.normal[2]};
            auto tNorm = normalMatrix.transformDirection(norm).normalized();
            tv.normal[0] = tNorm.x;
            tv.normal[1] = tNorm.y;
            tv.normal[2] = tNorm.z;

            combinedVertices.push_back(tv);
        }

        for (uint32_t idx : obj.cpuIndices)
        {
            combinedIndices.push_back(baseIndex + idx);
        }
    }

    if (combinedVertices.empty() || combinedIndices.size() < 3)
    {
        m_exportStatus = "Export error: Empty assembly";
        return false;
    }

    uint32_t triCount = static_cast<uint32_t>(combinedIndices.size() / 3);
    const std::string downloadPath = std::string("/sdcard/Download/") + m_customFileName + ".stl";
    const std::string internalPath =
        std::string("/data/data/com.mobilecad/files/") + m_customFileName + ".stl";

    std::remove(downloadPath.c_str());
    bool ok = io::MeshExporter::exportBinarySTL(downloadPath, combinedVertices, combinedIndices);
    if (ok)
    {
        char buf[256];
        snprintf(buf, sizeof(buf), "Exported %u tris (%zu parts) -> %s", triCount, m_objects.size(),
                 downloadPath.c_str());
        m_exportStatus = buf;
        LOGI("%s", buf);
        return true;
    }

    LOGI("Primary export to %s failed, falling back to internal storage: %s", downloadPath.c_str(),
         internalPath.c_str());

    std::remove(internalPath.c_str());
    ok = io::MeshExporter::exportBinarySTL(internalPath, combinedVertices, combinedIndices);
    if (ok)
    {
        char buf[256];
        snprintf(buf, sizeof(buf), "Exported %u tris (%zu parts) -> %s", triCount, m_objects.size(),
                 internalPath.c_str());
        m_exportStatus = buf;
        LOGI("%s", buf);
        return true;
    }

    m_exportStatus = "Export failed (check permissions)";
    LOGE("Failed to export STL to both %s and %s", downloadPath.c_str(), internalPath.c_str());
    return false;
}

bool CADApp::exportOBJ()
{
    if (m_objects.empty())
    {
        m_exportStatus = "Export error: No objects in scene";
        return false;
    }

    std::vector<io::MeshExporter::OBJMeshPart> parts;
    parts.reserve(m_objects.size());

    for (size_t i = 0; i < m_objects.size(); ++i)
    {
        const auto& obj = m_objects[i];
        if (obj.cpuVertices.empty() || obj.cpuIndices.size() < 3)
            continue;

        io::MeshExporter::OBJMeshPart part;
        part.name = obj.name.empty() ? ("Part_" + std::to_string(i + 1)) : obj.name;
        part.indices = obj.cpuIndices;
        part.vertices.reserve(obj.cpuVertices.size());

        auto model = obj.getModelMatrix();
        auto normalMatrix = model.inverted().transposed();

        for (const auto& v : obj.cpuVertices)
        {
            Vertex tv = v;
            utils::math::Vec3f pos{v.position[0], v.position[1], v.position[2]};
            auto tPos = model * pos;
            tv.position[0] = tPos.x;
            tv.position[1] = tPos.y;
            tv.position[2] = tPos.z;

            utils::math::Vec3f norm{v.normal[0], v.normal[1], v.normal[2]};
            auto tNorm = normalMatrix.transformDirection(norm).normalized();
            tv.normal[0] = tNorm.x;
            tv.normal[1] = tNorm.y;
            tv.normal[2] = tNorm.z;

            part.vertices.push_back(tv);
        }

        parts.push_back(std::move(part));
    }

    if (parts.empty())
    {
        m_exportStatus = "Export error: Empty assembly";
        return false;
    }

    const std::string downloadPath = std::string("/sdcard/Download/") + m_customFileName + ".obj";
    const std::string internalPath =
        std::string("/data/data/com.mobilecad/files/") + m_customFileName + ".obj";

    std::remove(downloadPath.c_str());
    bool ok = io::MeshExporter::exportWavefrontOBJ(downloadPath, parts);
    if (ok)
    {
        char buf[256];
        snprintf(buf, sizeof(buf), "Exported %zu OBJ parts -> %s", parts.size(),
                 downloadPath.c_str());
        m_exportStatus = buf;
        LOGI("%s", buf);
        return true;
    }

    LOGI("Primary OBJ export to %s failed, falling back to internal storage: %s",
         downloadPath.c_str(), internalPath.c_str());

    std::remove(internalPath.c_str());
    ok = io::MeshExporter::exportWavefrontOBJ(internalPath, parts);
    if (ok)
    {
        char buf[256];
        snprintf(buf, sizeof(buf), "Exported %zu OBJ parts -> %s", parts.size(),
                 internalPath.c_str());
        m_exportStatus = buf;
        LOGI("%s", buf);
        return true;
    }

    m_exportStatus = "OBJ export failed (check permissions)";
    LOGE("Failed to export OBJ to both %s and %s", downloadPath.c_str(), internalPath.c_str());
    return false;
}

bool CADApp::exportSTEP()
{
    if (m_objects.empty())
    {
        m_exportStatus = "Export error: No objects in scene";
        return false;
    }

    const std::string downloadPath = std::string("/sdcard/Download/") + m_customFileName + ".step";
    const std::string internalPath =
        std::string("/data/data/com.mobilecad/files/") + m_customFileName + ".step";

    std::remove(downloadPath.c_str());
    bool ok = io::StepExporter::exportSTEP(downloadPath, m_objects, m_customFileName);
    if (ok)
    {
        char buf[256];
        snprintf(buf, sizeof(buf), "Exported ISO STEP -> %s", downloadPath.c_str());
        m_exportStatus = buf;
        LOGI("%s", buf);
        return true;
    }

    LOGI("Primary STEP export to %s failed, falling back to internal storage: %s",
         downloadPath.c_str(), internalPath.c_str());

    std::remove(internalPath.c_str());
    ok = io::StepExporter::exportSTEP(internalPath, m_objects, m_customFileName);
    if (ok)
    {
        char buf[256];
        snprintf(buf, sizeof(buf), "Exported ISO STEP -> %s", internalPath.c_str());
        m_exportStatus = buf;
        LOGI("%s", buf);
        return true;
    }

    m_exportStatus = "STEP export failed (check permissions)";
    LOGE("Failed to export STEP to both %s and %s", downloadPath.c_str(), internalPath.c_str());
    return false;
}

bool CADApp::exportDXF()
{
    if (m_objects.empty())
    {
        m_exportStatus = "Export error: No objects in scene";
        return false;
    }

    const std::string downloadPath = std::string("/sdcard/Download/") + m_customFileName + ".dxf";
    const std::string internalPath =
        std::string("/data/data/com.mobilecad/files/") + m_customFileName + ".dxf";

    std::remove(downloadPath.c_str());
    bool ok = io::ArchFormat::exportDXF(downloadPath, m_objects, m_customFileName);
    if (ok)
    {
        char buf[256];
        snprintf(buf, sizeof(buf), "Exported AutoCAD DXF -> %s", downloadPath.c_str());
        m_exportStatus = buf;
        LOGI("%s", buf);
        return true;
    }

    LOGI("Primary DXF export to %s failed, falling back to internal storage: %s",
         downloadPath.c_str(), internalPath.c_str());

    std::remove(internalPath.c_str());
    ok = io::ArchFormat::exportDXF(internalPath, m_objects, m_customFileName);
    if (ok)
    {
        char buf[256];
        snprintf(buf, sizeof(buf), "Exported AutoCAD DXF -> %s", internalPath.c_str());
        m_exportStatus = buf;
        LOGI("%s", buf);
        return true;
    }

    m_exportStatus = "DXF export failed (check permissions)";
    LOGE("Failed to export DXF to both %s and %s", downloadPath.c_str(), internalPath.c_str());
    return false;
}

bool CADApp::saveWorkspace()
{
    if (m_objects.empty())
    {
        m_projectStatus = "Save error: Scene is empty";
        return false;
    }

    const std::string downloadPath = std::string("/sdcard/Download/") + m_customFileName + ".mcad";
    const std::string internalPath =
        std::string("/data/data/com.mobilecad/files/") + m_customFileName + ".mcad";

    std::remove(downloadPath.c_str());
    bool ok = io::SceneSerializer::saveWorkspace(downloadPath, m_objects);
    if (ok)
    {
        char buf[256];
        snprintf(buf, sizeof(buf), "Saved %zu parts -> %s", m_objects.size(), downloadPath.c_str());
        m_projectStatus = buf;
        LOGI("%s", buf);
        m_dirty = false;
        return true;
    }

    LOGI("Primary save to %s failed, falling back to internal storage: %s", downloadPath.c_str(),
         internalPath.c_str());

    std::remove(internalPath.c_str());
    ok = io::SceneSerializer::saveWorkspace(internalPath, m_objects);
    if (ok)
    {
        char buf[256];
        snprintf(buf, sizeof(buf), "Saved %zu parts -> %s", m_objects.size(), internalPath.c_str());
        m_projectStatus = buf;
        LOGI("%s", buf);
        m_dirty = false;
        return true;
    }

    m_projectStatus = "Save failed (check permissions)";
    LOGE("Failed to save workspace to both %s and %s", downloadPath.c_str(), internalPath.c_str());
    return false;
}

bool CADApp::loadWorkspaceFile(const std::string& filepath)
{
    if (!m_vkContext)
        return false;

    if (!std::filesystem::exists(filepath))
    {
        m_projectStatus = "Load failed: File not found";
        return false;
    }

    std::vector<SceneObject> loadedObjects;
    bool ok = io::SceneSerializer::loadWorkspace(filepath, loadedObjects);
    if (!ok)
    {
        m_projectStatus = "Load failed: Cannot parse .mcad file";
        return false;
    }

    auto device = m_vkContext->getDevice();
    vkDeviceWaitIdle(device);

    m_objects = std::move(loadedObjects);
    m_selectedIndex = m_objects.empty() ? -1 : 0;

    for (size_t i = 0; i < m_objects.size(); ++i)
    {
        rebuildObjectGeometry(i);

        // rebuildObjectGeometry() keeps the loaded surfaceMaterials and re-applies those with a
        // preset > 0; preset 0 entries (default colour, custom metallic/roughness) need the
        // applySurfaceMaterial() path.
        auto& obj = m_objects[i];
        obj.ensureSurfaceMaterials();
        for (size_t sid = 0; sid < obj.surfaceMaterials.size(); ++sid)
        {
            if (obj.surfaceMaterials[sid].preset == 0)
            {
                SurfaceMaterial sm = obj.surfaceMaterials[sid];
                applySurfaceMaterial(obj, static_cast<int>(sid), sm);
            }
        }
    }

    std::string stem = std::filesystem::path(filepath).stem().string();
    if (!stem.empty())
    {
        setCustomFileName(stem.c_str());
    }

    char buf[256];
    snprintf(buf, sizeof(buf), "Loaded %zu parts <- %s", m_objects.size(), filepath.c_str());
    m_projectStatus = buf;
    LOGI("%s", buf);
    m_dirty = false;
    return true;
}

bool CADApp::loadWorkspace()
{
    const std::string downloadPath = std::string("/sdcard/Download/") + m_customFileName + ".mcad";
    const std::string internalPath =
        std::string("/data/data/com.mobilecad/files/") + m_customFileName + ".mcad";

    if (loadWorkspaceFile(downloadPath))
        return true;

    LOGI("Primary load from %s failed, attempting fallback: %s", downloadPath.c_str(),
         internalPath.c_str());
    return loadWorkspaceFile(internalPath);
}

bool CADApp::saveMCADX()
{
    if (m_objects.empty())
    {
        m_projectStatus = "Save error: Scene is empty";
        return false;
    }

    const std::string downloadPath = std::string("/sdcard/Download/") + m_customFileName + ".mcadx";
    const std::string internalPath =
        std::string("/data/data/com.mobilecad/files/") + m_customFileName + ".mcadx";

    std::remove(downloadPath.c_str());
    bool ok = io::ArchFormat::saveMCADX(downloadPath, m_objects, m_customFileName, "MobileCAD User",
                                        m_camera);
    if (ok)
    {
        char buf[256];
        snprintf(buf, sizeof(buf), "Saved %zu BIM parts -> %s", m_objects.size(),
                 downloadPath.c_str());
        m_projectStatus = buf;
        LOGI("%s", buf);
        m_dirty = false;
        return true;
    }

    LOGI("Primary save to %s failed, falling back to internal storage: %s", downloadPath.c_str(),
         internalPath.c_str());

    std::remove(internalPath.c_str());
    ok = io::ArchFormat::saveMCADX(internalPath, m_objects, m_customFileName, "MobileCAD User",
                                   m_camera);
    if (ok)
    {
        char buf[256];
        snprintf(buf, sizeof(buf), "Saved %zu BIM parts -> %s", m_objects.size(),
                 internalPath.c_str());
        m_projectStatus = buf;
        LOGI("%s", buf);
        m_dirty = false;
        return true;
    }

    m_projectStatus = "MCADX Save failed (check permissions)";
    LOGE("Failed to save .mcadx to both %s and %s", downloadPath.c_str(), internalPath.c_str());
    return false;
}

bool CADApp::loadMCADXFile(const std::string& filepath)
{
    if (!m_vkContext)
        return false;

    if (!std::filesystem::exists(filepath))
    {
        m_projectStatus = "Load failed: File not found";
        return false;
    }

    std::vector<SceneObject> loadedObjects;
    std::string projName;
    bool ok = io::ArchFormat::loadMCADX(filepath, loadedObjects, m_camera, &projName);
    if (!ok)
    {
        m_projectStatus = "Load failed: Invalid .mcadx container";
        return false;
    }

    if (!projName.empty())
    {
        setCustomFileName(projName.c_str());
    }
    else
    {
        std::string stem = std::filesystem::path(filepath).stem().string();
        if (!stem.empty())
            setCustomFileName(stem.c_str());
    }

    auto device = m_vkContext->getDevice();
    vkDeviceWaitIdle(device);

    m_objects = std::move(loadedObjects);
    m_selectedIndex = m_objects.empty() ? -1 : 0;

    for (size_t i = 0; i < m_objects.size(); ++i)
    {
        rebuildObjectGeometry(i);
    }

    char buf[256];
    snprintf(buf, sizeof(buf), "Loaded %zu BIM parts <- %s", m_objects.size(), filepath.c_str());
    m_projectStatus = buf;
    LOGI("%s", buf);
    m_dirty = false;
    return true;
}

bool CADApp::loadMCADX()
{
    const std::string downloadPath = std::string("/sdcard/Download/") + m_customFileName + ".mcadx";
    const std::string internalPath =
        std::string("/data/data/com.mobilecad/files/") + m_customFileName + ".mcadx";

    if (loadMCADXFile(downloadPath))
        return true;

    LOGI("Primary MCADX load from %s failed, attempting fallback: %s", downloadPath.c_str(),
         internalPath.c_str());
    return loadMCADXFile(internalPath);
}

bool CADApp::importMeshFile(const std::string& filepath)
{
    if (!m_vkContext)
        return false;

    if (!std::filesystem::exists(filepath))
    {
        m_importStatus = "Import failed: File not found";
        LOGE("importMeshFile: file not found: %s", filepath.c_str());
        return false;
    }

    std::vector<rendering::Vertex> vertices;
    std::vector<uint32_t> indices;

    bool ok = io::MeshImporter::importMesh(filepath, vertices, indices);
    if (!ok || vertices.empty() || indices.size() < 3)
    {
        m_importStatus = "Import failed: Invalid or empty mesh";
        LOGE("importMeshFile: failed to parse %s", filepath.c_str());
        return false;
    }

    // Auto-Centering and Millimeter Auto-Scaling
    float minX = 1e9f, maxX = -1e9f;
    float minY = 1e9f, maxY = -1e9f;
    float minZ = 1e9f, maxZ = -1e9f;

    for (const auto& v : vertices)
    {
        minX = std::min(minX, v.position[0]);
        maxX = std::max(maxX, v.position[0]);
        minY = std::min(minY, v.position[1]);
        maxY = std::max(maxY, v.position[1]);
        minZ = std::min(minZ, v.position[2]);
        maxZ = std::max(maxZ, v.position[2]);
    }

    float dimX = maxX - minX;
    float dimY = maxY - minY;
    float dimZ = maxZ - minZ;
    float maxDim = std::max({dimX, dimY, dimZ});

    float scaleFactor = 1.0f;
    if (maxDim > 15.0f)
    {
        scaleFactor = 3.0f / maxDim;
        LOGI("importMeshFile: auto-scaling millimeter model (maxDim=%.1f, scaleFactor=%.4f)",
             maxDim, scaleFactor);
    }

    float centerX = (minX + maxX) * 0.5f;
    float centerZ = (minZ + maxZ) * 0.5f;
    float baseY = minY;

    for (auto& v : vertices)
    {
        v.position[0] = (v.position[0] - centerX) * scaleFactor;
        v.position[1] = (v.position[1] - baseY) * scaleFactor;
        v.position[2] = (v.position[2] - centerZ) * scaleFactor;
    }

    geometry::Primitives::assignSurfaceClusters(vertices, indices);

    pushUndoState();

    for (auto& obj : m_objects)
    {
        obj.isSelected = false;
    }

    SceneObject newObj;
    std::string stem = std::filesystem::path(filepath).stem().string();
    if (stem.empty())
        stem = "Imported_" + std::to_string(m_objects.size() + 1);
    newObj.name = stem;
    newObj.primitiveType = PrimitiveType::Box;
    newObj.params.csgMode = -1;  // Baked / Custom mesh
    newObj.position = {0.0f, 0.0f, 0.0f};
    newObj.rotationDeg = {0.0f, 0.0f, 0.0f};
    newObj.scale = {1.0f, 1.0f, 1.0f};
    newObj.isSelected = true;
    newObj.isNegative = false;
    newObj.materialPreset = 0;
    newObj.materialColor = {0.75f, 0.78f, 0.82f};
    newObj.metallic = 0.35f;
    newObj.roughness = 0.40f;

    newObj.cpuVertices = std::move(vertices);
    newObj.cpuIndices = std::move(indices);
    newObj.ensureSurfaceMaterials();
    newObj.updateAABB();

    // Watertight manifold building for CSG & Caliper compatibility
    newObj.localManifold = newObj.buildManifoldFromMesh();

    auto device = m_vkContext->getDevice();
    auto physDevice = m_vkContext->getPhysicalDevice();

    newObj.solidMesh = std::make_unique<rendering::MeshBuffer>(
        device, physDevice, newObj.cpuVertices, newObj.cpuIndices);
    auto wireLines =
        geometry::Primitives::createWireframeLines(newObj.cpuVertices, newObj.cpuIndices);
    newObj.wireframeMesh = std::make_unique<rendering::MeshBuffer>(device, physDevice, wireLines);

    auto selectedWireLines = wireLines;
    for (auto& v : selectedWireLines)
    {
        v.color[0] = 1.0f;
        v.color[1] = 0.78f;
        v.color[2] = 0.10f;
    }
    newObj.selectedWireframeMesh =
        std::make_unique<rendering::MeshBuffer>(device, physDevice, selectedWireLines);

    m_objects.push_back(std::move(newObj));
    m_selectedIndex = static_cast<int>(m_objects.size() - 1);

    uint32_t numTris = static_cast<uint32_t>(m_objects.back().cpuIndices.size() / 3);
    char outBuf[256];
    snprintf(outBuf, sizeof(outBuf), "Imported %s (%u tris)", stem.c_str(), numTris);
    m_importStatus = outBuf;
    LOGI("%s", outBuf);
    return true;
}

void CADApp::refreshDiscoveredFiles()
{
    m_discoveredMeshFiles.clear();
    const std::vector<std::string> scanDirs = {"/sdcard/Download",
                                               "/data/data/com.mobilecad/files"};

    for (const auto& dirPath : scanDirs)
    {
        try
        {
            if (std::filesystem::exists(dirPath))
            {
                for (const auto& entry : std::filesystem::directory_iterator(dirPath))
                {
                    if (entry.is_regular_file())
                    {
                        std::string ext = entry.path().extension().string();
                        std::transform(ext.begin(), ext.end(), ext.begin(), ::tolower);
                        if (ext == ".stl" || ext == ".obj" || ext == ".mcad" || ext == ".mcadx")
                        {
                            m_discoveredMeshFiles.push_back(entry.path().string());
                        }
                    }
                }
            }
        }
        catch (const std::exception& e)
        {
            LOGE("refreshDiscoveredFiles: error scanning %s: %s", dirPath.c_str(), e.what());
        }
    }

    std::sort(m_discoveredMeshFiles.begin(), m_discoveredMeshFiles.end());
    m_selectedMeshFileIdx = 0;

    if (!m_discoveredMeshFiles.empty())
    {
        m_importStatus =
            "Found " + std::to_string(m_discoveredMeshFiles.size()) + " CAD / mesh file(s)";
    }
    else
    {
        m_importStatus = "No .mcad, .mcadx, .stl, or .obj files found in /sdcard/Download/";
    }
    LOGI("%s", m_importStatus.c_str());
}

HistoryState CADApp::captureCurrentState() const
{
    HistoryState state;
    state.selectedIndex = m_selectedIndex;
    state.objects.reserve(m_objects.size());
    for (const auto& obj : m_objects)
    {
        SceneObjectSnapshot snap;
        snap.name = obj.name;
        snap.primitiveType = obj.primitiveType;
        snap.params = obj.params;
        snap.sketchPoints = obj.sketchPoints;
        snap.position = obj.position;
        snap.rotationDeg = obj.rotationDeg;
        snap.scale = obj.scale;
        snap.isSelected = obj.isSelected;
        snap.isNegative = obj.isNegative;
        snap.materialPreset = obj.materialPreset;
        snap.materialColor = obj.materialColor;
        snap.metallic = obj.metallic;
        snap.roughness = obj.roughness;
        snap.aabbMin = obj.aabbMin;
        snap.aabbMax = obj.aabbMax;
        snap.cpuVertices = obj.cpuVertices;
        snap.cpuIndices = obj.cpuIndices;
        snap.surfaceMaterials = obj.surfaceMaterials;
        snap.selectedSurfaceId = obj.selectedSurfaceId;
        state.objects.push_back(std::move(snap));
    }
    return state;
}

void CADApp::restoreState(const HistoryState& state)
{
    if (!m_vkContext)
        return;
    m_dirty = true;

    auto device = m_vkContext->getDevice();
    auto physDevice = m_vkContext->getPhysicalDevice();
    vkDeviceWaitIdle(device);

    m_objects.clear();
    m_objects.reserve(state.objects.size());

    for (const auto& snap : state.objects)
    {
        SceneObject obj;
        obj.name = snap.name;
        obj.primitiveType = snap.primitiveType;
        obj.params = snap.params;
        obj.sketchPoints = snap.sketchPoints;
        obj.position = snap.position;
        obj.rotationDeg = snap.rotationDeg;
        obj.scale = snap.scale;
        obj.isSelected = snap.isSelected;
        obj.isNegative = snap.isNegative;
        obj.materialPreset = snap.materialPreset;
        obj.materialColor = snap.materialColor;
        obj.metallic = snap.metallic;
        obj.roughness = snap.roughness;
        obj.aabbMin = snap.aabbMin;
        obj.aabbMax = snap.aabbMax;
        obj.cpuVertices = snap.cpuVertices;
        obj.cpuIndices = snap.cpuIndices;
        obj.surfaceMaterials = snap.surfaceMaterials;
        obj.selectedSurfaceId = snap.selectedSurfaceId;

        if (!obj.cpuVertices.empty() && obj.cpuIndices.size() >= 3)
        {
            obj.solidMesh = std::make_unique<rendering::MeshBuffer>(
                device, physDevice, obj.cpuVertices, obj.cpuIndices);

            auto wireLines =
                geometry::Primitives::createWireframeLines(obj.cpuVertices, obj.cpuIndices);
            obj.wireframeMesh =
                std::make_unique<rendering::MeshBuffer>(device, physDevice, wireLines);

            auto selectedWireLines = wireLines;
            for (auto& v : selectedWireLines)
            {
                v.color[0] = 1.0f;
                v.color[1] = 0.78f;
                v.color[2] = 0.10f;
            }
            obj.selectedWireframeMesh =
                std::make_unique<rendering::MeshBuffer>(device, physDevice, selectedWireLines);

            obj.localManifold = obj.buildManifoldFromMesh();
        }

        m_objects.push_back(std::move(obj));
    }

    m_selectedIndex = state.selectedIndex;
    if (m_selectedIndex >= static_cast<int>(m_objects.size()))
    {
        m_selectedIndex = m_objects.empty() ? -1 : static_cast<int>(m_objects.size() - 1);
    }
}

void CADApp::pushUndoState()
{
    m_dirty = true;  // every undoable edit pushes here first
    m_undoStack.push_back(captureCurrentState());
    if (m_undoStack.size() > kMaxHistory)
    {
        m_undoStack.erase(m_undoStack.begin());
    }
    m_redoStack.clear();
}

void CADApp::undo()
{
    if (m_undoStack.empty())
        return;

    m_redoStack.push_back(captureCurrentState());
    HistoryState prev = std::move(m_undoStack.back());
    m_undoStack.pop_back();
    restoreState(prev);
    LOGI("Undo executed. History stack: %zu undo, %zu redo", m_undoStack.size(),
         m_redoStack.size());
}

void CADApp::redo()
{
    if (m_redoStack.empty())
        return;

    m_undoStack.push_back(captureCurrentState());
    HistoryState next = std::move(m_redoStack.back());
    m_redoStack.pop_back();
    restoreState(next);
    LOGI("Redo executed. History stack: %zu undo, %zu redo", m_undoStack.size(),
         m_redoStack.size());
}

SessionState CADApp::exportSession() const
{
    SessionState s;
    s.scene = captureCurrentState();
    s.undoStack = m_undoStack;
    s.redoStack = m_redoStack;
    s.selectedIndex = m_selectedIndex;
    s.camera = m_camera;

    s.sketchPoints = m_sketchPoints;
    s.sketchMode = m_sketchMode;
    s.sketchTool = m_sketchTool;
    s.sketchDimX = m_sketchDimX;
    s.sketchDimZ = m_sketchDimZ;
    s.sketchSegments = m_sketchSegments;
    s.extrudeHeight = m_extrudeHeight;
    s.bevelWidth = m_bevelWidth;
    s.bevelSegments = m_bevelSegments;
    s.revolveAngle = m_revolveAngle;
    s.revolveSegments = m_revolveSegments;
    s.revolveOffset = m_revolveOffset;
    s.snapToGrid = m_snapToGrid;

    s.wallChainPoints = m_wallChainPoints;
    s.archWallDrawMode = m_archWallDrawMode;
    s.archWallThickness = m_archWallThickness;
    s.archWallHeight = m_archWallHeight;
    s.archBlueprintMode = m_archBlueprintMode;

    s.measureMode = m_measureMode;
    s.measureSnapVertex = m_measureSnapVertex;
    s.measurePointCount = m_measurePointCount;
    s.measurePtA = m_measurePtA;
    s.measurePtB = m_measurePtB;

    s.customFileName = m_customFileName;
    s.showMenu = m_showMenu;
    s.fullWidth = m_fullWidth;
    s.showGrid = m_showGrid;
    s.showSolid = m_showSolid;
    s.showWireframe = m_showWireframe;
    s.vsync = m_vsync;
    s.dirty = m_dirty;
    return s;
}

void CADApp::importSession(const SessionState& s)
{
    if (!m_initialized)
        return;

    // restoreState() recreates MeshBuffers from the snapshot's CPU data
    restoreState(s.scene);
    m_undoStack = s.undoStack;
    m_redoStack = s.redoStack;
    m_selectedIndex = s.selectedIndex;
    if (m_selectedIndex >= static_cast<int>(m_objects.size()))
    {
        m_selectedIndex = m_objects.empty() ? -1 : static_cast<int>(m_objects.size() - 1);
    }
    m_camera = s.camera;

    m_sketchPoints = s.sketchPoints;
    m_sketchMode = s.sketchMode;
    m_sketchTool = s.sketchTool;
    m_sketchDimX = s.sketchDimX;
    m_sketchDimZ = s.sketchDimZ;
    m_sketchSegments = s.sketchSegments;
    m_extrudeHeight = s.extrudeHeight;
    m_bevelWidth = s.bevelWidth;
    m_bevelSegments = s.bevelSegments;
    m_revolveAngle = s.revolveAngle;
    m_revolveSegments = s.revolveSegments;
    m_revolveOffset = s.revolveOffset;
    m_snapToGrid = s.snapToGrid;

    m_wallChainPoints = s.wallChainPoints;
    m_archWallDrawMode = s.archWallDrawMode;
    m_archWallThickness = s.archWallThickness;
    m_archWallHeight = s.archWallHeight;
    m_archBlueprintMode = s.archBlueprintMode;

    m_measureMode = s.measureMode;
    m_measureSnapVertex = s.measureSnapVertex;
    m_measurePointCount = s.measurePointCount;
    m_measurePtA = s.measurePtA;
    m_measurePtB = s.measurePtB;

    setCustomFileName(s.customFileName.c_str());
    m_showMenu = s.showMenu;
    m_fullWidth = s.fullWidth;
    m_showGrid = s.showGrid;
    m_showSolid = s.showSolid;
    m_showWireframe = s.showWireframe;
    setVsync(s.vsync);  // flags a swapchain rebuild if it differs from the init default

    if (!m_sketchPoints.empty())
    {
        rebuildSketchMesh();
    }
    m_dirty = s.dirty;  // after the rebuilds above, which mark the scene dirty
}

bool CADApp::autosave(const std::string& path)
{
    try
    {
        // An empty scene is written as a 0-part file (not skipped) so a relaunch restores the
        // empty scene instead of the default Part_1 or a stale autosave.
        const std::string tmpPath = path + ".tmp";
        if (!io::SceneSerializer::saveWorkspace(tmpPath, m_objects))
        {
            LOGE("Autosave failed: cannot write %s", tmpPath.c_str());
            std::remove(tmpPath.c_str());
            return false;
        }
        if (std::rename(tmpPath.c_str(), path.c_str()) != 0)
        {
            LOGE("Autosave failed: rename %s -> %s: %s", tmpPath.c_str(), path.c_str(),
                 strerror(errno));
            std::remove(tmpPath.c_str());
            return false;
        }
        LOGI("Autosaved %zu parts -> %s", m_objects.size(), path.c_str());
        return true;
    }
    catch (const std::exception& e)
    {
        LOGE("Autosave failed: %s", e.what());
    }
    catch (...)
    {
        LOGE("Autosave failed: unknown exception");
    }
    return false;
}

void CADApp::renderCaliperOverlay()
{
    if (m_measurePointCount < 1 || !m_swapchain)
        return;

    float screenW = static_cast<float>(getSwapchainExtentW());
    float screenH = static_cast<float>(getSwapchainExtentH());
    if (screenW <= 0.0f || screenH <= 0.0f)
        return;

    float aspect = screenW / screenH;
    auto vp = m_camera.getViewProjectionMatrix(aspect);

    auto projectWorldToScreen = [&](const utils::math::Vec3f& worldPos,
                                    ImVec2& outScreenPos) -> bool
    {
        float w = vp(3, 0) * worldPos.x + vp(3, 1) * worldPos.y + vp(3, 2) * worldPos.z + vp(3, 3);
        if (w <= 0.001f)
            return false;

        float x = vp(0, 0) * worldPos.x + vp(0, 1) * worldPos.y + vp(0, 2) * worldPos.z + vp(0, 3);
        float y = vp(1, 0) * worldPos.x + vp(1, 1) * worldPos.y + vp(1, 2) * worldPos.z + vp(1, 3);

        float ndcX = x / w;
        float ndcY = y / w;

        outScreenPos.x = (ndcX + 1.0f) * 0.5f * screenW;
        outScreenPos.y = (ndcY + 1.0f) * 0.5f * screenH;
        return true;
    };

    ImDrawList* drawList = ImGui::GetBackgroundDrawList();
    if (!drawList)
        return;

    ImVec2 screenA;
    bool visA = projectWorldToScreen(m_measurePtA, screenA);

    if (visA)
    {
        // Draw CAD Magenta Point A marker
        drawList->AddCircleFilled(screenA, dp(3.0f), IM_COL32(255, 60, 180, 255));
        drawList->AddCircle(screenA, dp(4.5f), IM_COL32(255, 255, 255, 240), 20, dp(0.9f));
        drawList->AddCircle(screenA, dp(6.0f), IM_COL32(255, 60, 180, 120), 20, dp(0.5f));
        drawList->AddText(
            ImVec2(screenA.x + dp(6.0f), screenA.y - dp(4.0f) - ImGui::GetFontSize() * 0.5f),
            IM_COL32(255, 255, 255, 255), "Point A");
    }

    if (m_measurePointCount >= 2)
    {
        ImVec2 screenB;
        bool visB = projectWorldToScreen(m_measurePtB, screenB);

        if (visB)
        {
            // Draw CAD Cyan Point B marker
            drawList->AddCircleFilled(screenB, dp(3.0f), IM_COL32(40, 220, 255, 255));
            drawList->AddCircle(screenB, dp(4.5f), IM_COL32(255, 255, 255, 240), 20, dp(0.9f));
            drawList->AddCircle(screenB, dp(6.0f), IM_COL32(40, 220, 255, 120), 20, dp(0.5f));
            drawList->AddText(
                ImVec2(screenB.x + dp(6.0f), screenB.y - dp(4.0f) - ImGui::GetFontSize() * 0.5f),
                IM_COL32(255, 255, 255, 255), "Point B");
        }

        if (visA && visB)
        {
            // Draw dimension line
            drawList->AddLine(screenA, screenB, IM_COL32(255, 240, 90, 255), dp(0.9f));

            // Perpendicular tick marks at ends
            float dx = screenB.x - screenA.x;
            float dy = screenB.y - screenA.y;
            float lineLen = std::hypot(dx, dy);
            if (lineLen > 1e-3f)
            {
                float nx = -dy / lineLen * dp(3.2f);
                float ny = dx / lineLen * dp(3.2f);
                drawList->AddLine(ImVec2(screenA.x - nx, screenA.y - ny),
                                  ImVec2(screenA.x + nx, screenA.y + ny),
                                  IM_COL32(255, 255, 255, 255), dp(0.7f));
                drawList->AddLine(ImVec2(screenB.x - nx, screenB.y - ny),
                                  ImVec2(screenB.x + nx, screenB.y + ny),
                                  IM_COL32(255, 255, 255, 255), dp(0.7f));
            }

            // High-contrast floating dimension badge at midpoint
            utils::math::Vec3f delta = m_measurePtB - m_measurePtA;
            float dist = delta.length();
            char badgeText[64];
            snprintf(badgeText, sizeof(badgeText), "L = %.3f", dist);

            ImVec2 midScreen((screenA.x + screenB.x) * 0.5f, (screenA.y + screenB.y) * 0.5f);
            ImVec2 txtSize = ImGui::CalcTextSize(badgeText);
            float padX = dp(3.0f);
            float padY = dp(1.8f);
            ImVec2 bMin(midScreen.x - txtSize.x * 0.5f - padX,
                        midScreen.y - txtSize.y * 0.5f - padY);
            ImVec2 bMax(midScreen.x + txtSize.x * 0.5f + padX,
                        midScreen.y + txtSize.y * 0.5f + padY);

            drawList->AddRectFilled(bMin, bMax, IM_COL32(18, 22, 30, 235), dp(2.0f));
            drawList->AddRect(bMin, bMax, IM_COL32(255, 240, 90, 255), dp(2.0f), 0, dp(0.65f));
            drawList->AddText(ImVec2(bMin.x + padX, bMin.y + padY), IM_COL32(255, 255, 255, 255),
                              badgeText);
        }
    }
}

void CADApp::initImGui(ANativeWindow* window)
{
    auto device = m_vkContext->getDevice();

    VkDescriptorPoolSize poolSizes[] = {{VK_DESCRIPTOR_TYPE_SAMPLER, 16},
                                        {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 16},
                                        {VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 16},
                                        {VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 16},
                                        {VK_DESCRIPTOR_TYPE_UNIFORM_TEXEL_BUFFER, 16},
                                        {VK_DESCRIPTOR_TYPE_STORAGE_TEXEL_BUFFER, 16},
                                        {VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 16},
                                        {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 16},
                                        {VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, 16},
                                        {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER_DYNAMIC, 16},
                                        {VK_DESCRIPTOR_TYPE_INPUT_ATTACHMENT, 16}};

    VkDescriptorPoolCreateInfo poolInfo{};
    poolInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
    poolInfo.flags = VK_DESCRIPTOR_POOL_CREATE_FREE_DESCRIPTOR_SET_BIT;
    poolInfo.maxSets = 16 * sizeof(poolSizes) / sizeof(poolSizes[0]);
    poolInfo.poolSizeCount = static_cast<uint32_t>(sizeof(poolSizes) / sizeof(poolSizes[0]));
    poolInfo.pPoolSizes = poolSizes;

    if (vkCreateDescriptorPool(device, &poolInfo, nullptr, &m_imguiDescriptorPool) != VK_SUCCESS)
    {
        throw std::runtime_error("Failed to create ImGui descriptor pool");
    }

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    // Window positions/sizes persist in internal storage; loaded on the first NewFrame
    if (!m_uiConfig.dataDir.empty())
    {
        m_iniPath = m_uiConfig.dataDir + "/imgui.ini";
        io.IniFilename = m_iniPath.c_str();
    }
    else
    {
        io.IniFilename = nullptr;
    }

    loadUiFont();
    applyUiScale(m_uiScale);

    ImGui_ImplAndroid_Init(window);

    // Touch: only the title bar moves windows (drags on content scroll instead, see
    // applyTouchDragScroll), and windows resize from any edge. In 1.93 edge resizing does not
    // depend on ImGuiBackendFlags_HasMouseCursors, so that flag is not set.
    io.ConfigWindowsMoveFromTitleBarOnly = true;
    io.ConfigWindowsResizeFromEdges = true;

    ImGui_ImplVulkan_InitInfo initInfo{};
    initInfo.ApiVersion = VK_API_VERSION_1_3;
    initInfo.Instance = m_vkContext->getInstance();
    initInfo.PhysicalDevice = m_vkContext->getPhysicalDevice();
    initInfo.Device = m_vkContext->getDevice();
    initInfo.QueueFamily = m_vkContext->getGraphicsQueueFamily();
    initInfo.Queue = m_vkContext->getGraphicsQueue();
    initInfo.DescriptorPool = m_imguiDescriptorPool;
    initInfo.MinImageCount = m_swapchain->getImageCount();
    initInfo.ImageCount = m_swapchain->getImageCount();
    initInfo.PipelineInfoMain.RenderPass = m_renderPass;
    initInfo.PipelineInfoMain.Subpass = 0;
    initInfo.PipelineInfoMain.MSAASamples = VK_SAMPLE_COUNT_1_BIT;

    if (!ImGui_ImplVulkan_Init(&initInfo))
    {
        throw std::runtime_error("Failed to initialize ImGui Vulkan backend");
    }
}

// Base text size in dp; the font is rasterized at FontSizeBase * FontScaleMain px (sharp, no
// bitmap stretching)
static constexpr float kFontSizeDp = 15.0f;

void CADApp::loadUiFont()
{
    ImGuiIO& io = ImGui::GetIO();
    AAssetManager* mgr = rendering::Pipeline::getAssetManager();
    AAsset* asset =
        mgr ? AAssetManager_open(mgr, "fonts/Roboto-Medium.ttf", AASSET_MODE_BUFFER) : nullptr;
    if (asset)
    {
        const off_t len = AAsset_getLength(asset);
        void* data = len > 0 ? IM_ALLOC(static_cast<size_t>(len)) : nullptr;
        if (data && AAsset_read(asset, data, static_cast<size_t>(len)) == len)
        {
            ImFontConfig cfg;
            cfg.FontDataOwnedByAtlas = true;  // atlas frees `data` with IM_FREE
            if (io.Fonts->AddFontFromMemoryTTF(data, static_cast<int>(len), 0.0f, &cfg))
            {
                AAsset_close(asset);
                LOGI("UI font: Roboto-Medium.ttf (%ld bytes)", static_cast<long>(len));
                return;
            }
        }
        else if (data)
        {
            IM_FREE(data);
        }
        AAsset_close(asset);
    }
    LOGE("UI font: assets/fonts/Roboto-Medium.ttf unavailable, using ImGui default font");
    io.Fonts->AddFontDefault();
}

// Rebuild the style for a UI scale: fresh dark style scaled to `scale` px per dp, plus touch
// metrics. PushStyleColor overrides in the UI code are per-frame and unaffected.
void CADApp::applyUiScale(float scale)
{
    m_uiScale = scale;
    ImGuiStyle style;
    ImGui::StyleColorsDark(&style);
    style.ScaleAllSizes(scale);
    style.FontSizeBase = kFontSizeDp;
    style.FontScaleMain = scale;
    style.ScrollbarSize = dp(14.0f);
    style.GrabMinSize = dp(14.0f);
    style.TouchExtraPadding = ImVec2(dp(4.0f), dp(4.0f));
    // One-line frames (buttons, combos, headers) reach the touch target height
    style.FramePadding.x = dp(10.0f);
    style.FramePadding.y = std::max(style.FramePadding.y, (touchTarget() - dp(kFontSizeDp)) * 0.5f);
    ImGui::GetStyle() = style;
    LOGI("UI scale %.3f (density %.3f x size %.2f), font %.1f px, touch %.0f px", scale,
         m_uiConfig.densityScale, m_uiSize, dp(kFontSizeDp), touchTarget());
}

// User "UI size" multipliers, offered in Display Layers & VSync
static constexpr float kUiSizes[] = {0.85f, 1.0f, 1.15f, 1.3f};
static const char* const kUiSizeNames[] = {"Small", "Normal", "Large", "Extra large"};

// ui_prefs.txt (key=value) survives every exit, including an explicit one
void CADApp::loadUiPrefs()
{
    if (m_uiConfig.dataDir.empty())
        return;
    std::ifstream in(m_uiConfig.dataDir + "/ui_prefs.txt");
    std::string line;
    while (std::getline(in, line))
    {
        if (line.rfind("ui_size=", 0) == 0)
        {
            float v = std::strtof(line.c_str() + 8, nullptr);
            for (float allowed : kUiSizes)
                if (std::abs(v - allowed) < 0.001f)
                    m_uiSize = allowed;
        }
    }
    LOGI("UI prefs: ui_size=%.2f", m_uiSize);
}

void CADApp::saveUiPrefs() const
{
    if (m_uiConfig.dataDir.empty())
        return;
    std::ofstream out(m_uiConfig.dataDir + "/ui_prefs.txt", std::ios::trunc);
    out << "ui_size=" << m_uiSize << "\n";
    if (!out)
        LOGE("UI prefs: cannot write %s/ui_prefs.txt", m_uiConfig.dataDir.c_str());
}

void CADApp::setUiSize(float size)
{
    if (size != m_uiSize)
    {
        m_uiSize = size;
        m_uiScaleDirty = true;
        saveUiPrefs();
    }
}

void CADApp::saveUiLayout() const
{
    if (ImGui::GetCurrentContext() && ImGui::GetIO().IniFilename)
        ImGui::SaveIniSettingsToDisk(ImGui::GetIO().IniFilename);
}

void CADApp::setDensityScale(float densityScale)
{
    if (densityScale > 0.0f && densityScale != m_uiConfig.densityScale)
    {
        m_uiConfig.densityScale = densityScale;
        m_uiScaleDirty = true;
    }
}

void CADApp::renderCompassGizmo()
{
    float screenW = static_cast<float>(getSwapchainExtentW());
    if (screenW <= 0.0f)
        return;

    // Top-right of the UI area (design: 27 dp axis radius on a 32 dp backing disc)
    float radius = dp(27.0f);
    const float backingR = radius + dp(5.0f);
    ImVec2 center(uiAreaMax().x - backingR - dp(10.0f), uiAreaMin().y + backingR + dp(6.0f));

    ImDrawList* drawList = ImGui::GetBackgroundDrawList();
    if (!drawList)
        return;

    // Subtle translucent dark circle backing behind the compass
    drawList->AddCircleFilled(center, backingR, IM_COL32(14, 20, 32, 175));
    drawList->AddCircle(center, backingR, IM_COL32(70, 95, 130, 150), 32, dp(0.5f));
    drawList->AddCircleFilled(center, dp(1.25f), IM_COL32(220, 220, 220, 230));

    auto viewMat = m_camera.getViewMatrix();

    struct AxisInfo
    {
        const char* label;
        utils::math::Vec3f worldDir;
        utils::math::Vec3f viewDir;
        ImU32 color;
        ImU32 textColor;
        float tipRadius;
        float lineThick;
        bool isPositive;
    };

    std::vector<AxisInfo> axes = {
        {"+X",
         {1.0f, 0.0f, 0.0f},
         {},
         IM_COL32(245, 60, 60, 255),
         IM_COL32(255, 255, 255, 255),
         dp(4.0f),
         dp(1.0f),
         true},
        {"-X",
         {-1.0f, 0.0f, 0.0f},
         {},
         IM_COL32(140, 40, 40, 160),
         IM_COL32(220, 180, 180, 200),
         dp(3.0f),
         dp(0.5f),
         false},
        {"+Y",
         {0.0f, 1.0f, 0.0f},
         {},
         IM_COL32(50, 225, 70, 255),
         IM_COL32(255, 255, 255, 255),
         dp(4.0f),
         dp(1.0f),
         true},
        {"-Y",
         {0.0f, -1.0f, 0.0f},
         {},
         IM_COL32(35, 130, 45, 160),
         IM_COL32(180, 220, 180, 200),
         dp(3.0f),
         dp(0.5f),
         false},
        {"+Z",
         {0.0f, 0.0f, 1.0f},
         {},
         IM_COL32(65, 145, 255, 255),
         IM_COL32(255, 255, 255, 255),
         dp(4.0f),
         dp(1.0f),
         true},
        {"-Z",
         {0.0f, 0.0f, -1.0f},
         {},
         IM_COL32(35, 80, 160, 160),
         IM_COL32(180, 200, 230, 200),
         dp(3.0f),
         dp(0.5f),
         false},
    };

    for (auto& a : axes)
    {
        a.viewDir = viewMat.transformDirection(a.worldDir);
    }

    std::sort(axes.begin(), axes.end(),
              [](const AxisInfo& a, const AxisInfo& b) { return a.viewDir.z < b.viewDir.z; });

    for (const auto& a : axes)
    {
        ImVec2 tipPos(center.x + a.viewDir.x * radius, center.y - a.viewDir.y * radius);

        drawList->AddLine(center, tipPos, a.color, a.lineThick);
        drawList->AddCircleFilled(tipPos, a.tipRadius, a.color);
        drawList->AddCircle(tipPos, a.tipRadius, IM_COL32(255, 255, 255, a.isPositive ? 200 : 100),
                            16, dp(0.45f));

        const char* labelText = a.isPositive ? (a.label + 1) : a.label;
        ImVec2 txtSize = ImGui::CalcTextSize(labelText);
        drawList->AddText(ImVec2(tipPos.x - txtSize.x * 0.5f, tipPos.y - txtSize.y * 0.5f),
                          a.textColor, labelText);
    }
}

void CADApp::openNumpad(const char* title, float initialValue, float minVal, float maxVal,
                        float defaultVal, const char* format, std::function<void(float)> apply)
{
    m_numpad.title = title ? title : "Value";
    m_numpad.minVal = minVal;
    m_numpad.maxVal = maxVal;
    m_numpad.defaultVal = defaultVal;
    m_numpad.apply = std::move(apply);

    char buf[64];
    snprintf(buf, sizeof(buf), format, initialValue);
    m_numpad.inputBuffer = buf;
    m_numpadNeedOpen = true;
}

void CADApp::renderNumpadPopup()
{
    if (m_numpadNeedOpen)
    {
        ImGui::OpenPopup("Numeric Keypad");
        m_numpadNeedOpen = false;
    }

    // Keys: up to 1.6 touch targets wide, 4 columns that fit the UI area; at least touch-high
    const ImVec2 areaMin = uiAreaMin();
    const ImVec2 areaMax = uiAreaMax();
    const ImGuiStyle& st = ImGui::GetStyle();
    const float spacingX = st.ItemSpacing.x;
    const float maxContentW = (areaMax.x - areaMin.x) - st.WindowPadding.x * 2.0f;
    const float btnW = std::min(touchTarget() * 1.6f, (maxContentW - spacingX * 3.0f) / 4.0f);
    const float btnH = touchTarget();
    const float gridW = btnW * 4.0f + spacingX * 3.0f;

    ImGui::SetNextWindowPos(ImVec2((areaMin.x + areaMax.x) * 0.5f, (areaMin.y + areaMax.y) * 0.5f),
                            ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));

    if (ImGui::BeginPopupModal("Numeric Keypad", nullptr, ImGuiWindowFlags_AlwaysAutoResize))
    {
        keepCurrentWindowOnScreen();
        if (m_numpadCloseRequested)  // BACK key: same as Cancel
        {
            m_numpadCloseRequested = false;
            m_numpad.apply = nullptr;
            ImGui::CloseCurrentPopup();
        }
        ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + gridW);
        ImGui::Text("Set %s  [Range: %.1f to %.1f]", m_numpad.title.c_str(), m_numpad.minVal,
                    m_numpad.maxVal);
        ImGui::PopTextWrapPos();
        ImGui::Separator();

        // Large display box showing current typed input string
        // Readout height follows the (1.3x) font size and padding so the value is never clipped
        const float readoutH =
            ImGui::GetFontSize() * 1.3f + ImGui::GetStyle().WindowPadding.y * 2.0f;
        ImGui::BeginChild("NumpadDisplay", ImVec2(gridW, readoutH), true,
                          ImGuiWindowFlags_NoScrollbar);
        ImGui::PushFont(nullptr, ImGui::GetStyle().FontSizeBase * 1.3f);
        ImGui::TextUnformatted(m_numpad.inputBuffer.empty() ? "0" : m_numpad.inputBuffer.c_str());
        ImGui::PopFont();
        ImGui::EndChild();

        ImGui::Spacing();

        // Keypad grid
        ImVec2 btnSize(btnW, btnH);

        auto appendChar = [&](char c)
        {
            if (c == '.')
            {
                if (m_numpad.inputBuffer.find('.') == std::string::npos)
                {
                    if (m_numpad.inputBuffer.empty())
                        m_numpad.inputBuffer = "0.";
                    else
                        m_numpad.inputBuffer += '.';
                }
            }
            else
            {
                if (m_numpad.inputBuffer == "0")
                    m_numpad.inputBuffer.clear();
                m_numpad.inputBuffer += c;
            }
        };

        // Row 1: 7, 8, 9, Backspace
        if (ImGui::Button("7", btnSize))
            appendChar('7');
        ImGui::SameLine();
        if (ImGui::Button("8", btnSize))
            appendChar('8');
        ImGui::SameLine();
        if (ImGui::Button("9", btnSize))
            appendChar('9');
        ImGui::SameLine();
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.50f, 0.25f, 0.25f, 1.0f));
        if (ImGui::Button("<-", btnSize))
        {
            if (!m_numpad.inputBuffer.empty())
                m_numpad.inputBuffer.pop_back();
        }
        ImGui::PopStyleColor();

        // Row 2: 4, 5, 6, Clear
        if (ImGui::Button("4", btnSize))
            appendChar('4');
        ImGui::SameLine();
        if (ImGui::Button("5", btnSize))
            appendChar('5');
        ImGui::SameLine();
        if (ImGui::Button("6", btnSize))
            appendChar('6');
        ImGui::SameLine();
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.50f, 0.25f, 0.25f, 1.0f));
        if (ImGui::Button("C", btnSize))
        {
            m_numpad.inputBuffer.clear();
        }
        ImGui::PopStyleColor();

        // Row 3: 1, 2, 3, +/-
        if (ImGui::Button("1", btnSize))
            appendChar('1');
        ImGui::SameLine();
        if (ImGui::Button("2", btnSize))
            appendChar('2');
        ImGui::SameLine();
        if (ImGui::Button("3", btnSize))
            appendChar('3');
        ImGui::SameLine();
        if (ImGui::Button("+/-", btnSize))
        {
            if (!m_numpad.inputBuffer.empty() && m_numpad.inputBuffer[0] == '-')
                m_numpad.inputBuffer.erase(0, 1);
            else if (!m_numpad.inputBuffer.empty() && m_numpad.inputBuffer != "0")
                m_numpad.inputBuffer.insert(0, "-");
        }

        // Row 4: 0, ., Reset
        float zeroW = btnW * 2.0f + ImGui::GetStyle().ItemSpacing.x;
        if (ImGui::Button("0", ImVec2(zeroW, btnH)))
            appendChar('0');
        ImGui::SameLine();
        if (ImGui::Button(".", btnSize))
            appendChar('.');
        ImGui::SameLine();
        if (ImGui::Button("Rst", btnSize))
        {
            char buf[32];
            snprintf(buf, sizeof(buf), "%.2f", m_numpad.defaultVal);
            m_numpad.inputBuffer = buf;
        }

        ImGui::Spacing();
        ImGui::Separator();
        ImGui::Spacing();

        // Bottom action buttons: Apply and Cancel
        float actionBtnW =
            (ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x) * 0.5f;

        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.18f, 0.65f, 0.28f, 1.0f));
        if (ImGui::Button("Apply", ImVec2(actionBtnW, btnH)))
        {
            float val = 0.0f;
            bool parsed = false;
            try
            {
                if (!m_numpad.inputBuffer.empty())
                {
                    val = std::stof(m_numpad.inputBuffer);
                    parsed = true;
                }
            }
            catch (...)
            {
            }
            if (parsed && m_numpad.apply)
            {
                if (val < m_numpad.minVal)
                    val = m_numpad.minVal;
                if (val > m_numpad.maxVal)
                    val = m_numpad.maxVal;
                pushUndoState();
                m_numpad.apply(val);
            }
            m_numpad.apply = nullptr;
            ImGui::CloseCurrentPopup();
        }
        ImGui::PopStyleColor();

        ImGui::SameLine();
        if (ImGui::Button("Cancel", ImVec2(actionBtnW, btnH)))
        {
            m_numpad.apply = nullptr;
            ImGui::CloseCurrentPopup();
        }

        ImGui::EndPopup();
    }
}

void CADApp::setCustomFileName(const char* name)
{
    if (!name || name[0] == '\0')
    {
        strncpy(m_customFileName, "my_cad_project", sizeof(m_customFileName) - 1);
        m_customFileName[sizeof(m_customFileName) - 1] = '\0';
        return;
    }

    std::string sanitized;
    sanitized.reserve(strlen(name));
    for (const char* p = name; *p != '\0'; ++p)
    {
        char c = *p;
        if (c == ' ' || c == '/' || c == '\\' || c == ':' || c == '*' || c == '?' || c == '"' ||
            c == '<' || c == '>' || c == '|')
        {
            sanitized += '_';
        }
        else
        {
            sanitized += c;
        }
    }
    if (sanitized.empty())
        sanitized = "my_cad_project";

    strncpy(m_customFileName, sanitized.c_str(), sizeof(m_customFileName) - 1);
    m_customFileName[sizeof(m_customFileName) - 1] = '\0';
}

void CADApp::openKeyboardPopup(std::function<void(bool applied)> onDone)
{
    m_keyboardBuffer = m_customFileName;
    m_keyboardError.clear();
    m_keyboardDone = std::move(onDone);
    m_keyboardNeedOpen = true;
    m_showKeyboardPopup = true;
}

void CADApp::renderKeyboardPopup()
{
    if (m_keyboardNeedOpen)
    {
        ImGui::OpenPopup("Enter Project / File Name");
        m_keyboardNeedOpen = false;
    }

    // The popup spans the UI area width; 10 keys per row fill it, each at least touch-high
    const ImVec2 areaMin = uiAreaMin();
    const ImVec2 areaMax = uiAreaMax();
    const ImGuiStyle& st = ImGui::GetStyle();
    const float spacingX = st.ItemSpacing.x;
    const float contentW = (areaMax.x - areaMin.x) - st.WindowPadding.x * 2.0f;
    const float keyW = (contentW - spacingX * 9.0f) / 10.0f;
    const float keyH = touchTarget();

    ImGui::SetNextWindowPos(ImVec2((areaMin.x + areaMax.x) * 0.5f, (areaMin.y + areaMax.y) * 0.5f),
                            ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));

    if (ImGui::BeginPopupModal("Enter Project / File Name", nullptr,
                               ImGuiWindowFlags_AlwaysAutoResize))
    {
        keepCurrentWindowOnScreen();
        ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + contentW);
        ImGui::TextUnformatted("Enter Project / Export File Name:");
        ImGui::PopTextWrapPos();
        ImGui::Separator();

        // Close on request (BACK key) and on Cancel/Apply: the callback runs after the popup has
        // closed, so it may open the next popup
        int closeResult = -1;  // -1 = stay open, 0 = cancelled, 1 = applied
        if (m_keyboardCloseRequested)
        {
            m_keyboardCloseRequested = false;
            closeResult = 0;
        }

        // Large display box showing current typed input string
        // Height follows the (1.3x) font size and padding; width fills the popup. A long name
        // shows its end, where typing happens.
        const float readoutH =
            ImGui::GetFontSize() * 1.3f + ImGui::GetStyle().WindowPadding.y * 2.0f;
        ImGui::BeginChild("KeyboardDisplay", ImVec2(0.0f, readoutH), true,
                          ImGuiWindowFlags_NoScrollbar);
        ImGui::PushFont(nullptr, ImGui::GetStyle().FontSizeBase * 1.3f);
        const char* shown = m_keyboardBuffer.empty() ? "_" : m_keyboardBuffer.c_str();
        const float avail = ImGui::GetContentRegionAvail().x;
        while (shown[0] && shown[1] && ImGui::CalcTextSize(shown).x > avail)
            ++shown;
        ImGui::TextColored(ImVec4(0.35f, 0.85f, 1.0f, 1.0f), "%s", shown);
        ImGui::PopFont();
        ImGui::EndChild();

        ImGui::Spacing();

        ImVec2 keySize(keyW, keyH);

        auto appendChar = [&](char c)
        {
            if (m_keyboardBuffer.size() < 64)
            {
                m_keyboardBuffer += c;
                m_keyboardError.clear();
            }
        };

        // Row 1: Numbers 1-0
        const char row1[] = "1234567890";
        for (int i = 0; i < 10; ++i)
        {
            if (i > 0)
                ImGui::SameLine();
            char label[2] = {row1[i], '\0'};
            if (ImGui::Button(label, keySize))
                appendChar(row1[i]);
        }

        // Row 2: QWERTYUIOP
        const char* row2Lower = "qwertyuiop";
        const char* row2Upper = "QWERTYUIOP";
        const char* row2 = m_keyboardShift ? row2Upper : row2Lower;
        for (int i = 0; i < 10; ++i)
        {
            if (i > 0)
                ImGui::SameLine();
            char label[2] = {row2[i], '\0'};
            if (ImGui::Button(label, keySize))
                appendChar(row2[i]);
        }

        // Row 3: ASDFGHJKL_
        const char* row3Lower = "asdfghjkl_";
        const char* row3Upper = "ASDFGHJKL_";
        const char* row3 = m_keyboardShift ? row3Upper : row3Lower;
        for (int i = 0; i < 10; ++i)
        {
            if (i > 0)
                ImGui::SameLine();
            char label[2] = {row3[i], '\0'};
            if (ImGui::Button(label, keySize))
                appendChar(row3[i]);
        }

        // Row 4: ZXCVBNM-, Backspace (two key widths). Shift moved to the action row, where its
        // label fits.
        const char* row4Lower = "zxcvbnm-";
        const char* row4Upper = "ZXCVBNM-";
        const char* row4 = m_keyboardShift ? row4Upper : row4Lower;
        for (int i = 0; i < 8; ++i)
        {
            if (i > 0)
                ImGui::SameLine();
            char label[2] = {row4[i], '\0'};
            if (ImGui::Button(label, keySize))
                appendChar(row4[i]);
        }

        ImGui::SameLine();
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.50f, 0.25f, 0.25f, 1.0f));
        if (ImGui::Button("<-", ImVec2(keyW * 2.0f + spacingX, keyH)))
        {
            if (!m_keyboardBuffer.empty())
                m_keyboardBuffer.pop_back();
        }
        ImGui::PopStyleColor();

        ImGui::Spacing();
        ImGui::Separator();

        // Action Buttons: Shift, Clear, Cancel, Apply Name, sized from their labels and wrapped
        // to the next line when the row is full
        float rowX = 0.0f;
        auto actionButton = [&](const char* text)
        {
            const float w = ImGui::CalcTextSize(text).x + st.FramePadding.x * 2.0f;
            if (rowX > 0.0f && rowX + spacingX + w <= contentW)
            {
                ImGui::SameLine();
                rowX += spacingX;
            }
            else
            {
                rowX = 0.0f;
            }
            rowX += w;
            return ImGui::Button(text, ImVec2(w, keyH));
        };

        if (m_keyboardShift)
        {
            ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.25f, 0.55f, 0.90f, 1.0f));
        }
        if (actionButton(m_keyboardShift ? "CAPS" : "shift"))
        {
            m_keyboardShift = !m_keyboardShift;
        }
        if (m_keyboardShift)
        {
            ImGui::PopStyleColor();
        }
        if (actionButton("Clear"))
        {
            m_keyboardBuffer.clear();
        }
        if (actionButton("Cancel"))
        {
            closeResult = 0;
        }
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.18f, 0.58f, 0.28f, 1.0f));
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.24f, 0.70f, 0.35f, 1.0f));
        if (actionButton("Apply Name"))
        {
            // Save & Exit needs a real name; the plain rename keeps the old default fallback
            size_t first = m_keyboardBuffer.find_first_not_of(" \t");
            if (m_keyboardDone && first == std::string::npos)
            {
                m_keyboardError = "Name required";
            }
            else
            {
                size_t last = m_keyboardBuffer.find_last_not_of(" \t");
                std::string name = first == std::string::npos
                                       ? std::string()
                                       : m_keyboardBuffer.substr(first, last - first + 1);
                setCustomFileName(name.c_str());
                closeResult = 1;
            }
        }
        ImGui::PopStyleColor(2);

        if (!m_keyboardError.empty())
        {
            ImGui::TextColored(ImVec4(1.0f, 0.40f, 0.40f, 1.0f), "%s", m_keyboardError.c_str());
        }

        if (closeResult >= 0)
        {
            m_showKeyboardPopup = false;
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();

        if (closeResult >= 0 && m_keyboardDone)
        {
            auto done = std::move(m_keyboardDone);
            m_keyboardDone = nullptr;
            done(closeResult == 1);
        }
    }
    else
    {
        m_showKeyboardPopup = false;
        m_keyboardCloseRequested = false;
    }
}

void CADApp::addWallChainPoint(const utils::math::Vec3f& pt)
{
    if (m_wallChainPoints.empty())
    {
        m_dirty = true;
        m_wallChainPoints.push_back(pt);
        char buf[128];
        snprintf(buf, sizeof(buf), "Wall Chain started at (%.2f, %.2f)", pt.x, pt.z);
        m_projectStatus = buf;
        LOGI("%s", buf);
        return;
    }

    utils::math::Vec3f p0 = m_wallChainPoints.back();
    utils::math::Vec3f p1 = pt;

    float dx = p1.x - p0.x;
    float dz = p1.z - p0.z;
    float spanLen = std::hypot(dx, dz);

    if (spanLen < 0.20f)
    {
        return;  // Too small to spawn wall segment
    }

    pushUndoState();

    utils::math::Vec3f mid = (p0 + p1) * 0.5f;
    // Angle in degrees in X-Z plane
    float angleRad = std::atan2(-dz, dx);
    float angleDeg = angleRad * 180.0f / 3.14159265358979323846f;

    for (auto& o : m_objects)
    {
        o.isSelected = false;
    }

    SceneObject newObj;
    newObj.name = "Wall_" + std::to_string(m_objects.size() + 1);
    newObj.primitiveType = PrimitiveType::ArchWall;
    newObj.position = {mid.x, 0.0f, mid.z};
    newObj.rotationDeg = {0.0f, angleDeg, 0.0f};
    newObj.scale = {1.0f, 1.0f, 1.0f};
    newObj.isSelected = true;
    newObj.isNegative = false;
    newObj.materialPreset = 0;
    newObj.materialColor = {0.84f, 0.83f, 0.80f};  // Masonry
    newObj.metallic = 0.10f;
    newObj.roughness = 0.80f;

    newObj.params.wallLength = spanLen;
    newObj.params.wallThickness = m_archWallThickness;
    newObj.params.wallHeight = m_archWallHeight;
    newObj.params.bimLayer = "A-WALL";

    m_objects.push_back(std::move(newObj));
    m_selectedIndex = static_cast<int>(m_objects.size() - 1);
    rebuildObjectGeometry(static_cast<size_t>(m_selectedIndex));

    m_wallChainPoints.push_back(pt);

    char buf[128];
    snprintf(buf, sizeof(buf), "Wall spawned: L=%.2f m, T=%.2f m, H=%.2f m", spanLen,
             m_archWallThickness, m_archWallHeight);
    m_projectStatus = buf;
    LOGI("%s", buf);
}

void CADApp::closeWallLoop()
{
    if (m_wallChainPoints.size() >= 3)
    {
        addWallChainPoint(m_wallChainPoints.front());
    }
}

void CADApp::renderArchBlueprintOverlay()
{
    if (!m_archBlueprintMode)
        return;

    ImDrawList* drawList = ImGui::GetBackgroundDrawList();
    if (!drawList)
        return;

    float screenW = static_cast<float>(getSwapchainExtentW());
    float screenH = static_cast<float>(getSwapchainExtentH());
    if (screenW <= 10.0f || screenH <= 10.0f)
        return;

    float aspect = screenW / screenH;
    auto viewProj = m_camera.getViewProjectionMatrix(aspect);

    auto projectToScreen = [&](const utils::math::Vec3f& worldPt) -> ImVec2
    {
        float x = viewProj(0, 0) * worldPt.x + viewProj(0, 1) * worldPt.y +
                  viewProj(0, 2) * worldPt.z + viewProj(0, 3);
        float y = viewProj(1, 0) * worldPt.x + viewProj(1, 1) * worldPt.y +
                  viewProj(1, 2) * worldPt.z + viewProj(1, 3);
        float w = viewProj(3, 0) * worldPt.x + viewProj(3, 1) * worldPt.y +
                  viewProj(3, 2) * worldPt.z + viewProj(3, 3);
        if (w <= 0.001f)
            w = 0.001f;
        float ndcX = x / w;
        float ndcY = y / w;
        float sx = (ndcX * 0.5f + 0.5f) * screenW;
        float sy = (-ndcY * 0.5f + 0.5f) * screenH;
        return ImVec2(sx, sy);
    };

    // Draw active wall chain points and lines in yellow
    if (m_archWallDrawMode && m_wallChainPoints.size() > 0)
    {
        for (size_t i = 0; i < m_wallChainPoints.size(); ++i)
        {
            ImVec2 scr = projectToScreen(m_wallChainPoints[i]);
            drawList->AddCircleFilled(scr, 5.0f, IM_COL32(255, 220, 40, 255));
            if (i + 1 < m_wallChainPoints.size())
            {
                ImVec2 nextScr = projectToScreen(m_wallChainPoints[i + 1]);
                drawList->AddLine(scr, nextScr, IM_COL32(255, 220, 40, 200), 2.0f);
            }
        }
    }

    // Draw architectural floorplan overlay for scene objects
    for (const auto& obj : m_objects)
    {
        if (obj.isNegative)
            continue;

        auto model = obj.getModelMatrix();

        float len = obj.params.wallLength;
        float thick = obj.params.wallThickness;
        if (len <= 0.01f)
            len = obj.params.width;
        if (thick <= 0.01f)
            thick = obj.params.depth;

        float hw = len * 0.5f;
        float ht = thick * 0.5f;

        utils::math::Vec3f c0 = model * utils::math::Vec3f{-hw, 0.01f, -ht};
        utils::math::Vec3f c1 = model * utils::math::Vec3f{hw, 0.01f, -ht};
        utils::math::Vec3f c2 = model * utils::math::Vec3f{hw, 0.01f, ht};
        utils::math::Vec3f c3 = model * utils::math::Vec3f{-hw, 0.01f, ht};

        ImVec2 s0 = projectToScreen(c0);
        ImVec2 s1 = projectToScreen(c1);
        ImVec2 s2 = projectToScreen(c2);
        ImVec2 s3 = projectToScreen(c3);

        ImU32 outlineColor = IM_COL32(230, 235, 245, 230);
        ImU32 fillColor = IM_COL32(80, 100, 130, 70);

        if (obj.primitiveType == PrimitiveType::ArchDoor)
        {
            outlineColor = IM_COL32(255, 110, 90, 240);
            fillColor = IM_COL32(180, 60, 50, 60);
        }
        else if (obj.primitiveType == PrimitiveType::ArchWindow)
        {
            outlineColor = IM_COL32(80, 200, 245, 240);
            fillColor = IM_COL32(50, 130, 180, 60);
        }
        else if (obj.primitiveType == PrimitiveType::ArchStair)
        {
            outlineColor = IM_COL32(240, 210, 80, 240);
            fillColor = IM_COL32(160, 140, 40, 60);
        }
        else if (obj.primitiveType == PrimitiveType::ArchRoof)
        {
            outlineColor = IM_COL32(235, 120, 60, 240);
            fillColor = IM_COL32(170, 80, 40, 60);
        }

        // Draw quad outline & subtle fill
        drawList->AddQuadFilled(s0, s1, s2, s3, fillColor);
        drawList->AddQuad(s0, s1, s2, s3, outlineColor, dp(0.7f));

        // Centerline
        utils::math::Vec3f mLeft = model * utils::math::Vec3f{-hw, 0.01f, 0.0f};
        utils::math::Vec3f mRight = model * utils::math::Vec3f{hw, 0.01f, 0.0f};
        ImVec2 smL = projectToScreen(mLeft);
        ImVec2 smR = projectToScreen(mRight);
        drawList->AddLine(smL, smR, IM_COL32(120, 190, 255, 180), dp(0.5f));

        // Dimension callout at center
        if (len >= 0.40f)
        {
            ImVec2 smMid = ImVec2((smL.x + smR.x) * 0.5f, (smL.y + smR.y) * 0.5f);
            char dimStr[32];
            snprintf(dimStr, sizeof(dimStr), "%.2f m", len);

            // Label box sized from the text
            const ImVec2 dimSize = ImGui::CalcTextSize(dimStr);
            const ImVec2 dimPad(dp(2.0f), dp(1.0f));
            drawList->AddRectFilled(ImVec2(smMid.x - dimSize.x * 0.5f - dimPad.x,
                                           smMid.y - dimSize.y * 0.5f - dimPad.y),
                                    ImVec2(smMid.x + dimSize.x * 0.5f + dimPad.x,
                                           smMid.y + dimSize.y * 0.5f + dimPad.y),
                                    IM_COL32(15, 20, 30, 220), dp(1.4f));
            drawList->AddText(ImVec2(smMid.x - dimSize.x * 0.5f, smMid.y - dimSize.y * 0.5f),
                              IM_COL32(90, 240, 140, 255), dimStr);
        }

        // Door Swing Arc for ArchDoor
        if (obj.primitiveType == PrimitiveType::ArchDoor)
        {
            float dw = obj.params.doorWidth > 0.1f ? obj.params.doorWidth : 0.90f;
            std::vector<ImVec2> arcScreenPts;
            for (int a = 0; a <= 16; ++a)
            {
                float rad = (static_cast<float>(a) / 16.0f) * 1.570796f;  // 0 to 90 deg
                utils::math::Vec3f ptLocal = {-dw * 0.5f + dw * std::sin(rad), 0.01f,
                                              dw * std::cos(rad)};
                arcScreenPts.push_back(projectToScreen(model * ptLocal));
            }
            drawList->AddPolyline(arcScreenPts.data(), static_cast<int>(arcScreenPts.size()),
                                  IM_COL32(255, 80, 80, 255), false, dp(0.7f));
        }

        // Layer Badge
        const char* layerBadge = "A-WALL";
        if (obj.primitiveType == PrimitiveType::ArchDoor)
            layerBadge = "A-DOOR";
        else if (obj.primitiveType == PrimitiveType::ArchWindow)
            layerBadge = "A-WIND";
        else if (obj.primitiveType == PrimitiveType::ArchStair)
            layerBadge = "A-STAIR";
        else if (obj.primitiveType == PrimitiveType::ArchRoof)
            layerBadge = "A-ROOF";

        const ImVec2 badgeSize = ImGui::CalcTextSize(layerBadge);
        const float badgePad = dp(1.0f);
        drawList->AddRectFilled(ImVec2(s0.x - badgePad, s0.y - badgeSize.y - badgePad * 2.0f),
                                ImVec2(s0.x + badgeSize.x + badgePad * 2.0f, s0.y),
                                IM_COL32(20, 30, 45, 200), dp(1.0f));
        drawList->AddText(ImVec2(s0.x + badgePad, s0.y - badgeSize.y - badgePad),
                          IM_COL32(200, 220, 250, 240), layerBadge);
    }
}

CADApp::FloatTarget CADApp::paramTarget(size_t objIndex, float PrimitiveParams::*field)
{
    return [this, objIndex, field]() -> float*
    { return objIndex < m_objects.size() ? &(m_objects[objIndex].params.*field) : nullptr; };
}

CADApp::IntTarget CADApp::paramTarget(size_t objIndex, int PrimitiveParams::*field)
{
    return [this, objIndex, field]() -> int*
    { return objIndex < m_objects.size() ? &(m_objects[objIndex].params.*field) : nullptr; };
}

CADApp::Vec3Target CADApp::objectTarget(size_t objIndex, utils::math::Vec3f SceneObject::*field)
{
    return [this, objIndex, field]() -> utils::math::Vec3f*
    { return objIndex < m_objects.size() ? &(m_objects[objIndex].*field) : nullptr; };
}

// SameLine() if an item of width `nextW` still fits on the current line, else start a new line
static void sameLineOrWrap(float nextW)
{
    ImGui::SameLine();
    if (ImGui::GetContentRegionAvail().x < nextW)
        ImGui::NewLine();
}

// CollapsingHeader whose title wraps inside the header when it is wider than the window (a long
// title at a large UI size would otherwise widen the window content). Same ID as
// ImGui::CollapsingHeader(label), so the open state is shared.
static bool sectionHeader(const char* label, ImGuiTreeNodeFlags flags = 0)
{
    const ImGuiStyle& st = ImGui::GetStyle();
    const float textX = ImGui::GetFontSize() + st.FramePadding.x * 3.0f;  // arrow + spacing
    const float avail = ImGui::GetContentRegionAvail().x;
    if (textX + ImGui::CalcTextSize(label, nullptr, true).x + st.FramePadding.x <= avail)
        return ImGui::CollapsingHeader(label, flags);

    const ImGuiID id = ImGui::GetID(label);
    const bool open =
        ImGui::TreeNodeBehavior(id, flags | ImGuiTreeNodeFlags_CollapsingHeader, "##");
    const ImVec2 rmin = ImGui::GetItemRectMin();
    const ImVec2 rmax = ImGui::GetItemRectMax();
    const float wrapW = std::max(1.0f, (rmax.x - rmin.x) - textX - st.FramePadding.x);
    const char* labelEnd = ImGui::FindRenderedTextEnd(label);
    const ImVec2 ts = ImGui::CalcTextSize(label, labelEnd, false, wrapW);
    ImGui::GetWindowDrawList()->AddText(ImGui::GetFont(), ImGui::GetFontSize(),
                                        ImVec2(rmin.x + textX, (rmin.y + rmax.y - ts.y) * 0.5f),
                                        ImGui::GetColorU32(ImGuiCol_Text), label, labelEnd, wrapW);
    return open;
}

// Checkbox whose label wraps when it is wider than the window; tapping the text still toggles it
static bool wrapCheckbox(const char* label, bool* v)
{
    const ImGuiStyle& st = ImGui::GetStyle();
    const float boxW = ImGui::GetFrameHeight() + st.ItemInnerSpacing.x;
    if (boxW + ImGui::CalcTextSize(label, nullptr, true).x <= ImGui::GetContentRegionAvail().x)
        return ImGui::Checkbox(label, v);

    ImGui::PushID(label);
    bool changed = ImGui::Checkbox("##box", v);
    ImGui::PopID();
    ImGui::SameLine(0.0f, st.ItemInnerSpacing.x);
    ImGui::AlignTextToFramePadding();
    ImGui::PushTextWrapPos(0.0f);
    ImGui::TextUnformatted(label, ImGui::FindRenderedTextEnd(label));
    ImGui::PopTextWrapPos();
    if (ImGui::IsItemClicked())
    {
        *v = !*v;
        changed = true;
    }
    return changed;
}

// Combo wide enough for its longest option; the label goes on its own line when it doesn't fit
// beside the combo
static bool fittedCombo(const char* label, int* current, const char* const items[], int count)
{
    const ImGuiStyle& st = ImGui::GetStyle();
    float itemsW = 0.0f;
    for (int i = 0; i < count; ++i)
        itemsW = std::max(itemsW, ImGui::CalcTextSize(items[i]).x);
    const float comboW = itemsW + st.FramePadding.x * 2.0f + ImGui::GetFrameHeight();
    const float labelW = ImGui::CalcTextSize(label, nullptr, true).x;
    const float avail = ImGui::GetContentRegionAvail().x;
    if (std::max(comboW, avail * 0.6f) + st.ItemInnerSpacing.x + labelW <= avail)
    {
        ImGui::SetNextItemWidth(avail - st.ItemInnerSpacing.x - labelW);
        return ImGui::Combo(label, current, items, count);
    }
    ImGui::TextUnformatted(label, ImGui::FindRenderedTextEnd(label));
    ImGui::SetNextItemWidth(-FLT_MIN);
    ImGui::PushID(label);
    bool changed = ImGui::Combo("##combo", current, items, count);
    ImGui::PopID();
    return changed;
}

// Full-width button whose label breaks onto more lines when it is wider than the button. The
// "###" suffix keeps the widget ID equal to the original label.
static bool fillButton(const char* label)
{
    const char* labelEnd = ImGui::FindRenderedTextEnd(label);
    const float maxW = ImGui::GetContentRegionAvail().x - ImGui::GetStyle().FramePadding.x * 2.0f;
    if (ImGui::CalcTextSize(label, labelEnd).x <= maxW)
        return ImGui::Button(label, ImVec2(-1.0f, 0.0f));

    std::string wrapped;
    std::string line;
    const std::string text(label, labelEnd);
    size_t pos = 0;
    while (pos < text.size())
    {
        size_t next = text.find(' ', pos);
        std::string word =
            text.substr(pos, next == std::string::npos ? std::string::npos : next - pos);
        std::string candidate = line.empty() ? word : line + " " + word;
        if (!line.empty() && ImGui::CalcTextSize(candidate.c_str()).x > maxW)
        {
            wrapped += line + "\n";
            line = word;
        }
        else
        {
            line = candidate;
        }
        pos = next == std::string::npos ? text.size() : next + 1;
    }
    wrapped += line;
    wrapped += "###";
    wrapped += label;
    return ImGui::Button(wrapped.c_str(), ImVec2(-1.0f, 0.0f));
}

static float buttonWidth(const char* label)
{
    return ImGui::CalcTextSize(label, nullptr, true).x + ImGui::GetStyle().FramePadding.x * 2.0f;
}

static float checkboxWidth(const char* label)
{
    return ImGui::GetFrameHeight() + ImGui::GetStyle().ItemInnerSpacing.x +
           ImGui::CalcTextSize(label, nullptr, true).x;
}

// Width of a value box that can show any of `texts` without clipping
static float valueBoxWidth(std::initializer_list<const char*> texts)
{
    float w = 0.0f;
    for (const char* t : texts)
        w = std::max(w, ImGui::CalcTextSize(t).x);
    return w + ImGui::GetStyle().FramePadding.x * 2.0f;
}

// [label]  [-][value][+], right-aligned; moves to its own line when label + control don't fit.
// widestText is the longest string the value can show (sizes the value box).
CADApp::StepperAction CADApp::drawStepperRow(const char* label, const char* valueText,
                                             const char* widestText)
{
    StepperAction action = StepperAction::None;
    ImGui::PushID(label);

    const float btnW = touchTarget();
    const float valW = valueBoxWidth({valueText, widestText});
    const float spacing = ImGui::GetStyle().ItemSpacing.x;
    const float controlW = btnW * 2.0f + valW + spacing * 2.0f;

    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(label);

    const float rightEdge = ImGui::GetWindowContentRegionMax().x;
    const float targetX = std::max(ImGui::GetCursorStartPos().x, rightEdge - controlW);
    ImGui::SameLine();
    if (ImGui::GetCursorPosX() <= targetX)
    {
        ImGui::SetCursorPosX(targetX);
    }
    else
    {
        ImGui::NewLine();  // label too wide: control on the next line, right-aligned
        ImGui::SetCursorPosX(targetX);
    }

    // [-] hold-repeat stepper
    ImGui::PushItemFlag(ImGuiItemFlags_ButtonRepeat, true);
    if (ImGui::Button("-##dec", ImVec2(btnW, 0.0f)))
    {
        action = StepperAction::Decrement;
    }
    if (ImGui::IsItemActivated())
    {
        pushUndoState();
    }
    ImGui::PopItemFlag();

    ImGui::SameLine();

    // [ value ] Direct-type button
    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.18f, 0.22f, 0.30f, 1.0f));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.25f, 0.35f, 0.50f, 1.0f));
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(0.12f, 0.16f, 0.22f, 1.0f));
    if (ImGui::Button(valueText, ImVec2(valW, 0.0f)))
    {
        action = StepperAction::OpenKeypad;
    }
    ImGui::PopStyleColor(3);

    ImGui::SameLine();

    // [+] hold-repeat stepper
    ImGui::PushItemFlag(ImGuiItemFlags_ButtonRepeat, true);
    if (ImGui::Button("+##inc", ImVec2(btnW, 0.0f)))
    {
        action = StepperAction::Increment;
    }
    if (ImGui::IsItemActivated())
    {
        pushUndoState();
    }
    ImGui::PopItemFlag();

    ImGui::PopID();
    return action;
}

bool CADApp::drawNumericControl(const char* label, float* value, float step, float minVal,
                                float maxVal, const char* format, std::function<void()> onChanged)
{
    return drawNumericControl(label, FloatTarget([value]() { return value; }), step, minVal, maxVal,
                              format, std::move(onChanged));
}

bool CADApp::drawNumericControl(const char* label, FloatTarget target, float step, float minVal,
                                float maxVal, const char* format, std::function<void()> onChanged)
{
    float* value = target ? target() : nullptr;
    if (!value)
        return false;

    char valBuf[32];
    char minBuf[32];
    char maxBuf[32];
    snprintf(valBuf, sizeof(valBuf), format, *value);
    snprintf(minBuf, sizeof(minBuf), format, minVal);
    snprintf(maxBuf, sizeof(maxBuf), format, maxVal);
    const char* widest = std::strlen(minBuf) > std::strlen(maxBuf) ? minBuf : maxBuf;

    bool changed = false;
    switch (drawStepperRow(label, valBuf, widest))
    {
    case StepperAction::Decrement:
        *value = std::max(*value - step, minVal);
        changed = true;
        break;
    case StepperAction::Increment:
        *value = std::min(*value + step, maxVal);
        changed = true;
        break;
    case StepperAction::OpenKeypad:
        openNumpad(label, *value, minVal, maxVal, *value, format,
                   [target, onChanged](float v)
                   {
                       if (float* p = target())
                       {
                           *p = v;
                           if (onChanged)
                               onChanged();
                       }
                   });
        break;
    case StepperAction::None:
        break;
    }

    if (changed && onChanged)
    {
        onChanged();
    }
    return changed;
}

bool CADApp::drawIntControl(const char* label, int* value, int step, int minVal, int maxVal,
                            std::function<void()> onChanged)
{
    return drawIntControl(label, IntTarget([value]() { return value; }), step, minVal, maxVal,
                          std::move(onChanged));
}

bool CADApp::drawIntControl(const char* label, IntTarget target, int step, int minVal, int maxVal,
                            std::function<void()> onChanged)
{
    int* value = target ? target() : nullptr;
    if (!value)
        return false;

    char valBuf[32];
    char minBuf[32];
    char maxBuf[32];
    snprintf(valBuf, sizeof(valBuf), "%d", *value);
    snprintf(minBuf, sizeof(minBuf), "%d", minVal);
    snprintf(maxBuf, sizeof(maxBuf), "%d", maxVal);
    const char* widest = std::strlen(minBuf) > std::strlen(maxBuf) ? minBuf : maxBuf;

    bool changed = false;
    switch (drawStepperRow(label, valBuf, widest))
    {
    case StepperAction::Decrement:
        *value = std::max(*value - step, minVal);
        changed = true;
        break;
    case StepperAction::Increment:
        *value = std::min(*value + step, maxVal);
        changed = true;
        break;
    case StepperAction::OpenKeypad:
        openNumpad(label, static_cast<float>(*value), static_cast<float>(minVal),
                   static_cast<float>(maxVal), static_cast<float>(*value), "%.0f",
                   [target, onChanged](float v)
                   {
                       if (int* p = target())
                       {
                           *p = static_cast<int>(std::lround(v));
                           if (onChanged)
                               onChanged();
                       }
                   });
        break;
    case StepperAction::None:
        break;
    }

    if (changed && onChanged)
    {
        onChanged();
    }
    return changed;
}

bool CADApp::drawVec3Control(const char* label, Vec3Target target, float step, float minVal,
                             float maxVal, float resetVal, std::function<void()> onChanged)
{
    utils::math::Vec3f* vec = target ? target() : nullptr;
    if (!vec)
        return false;

    bool changed = false;
    ImGui::PushID(label);

    ImGui::AlignTextToFramePadding();
    ImGui::Text("%s", label);
    ImGui::SameLine();
    if (ImGui::SmallButton("Reset"))
    {
        pushUndoState();
        vec->x = resetVal;
        vec->y = resetVal;
        vec->z = resetVal;
        changed = true;
    }

    struct AxisInfo
    {
        const char* name;
        float utils::math::Vec3f::*field;
        ImVec4 col;
    };
    const AxisInfo axes[3] = {
        {"X", &utils::math::Vec3f::x, ImVec4(1.0f, 0.40f, 0.40f, 1.0f)},
        {"Y", &utils::math::Vec3f::y, ImVec4(0.40f, 1.0f, 0.40f, 1.0f)},
        {"Z", &utils::math::Vec3f::z, ImVec4(0.40f, 0.65f, 1.0f, 1.0f)},
    };
    const char* fmt = (maxVal > 100.0f) ? "%.0f" : "%.2f";

    // Value box wide enough for any value in range (and the current ones)
    char minBuf[32];
    char maxBuf[32];
    char curBuf[3][32];
    snprintf(minBuf, sizeof(minBuf), fmt, minVal);
    snprintf(maxBuf, sizeof(maxBuf), fmt, maxVal);
    for (int i = 0; i < 3; ++i)
        snprintf(curBuf[i], sizeof(curBuf[i]), fmt, (*vec).*axes[i].field);
    const float btnW = touchTarget();
    const float gap = dp(2.0f);
    const float valW = valueBoxWidth({minBuf, maxBuf, curBuf[0], curBuf[1], curBuf[2]});
    const float letterW = ImGui::CalcTextSize("X").x;
    const float groupW = letterW + btnW * 2.0f + valW + gap * 3.0f;
    const float cellPad = ImGui::GetStyle().CellPadding.x * 2.0f;
    const bool oneRow = groupW * 3.0f + cellPad * 3.0f <= ImGui::GetContentRegionAvail().x;

    // [letter][-][value][+] for one axis
    auto drawAxis = [&](int i)
    {
        float& axisVal = (*vec).*axes[i].field;
        ImGui::PushID(axes[i].name);

        // Colored axis letter
        ImGui::PushStyleColor(ImGuiCol_Text, axes[i].col);
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(axes[i].name);
        ImGui::PopStyleColor();

        ImGui::SameLine(0.0f, gap);

        // [-] button
        ImGui::PushItemFlag(ImGuiItemFlags_ButtonRepeat, true);
        if (ImGui::Button("-##dec", ImVec2(btnW, 0.0f)))
        {
            axisVal -= step;
            if (axisVal < minVal)
                axisVal = minVal;
            changed = true;
        }
        if (ImGui::IsItemActivated())
        {
            pushUndoState();
        }
        ImGui::PopItemFlag();

        ImGui::SameLine(0.0f, gap);

        // [ val ] direct-type button (fills a stretched table cell)
        char valBuf[32];
        snprintf(valBuf, sizeof(valBuf), fmt, axisVal);
        float boxW = std::max(valW, ImGui::GetContentRegionAvail().x - btnW - gap);
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.18f, 0.22f, 0.30f, 1.0f));
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.25f, 0.35f, 0.50f, 1.0f));
        ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(0.12f, 0.16f, 0.22f, 1.0f));
        if (ImGui::Button(valBuf, ImVec2(boxW, 0.0f)))
        {
            std::string fullTitle = std::string(label) + " " + axes[i].name;
            openNumpad(fullTitle.c_str(), axisVal, minVal, maxVal, resetVal, fmt,
                       [target, field = axes[i].field, onChanged](float v)
                       {
                           if (utils::math::Vec3f* p = target())
                           {
                               (*p).*field = v;
                               if (onChanged)
                                   onChanged();
                           }
                       });
        }
        ImGui::PopStyleColor(3);

        ImGui::SameLine(0.0f, gap);

        // [+] button
        ImGui::PushItemFlag(ImGuiItemFlags_ButtonRepeat, true);
        if (ImGui::Button("+##inc", ImVec2(btnW, 0.0f)))
        {
            axisVal += step;
            if (axisVal > maxVal)
                axisVal = maxVal;
            changed = true;
        }
        if (ImGui::IsItemActivated())
        {
            pushUndoState();
        }
        ImGui::PopItemFlag();

        ImGui::PopID();
    };

    if (oneRow && ImGui::BeginTable("##vec3tbl", 3, ImGuiTableFlags_SizingStretchSame))
    {
        for (int i = 0; i < 3; ++i)
        {
            ImGui::TableNextColumn();
            drawAxis(i);
        }
        ImGui::EndTable();
    }
    else if (!oneRow)
    {
        // Too narrow for three groups: one axis per row
        for (int i = 0; i < 3; ++i)
            drawAxis(i);
    }

    ImGui::PopID();

    if (changed && onChanged)
    {
        onChanged();
    }
    return changed;
}

void CADApp::renderHelpWindow()
{
    // First launch fills the UI area; afterwards the user's position/size (imgui.ini) is kept,
    // clamped to the UI area every frame
    const ImVec2 areaMin = uiAreaMin();
    const ImVec2 areaMax = uiAreaMax();
    const ImVec2 areaSize(areaMax.x - areaMin.x, areaMax.y - areaMin.y);
    ImGui::SetNextWindowPos(areaMin, ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowSize(areaSize, ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowSizeConstraints(
        ImVec2(std::min(dp(140.0f), areaSize.x), std::min(dp(107.0f), areaSize.y)), areaSize);
    ImGui::SetNextWindowBgAlpha(0.96f);
    ImGui::SetNextWindowCollapsed(false, ImGuiCond_Always);

    if (!ImGui::Begin("MobileCAD Help & User Guide", &m_showHelpWindow,
                      ImGuiWindowFlags_NoCollapse))
    {
        ImGui::End();
        return;
    }

    keepCurrentWindowOnScreen();

    ImGui::PushTextWrapPos(0.0f);

    // Header & Quick Close Button (right-aligned; own line when the title leaves no room)
    float closeBtnW =
        ImGui::CalcTextSize("Close Guide").x + ImGui::GetStyle().FramePadding.x * 2.0f;
    float rightEdge = ImGui::GetWindowContentRegionMax().x;
    float closeTargetX = rightEdge - closeBtnW;
    const char* helpTitle = "MobileCAD Studio v1.2.0 - In-App User Guide";
    if (ImGui::GetCursorPosX() + ImGui::CalcTextSize(helpTitle).x +
            ImGui::GetStyle().ItemSpacing.x <=
        closeTargetX)
    {
        ImGui::TextColored(ImVec4(0.35f, 0.85f, 1.0f, 1.0f), "%s", helpTitle);
        ImGui::SameLine(closeTargetX);
    }
    else
    {
        ImGui::TextColored(ImVec4(0.35f, 0.85f, 1.0f, 1.0f), "%s", helpTitle);
        ImGui::SetCursorPosX(std::max(ImGui::GetCursorPosX(), closeTargetX));
    }
    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.75f, 0.20f, 0.20f, 0.90f));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.88f, 0.28f, 0.28f, 1.0f));
    if (ImGui::SmallButton("Close Guide"))
    {
        m_showHelpWindow = false;
    }
    ImGui::PopStyleColor(2);

    ImGui::TextColored(
        ImVec4(0.75f, 0.78f, 0.82f, 1.0f),
        "Complete guide to touch navigation, precision numpad, CSG booleans, S-Pen sketching, "
        "PBR materials, caliper, and 3D export.");
    ImGui::Separator();

    // Toggle: [x] Expand All Sections
    wrapCheckbox("Expand All Sections (Continuous Scroll)", &m_helpExpandAll);
    sameLineOrWrap(ImGui::CalcTextSize("| Category Tabs:").x);
    ImGui::TextDisabled("| Category Tabs:");

    const char* tabNames[] = {"1. Viewport",     "2. UI & Numpad",    "3. Assembly",
                              "4. CSG Booleans", "5. 2D Sketch",      "6. Materials",
                              "7. 3D Caliper",   "8. Files / Export", "9. Arch BIM & STEP"};

    if (!m_helpExpandAll)
    {
        float contentW = ImGui::GetContentRegionAvail().x;
        float spacingX = ImGui::GetStyle().ItemSpacing.x;
        // As many columns (3 max) as fit the longest tab label without clipping
        float labelW = 0.0f;
        for (const char* name : tabNames)
            labelW = std::max(labelW, ImGui::CalcTextSize(name).x);
        labelW += ImGui::GetStyle().FramePadding.x * 2.0f;
        int cols = 3;
        while (cols > 1 && (contentW - spacingX * (cols - 1)) / cols < labelW)
            --cols;
        float btnW3 = (contentW - spacingX * (cols - 1)) / cols;
        for (int i = 0; i < 9; ++i)
        {
            if (i % cols != 0)
            {
                ImGui::SameLine();
            }
            bool isCurrent = (m_helpTab == i);
            if (isCurrent)
            {
                ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.20f, 0.50f, 0.85f, 1.0f));
                ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.0f, 1.0f, 1.0f, 1.0f));
            }
            else
            {
                ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.18f, 0.22f, 0.28f, 0.9f));
                ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.80f, 0.85f, 0.90f, 1.0f));
            }
            if (ImGui::Button(tabNames[i], ImVec2(btnW3, 0.0f)))
            {
                m_helpTab = i;
            }
            ImGui::PopStyleColor(2);
        }
        ImGui::Separator();
    }

    auto bulletItem = [this](const char* heading, const char* body)
    {
        ImGui::Bullet();
        ImGui::TextColored(ImVec4(0.40f, 0.85f, 1.0f, 1.0f), "%s", heading);
        ImGui::Indent(dp(8.0f));
        ImGui::TextWrapped("%s", body);
        ImGui::Unindent(dp(8.0f));
        ImGui::Spacing();
    };

    auto renderSection0 = [&]()
    {
        ImGui::TextColored(ImVec4(0.35f, 0.85f, 1.0f, 1.0f),
                           "1. 3D Viewport Navigation & Touch Gestures");
        ImGui::Separator();
        ImGui::Spacing();

        bulletItem(
            "1-Finger Drag (Touch & S-Pen)",
            "Orbit camera around the scene origin using smooth spherical Arcball kinematics. "
            "S-Pen tip offers sub-pixel rotational control for inspecting tight mechanical "
            "assemblies.");

        bulletItem(
            "2-Finger Pinch",
            "Smooth, logarithmic zoom in and out. Maintains steady sensitivity from close-up "
            "millimeter details to expansive multi-part scenes.");

        bulletItem("2-Finger Slide / Drag",
                   "Pan camera focus point along the camera-relative viewing plane.");

        bulletItem(
            "Single Tap in 3D Space",
            "High-precision ray casting. Tapping any 3D solid or surface selects it, highlights "
            "its geometry, and populates the inspector. Tapping empty background space clears "
            "selection.");

        bulletItem("Camera Presets (Reset, Iso, Front, Top, Right)",
                   "Instant 1-tap alignment to canonical engineering projections. 'Reset' restores "
                   "the default 45-deg isometric view.");

        bulletItem(
            "Interactive Compass Gizmo",
            "Real-time 3D orientation indicator pinned at the top-right corner. Shows red (X), "
            "green (Y), and blue (Z) axes rotating synchronously with the viewport camera.");
    };

    auto renderSection1 = [&]()
    {
        ImGui::TextColored(ImVec4(0.35f, 0.85f, 1.0f, 1.0f),
                           "2. Precise Numeric Steppers, Direct Typing & Undo / Redo");
        ImGui::Separator();
        ImGui::Spacing();

        bulletItem("Dual Fine & Coarse Steppers",
                   "Every dimension and transform features [-] / [+] steppers for fine adjustments "
                   "and [--] / [++] for coarse 10x steps.");

        bulletItem("Long-Press Hold-to-Repeat",
                   "Press and hold any stepper button to continuously scroll values without "
                   "exhausting finger taps.");

        bulletItem("On-Screen Touch Numpad",
                   "Tap directly on any numeric value box (e.g. [ 1.20 ]) to open the full "
                   "on-screen keypad. "
                   "Features digits 0-9, decimal point [.], +/- sign toggle, backspace [<-], "
                   "[Clear], and [OK]. "
                   "Inputs are automatically clamped to valid mathematical bounds.");

        bulletItem(
            "Zero-Lag Undo / Redo History Stack",
            "20-level non-blocking CPU history snapshots. Every transform, geometry change, "
            "boolean cut/union, "
            "sketch point, and material assignment is fully reversible via [< Undo] and [Redo >].");
    };

    auto renderSection2 = [&]()
    {
        ImGui::TextColored(ImVec4(0.35f, 0.85f, 1.0f, 1.0f),
                           "3. Multi-Part Scene Assembly & 3D Transforms");
        ImGui::Separator();
        ImGui::Spacing();

        bulletItem(
            "Parametric Solids",
            "Choose from Box, Cylinder, Cone, Sphere, Torus, or Extruded/Revolved 2D profiles. "
            "Configure dimensions and tap [+ Add Part] to instantiate a new part in the scene.");

        bulletItem("Part Hierarchy & Selection",
                   "Switch active parts using the dropdown selector, parts list, or direct 3D "
                   "ray-cast viewport tap.");

        bulletItem("Duplicate & Delete",
                   "[Duplicate Part] clones the selected part with all transforms, materials, and "
                   "geometry with a slight offset. "
                   "[Delete Part] removes it from the scene (fully recoverable via Undo).");

        bulletItem("3D Spatial Transforms",
                   "Full 9-DOF positioning (X, Y, Z in units), Euler rotation (Pitch, Yaw, Roll in "
                   "degrees), and uniform or non-uniform scaling (X, Y, Z).");

        bulletItem("Multi-Select Tap Mode",
                   "Check [x] Multi-Select Tap Mode to select multiple solids simultaneously in "
                   "the viewport for batch transforms or boolean grouping.");
    };

    auto renderSection3 = [&]()
    {
        ImGui::TextColored(ImVec4(0.35f, 0.85f, 1.0f, 1.0f),
                           "4. Constructive Solid Geometry (Boolean Subtract & Union)");
        ImGui::Separator();
        ImGui::Spacing();

        bulletItem("Solid (+ve) vs Cutter (-ve Hologram)",
                   "Solids (+ve) render with opaque PBR shading. Cutters (-ve) render as "
                   "translucent ruby hologram ghosts "
                   "(alpha = 0.38) with wireframe contours so you can position drill cavities and "
                   "slots inside solid bodies with sub-millimeter precision.");

        bulletItem(
            "Step-by-Step CSG Subtract (Drilling / Hollowing)",
            "1. Add or select your base solid part (marked +ve Solid).\n"
            "2. Add your cutting tool (e.g. a Cylinder or custom shape).\n"
            "3. Check [x] Negative Cutter (-ve) on the cutter part; it turns into a ruby ghost.\n"
            "4. Position and rotate the cutter intersecting the base solid.\n"
            "5. Select the base solid, then tap [ Apply CSG Subtract ].\n"
            "6. The cutter volume is carved out with clean manifold boundaries and auto-split "
            "crease normals.");

        bulletItem("CSG Union & Assembly Grouping",
                   "Select multiple touching parts and tap [ Union / Group ] to weld them into a "
                   "single watertight solid. "
                   "If parts do not touch, they are grouped into a compound assembly preserving "
                   "individual transforms.");
    };

    auto renderSection4 = [&]()
    {
        ImGui::TextColored(ImVec4(0.35f, 0.85f, 1.0f, 1.0f),
                           "5. 2D S-Pen Sketching, Extrude (Bevel/Chamfer) & 3D Revolve");
        ImGui::Separator();
        ImGui::Spacing();

        bulletItem("Sketch Mode Activation",
                   "Tap [ Sketch Mode: OFF -> ON ] to lock the viewport to an overhead 2D drafting "
                   "plane with coordinate grid snapping.");

        bulletItem("9 Specialized 2D Drafting Tools",
                   "- Polyline: Tap points to construct sharp mechanical polygons.\n"
                   "- Freehand: Natural drawing with S-Pen or finger; automatically filters jitter "
                   "and welds points.\n"
                   "- Smooth Curve: Closed Catmull-Rom spline evaluating smooth tangent curvature "
                   "through control points.\n"
                   "- Wave: Parametric sinusoidal undulating curve for heat sinks, grips, and "
                   "corrugated structures.\n"
                   "- Circle / Ellipse: Parametric circular cross-sections with configurable "
                   "radius and segment resolution.\n"
                   "- Square / Rectangle / Triangle: Standard geometric profiles with configurable "
                   "dimensions.");

        bulletItem("3D Extrusion with Bevel / Chamfer",
                   "Set Extrude Height to pull 2D sketch into a 3D solid prism. Configure Bevel "
                   "Width and Bevel Segments to apply "
                   "smooth rounded fillets or angled chamfers along top and bottom edges. Tap [ "
                   "Extrude 2D Sketch to 3D Part ] to instantiate.");

        bulletItem("3D Revolve / Lathe Tool",
                   "Revolve 2D profile around a central lathe axis (0 to 360 deg). Configure "
                   "Revolve Angle, Radial Offset (distance from lathe axis), "
                   "and Angular Segments. Perfect for creating bottles, vases, pulleys, wheels, "
                   "shafts, and axisymmetric mechanical parts. "
                   "Tap [ Revolve Sketch to 3D Part ] to instantiate.");
    };

    auto renderSection5 = [&]()
    {
        ImGui::TextColored(ImVec4(0.35f, 0.85f, 1.0f, 1.0f),
                           "6. Studio PBR Materials & Per-Surface Customization");
        ImGui::Separator();
        ImGui::Spacing();

        bulletItem("Cook-Torrance GGX PBR Shading",
                   "Physically Based Rendering with GGX microfacet distribution, Schlick-Fresnel "
                   "approximation, and Smith geometric shadowing. "
                   "Realistic metallic specular highlights, camera-relative view reflections, and "
                   "roughness blur.");

        bulletItem("9 Industrial Material Presets",
                   "Default Aluminium, Stainless Steel (high-specular mirror sheen), Anodized "
                   "Titanium, Polished Brass / Gold, Chrome Finish, "
                   "Matte Red ABS, Gloss White PLA, Carbon Fiber / Polymer, and Safety Orange.");

        bulletItem("Whole Part vs Per-Surface Face Painting",
                   "By default, applying a preset coats the entire 3D part. Set target to "
                   "'Specific Surface / Face' to customize individual faces.");

        bulletItem("Direct 3D Face Picking",
                   "Check [x] Tap 3D Face to Pick Surface, then tap directly on any face in the 3D "
                   "viewport to inspect and paint only that surface "
                   "(e.g. paint cylinder caps different from cylinder walls, or highlight cut "
                   "surfaces after a CSG subtract).");
    };

    auto renderSection6 = [&]()
    {
        ImGui::TextColored(ImVec4(0.35f, 0.85f, 1.0f, 1.0f),
                           "7. 3D Surface Caliper & Point-to-Point Measurement");
        ImGui::Separator();
        ImGui::Spacing();

        bulletItem("Point-to-Point 3D Measurement",
                   "Tap [ Caliper: Measure 3D Distance ] to activate measurement mode. Tap any "
                   "surface or edge on your 3D parts to place "
                   "Point A (green marker). Tap another point on any part to place Point B (amber "
                   "marker).");

        bulletItem("Real-Time Floating 3D HUD Badge",
                   "Automatically draws a high-visibility dashed measurement line and floating "
                   "badge showing exact Euclidean distance (in mm / scene units).");

        bulletItem("Coordinate Deltas",
                   "Caliper displays delta X (dX), delta Y (dY), and delta Z (dZ) for precise "
                   "clearance checking.");

        bulletItem("Mesh Vertex Snap",
                   "Check [x] Snap to Mesh Vertices to snap caliper endpoints to the nearest "
                   "geometric mesh vertex for exact CAD dimension verification.");

        bulletItem("Clear Measurement", "Tap [ Clear Measurement ] to reset points anytime.");
    };

    auto renderSection7 = [&]()
    {
        ImGui::TextColored(ImVec4(0.35f, 0.85f, 1.0f, 1.0f),
                           "8. Project Serialization (.mcad) & STL / OBJ Import/Export");
        ImGui::Separator();
        ImGui::Spacing();

        bulletItem("Native .mcad Workspace Serialization",
                   "Save and load complete CAD multi-part assemblies, transforms, CSG negative "
                   "properties, sketch profiles, and custom PBR surface materials. "
                   "Saved directly in your application workspace for instant restoration across "
                   "app sessions.");

        bulletItem("Industry-Standard Mesh Export",
                   "- [ Export STL ]: Exports watertight Binary STL files ready for 3D slicing "
                   "software (Cura, PrusaSlicer, Bambu Studio) and CNC manufacturing.\n"
                   "- [ Export OBJ ]: Exports Wavefront .obj files including per-vertex normals "
                   "and material definitions for Blender, Maya, and game engines.");

        bulletItem("STL & OBJ Mesh Importer",
                   "Automatically scans device documents and downloads directories for .stl and "
                   ".obj files. Supports both Binary and ASCII STL files, "
                   "with automatic face normal generation and millimeter unit scaling. Imported "
                   "meshes become first-class scene objects capable of boolean CSG cutting, "
                   "transforms, and PBR painting.");
    };

    auto renderSection8 = [&]()
    {
        ImGui::TextColored(
            ImVec4(0.35f, 0.85f, 1.0f, 1.0f),
            "9. Architectural BIM Studio, ISO STEP AP214, DXF & .mcadx Super-Format");
        ImGui::Separator();
        ImGui::Spacing();

        bulletItem(
            "On-Screen Touch QWERTY File Naming",
            "Tap [ Edit File Name ] in the Save / Export menu to open the full Touch QWERTY "
            "keyboard modal. Features numbers, shift/caps toggle, backspace, clear, and name "
            "sanitization. All exports (.mcad, .mcadx, .stl, .obj, .step, .dxf) automatically use "
            "your custom name!");

        bulletItem(
            "Native ISO 10303-21 STEP AP214 Exporter",
            "Export true solid topological B-Reps (MANIFOLD_SOLID_BREP) directly from your Android "
            "device. Features standards-compliant AUTOMOTIVE_DESIGN AP214 schema, SI millimeter "
            "units, CLOSED_SHELL of ADVANCED_FACE entities with exact AXIS2_PLACEMENT_3D plane "
            "normals, and embedded PBR COLOUR_RGB styles. Compatible with FreeCAD, SolidWorks, "
            "Autodesk Fusion, Rhino, and CATIA.");

        bulletItem(
            "AutoCAD DXF Exporter (.dxf)",
            "Generates dual-format DXF files containing full 3D mesh geometry (3DFACE entities) "
            "AND projected 2D floorplan vectors (LINE walls, ARC door swings, and TEXT dimension "
            "annotations) organized across industry-standard CAD layers (A-WALL, A-DOOR, A-WIND, "
            "A-DIMS, 3D-MESH).");

        bulletItem(
            "Architectural BIM Element Generators",
            "Quickly stamp parametric architectural components:\n"
            "- ArchWall: Solid concrete/masonry wall segment (L, T, H).\n"
            "- ArchWallWithDoor: Wall with framed doorway cutout, jambs, header, and "
            "90-degree open door leaf.\n"
            "- ArchWallWithWindow: Wall with centered window cutout, timber frame, sill, and "
            "glazing pane.\n"
            "- ArchStaircase: Watertight parametric flight of stairs with customizable step "
            "count, rise, and run.\n"
            "- ArchRoof: Pitched gabled roof prism with eave overhangs.");

        bulletItem(
            "2D Continuous Wall Chain Tool",
            "Enable [x] Tap Ground to Draw Continuous Walls. Simply tap sequential points P0 -> P1 "
            "-> P2 on the ground plane; MobileCAD automatically computes lengths and orientations "
            "to spawn connected 3D wall segments in real time. Use [ Close Wall Loop ] to seal "
            "your floorplan perimeter.");

        bulletItem(
            "2D Blueprint Plan View Overlay",
            "Tap [ Toggle 2D Blueprint Plan View ] to snap the Arcball camera to a crisp Top-down "
            "view. MobileCAD renders 2D blueprint overlays with automatic wall length dimension "
            "tags (e.g. '4.00 m'), 90-degree door swing arcs, and CAD layer badges directly on the "
            "viewport canvas.");

        bulletItem("MobileCAD Extended Super-Format (.mcadx)",
                   "Next-generation spatial CAD container (MCADX100) with 16-byte chunk alignment "
                   "and CRC32 integrity check. Stores project metadata, author, grid scale, active "
                   "camera position/orientation, CAD layer table, parametric BIM properties, and "
                   "full Cook-Torrance PBR surface materials.");
    };

    if (m_helpExpandAll)
    {
        renderSection0();
        ImGui::Separator();
        renderSection1();
        ImGui::Separator();
        renderSection2();
        ImGui::Separator();
        renderSection3();
        ImGui::Separator();
        renderSection4();
        ImGui::Separator();
        renderSection5();
        ImGui::Separator();
        renderSection6();
        ImGui::Separator();
        renderSection7();
        ImGui::Separator();
        renderSection8();
    }
    else
    {
        switch (m_helpTab)
        {
        case 0:
            renderSection0();
            break;
        case 1:
            renderSection1();
            break;
        case 2:
            renderSection2();
            break;
        case 3:
            renderSection3();
            break;
        case 4:
            renderSection4();
            break;
        case 5:
            renderSection5();
            break;
        case 6:
            renderSection6();
            break;
        case 7:
            renderSection7();
            break;
        case 8:
            renderSection8();
            break;
        default:
            renderSection0();
            break;
        }
    }

    ImGui::Separator();
    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.20f, 0.50f, 0.85f, 0.90f));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.30f, 0.60f, 0.95f, 1.0f));
    if (ImGui::Button("[ Close Help Guide ]", ImVec2(-1.0f, 0.0f)))
    {
        m_showHelpWindow = false;
    }
    ImGui::PopStyleColor(2);

    ImGui::PopTextWrapPos();
    applyTouchDragScroll();
    ImGui::End();
}

void CADApp::renderImGui()
{
    if (m_backPressed)
    {
        // BACK closes the top popup, steps back in the exit flow, or starts the exit flow
        m_backPressed = false;
        ImGuiContext& g = *GImGui;
        if (ImGui::IsPopupOpen("Numeric Keypad"))
            m_numpadCloseRequested = true;
        else if (m_showKeyboardPopup)
            m_keyboardCloseRequested = true;
        else if (m_exitStep != ExitStep::None)
            exitStepBack();
        else if (!g.OpenPopupStack.empty())
            ImGui::ClosePopupToLevel(g.OpenPopupStack.Size - 1, true);
        else
            setExitStep(ExitStep::Ask);
    }

    renderCompassGizmo();
    renderCaliperOverlay();
    renderArchBlueprintOverlay();

    if (m_showHelpWindow)
    {
        renderHelpWindow();
    }

    if (!m_showMenu)
    {
        // Sleek floating [ + Open CAD Menu ] button below Android status bar
        ImGui::SetNextWindowPos(uiAreaMin(), ImGuiCond_Always);
        ImGui::SetNextWindowBgAlpha(0.85f);
        ImGuiWindowFlags toggleFlags =
            ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize |
            ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing |
            ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoMove;
        if (ImGui::Begin("##CADMenuToggle", nullptr, toggleFlags))
        {
            ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.18f, 0.45f, 0.75f, 0.95f));
            ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.25f, 0.55f, 0.88f, 1.0f));
            ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(0.12f, 0.35f, 0.60f, 1.0f));
            if (ImGui::Button("[ + Open CAD Menu ]", ImVec2(0.0f, touchTarget() * 1.25f)))
            {
                m_showMenu = true;
            }
            ImGui::PopStyleColor(3);
        }
        ImGui::End();
    }
    else
    {
        const ImVec2 areaMin = uiAreaMin();
        const ImVec2 areaMax = uiAreaMax();
        const float fullW = areaMax.x - areaMin.x;
        // Compact: narrow, but wide enough for the widest combo preview ("Default (Multi-Face)")
        const ImGuiStyle& menuStyle = ImGui::GetStyle();
        const float widestComboW = ImGui::CalcTextSize("Default (Multi-Face)").x +
                                   menuStyle.FramePadding.x * 2.0f + ImGui::GetFrameHeight();
        // ...and for the widest stepper: [-][360.0 deg][+] with touch-size buttons
        const float widestStepperW = touchTarget() * 2.0f + menuStyle.ItemSpacing.x * 2.0f +
                                     ImGui::CalcTextSize("360.0 deg").x +
                                     menuStyle.FramePadding.x * 2.0f;
        const float compactW =
            std::min(fullW, std::max(dp(185.0f), std::max(widestComboW, widestStepperW) +
                                                     menuStyle.WindowPadding.x * 2.0f +
                                                     menuStyle.ScrollbarSize));

        ImGui::SetNextWindowPos(areaMin, ImGuiCond_FirstUseEver);
        ImGui::SetNextWindowSize(ImVec2(fullW, 0.0f), ImGuiCond_FirstUseEver);
        ImGui::SetNextWindowSizeConstraints(
            ImVec2(std::min(dp(160.0f), fullW), std::min(dp(78.0f), areaMax.y - areaMin.y)),
            ImVec2(fullW, areaMax.y - areaMin.y));
        ImGui::SetNextWindowBgAlpha(0.92f);
        ImGui::SetNextWindowCollapsed(false, ImGuiCond_Always);  // a collapsed window can't resize
        // No horizontal scrollbar: every row wraps or sizes to the window width, and with the flag
        // ImGui widens the work rect to last frame's content, which defeats those fit checks
        if (ImGui::Begin("MobileCAD Studio", &m_showMenu, ImGuiWindowFlags_NoCollapse))
        {
            keepCurrentWindowOnScreen();
            // All text in the menu wraps at the window edge (narrow Compact / large UI sizes)
            ImGui::PushTextWrapPos(0.0f);

            // 1. Performance & Stats
            float fps = ImGui::GetIO().Framerate;
            uint32_t solidVerts = 0;
            uint32_t solidTris = 0;
            for (const auto& obj : m_objects)
            {
                solidVerts += static_cast<uint32_t>(obj.cpuVertices.size());
                solidTris += static_cast<uint32_t>(obj.cpuIndices.size() / 3);
            }
            uint32_t totalVerts = solidVerts;
            if (m_gridMesh && m_showGrid)
            {
                totalVerts += m_gridMesh->getVertexCount();
            }
            for (const auto& obj : m_objects)
            {
                if (obj.wireframeMesh && m_showWireframe)
                {
                    totalVerts += obj.wireframeMesh->getVertexCount();
                }
            }

            ImGui::TextColored(ImVec4(0.35f, 0.85f, 1.0f, 1.0f), "Vulkan 1.4 Native CAD");
            ImGui::SameLine();

            float rightEdge = ImGui::GetWindowContentRegionMax().x;
            auto smallBtnW = [](const char* text)
            { return ImGui::CalcTextSize(text).x + ImGui::GetStyle().FramePadding.x * 2.0f; };
            float hideBtnW = smallBtnW("Hide");
            float toggleBtnW = smallBtnW(m_fullWidth ? "Compact" : "Full Width");
            float helpBtnW = smallBtnW("? Help");
            float spacing = ImGui::GetStyle().ItemSpacing.x;
            float targetX = rightEdge - (hideBtnW + toggleBtnW + helpBtnW + spacing * 2.0f);

            if (ImGui::GetCursorPosX() < targetX)
            {
                ImGui::SameLine(targetX);
            }
            else
            {
                // Not enough room after the title: buttons on their own line, right-aligned
                ImGui::SameLine();
                ImGui::NewLine();
                ImGui::SetCursorPosX(std::max(ImGui::GetCursorStartPos().x, targetX));
            }

            ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.20f, 0.48f, 0.88f, 0.90f));
            ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.30f, 0.58f, 0.98f, 1.0f));
            if (ImGui::SmallButton("? Help"))
            {
                m_showHelpWindow = !m_showHelpWindow;
            }
            ImGui::PopStyleColor(2);

            sameLineOrWrap(toggleBtnW);
            if (ImGui::SmallButton(m_fullWidth ? "Compact" : "Full Width"))
            {
                m_fullWidth = !m_fullWidth;
                ImGui::SetWindowSize(ImVec2(m_fullWidth ? fullW : compactW, 0.0f));
            }

            sameLineOrWrap(hideBtnW);
            if (ImGui::SmallButton("Hide"))
            {
                m_showMenu = false;
            }

            ImGui::PushTextWrapPos(0.0f);  // wrap at the window edge on narrow/large-UI screens
            ImGui::Text("FPS: %.1f (%.2f ms/f) | %s", fps, 1000.0f / (fps > 0.0f ? fps : 60.0f),
                        m_vsync ? "120Hz VSync" : "Uncapped Benchmark");
            ImGui::Text("Assembly: %zu parts | %u tris (Total: %u)", m_objects.size(), solidTris,
                        totalVerts);
            ImGui::PopTextWrapPos();
            ImGui::Separator();

            // 2. View Presets (4 clean side-by-side buttons + Reset)
            ImGui::AlignTextToFramePadding();
            ImGui::Text("Camera Presets:");
            ImGui::SameLine();
            if (ImGui::SmallButton("Reset"))
            {
                m_camera.resetView();
            }

            float availW = ImGui::GetContentRegionAvail().x;
            spacing = ImGui::GetStyle().ItemSpacing.x;
            float presetBtnW = (availW - spacing * 3.0f) * 0.25f;
            // 4 across, or 2 x 2 when the labels don't fit a quarter width
            const bool presetsOneRow = buttonWidth("Front") <= presetBtnW;
            if (!presetsOneRow)
                presetBtnW = (availW - spacing) * 0.5f;

            if (ImGui::Button("Iso", ImVec2(presetBtnW, 0.0f)))
            {
                m_camera.setViewIso();
            }
            ImGui::SameLine();
            if (ImGui::Button("Top", ImVec2(presetBtnW, 0.0f)))
            {
                m_camera.setViewTop();
            }
            if (presetsOneRow)
                ImGui::SameLine();
            if (ImGui::Button("Front", ImVec2(presetBtnW, 0.0f)))
            {
                m_camera.setViewFront();
            }
            ImGui::SameLine();
            if (ImGui::Button("Right", ImVec2(presetBtnW, 0.0f)))
            {
                m_camera.setViewRight();
            }

            // Undo / Redo History Controls
            float historyBtnW = (availW - spacing) * 0.5f;
            std::string undoLabel = "< Undo (" + std::to_string(m_undoStack.size()) + ")";
            std::string redoLabel = "Redo (" + std::to_string(m_redoStack.size()) + ") >";

            // Latch before the buttons: undo()/redo() change the stacks mid-frame, and
            // Begin/EndDisabled must pair up
            const bool undoDisabled = m_undoStack.empty();
            const bool redoDisabled = m_redoStack.empty();
            if (undoDisabled)
                ImGui::BeginDisabled();
            if (ImGui::Button(undoLabel.c_str(), ImVec2(historyBtnW, 0.0f)))
            {
                undo();
            }
            if (undoDisabled)
                ImGui::EndDisabled();

            ImGui::SameLine();

            if (redoDisabled)
                ImGui::BeginDisabled();
            if (ImGui::Button(redoLabel.c_str(), ImVec2(historyBtnW, 0.0f)))
            {
                redo();
            }
            if (redoDisabled)
                ImGui::EndDisabled();

            // 3. Scene Assembly Section
            if (sectionHeader("Scene Assembly", ImGuiTreeNodeFlags_DefaultOpen))
            {
                if (ImGui::Button("+ Add Part"))
                {
                    pushUndoState();
                    SceneObject newObj;
                    newObj.name = "Part_" + std::to_string(m_objects.size() + 1);
                    newObj.position = {static_cast<float>(m_objects.size()) * 1.5f, 0.0f, 0.0f};
                    newObj.isSelected = true;
                    newObj.isNegative = false;
                    m_objects.push_back(std::move(newObj));
                    m_selectedIndex = static_cast<int>(m_objects.size() - 1);
                    rebuildObjectGeometry(static_cast<size_t>(m_selectedIndex));
                }
                sameLineOrWrap(buttonWidth("Duplicate"));
                if (ImGui::Button("Duplicate"))
                {
                    if (m_selectedIndex >= 0 &&
                        m_selectedIndex < static_cast<int>(m_objects.size()))
                    {
                        pushUndoState();
                        const auto& src = m_objects[m_selectedIndex];
                        SceneObject dup;
                        dup.name = src.name + "_copy";
                        dup.primitiveType = src.primitiveType;
                        dup.params = src.params;
                        dup.sketchPoints = src.sketchPoints;
                        dup.position = src.position + utils::math::Vec3f(0.8f, 0.0f, 0.8f);
                        dup.rotationDeg = src.rotationDeg;
                        dup.scale = src.scale;
                        dup.isSelected = true;
                        dup.isNegative = src.isNegative;
                        dup.localManifold = src.localManifold;
                        m_objects.push_back(std::move(dup));
                        m_selectedIndex = static_cast<int>(m_objects.size() - 1);
                        rebuildObjectGeometry(static_cast<size_t>(m_selectedIndex));
                    }
                }
                sameLineOrWrap(buttonWidth("Delete"));
                if (ImGui::Button("Delete"))
                {
                    if (m_selectedIndex >= 0 &&
                        m_selectedIndex < static_cast<int>(m_objects.size()))
                    {
                        pushUndoState();
                        m_objects.erase(m_objects.begin() + m_selectedIndex);
                        if (m_objects.empty())
                        {
                            m_selectedIndex = -1;
                        }
                        else if (m_selectedIndex >= static_cast<int>(m_objects.size()))
                        {
                            m_selectedIndex = static_cast<int>(m_objects.size()) - 1;
                        }
                    }
                }

                // Multi-select controls
                wrapCheckbox("Multi-Select Tap Mode", &m_multiSelectTapMode);
                sameLineOrWrap(buttonWidth("Select All"));
                if (ImGui::SmallButton("Select All"))
                {
                    for (auto& o : m_objects)
                        o.isSelected = true;
                }
                sameLineOrWrap(buttonWidth("Clear"));
                if (ImGui::SmallButton("Clear"))
                {
                    for (auto& o : m_objects)
                        o.isSelected = false;
                }

                if (!m_objects.empty())
                {
                    ImGui::Spacing();
                    float availW = ImGui::GetContentRegionAvail().x;
                    const float framePadX = ImGui::GetStyle().FramePadding.x * 2.0f;
                    float roleBtnW = std::max(ImGui::CalcTextSize("+ve Solid").x,
                                              ImGui::CalcTextSize("-ve Cut").x) +
                                     framePadX;
                    float checkW = ImGui::GetFrameHeight();  // checkbox is a square frame
                    float nameBtnW =
                        availW - (roleBtnW + checkW + ImGui::GetStyle().ItemSpacing.x * 2.0f);
                    // Too narrow for [x][name][role] on one line: role toggle goes under the name
                    const bool roleOnOwnLine = nameBtnW < dp(60.0f);
                    if (roleOnOwnLine)
                        nameBtnW = availW - (checkW + ImGui::GetStyle().ItemSpacing.x);

                    for (size_t i = 0; i < m_objects.size(); ++i)
                    {
                        auto& obj = m_objects[i];
                        ImGui::PushID(static_cast<int>(i));

                        // 1. Checkbox for multi-select
                        ImGui::Checkbox("##sel", &obj.isSelected);
                        ImGui::SameLine();

                        // 2. Selectable button for obj.name
                        bool isActive = (static_cast<int>(i) == m_selectedIndex);
                        if (isActive)
                        {
                            ImGui::PushStyleColor(ImGuiCol_Button,
                                                  ImVec4(0.20f, 0.48f, 0.85f, 1.0f));
                        }
                        if (ImGui::Button(obj.name.c_str(), ImVec2(nameBtnW, 0.0f)))
                        {
                            m_selectedIndex = static_cast<int>(i);
                            obj.isSelected = true;
                        }
                        if (isActive)
                        {
                            ImGui::PopStyleColor();
                        }
                        if (roleOnOwnLine)
                            ImGui::SetCursorPosX(ImGui::GetCursorPosX() + checkW +
                                                 ImGui::GetStyle().ItemSpacing.x);
                        else
                            ImGui::SameLine();

                        // 3. Role toggle: [+ve Solid] vs [-ve Cut]
                        if (obj.isNegative)
                        {
                            ImGui::PushStyleColor(ImGuiCol_Button,
                                                  ImVec4(0.80f, 0.25f, 0.20f, 0.95f));
                            ImGui::PushStyleColor(ImGuiCol_ButtonHovered,
                                                  ImVec4(0.90f, 0.35f, 0.30f, 1.0f));
                            if (ImGui::Button("-ve Cut", ImVec2(roleBtnW, 0.0f)))
                            {
                                obj.isNegative = false;
                                rebuildObjectGeometry(i);
                            }
                            ImGui::PopStyleColor(2);
                        }
                        else
                        {
                            ImGui::PushStyleColor(ImGuiCol_Button,
                                                  ImVec4(0.18f, 0.55f, 0.35f, 0.95f));
                            ImGui::PushStyleColor(ImGuiCol_ButtonHovered,
                                                  ImVec4(0.25f, 0.68f, 0.45f, 1.0f));
                            if (ImGui::Button("+ve Solid", ImVec2(roleBtnW, 0.0f)))
                            {
                                obj.isNegative = true;
                                rebuildObjectGeometry(i);
                            }
                            ImGui::PopStyleColor(2);
                        }

                        ImGui::PopID();
                    }

                    ImGui::Spacing();
                    ImGui::Separator();
                    ImGui::Spacing();

                    // Boolean & Assembly Action Bar: side by side if both labels fit, else
                    // stacked full width
                    float actionBtnW =
                        (ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x) * 0.5f;
                    const bool actionsFit =
                        std::max(ImGui::CalcTextSize("Apply Subtract (Cut -ve)").x,
                                 ImGui::CalcTextSize("Union / Group (+ve)").x) +
                            framePadX <=
                        actionBtnW;
                    if (!actionsFit)
                        actionBtnW = -1.0f;

                    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.70f, 0.20f, 0.25f, 0.95f));
                    ImGui::PushStyleColor(ImGuiCol_ButtonHovered,
                                          ImVec4(0.85f, 0.28f, 0.32f, 1.0f));
                    if (ImGui::Button("Apply Subtract (Cut -ve)", ImVec2(actionBtnW, 0.0f)))
                    {
                        applyCsgSubtract();
                    }
                    ImGui::PopStyleColor(2);

                    if (actionsFit)
                        ImGui::SameLine();

                    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.18f, 0.45f, 0.75f, 0.95f));
                    ImGui::PushStyleColor(ImGuiCol_ButtonHovered,
                                          ImVec4(0.25f, 0.55f, 0.88f, 1.0f));
                    if (ImGui::Button("Union / Group (+ve)", ImVec2(actionBtnW, 0.0f)))
                    {
                        applyUnionOrGroup();
                    }
                    ImGui::PopStyleColor(2);

                    if (!m_csgStatus.empty())
                    {
                        ImGui::Spacing();
                        ImGui::TextColored(ImVec4(0.40f, 0.95f, 0.55f, 1.0f), "%s",
                                           m_csgStatus.c_str());
                    }
                }
                else
                {
                    ImGui::TextDisabled("(Scene is empty — tap [+ Add Part] or 2D Sketch)");
                }
            }

            // 4. 2D Sketch & Extrude Section
            if (sectionHeader("2D Sketch & Extrude"))
            {
                wrapCheckbox("2D Sketch Mode (Tap/Draw Ground)", &m_sketchMode);
                sameLineOrWrap(buttonWidth("Top View"));
                if (ImGui::Button("Top View"))
                {
                    m_camera.setViewTop();
                }

                const char* toolNames[] = {
                    "Polyline (Tap)",     "Freehand (S-Pen Drag)", "Smooth Curve (Spline)",
                    "Wave (Sine Ribbon)", "Circle (Stamp)",        "Ellipse (Stamp)",
                    "Square (Stamp)",     "Rectangle (Stamp)",     "Triangle (Stamp)"};
                int currentTool = static_cast<int>(m_sketchTool);
                if (fittedCombo("Tool", &currentTool, toolNames, IM_ARRAYSIZE(toolNames)))
                {
                    m_sketchTool = static_cast<SketchTool>(currentTool);
                    rebuildSketchMesh();
                }

                if (m_sketchTool == SketchTool::Freehand)
                {
                    ImGui::TextColored(ImVec4(0.40f, 1.0f, 0.50f, 1.0f),
                                       "S-Pen / Finger: Drag on ground plane to draw!");
                }
                else if (m_sketchTool >= SketchTool::Circle || m_sketchTool == SketchTool::Wave)
                {
                    ImGui::TextColored(ImVec4(1.0f, 0.85f, 0.35f, 1.0f),
                                       "Tap ground plane to stamp shape at coordinate");
                    if (fillButton("Stamp Shape at Origin (0,0)"))
                    {
                        switch (m_sketchTool)
                        {
                        case SketchTool::Circle:
                            m_sketchPoints = geometry::Primitives::create2DCircle(
                                0.0f, 0.0f, m_sketchDimX * 0.5f, m_sketchSegments);
                            break;
                        case SketchTool::Ellipse:
                            m_sketchPoints = geometry::Primitives::create2DEllipse(
                                0.0f, 0.0f, m_sketchDimX * 0.5f, m_sketchDimZ * 0.5f,
                                m_sketchSegments);
                            break;
                        case SketchTool::Square:
                            m_sketchPoints =
                                geometry::Primitives::create2DSquare(0.0f, 0.0f, m_sketchDimX);
                            break;
                        case SketchTool::Rectangle:
                            m_sketchPoints = geometry::Primitives::create2DRectangle(
                                0.0f, 0.0f, m_sketchDimX, m_sketchDimZ);
                            break;
                        case SketchTool::Triangle:
                            m_sketchPoints = geometry::Primitives::create2DTriangle(
                                0.0f, 0.0f, m_sketchDimX, m_sketchDimZ);
                            break;
                        case SketchTool::Wave:
                            m_sketchPoints = geometry::Primitives::create2DWave(
                                0.0f, 0.0f, m_sketchDimX, m_sketchDimZ, m_sketchSegments);
                            break;
                        default:
                            break;
                        }
                        rebuildSketchMesh();
                    }
                }

                wrapCheckbox("Snap to 0.25 Grid", &m_snapToGrid);

                ImGui::Text("Sketch Points: %zu", m_sketchPoints.size());

                if (ImGui::Button("Undo Point") && !m_sketchPoints.empty())
                {
                    undoSketchPoint();
                }
                sameLineOrWrap(buttonWidth("Clear Sketch"));
                if (ImGui::Button("Clear Sketch") && !m_sketchPoints.empty())
                {
                    clearSketch();
                }

                if (m_sketchTool >= SketchTool::Circle || m_sketchTool == SketchTool::Wave)
                {
                    drawNumericControl("Shape Width / RadX", &m_sketchDimX, 0.1f, 0.2f, 10.0f,
                                       "%.2f");
                    drawNumericControl("Shape Depth / RadZ", &m_sketchDimZ, 0.1f, 0.2f, 10.0f,
                                       "%.2f");
                }

                drawNumericControl("Extrude Height", &m_extrudeHeight, 0.05f, 0.2f, 4.0f, "%.2f");
                drawNumericControl("Bevel / Chamfer Width", &m_bevelWidth, 0.02f, 0.0f, 0.50f,
                                   "%.2f");

                drawIntControl("Bevel Steps (1=Chamf, 2-5=Round)", &m_bevelSegments, 1, 1, 5);

                bool canExtrude = (m_sketchPoints.size() >= 3);
                if (!canExtrude)
                {
                    ImGui::BeginDisabled();
                }
                if (fillButton("Extrude Profile to 3D Part"))
                {
                    extrudeSketchToPart();
                }
                if (!canExtrude)
                {
                    ImGui::EndDisabled();
                }

                ImGui::Separator();
                ImGui::Text("3D Revolve / Lathe:");
                drawNumericControl("Revolve Angle", &m_revolveAngle, 5.0f, 15.0f, 360.0f,
                                   "%.1f deg");
                drawNumericControl("Radial Offset", &m_revolveOffset, 0.05f, 0.05f, 5.0f, "%.2f");
                drawIntControl("Revolve Steps", &m_revolveSegments, 2, 8, 72);

                if (!canExtrude)
                {
                    ImGui::BeginDisabled();
                }
                if (fillButton("Revolve Profile to 3D Part (Lathe)"))
                {
                    revolveSketchToPart();
                }
                if (!canExtrude)
                {
                    ImGui::EndDisabled();
                }
            }

            // 5. Transform Inspector & Parametric Modeling for Selected Part
            if (m_selectedIndex >= 0 && m_selectedIndex < static_cast<int>(m_objects.size()))
            {
                auto& obj = m_objects[m_selectedIndex];
                const size_t selIdx = static_cast<size_t>(m_selectedIndex);

                if (sectionHeader("Transform Inspector"))
                {
                    drawVec3Control("Position", objectTarget(selIdx, &SceneObject::position), 0.05f,
                                    -5.0f, 5.0f, 0.0f);
                    drawVec3Control("Rotate (deg)", objectTarget(selIdx, &SceneObject::rotationDeg),
                                    1.0f, -180.0f, 180.0f, 0.0f);
                    drawVec3Control("Scale", objectTarget(selIdx, &SceneObject::scale), 0.05f,
                                    0.05f, 10.0f, 1.0f);
                }

                if (sectionHeader("Parameters & CSG"))
                {
                    bool changed = false;
                    auto onGeomChanged = [this, selIdx]() { rebuildObjectGeometry(selIdx); };

                    if (obj.params.csgMode == -1)
                    {
                        ImGui::TextColored(ImVec4(0.40f, 0.85f, 1.0f, 1.0f),
                                           "Baked CSG Solid (%zu triangles)",
                                           obj.cpuIndices.size() / 3);
                        ImGui::TextDisabled(
                            "Transform via Transform Inspector or combine with parts");
                    }
                    else
                    {
                        const char* csgItems[] = {"Solid Primitive", "Subtract (Drill Hole)",
                                                  "Union (Boss Hub)", "Intersect (Box ^ Sphere)",
                                                  "Hollow Cylinder Pipe"};
                        if (fittedCombo("CSG Op", &obj.params.csgMode, csgItems,
                                        IM_ARRAYSIZE(csgItems)))
                        {
                            pushUndoState();
                            changed = true;
                        }

                        if (obj.params.csgMode == 0)
                        {
                            if (obj.primitiveType == PrimitiveType::Extrude)
                            {
                                ImGui::Text("Extruded Solid Part (%zu sketch points)",
                                            obj.sketchPoints.size());
                                changed |= drawNumericControl(
                                    "Extrude Height", paramTarget(selIdx, &PrimitiveParams::height),
                                    0.05f, 0.2f, 4.0f, "%.2f", onGeomChanged);
                                changed |= drawNumericControl(
                                    "Bevel Width",
                                    paramTarget(selIdx, &PrimitiveParams::bevelWidth), 0.02f, 0.0f,
                                    0.50f, "%.2f", onGeomChanged);
                                changed |= drawIntControl(
                                    "Bevel Steps (1=Chamf, 2-5=Round)",
                                    paramTarget(selIdx, &PrimitiveParams::bevelSegments), 1, 1, 5,
                                    onGeomChanged);
                            }
                            else if (obj.primitiveType == PrimitiveType::Revolve)
                            {
                                ImGui::Text("Revolved Lathe Part (%zu sketch points)",
                                            obj.sketchPoints.size());
                                changed |= drawNumericControl(
                                    "Revolve Angle",
                                    paramTarget(selIdx, &PrimitiveParams::revolveAngle), 5.0f,
                                    15.0f, 360.0f, "%.1f deg", onGeomChanged);
                                changed |= drawNumericControl(
                                    "Radial Offset",
                                    paramTarget(selIdx, &PrimitiveParams::revolveOffset), 0.05f,
                                    0.05f, 5.0f, "%.2f", onGeomChanged);
                                changed |= drawIntControl(
                                    "Revolve Steps",
                                    paramTarget(selIdx, &PrimitiveParams::revolveSegments), 2, 8,
                                    72, onGeomChanged);
                            }
                            else
                            {
                                ImGui::Text("Primitive:");
                                if (ImGui::RadioButton("Box",
                                                       obj.primitiveType == PrimitiveType::Box))
                                {
                                    pushUndoState();
                                    obj.primitiveType = PrimitiveType::Box;
                                    changed = true;
                                }
                                sameLineOrWrap(checkboxWidth("Cylinder"));
                                if (ImGui::RadioButton(
                                        "Cylinder", obj.primitiveType == PrimitiveType::Cylinder))
                                {
                                    pushUndoState();
                                    obj.primitiveType = PrimitiveType::Cylinder;
                                    changed = true;
                                }
                                sameLineOrWrap(checkboxWidth("Sphere"));
                                if (ImGui::RadioButton("Sphere",
                                                       obj.primitiveType == PrimitiveType::Sphere))
                                {
                                    pushUndoState();
                                    obj.primitiveType = PrimitiveType::Sphere;
                                    changed = true;
                                }
                            }
                        }

                        // Parametric Steppers with direct numpad
                        if (obj.primitiveType == PrimitiveType::Box || obj.params.csgMode > 0)
                        {
                            changed |= drawNumericControl(
                                "Width", paramTarget(selIdx, &PrimitiveParams::width), 0.05f, 0.2f,
                                4.0f, "%.2f", onGeomChanged);
                            changed |= drawNumericControl(
                                "Height", paramTarget(selIdx, &PrimitiveParams::height), 0.05f,
                                0.2f, 4.0f, "%.2f", onGeomChanged);
                            changed |= drawNumericControl(
                                "Depth", paramTarget(selIdx, &PrimitiveParams::depth), 0.05f, 0.2f,
                                4.0f, "%.2f", onGeomChanged);
                        }
                        if (obj.primitiveType == PrimitiveType::Cylinder ||
                            obj.primitiveType == PrimitiveType::Sphere || obj.params.csgMode > 0)
                        {
                            changed |= drawNumericControl(
                                "Radius", paramTarget(selIdx, &PrimitiveParams::radius), 0.05f,
                                0.1f, 2.0f, "%.2f", onGeomChanged);
                        }
                        if (obj.params.csgMode == 1 || obj.params.csgMode == 4)
                        {
                            changed |= drawNumericControl(
                                "Hole Radius", paramTarget(selIdx, &PrimitiveParams::holeRadius),
                                0.02f, 0.05f, 1.8f, "%.2f", onGeomChanged);
                        }
                        if (obj.primitiveType == PrimitiveType::Cylinder ||
                            obj.primitiveType == PrimitiveType::Sphere || obj.params.csgMode > 0)
                        {
                            changed |= drawIntControl(
                                "Segments", paramTarget(selIdx, &PrimitiveParams::segments), 2, 8,
                                64, onGeomChanged);
                        }

                        if (obj.primitiveType == PrimitiveType::ArchWall ||
                            obj.primitiveType == PrimitiveType::ArchDoor ||
                            obj.primitiveType == PrimitiveType::ArchWindow)
                        {
                            changed |= drawNumericControl(
                                "Wall Length", paramTarget(selIdx, &PrimitiveParams::wallLength),
                                0.10f, 0.5f, 50.0f, "%.2f m", onGeomChanged);
                            changed |= drawNumericControl(
                                "Wall Thickness",
                                paramTarget(selIdx, &PrimitiveParams::wallThickness), 0.025f, 0.05f,
                                2.0f, "%.3f m", onGeomChanged);
                            changed |= drawNumericControl(
                                "Wall Height", paramTarget(selIdx, &PrimitiveParams::wallHeight),
                                0.10f, 1.0f, 20.0f, "%.2f m", onGeomChanged);
                        }
                        if (obj.primitiveType == PrimitiveType::ArchDoor)
                        {
                            changed |= drawNumericControl(
                                "Door Width", paramTarget(selIdx, &PrimitiveParams::doorWidth),
                                0.05f, 0.6f, 3.0f, "%.2f m", onGeomChanged);
                            changed |= drawNumericControl(
                                "Door Height", paramTarget(selIdx, &PrimitiveParams::doorHeight),
                                0.05f, 1.5f, 4.0f, "%.2f m", onGeomChanged);
                            changed |= drawNumericControl(
                                "Door Swing Angle",
                                paramTarget(selIdx, &PrimitiveParams::doorSwingAngle), 5.0f, 0.0f,
                                180.0f, "%.0f deg", onGeomChanged);
                        }
                        if (obj.primitiveType == PrimitiveType::ArchWindow)
                        {
                            changed |= drawNumericControl(
                                "Window Width", paramTarget(selIdx, &PrimitiveParams::windowWidth),
                                0.05f, 0.4f, 4.0f, "%.2f m", onGeomChanged);
                            changed |= drawNumericControl(
                                "Window Height",
                                paramTarget(selIdx, &PrimitiveParams::windowHeight), 0.05f, 0.4f,
                                3.0f, "%.2f m", onGeomChanged);
                            changed |= drawNumericControl(
                                "Sill Height",
                                paramTarget(selIdx, &PrimitiveParams::windowSillHeight), 0.05f,
                                0.2f, 2.0f, "%.2f m", onGeomChanged);
                        }
                        if (obj.primitiveType == PrimitiveType::ArchStair)
                        {
                            changed |= drawIntControl(
                                "Step Count", paramTarget(selIdx, &PrimitiveParams::stairSteps), 1,
                                2, 40, onGeomChanged);
                            changed |= drawNumericControl(
                                "Total Rise", paramTarget(selIdx, &PrimitiveParams::stairRise),
                                0.10f, 0.5f, 10.0f, "%.2f m", onGeomChanged);
                            changed |= drawNumericControl(
                                "Total Run", paramTarget(selIdx, &PrimitiveParams::stairRun), 0.10f,
                                0.5f, 15.0f, "%.2f m", onGeomChanged);
                            changed |= drawNumericControl(
                                "Stair Width", paramTarget(selIdx, &PrimitiveParams::stairWidth),
                                0.05f, 0.6f, 5.0f, "%.2f m", onGeomChanged);
                        }
                        if (obj.primitiveType == PrimitiveType::ArchRoof)
                        {
                            changed |= drawNumericControl(
                                "Roof Width", paramTarget(selIdx, &PrimitiveParams::roofWidth),
                                0.10f, 1.0f, 30.0f, "%.2f m", onGeomChanged);
                            changed |= drawNumericControl(
                                "Roof Length", paramTarget(selIdx, &PrimitiveParams::roofLength),
                                0.10f, 1.0f, 50.0f, "%.2f m", onGeomChanged);
                            changed |= drawNumericControl(
                                "Ridge Height",
                                paramTarget(selIdx, &PrimitiveParams::roofRidgeHeight), 0.05f, 0.2f,
                                10.0f, "%.2f m", onGeomChanged);
                            changed |= drawNumericControl(
                                "Overhang", paramTarget(selIdx, &PrimitiveParams::roofOverhang),
                                0.05f, 0.0f, 2.0f, "%.2f m", onGeomChanged);
                        }
                    }

                    if (changed)
                    {
                        rebuildObjectGeometry(static_cast<size_t>(m_selectedIndex));
                    }
                }

                if (sectionHeader("Material & Surface Finish", ImGuiTreeNodeFlags_DefaultOpen))
                {
                    obj.ensureSurfaceMaterials();
                    int numSurfaces = obj.getSurfaceCount();

                    // Surface Target Selector
                    std::vector<std::string> targetNames;
                    targetNames.reserve(numSurfaces + 1);
                    targetNames.push_back("Whole Object");
                    for (int si = 0; si < numSurfaces; ++si)
                    {
                        char buf[64];
                        if (obj.primitiveType == PrimitiveType::Box)
                        {
                            const char* boxFaceNames[] = {"Top (+Y)",  "Bottom (-Y)", "Front (+Z)",
                                                          "Back (-Z)", "Right (+X)",  "Left (-X)"};
                            if (si < 6)
                                snprintf(buf, sizeof(buf), "Surface #%d (%s)", si,
                                         boxFaceNames[si]);
                            else
                                snprintf(buf, sizeof(buf), "Surface #%d", si);
                        }
                        else if (obj.primitiveType == PrimitiveType::Cylinder)
                        {
                            const char* cylFaceNames[] = {"Top Cap", "Bottom Cap", "Side Wall"};
                            if (si < 3)
                                snprintf(buf, sizeof(buf), "Surface #%d (%s)", si,
                                         cylFaceNames[si]);
                            else
                                snprintf(buf, sizeof(buf), "Surface #%d", si);
                        }
                        else if (obj.primitiveType == PrimitiveType::Extrude)
                        {
                            const char* extFaceNames[] = {"Top Cap", "Bottom Cap", "Side Walls",
                                                          "Bevel Rim"};
                            if (si < 4)
                                snprintf(buf, sizeof(buf), "Surface #%d (%s)", si,
                                         extFaceNames[si]);
                            else
                                snprintf(buf, sizeof(buf), "Surface #%d", si);
                        }
                        else
                        {
                            snprintf(buf, sizeof(buf), "Surface #%d", si);
                        }
                        targetNames.push_back(buf);
                    }

                    int currentTargetIdx =
                        (obj.selectedSurfaceId < 0 || obj.selectedSurfaceId >= numSurfaces)
                            ? 0
                            : (obj.selectedSurfaceId + 1);

                    std::vector<const char*> targetItems;
                    targetItems.reserve(targetNames.size());
                    for (const auto& s : targetNames)
                        targetItems.push_back(s.c_str());

                    if (fittedCombo("Target", &currentTargetIdx, targetItems.data(),
                                    static_cast<int>(targetItems.size())))
                    {
                        obj.selectedSurfaceId = currentTargetIdx - 1;
                    }

                    wrapCheckbox("Tap 3D Face to Pick Surface", &m_pickSurfaceMode);

                    static const char* kMaterialPresets[] = {
                        "Default (Multi-Face)", "Brushed Aluminum",  "Polished Brass / Gold",
                        "Anodized Blue",        "Stainless Steel",   "Matte Red ABS",
                        "Polished Copper",      "Titanium Gunmetal", "Custom Color"};

                    int targetSurfaceId = obj.selectedSurfaceId;
                    int currentPreset = 0;
                    float* pMetallic = nullptr;
                    float* pRoughness = nullptr;
                    utils::math::Vec3f currentColor;

                    if (targetSurfaceId >= 0 &&
                        targetSurfaceId < static_cast<int>(obj.surfaceMaterials.size()))
                    {
                        currentPreset = obj.surfaceMaterials[targetSurfaceId].preset;
                        currentColor = obj.surfaceMaterials[targetSurfaceId].color;
                        pMetallic = &obj.surfaceMaterials[targetSurfaceId].metallic;
                        pRoughness = &obj.surfaceMaterials[targetSurfaceId].roughness;
                    }
                    else
                    {
                        currentPreset = obj.materialPreset;
                        currentColor = obj.materialColor;
                        pMetallic = &obj.metallic;
                        pRoughness = &obj.roughness;
                    }

                    if (currentPreset < 0 || currentPreset > 8)
                        currentPreset = 8;

                    if (fittedCombo("Preset", &currentPreset, kMaterialPresets,
                                    IM_ARRAYSIZE(kMaterialPresets)))
                    {
                        pushUndoState();
                        SurfaceMaterial sm = getPresetMaterial(currentPreset, currentColor);
                        applySurfaceMaterial(obj, targetSurfaceId, sm);
                    }

                    float col[3] = {currentColor.x, currentColor.y, currentColor.z};
                    // Label above, editor across the full width (fits Compact / large UI sizes)
                    ImGui::TextUnformatted(targetSurfaceId < 0 ? "Part Color" : "Surface Color");
                    ImGui::SetNextItemWidth(-FLT_MIN);
                    if (ImGui::ColorEdit3("##color", col))
                    {
                        pushUndoState();
                        SurfaceMaterial sm;
                        sm.color = {col[0], col[1], col[2]};
                        sm.metallic = *pMetallic;
                        sm.roughness = *pRoughness;
                        sm.preset = 8;
                        applySurfaceMaterial(obj, targetSurfaceId, sm);
                    }

                    auto onMatChanged = [this, targetSurfaceId]()
                    {
                        if (m_selectedIndex >= 0 &&
                            m_selectedIndex < static_cast<int>(m_objects.size()))
                        {
                            auto& o = m_objects[m_selectedIndex];
                            if (targetSurfaceId < 0)
                            {
                                o.materialPreset = 8;
                                SurfaceMaterial sm;
                                sm.color = o.materialColor;
                                sm.metallic = o.metallic;
                                sm.roughness = o.roughness;
                                sm.preset = 8;
                                applySurfaceMaterial(o, -1, sm);
                            }
                            else if (targetSurfaceId < static_cast<int>(o.surfaceMaterials.size()))
                            {
                                o.surfaceMaterials[targetSurfaceId].preset = 8;
                                applySurfaceMaterial(o, targetSurfaceId,
                                                     o.surfaceMaterials[targetSurfaceId]);
                            }
                        }
                    };

                    // Same surface-vs-object choice as pMetallic/pRoughness, resolved at apply time
                    auto materialTarget = [this, selIdx, targetSurfaceId](
                                              float SurfaceMaterial::*surfField,
                                              float SceneObject::*objField) -> FloatTarget
                    {
                        return [this, selIdx, targetSurfaceId, surfField, objField]() -> float*
                        {
                            if (selIdx >= m_objects.size())
                                return nullptr;
                            auto& o = m_objects[selIdx];
                            if (targetSurfaceId >= 0 &&
                                targetSurfaceId < static_cast<int>(o.surfaceMaterials.size()))
                                return &(o.surfaceMaterials[targetSurfaceId].*surfField);
                            return &(o.*objField);
                        };
                    };

                    if (drawNumericControl(
                            "Metallic",
                            materialTarget(&SurfaceMaterial::metallic, &SceneObject::metallic),
                            0.05f, 0.0f, 1.0f, "%.2f", onMatChanged))
                    {
                        onMatChanged();
                    }

                    if (drawNumericControl(
                            "Roughness",
                            materialTarget(&SurfaceMaterial::roughness, &SceneObject::roughness),
                            0.05f, 0.04f, 1.0f, "%.2f", onMatChanged))
                    {
                        onMatChanged();
                    }
                }
            }

            // 3D Point-to-Point Caliper & Measurement
            if (sectionHeader("3D Caliper & Measure"))
            {
                wrapCheckbox("3D Measure Mode (Tap 2 Surface Points)", &m_measureMode);
                wrapCheckbox("Snap to Exact Mesh Corners/Vertices", &m_measureSnapVertex);

                if (fillButton("Clear Measurement"))
                {
                    clearMeasurement();
                }

                if (m_measurePointCount == 0)
                {
                    ImGui::TextDisabled("(Tap any 3D object surface or grid to place Point A)");
                }
                else if (m_measurePointCount == 1)
                {
                    ImGui::TextColored(ImVec4(1.0f, 0.25f, 0.70f, 1.0f),
                                       "Point A: (%.3f, %.3f, %.3f)", m_measurePtA.x,
                                       m_measurePtA.y, m_measurePtA.z);
                    ImGui::TextDisabled("(Tap second surface point to place Point B)");
                }
                else if (m_measurePointCount >= 2)
                {
                    utils::math::Vec3f delta = m_measurePtB - m_measurePtA;
                    float dist = delta.length();

                    ImGui::TextColored(ImVec4(1.0f, 0.25f, 0.70f, 1.0f),
                                       "Point A: (%.3f, %.3f, %.3f)", m_measurePtA.x,
                                       m_measurePtA.y, m_measurePtA.z);
                    ImGui::TextColored(ImVec4(0.25f, 0.90f, 1.0f, 1.0f),
                                       "Point B: (%.3f, %.3f, %.3f)", m_measurePtB.x,
                                       m_measurePtB.y, m_measurePtB.z);

                    ImGui::Separator();
                    ImGui::TextColored(ImVec4(1.0f, 1.0f, 0.35f, 1.0f), "Distance L = %.4f", dist);
                    ImGui::Text("Delta: |dX|=%.4f, |dY|=%.4f, |dZ|=%.4f", std::abs(delta.x),
                                std::abs(delta.y), std::abs(delta.z));
                }
            }

            // Display Layers & VSync
            if (sectionHeader("Display Layers & VSync"))
            {
                // Keep checkboxes on one row only while they fit
                wrapCheckbox("Grid & Triad", &m_showGrid);
                sameLineOrWrap(checkboxWidth("Solid"));
                wrapCheckbox("Solid", &m_showSolid);
                sameLineOrWrap(checkboxWidth("Wireframe"));
                wrapCheckbox("Wireframe", &m_showWireframe);

                if (wrapCheckbox("VSync (120Hz Lock)", &m_vsync))
                {
                    m_vsyncChanged = true;
                }

                // UI size: applies before the next frame and is remembered across launches
                int sizeIdx = 1;
                for (int i = 0; i < IM_ARRAYSIZE(kUiSizes); ++i)
                    if (std::abs(kUiSizes[i] - m_uiSize) < 0.001f)
                        sizeIdx = i;
                if (fittedCombo("UI size", &sizeIdx, kUiSizeNames, IM_ARRAYSIZE(kUiSizeNames)))
                {
                    setUiSize(kUiSizes[sizeIdx]);
                }
            }

            // 5. Architectural BIM & Floorplan Studio Section
            if (sectionHeader("Architectural BIM & Floorplan Studio"))
            {
                ImGui::TextColored(ImVec4(0.35f, 0.85f, 1.0f, 1.0f), "Parametric BIM Elements:");

                float bimBtnW =
                    (ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x) * 0.5f;
                // Two per row when the longest label fits a half-width button, else one per row
                const bool bimFits = ImGui::CalcTextSize("+ Window Wall (1.2x1.2m)").x +
                                         ImGui::GetStyle().FramePadding.x * 2.0f <=
                                     bimBtnW;
                if (!bimFits)
                    bimBtnW = -1.0f;

                if (ImGui::Button("+ Wall (4m x 3m)", ImVec2(bimBtnW, 0.0f)))
                {
                    pushUndoState();
                    for (auto& o : m_objects)
                        o.isSelected = false;
                    SceneObject obj;
                    obj.name = "Wall_" + std::to_string(m_objects.size() + 1);
                    obj.primitiveType = PrimitiveType::ArchWall;
                    obj.params.wallLength = 4.0f;
                    obj.params.wallThickness = 0.225f;
                    obj.params.wallHeight = 3.0f;
                    obj.params.bimLayer = "A-WALL";
                    obj.materialColor = {0.84f, 0.83f, 0.80f};
                    obj.metallic = 0.10f;
                    obj.roughness = 0.80f;
                    obj.isSelected = true;
                    m_objects.push_back(std::move(obj));
                    m_selectedIndex = static_cast<int>(m_objects.size() - 1);
                    rebuildObjectGeometry(static_cast<size_t>(m_selectedIndex));
                }
                if (bimFits)
                    ImGui::SameLine();
                if (ImGui::Button("+ Door Wall (0.9x2.1m)", ImVec2(bimBtnW, 0.0f)))
                {
                    pushUndoState();
                    for (auto& o : m_objects)
                        o.isSelected = false;
                    SceneObject obj;
                    obj.name = "DoorWall_" + std::to_string(m_objects.size() + 1);
                    obj.primitiveType = PrimitiveType::ArchDoor;
                    obj.params.wallLength = 4.0f;
                    obj.params.wallThickness = 0.225f;
                    obj.params.wallHeight = 3.0f;
                    obj.params.doorWidth = 0.90f;
                    obj.params.doorHeight = 2.10f;
                    obj.params.doorSwingAngle = 90.0f;
                    obj.params.bimLayer = "A-DOOR";
                    obj.materialColor = {0.84f, 0.83f, 0.80f};
                    obj.metallic = 0.10f;
                    obj.roughness = 0.80f;
                    obj.isSelected = true;
                    m_objects.push_back(std::move(obj));
                    m_selectedIndex = static_cast<int>(m_objects.size() - 1);
                    rebuildObjectGeometry(static_cast<size_t>(m_selectedIndex));
                }

                if (ImGui::Button("+ Window Wall (1.2x1.2m)", ImVec2(bimBtnW, 0.0f)))
                {
                    pushUndoState();
                    for (auto& o : m_objects)
                        o.isSelected = false;
                    SceneObject obj;
                    obj.name = "WindowWall_" + std::to_string(m_objects.size() + 1);
                    obj.primitiveType = PrimitiveType::ArchWindow;
                    obj.params.wallLength = 4.0f;
                    obj.params.wallThickness = 0.225f;
                    obj.params.wallHeight = 3.0f;
                    obj.params.windowWidth = 1.20f;
                    obj.params.windowHeight = 1.20f;
                    obj.params.windowSillHeight = 0.90f;
                    obj.params.bimLayer = "A-WIND";
                    obj.materialColor = {0.84f, 0.83f, 0.80f};
                    obj.metallic = 0.10f;
                    obj.roughness = 0.80f;
                    obj.isSelected = true;
                    m_objects.push_back(std::move(obj));
                    m_selectedIndex = static_cast<int>(m_objects.size() - 1);
                    rebuildObjectGeometry(static_cast<size_t>(m_selectedIndex));
                }
                if (bimFits)
                    ImGui::SameLine();
                if (ImGui::Button("+ Staircase (10 Steps)", ImVec2(bimBtnW, 0.0f)))
                {
                    pushUndoState();
                    for (auto& o : m_objects)
                        o.isSelected = false;
                    SceneObject obj;
                    obj.name = "Stairs_" + std::to_string(m_objects.size() + 1);
                    obj.primitiveType = PrimitiveType::ArchStair;
                    obj.params.stairSteps = 10;
                    obj.params.stairRise = 2.5f;
                    obj.params.stairRun = 2.8f;
                    obj.params.stairWidth = 1.2f;
                    obj.params.bimLayer = "A-STAIR";
                    obj.materialColor = {0.75f, 0.76f, 0.78f};
                    obj.metallic = 0.15f;
                    obj.roughness = 0.70f;
                    obj.isSelected = true;
                    m_objects.push_back(std::move(obj));
                    m_selectedIndex = static_cast<int>(m_objects.size() - 1);
                    rebuildObjectGeometry(static_cast<size_t>(m_selectedIndex));
                }

                if (fillButton("+ Gabled Roof (4.5x6m)"))
                {
                    pushUndoState();
                    for (auto& o : m_objects)
                        o.isSelected = false;
                    SceneObject obj;
                    obj.name = "Roof_" + std::to_string(m_objects.size() + 1);
                    obj.primitiveType = PrimitiveType::ArchRoof;
                    obj.params.roofWidth = 4.5f;
                    obj.params.roofLength = 6.0f;
                    obj.params.roofRidgeHeight = 1.8f;
                    obj.params.roofOverhang = 0.3f;
                    obj.params.bimLayer = "A-ROOF";
                    obj.materialColor = {0.78f, 0.35f, 0.22f};
                    obj.metallic = 0.05f;
                    obj.roughness = 0.85f;
                    obj.isSelected = true;
                    m_objects.push_back(std::move(obj));
                    m_selectedIndex = static_cast<int>(m_objects.size() - 1);
                    rebuildObjectGeometry(static_cast<size_t>(m_selectedIndex));
                }

                ImGui::Separator();
                ImGui::TextColored(ImVec4(0.35f, 0.85f, 1.0f, 1.0f),
                                   "2D Continuous Wall Chain Tool:");
                wrapCheckbox("Tap Ground to Draw Continuous Walls", &m_archWallDrawMode);
                if (m_archWallDrawMode)
                {
                    drawNumericControl("Wall Thickness", &m_archWallThickness, 0.025f, 0.10f, 1.0f,
                                       "%.3f m");
                    drawNumericControl("Wall Height", &m_archWallHeight, 0.10f, 1.0f, 10.0f,
                                       "%.2f m");
                    ImGui::Text("Points in Chain: %zu", m_wallChainPoints.size());
                    if (ImGui::Button("Clear Wall Chain", ImVec2(bimBtnW, 0.0f)))
                    {
                        clearWallChain();
                    }
                    if (bimFits)
                        ImGui::SameLine();
                    if (ImGui::Button("Close Wall Loop", ImVec2(bimBtnW, 0.0f)))
                    {
                        closeWallLoop();
                    }
                }

                ImGui::Separator();
                ImGui::TextColored(ImVec4(0.35f, 0.85f, 1.0f, 1.0f),
                                   "Architectural Blueprint Plan View:");
                if (fillButton(m_archBlueprintMode ? "Exit 2D Blueprint Plan View"
                                                   : "Toggle 2D Blueprint Plan View"))
                {
                    m_archBlueprintMode = !m_archBlueprintMode;
                    if (m_archBlueprintMode)
                    {
                        m_camera.setViewTop();
                    }
                }
                if (m_archBlueprintMode)
                {
                    ImGui::TextColored(
                        ImVec4(0.4f, 1.0f, 0.6f, 1.0f),
                        "Blueprint Overlay Active (Top View / Vector Dimensions / Door Arcs)");
                }
            }

            // 6. Project Save / Load & Export Section
            if (sectionHeader("Project Save / Load & Export"))
            {
                ImGui::Text("File Name: [ %s ]", m_customFileName);
                sameLineOrWrap(buttonWidth("Edit File Name"));
                ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.20f, 0.45f, 0.75f, 1.0f));
                if (ImGui::Button("Edit File Name"))
                {
                    openKeyboardPopup();
                }
                ImGui::PopStyleColor();
                ImGui::Separator();

                if (fillButton("Save Workspace (.mcad)"))
                {
                    saveWorkspace();
                }
                if (fillButton("Load Workspace (.mcad)"))
                {
                    loadWorkspace();
                }
                if (fillButton("Save Extended CAD/BIM (.mcadx)"))
                {
                    saveMCADX();
                }
                if (fillButton("Load Extended (.mcadx)"))
                {
                    loadMCADX();
                }
                if (!m_projectStatus.empty())
                {
                    ImGui::TextColored(ImVec4(0.4f, 1.0f, 0.8f, 1.0f), "%s",
                                       m_projectStatus.c_str());
                }
                ImGui::TextDisabled("Workspace: /sdcard/Download/%s.{mcad,mcadx}",
                                    m_customFileName);

                ImGui::Separator();
                if (fillButton("Export Binary STL (.stl)"))
                {
                    exportSTL();
                }
                if (fillButton("Export Wavefront OBJ (.obj)"))
                {
                    exportOBJ();
                }
                if (fillButton("Export ISO STEP (.step)"))
                {
                    exportSTEP();
                }
                if (fillButton("Export AutoCAD DXF (.dxf)"))
                {
                    exportDXF();
                }
                if (!m_exportStatus.empty())
                {
                    ImGui::TextColored(ImVec4(0.4f, 1.0f, 0.4f, 1.0f), "%s",
                                       m_exportStatus.c_str());
                }
                ImGui::TextDisabled("Exports: /sdcard/Download/%s.{stl,obj,step,dxf}",
                                    m_customFileName);

                ImGui::Separator();
                ImGui::Text("File Scanner & Project Loader:");
                if (fillButton("Scan /sdcard/Download/ for Projects & Meshes"))
                {
                    refreshDiscoveredFiles();
                }

                if (!m_discoveredMeshFiles.empty())
                {
                    std::vector<const char*> fileItems;
                    std::vector<std::string> fileLabels;
                    fileItems.reserve(m_discoveredMeshFiles.size());
                    fileLabels.reserve(m_discoveredMeshFiles.size());
                    for (const auto& path : m_discoveredMeshFiles)
                    {
                        fileLabels.push_back(std::filesystem::path(path).filename().string());
                    }
                    for (const auto& l : fileLabels)
                    {
                        fileItems.push_back(l.c_str());
                    }

                    if (m_selectedMeshFileIdx < 0 ||
                        m_selectedMeshFileIdx >= static_cast<int>(fileItems.size()))
                        m_selectedMeshFileIdx = 0;

                    fittedCombo("Files", &m_selectedMeshFileIdx, fileItems.data(),
                                static_cast<int>(fileItems.size()));
                    if (fillButton("Load Selected Project / Mesh"))
                    {
                        if (m_selectedMeshFileIdx >= 0 &&
                            m_selectedMeshFileIdx < static_cast<int>(m_discoveredMeshFiles.size()))
                        {
                            const std::string& selPath =
                                m_discoveredMeshFiles[m_selectedMeshFileIdx];
                            std::string ext = std::filesystem::path(selPath).extension().string();
                            std::transform(ext.begin(), ext.end(), ext.begin(), ::tolower);
                            if (ext == ".mcad")
                            {
                                loadWorkspaceFile(selPath);
                            }
                            else if (ext == ".mcadx")
                            {
                                loadMCADXFile(selPath);
                            }
                            else
                            {
                                importMeshFile(selPath);
                            }
                        }
                    }
                }
                if (!m_importStatus.empty())
                {
                    ImGui::TextColored(ImVec4(0.3f, 0.9f, 1.0f, 1.0f), "%s",
                                       m_importStatus.c_str());
                }
            }

            // 6. Help & User Guide
            ImGui::Separator();
            ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.18f, 0.48f, 0.88f, 0.90f));
            ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.28f, 0.58f, 0.98f, 1.0f));
            if (fillButton("? Help & User Guide"))
            {
                m_showHelpWindow = true;
            }
            ImGui::PopStyleColor(2);

            // 7. Graceful Exit
            ImGui::Separator();
            ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.75f, 0.18f, 0.18f, 1.0f));
            ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.88f, 0.25f, 0.25f, 1.0f));
            ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(0.60f, 0.12f, 0.12f, 1.0f));
            if (fillButton("Exit App"))
            {
                setExitStep(ExitStep::Ask);
            }
            ImGui::PopStyleColor(3);

            ImGui::PopTextWrapPos();
            applyTouchDragScroll();
        }
        ImGui::End();
    }

    renderNumpadPopup();
    renderKeyboardPopup();
    renderExitFlow();
}

static const char* exitStepName(int step)
{
    static const char* kNames[] = {"None",           "Ask",   "Name",      "ConfirmOverwrite",
                                   "ConfirmDiscard", "Saved", "SaveFailed"};
    return (step >= 0 && step < 7) ? kNames[step] : "?";
}

bool CADApp::handleBackPressed()
{
    // Popup state is only reliable inside a frame, so the action is applied in renderImGui()
    m_backPressed = true;
    return true;
}

void CADApp::setExitStep(ExitStep step)
{
    m_exitStep = step;
    LOGI("exit: step=%s dirty=%d", exitStepName(static_cast<int>(step)), m_dirty ? 1 : 0);
    m_exitPopupNeedOpen = (step != ExitStep::None && step != ExitStep::Name);

    if (step == ExitStep::Name)
    {
        openKeyboardPopup(
            [this](bool applied)
            {
                if (!applied)
                {
                    setExitStep(ExitStep::Ask);
                    return;
                }
                const std::string name = m_customFileName;
                if (std::filesystem::exists("/sdcard/Download/" + name + ".mcad") ||
                    std::filesystem::exists("/data/data/com.mobilecad/files/" + name + ".mcad"))
                {
                    setExitStep(ExitStep::ConfirmOverwrite);
                }
                else
                {
                    saveAndExit();
                }
            });
    }
    else if (step == ExitStep::Saved)
    {
        m_exitSavedTime = ImGui::GetTime();
    }
}

// BACK inside the exit flow: one level back, or out of it. Applied by renderExitFlow() from
// inside the step's modal so that the modal is closed too.
void CADApp::exitStepBack()
{
    switch (m_exitStep)
    {
    case ExitStep::ConfirmOverwrite:
        m_exitBackTarget = ExitStep::Name;
        m_exitBackPending = true;
        break;
    case ExitStep::ConfirmDiscard:
        m_exitBackTarget = ExitStep::Ask;
        m_exitBackPending = true;
        break;
    case ExitStep::Ask:
    case ExitStep::SaveFailed:
        m_exitBackTarget = ExitStep::None;
        m_exitBackPending = true;
        break;
    case ExitStep::Name:  // keyboard already closed: no modal to close
        setExitStep(ExitStep::Ask);
        break;
    case ExitStep::Saved:  // already exiting
    case ExitStep::None:
        break;
    }
}

void CADApp::saveAndExit()
{
    if (saveWorkspace())
    {
        setExitStep(ExitStep::Saved);
    }
    else
    {
        m_exitError = m_projectStatus.empty() ? "Save failed" : m_projectStatus;
        setExitStep(ExitStep::SaveFailed);
    }
}

// One centred modal per exit step, rendered at top level (never inside another window)
void CADApp::renderExitFlow()
{
    const char* title = nullptr;
    switch (m_exitStep)
    {
    case ExitStep::Ask:
        title = "Exit MobileCAD?";
        break;
    case ExitStep::ConfirmOverwrite:
        title = "Replace File?";
        break;
    case ExitStep::ConfirmDiscard:
        title = "Discard Work?";
        break;
    case ExitStep::Saved:
        title = "Saved";
        break;
    case ExitStep::SaveFailed:
        title = "Save Failed";
        break;
    case ExitStep::None:
    case ExitStep::Name:  // handled by the file-name keyboard popup
        return;
    }

    if (m_exitPopupNeedOpen)
    {
        ImGui::OpenPopup(title);
        m_exitPopupNeedOpen = false;
    }

    const ImVec2 areaMin = uiAreaMin();
    const ImVec2 areaMax = uiAreaMax();
    ImGui::SetNextWindowPos(ImVec2((areaMin.x + areaMax.x) * 0.5f, (areaMin.y + areaMax.y) * 0.5f),
                            ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    if (!ImGui::BeginPopupModal(title, nullptr,
                                ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoMove))
    {
        return;
    }

    keepCurrentWindowOnScreen();
    // Full-width buttons: 240 dp, or the UI area width if narrower
    const ImVec2 btn(
        std::min(dp(240.0f), (areaMax.x - areaMin.x) - ImGui::GetStyle().WindowPadding.x * 2.0f),
        touchTarget());
    ExitStep next = m_exitStep;
    bool save = false;
    bool exitNow = false;
    ImGui::PushTextWrapPos(btn.x);

    switch (m_exitStep)
    {
    case ExitStep::Ask:
    {
        const bool canSave = !m_objects.empty();
        if (m_dirty && canSave)
        {
            ImGui::TextUnformatted("You have unsaved work.");
            ImGui::Spacing();
            if (ImGui::Button("Save & Exit", btn))
                next = ExitStep::Name;
            if (ImGui::Button("Exit without saving", btn))
                next = ExitStep::ConfirmDiscard;
        }
        else
        {
            ImGui::TextUnformatted(canSave ? "All work is saved." : "The scene is empty.");
            ImGui::Spacing();
            if (ImGui::Button("Exit", btn))
                exitNow = true;
        }
        if (ImGui::Button("Cancel", btn))
            next = ExitStep::None;
        break;
    }
    case ExitStep::ConfirmOverwrite:
        ImGui::Text("%s.mcad already exists. Replace it?", m_customFileName);
        ImGui::Spacing();
        if (ImGui::Button("Replace", btn))
            save = true;
        if (ImGui::Button("Rename", btn))
            next = ExitStep::Name;
        break;
    case ExitStep::ConfirmDiscard:
        ImGui::TextUnformatted("Discard all unsaved work? This can't be undone.");
        ImGui::Spacing();
        if (ImGui::Button("Discard & Exit", btn))
            exitNow = true;
        if (ImGui::Button("Go back", btn))
            next = ExitStep::Ask;
        break;
    case ExitStep::Saved:
    {
        size_t arrow = m_projectStatus.find("-> ");
        if (arrow != std::string::npos)
            ImGui::Text("Saved to %s", m_projectStatus.c_str() + arrow + 3);
        else
            ImGui::TextUnformatted(m_projectStatus.c_str());
        ImGui::Dummy(ImVec2(btn.x, 1.0f));
        if (ImGui::GetTime() - m_exitSavedTime >= 1.5)
            exitNow = true;
        break;
    }
    case ExitStep::SaveFailed:
        ImGui::TextColored(ImVec4(1.0f, 0.45f, 0.45f, 1.0f), "%s", m_exitError.c_str());
        ImGui::Spacing();
        if (ImGui::Button("Try another name", btn))
            next = ExitStep::Name;
        if (ImGui::Button("Back to app", btn))
            next = ExitStep::None;
        break;
    case ExitStep::None:
    case ExitStep::Name:
        break;
    }

    ImGui::PopTextWrapPos();
    if (m_exitBackPending)
    {
        m_exitBackPending = false;
        save = false;
        exitNow = false;
        next = m_exitBackTarget;
    }
    if (save || next != m_exitStep)
        ImGui::CloseCurrentPopup();
    ImGui::EndPopup();

    if (save)
        saveAndExit();
    else if (next != m_exitStep)
        setExitStep(next);

    if (exitNow && !m_exitCallbackFired)
    {
        // Explicit exit: the session is cleared so the next launch starts fresh
        m_exitCallbackFired = true;
        LOGI("exit: finishing with cleared session");
        if (m_exitCallback)
            m_exitCallback(true);
    }
}

ImVec2 CADApp::uiAreaMin() const
{
    if (!m_safeInsets.valid)
        return ImVec2(kWindowSideMargin, kWindowTopMargin);
    return ImVec2(m_safeInsets.left + dp(8.0f), m_safeInsets.top + dp(8.0f));
}

ImVec2 CADApp::uiAreaMax() const
{
    const ImVec2 display = ImGui::GetIO().DisplaySize;
    if (!m_safeInsets.valid)
        return ImVec2(display.x - kWindowSideMargin, display.y - kWindowBottomMargin);
    return ImVec2(display.x - m_safeInsets.right - dp(8.0f),
                  display.y - m_safeInsets.bottom - dp(8.0f));
}

// Keep the current window fully inside the UI area (safe area + margin), shrinking it if needed.
// Runs every frame, so it also catches user moves/resizes and the Compact/Full Width toggle.
void CADApp::keepCurrentWindowOnScreen()
{
    const ImVec2 pos = ImGui::GetWindowPos();
    const ImVec2 size = ImGui::GetWindowSize();
    const ImVec2 lo = uiAreaMin();
    const ImVec2 hi = uiAreaMax();

    ImVec2 newSize(std::min(size.x, std::max(1.0f, hi.x - lo.x)),
                   std::min(size.y, std::max(1.0f, hi.y - lo.y)));
    ImVec2 newPos(std::clamp(pos.x, lo.x, std::max(lo.x, hi.x - newSize.x)),
                  std::clamp(pos.y, lo.y, std::max(lo.y, hi.y - newSize.y)));

    if (newSize.x != size.x || newSize.y != size.y)
        ImGui::SetWindowSize(newSize);
    if (newPos.x != pos.x || newPos.y != pos.y)
        ImGui::SetWindowPos(newPos);
}

// ImGui has no touch drag-to-scroll. Call inside a window before End(): once a finger drag on the
// window's content passes the threshold, scroll the innermost scrollable window under it and
// release the item that was pressed, so it does not fire on lift. A still hold (ButtonRepeat
// steppers) and a quick tap are below the threshold and behave as before.
void CADApp::applyTouchDragScroll()
{
    constexpr float kDragThreshold = 14.0f;
    ImGuiContext& g = *GImGui;
    ImGuiWindow* window = g.CurrentWindow;
    ImGuiWindow* hovered = g.HoveredWindow;
    if (!window || !hovered || hovered->RootWindow != window->RootWindow)
        return;
    if (g.MovingWindow || !ImGui::IsMouseDragging(ImGuiMouseButton_Left, kDragThreshold))
        return;

    // A press on window background makes the window's MoveId active (title-bar-only moving then
    // drops the move); that is a scroll drag, not a widget drag.
    bool backgroundPress = false;
    for (ImGuiWindow* w = hovered; w; w = w->ParentWindow)
    {
        backgroundPress |= (g.ActiveId == w->MoveId);
        if (w == window)
            break;
    }

    if (g.ActiveId != 0 && !backgroundPress)
    {
        // Sliders, drags and text inputs claim nav directions while active: let them have the drag
        if (g.ActiveIdUsingNavDirMask != 0)
            return;
        for (ImGuiWindow* w = hovered; w; w = w->ParentWindow)
        {
            if (g.ActiveId == ImGui::GetWindowScrollbarID(w, ImGuiAxis_X) ||
                g.ActiveId == ImGui::GetWindowScrollbarID(w, ImGuiAxis_Y))
                return;
            for (int n = 0; n < 4; ++n)
            {
                if (g.ActiveId == ImGui::GetWindowResizeCornerID(w, n) ||
                    g.ActiveId == ImGui::GetWindowResizeBorderID(w, static_cast<ImGuiDir>(n)))
                    return;
            }
            if (w == window)
                break;
        }
        ImGui::ClearActiveID();
    }

    const ImVec2 delta = g.IO.MouseDelta;
    for (ImGuiWindow* w = hovered; w; w = w->ParentWindow)
    {
        if (w->ScrollMax.x > 0.0f || w->ScrollMax.y > 0.0f)
        {
            if (w->ScrollMax.y > 0.0f && delta.y != 0.0f)
                ImGui::SetScrollY(w, w->Scroll.y - delta.y);
            if (w->ScrollMax.x > 0.0f && delta.x != 0.0f)
                ImGui::SetScrollX(w, w->Scroll.x - delta.x);
            break;
        }
        if (w == window)
            break;
    }
}

void CADApp::cleanupSwapchain()
{
    auto device = m_vkContext->getDevice();

    for (auto framebuffer : m_swapchainFramebuffers)
    {
        vkDestroyFramebuffer(device, framebuffer, nullptr);
    }
    m_swapchainFramebuffers.clear();
}

void CADApp::cleanup()
{
    if (!m_initialized)
        return;

    // If device was lost, all Vulkan handles are invalid — attempting vkDestroy* on them
    // can crash inside the driver (see tombstone crash chain in BUILD_FIXES.md §17).
    // Skip all cleanup; OS reclaims the address space on process exit.
    if (m_deviceLost)
    {
        LOGE("cleanup: device lost — skipping vkDestroy calls");
        return;
    }

    auto device = m_vkContext->getDevice();
    if (device != VK_NULL_HANDLE)
    {
        vkDeviceWaitIdle(device);
    }

    m_objects.clear();
    m_sketchLineMesh.reset();
    if (m_gridMesh)
    {
        m_gridMesh.reset();
    }
    if (m_imguiDescriptorPool != VK_NULL_HANDLE)
    {
        ImGui_ImplVulkan_Shutdown();
        ImGui_ImplAndroid_Shutdown();
        ImGui::DestroyContext();
        vkDestroyDescriptorPool(device, m_imguiDescriptorPool, nullptr);
        m_imguiDescriptorPool = VK_NULL_HANDLE;
    }
    if (m_linePipeline != VK_NULL_HANDLE)
    {
        vkDestroyPipeline(device, m_linePipeline, nullptr);
        m_linePipeline = VK_NULL_HANDLE;
    }
    if (m_ghostPipeline != VK_NULL_HANDLE)
    {
        vkDestroyPipeline(device, m_ghostPipeline, nullptr);
        m_ghostPipeline = VK_NULL_HANDLE;
    }
    if (m_pipeline != VK_NULL_HANDLE)
    {
        vkDestroyPipeline(device, m_pipeline, nullptr);
        m_pipeline = VK_NULL_HANDLE;
    }
    if (m_pipelineLayout != VK_NULL_HANDLE)
    {
        vkDestroyPipelineLayout(device, m_pipelineLayout, nullptr);
        m_pipelineLayout = VK_NULL_HANDLE;
    }
    if (m_renderPass != VK_NULL_HANDLE)
    {
        vkDestroyRenderPass(device, m_renderPass, nullptr);
        m_renderPass = VK_NULL_HANDLE;
    }

    cleanupSwapchain();
    m_swapchain.reset();
    m_vkContext.reset();

    m_initialized = false;
}

void CADApp::onWindowResized(ANativeWindow* /*window*/, int32_t width, int32_t height)
{
    LOGI("onWindowResized ENTRY %dx%d vkCtx=%p swap=%p", width, height, (void*)m_vkContext.get(),
         (void*)m_swapchain.get());
    if (width <= 0 || height <= 0)
        return;
    if (!m_vkContext)
        return;

    m_vkContext->setDimensions(static_cast<uint32_t>(width), static_cast<uint32_t>(height));

    auto device = m_vkContext->getDevice();
    vkDeviceWaitIdle(device);

    cleanupSwapchain();
    m_swapchain.reset();
    initSwapchain();
    initFramebuffers();

    LOGI("onWindowResized: rebuild complete  swap=%dx%d", getSwapchainExtentW(),
         getSwapchainExtentH());
}

void CADApp::onTouchEvent(int32_t action, int32_t pointerCount, float x0, float y0, float x1,
                          float y1)
{
    if (action == AMOTION_EVENT_ACTION_DOWN)
    {
        m_activePointers = 1;
        m_downX = x0;
        m_downY = y0;
        m_maxDragDist = 0.0f;
        m_lastTouchX = x0;
        m_lastTouchY = y0;
        m_lastPinchDist = 0.0f;

        if (m_sketchMode && m_sketchTool == SketchTool::Freehand && m_swapchain)
        {
            float screenW = static_cast<float>(getSwapchainExtentW());
            float screenH = static_cast<float>(getSwapchainExtentH());
            if (screenW > 0.0f && screenH > 0.0f)
            {
                float aspect = screenW / screenH;
                auto viewProj = m_camera.getViewProjectionMatrix(aspect);
                auto ray = utils::math::Ray::screenPointToRay(x0, y0, screenW, screenH, viewProj);
                if (std::abs(ray.dir.y) > 1e-4f)
                {
                    float t = -ray.origin.y / ray.dir.y;
                    if (t > 0.0f)
                    {
                        float hitX = ray.origin.x + t * ray.dir.x;
                        float hitZ = ray.origin.z + t * ray.dir.z;
                        if (m_sketchPoints.empty())
                        {
                            m_sketchPoints.push_back({hitX, 0.005f, hitZ});
                            rebuildSketchMesh();
                        }
                        else
                        {
                            float dx = hitX - m_sketchPoints.back().x;
                            float dz = hitZ - m_sketchPoints.back().z;
                            if (std::hypot(dx, dz) >= 0.10f)
                            {
                                m_sketchPoints.push_back({hitX, 0.005f, hitZ});
                                rebuildSketchMesh();
                            }
                        }
                    }
                }
            }
        }
        return;
    }

    if (action == AMOTION_EVENT_ACTION_POINTER_DOWN)
    {
        m_activePointers = pointerCount;
        m_lastTouchX = x0;
        m_lastTouchY = y0;
        if (pointerCount >= 2)
        {
            m_lastPinchDist = std::hypot(x1 - x0, y1 - y0);
            m_lastMidX = (x0 + x1) * 0.5f;
            m_lastMidY = (y0 + y1) * 0.5f;
        }
        return;
    }

    if (action == AMOTION_EVENT_ACTION_UP)
    {
        // 3D Ray-Picking / 2D Sketch Tap on clean tap (< 12.0f movement)
        if (m_activePointers == 1 && m_maxDragDist < 12.0f && m_swapchain)
        {
            float screenW = static_cast<float>(getSwapchainExtentW());
            float screenH = static_cast<float>(getSwapchainExtentH());
            if (screenW > 0.0f && screenH > 0.0f)
            {
                float aspect = screenW / screenH;
                auto viewProj = m_camera.getViewProjectionMatrix(aspect);
                auto ray = utils::math::Ray::screenPointToRay(x0, y0, screenW, screenH, viewProj);

                if (m_measureMode)
                {
                    bool hitSurface = false;
                    float closestDist = 1e30f;
                    utils::math::Vec3f bestWorldHit{0.0f, 0.0f, 0.0f};
                    utils::math::Vec3f hitTriVerts[3];
                    bool hasHitTriangle = false;

                    for (const auto& obj : m_objects)
                    {
                        if (obj.cpuVertices.empty() || obj.cpuIndices.size() < 3)
                            continue;

                        auto model = obj.getModelMatrix();
                        auto invModel = model.inverted();

                        utils::math::Ray localRay;
                        localRay.origin = invModel * ray.origin;
                        localRay.dir = invModel.transformDirection(ray.dir).normalized();

                        float tAABB = 0.0f;
                        if (!utils::math::Ray::intersectAABB(localRay, obj.aabbMin, obj.aabbMax,
                                                             tAABB))
                            continue;

                        for (size_t ti = 0; ti + 2 < obj.cpuIndices.size(); ti += 3)
                        {
                            uint32_t i0 = obj.cpuIndices[ti];
                            uint32_t i1 = obj.cpuIndices[ti + 1];
                            uint32_t i2 = obj.cpuIndices[ti + 2];

                            if (i0 >= obj.cpuVertices.size() || i1 >= obj.cpuVertices.size() ||
                                i2 >= obj.cpuVertices.size())
                                continue;

                            utils::math::Vec3f lv0{obj.cpuVertices[i0].position[0],
                                                   obj.cpuVertices[i0].position[1],
                                                   obj.cpuVertices[i0].position[2]};
                            utils::math::Vec3f lv1{obj.cpuVertices[i1].position[0],
                                                   obj.cpuVertices[i1].position[1],
                                                   obj.cpuVertices[i1].position[2]};
                            utils::math::Vec3f lv2{obj.cpuVertices[i2].position[0],
                                                   obj.cpuVertices[i2].position[1],
                                                   obj.cpuVertices[i2].position[2]};

                            float tTri = 0.0f;
                            if (utils::math::Ray::intersectTriangle(localRay, lv0, lv1, lv2, tTri))
                            {
                                utils::math::Vec3f localHit = localRay.origin + localRay.dir * tTri;
                                utils::math::Vec3f worldHit = model * localHit;
                                float dist = (worldHit - ray.origin).length();
                                if (dist < closestDist)
                                {
                                    closestDist = dist;
                                    bestWorldHit = worldHit;
                                    hitSurface = true;
                                    hasHitTriangle = true;
                                    hitTriVerts[0] = model * lv0;
                                    hitTriVerts[1] = model * lv1;
                                    hitTriVerts[2] = model * lv2;
                                }
                            }
                        }
                    }

                    if (hitSurface && hasHitTriangle && m_measureSnapVertex)
                    {
                        float bestSnapDist = 0.18f;
                        for (int vi = 0; vi < 3; ++vi)
                        {
                            float d = (hitTriVerts[vi] - bestWorldHit).length();
                            if (d < bestSnapDist)
                            {
                                bestSnapDist = d;
                                bestWorldHit = hitTriVerts[vi];
                            }
                        }
                    }

                    if (!hitSurface)
                    {
                        // Fallback to ground plane Y = 0
                        if (std::abs(ray.dir.y) > 1e-4f)
                        {
                            float t = -ray.origin.y / ray.dir.y;
                            if (t > 0.0f)
                            {
                                bestWorldHit = {ray.origin.x + t * ray.dir.x, 0.0f,
                                                ray.origin.z + t * ray.dir.z};
                                if (m_snapToGrid)
                                {
                                    bestWorldHit.x = std::round(bestWorldHit.x / 0.25f) * 0.25f;
                                    bestWorldHit.z = std::round(bestWorldHit.z / 0.25f) * 0.25f;
                                }
                                hitSurface = true;
                            }
                        }
                    }

                    if (hitSurface)
                    {
                        if (m_measurePointCount == 0 || m_measurePointCount == 2)
                        {
                            m_measurePtA = bestWorldHit;
                            m_measurePointCount = 1;
                            LOGI("3D Caliper: Placed Point A at (%.3f, %.3f, %.3f)", m_measurePtA.x,
                                 m_measurePtA.y, m_measurePtA.z);
                        }
                        else if (m_measurePointCount == 1)
                        {
                            m_measurePtB = bestWorldHit;
                            m_measurePointCount = 2;
                            float dist = (m_measurePtB - m_measurePtA).length();
                            LOGI(
                                "3D Caliper: Placed Point B at (%.3f, %.3f, %.3f), Distance L = "
                                "%.3f",
                                m_measurePtB.x, m_measurePtB.y, m_measurePtB.z, dist);
                        }
                    }
                }
                else if (m_archWallDrawMode)
                {
                    // Intersect with ground plane Y = 0 to place wall chain points
                    if (std::abs(ray.dir.y) > 1e-4f)
                    {
                        float t = -ray.origin.y / ray.dir.y;
                        if (t > 0.0f)
                        {
                            float hitX = ray.origin.x + t * ray.dir.x;
                            float hitZ = ray.origin.z + t * ray.dir.z;
                            if (m_snapToGrid)
                            {
                                hitX = std::round(hitX / 0.25f) * 0.25f;
                                hitZ = std::round(hitZ / 0.25f) * 0.25f;
                            }
                            addWallChainPoint({hitX, 0.0f, hitZ});
                        }
                    }
                }
                else if (m_sketchMode)
                {
                    // Intersect with ground plane Y = 0
                    if (std::abs(ray.dir.y) > 1e-4f)
                    {
                        float t = -ray.origin.y / ray.dir.y;
                        if (t > 0.0f)
                        {
                            float hitX = ray.origin.x + t * ray.dir.x;
                            float hitZ = ray.origin.z + t * ray.dir.z;
                            if (m_snapToGrid)
                            {
                                hitX = std::round(hitX / 0.25f) * 0.25f;
                                hitZ = std::round(hitZ / 0.25f) * 0.25f;
                            }

                            switch (m_sketchTool)
                            {
                            case SketchTool::Polyline:
                            case SketchTool::SmoothCurve:
                                m_sketchPoints.push_back({hitX, 0.005f, hitZ});
                                rebuildSketchMesh();
                                LOGI("Sketch tap -> placed point (%.2f, 0.005, %.2f) [%zu pts]",
                                     hitX, hitZ, m_sketchPoints.size());
                                break;
                            case SketchTool::Freehand:
                                if (m_sketchPoints.empty())
                                {
                                    m_sketchPoints.push_back({hitX, 0.005f, hitZ});
                                    rebuildSketchMesh();
                                }
                                else
                                {
                                    float dx = hitX - m_sketchPoints.back().x;
                                    float dz = hitZ - m_sketchPoints.back().z;
                                    if (std::hypot(dx, dz) >= 0.10f)
                                    {
                                        m_sketchPoints.push_back({hitX, 0.005f, hitZ});
                                        rebuildSketchMesh();
                                    }
                                }
                                break;
                            case SketchTool::Circle:
                                m_sketchPoints = geometry::Primitives::create2DCircle(
                                    hitX, hitZ, m_sketchDimX * 0.5f, m_sketchSegments);
                                rebuildSketchMesh();
                                LOGI("Stamped Circle at (%.2f, %.2f) rad=%.2f", hitX, hitZ,
                                     m_sketchDimX * 0.5f);
                                break;
                            case SketchTool::Ellipse:
                                m_sketchPoints = geometry::Primitives::create2DEllipse(
                                    hitX, hitZ, m_sketchDimX * 0.5f, m_sketchDimZ * 0.5f,
                                    m_sketchSegments);
                                rebuildSketchMesh();
                                LOGI("Stamped Ellipse at (%.2f, %.2f) rx=%.2f, rz=%.2f", hitX, hitZ,
                                     m_sketchDimX * 0.5f, m_sketchDimZ * 0.5f);
                                break;
                            case SketchTool::Square:
                                m_sketchPoints =
                                    geometry::Primitives::create2DSquare(hitX, hitZ, m_sketchDimX);
                                rebuildSketchMesh();
                                LOGI("Stamped Square at (%.2f, %.2f) side=%.2f", hitX, hitZ,
                                     m_sketchDimX);
                                break;
                            case SketchTool::Rectangle:
                                m_sketchPoints = geometry::Primitives::create2DRectangle(
                                    hitX, hitZ, m_sketchDimX, m_sketchDimZ);
                                rebuildSketchMesh();
                                LOGI("Stamped Rectangle at (%.2f, %.2f) w=%.2f, d=%.2f", hitX, hitZ,
                                     m_sketchDimX, m_sketchDimZ);
                                break;
                            case SketchTool::Triangle:
                                m_sketchPoints = geometry::Primitives::create2DTriangle(
                                    hitX, hitZ, m_sketchDimX, m_sketchDimZ);
                                rebuildSketchMesh();
                                LOGI("Stamped Triangle at (%.2f, %.2f) base=%.2f, h=%.2f", hitX,
                                     hitZ, m_sketchDimX, m_sketchDimZ);
                                break;
                            case SketchTool::Wave:
                                m_sketchPoints = geometry::Primitives::create2DWave(
                                    hitX, hitZ, m_sketchDimX, m_sketchDimZ, m_sketchSegments);
                                rebuildSketchMesh();
                                LOGI("Stamped Wave at (%.2f, %.2f) len=%.2f, amp=%.2f", hitX, hitZ,
                                     m_sketchDimX, m_sketchDimZ * 0.3f);
                                break;
                            }
                        }
                    }
                }
                else if (m_pickSurfaceMode)
                {
                    int hitObjIndex = -1;
                    int hitSurfaceId = -1;
                    float closestDist = 1e30f;

                    for (size_t oi = 0; oi < m_objects.size(); ++oi)
                    {
                        const auto& obj = m_objects[oi];
                        if (obj.cpuVertices.empty() || obj.cpuIndices.size() < 3)
                            continue;

                        auto model = obj.getModelMatrix();
                        auto invModel = model.inverted();

                        utils::math::Ray localRay;
                        localRay.origin = invModel * ray.origin;
                        localRay.dir = invModel.transformDirection(ray.dir).normalized();

                        float tAABB = 0.0f;
                        if (!utils::math::Ray::intersectAABB(localRay, obj.aabbMin, obj.aabbMax,
                                                             tAABB))
                            continue;

                        for (size_t ti = 0; ti + 2 < obj.cpuIndices.size(); ti += 3)
                        {
                            uint32_t i0 = obj.cpuIndices[ti];
                            uint32_t i1 = obj.cpuIndices[ti + 1];
                            uint32_t i2 = obj.cpuIndices[ti + 2];
                            if (i0 >= obj.cpuVertices.size() || i1 >= obj.cpuVertices.size() ||
                                i2 >= obj.cpuVertices.size())
                                continue;

                            utils::math::Vec3f lv0{obj.cpuVertices[i0].position[0],
                                                   obj.cpuVertices[i0].position[1],
                                                   obj.cpuVertices[i0].position[2]};
                            utils::math::Vec3f lv1{obj.cpuVertices[i1].position[0],
                                                   obj.cpuVertices[i1].position[1],
                                                   obj.cpuVertices[i1].position[2]};
                            utils::math::Vec3f lv2{obj.cpuVertices[i2].position[0],
                                                   obj.cpuVertices[i2].position[1],
                                                   obj.cpuVertices[i2].position[2]};

                            float tTri = 0.0f;
                            if (utils::math::Ray::intersectTriangle(localRay, lv0, lv1, lv2, tTri))
                            {
                                utils::math::Vec3f localHit = localRay.origin + localRay.dir * tTri;
                                utils::math::Vec3f worldHit = model * localHit;
                                float dist = (worldHit - ray.origin).length();
                                if (dist < closestDist)
                                {
                                    closestDist = dist;
                                    hitObjIndex = static_cast<int>(oi);
                                    hitSurfaceId =
                                        static_cast<int>(std::round(obj.cpuVertices[i0].pbr[2]));
                                }
                            }
                        }
                    }

                    if (hitObjIndex >= 0)
                    {
                        m_selectedIndex = hitObjIndex;
                        for (size_t i = 0; i < m_objects.size(); ++i)
                        {
                            m_objects[i].isSelected = (static_cast<int>(i) == hitObjIndex);
                        }
                        m_objects[hitObjIndex].selectedSurfaceId = hitSurfaceId;
                        m_objects[hitObjIndex].ensureSurfaceMaterials();
                        LOGI("Picked Surface #%d on object %s", hitSurfaceId,
                             m_objects[hitObjIndex].name.c_str());
                    }
                }
                else
                {
                    int closestIndex = -1;
                    float minHit = 1e30f;

                    for (size_t i = 0; i < m_objects.size(); ++i)
                    {
                        const auto& obj = m_objects[i];
                        auto model = obj.getModelMatrix();
                        auto invModel = model.inverted();

                        utils::math::Ray localRay;
                        localRay.origin = invModel * ray.origin;
                        localRay.dir = invModel.transformDirection(ray.dir).normalized();

                        float tHit = 0.0f;
                        if (utils::math::Ray::intersectAABB(localRay, obj.aabbMin, obj.aabbMax,
                                                            tHit))
                        {
                            auto hitLocal = localRay.origin + localRay.dir * tHit;
                            auto hitWorld = model * hitLocal;
                            float hitDist = (hitWorld - ray.origin).length();

                            if (hitDist < minHit)
                            {
                                minHit = hitDist;
                                closestIndex = static_cast<int>(i);
                            }
                        }
                    }

                    if (closestIndex >= 0)
                    {
                        if (m_multiSelectTapMode)
                        {
                            m_objects[closestIndex].isSelected =
                                !m_objects[closestIndex].isSelected;
                            m_selectedIndex = closestIndex;
                        }
                        else
                        {
                            for (auto& obj : m_objects)
                            {
                                obj.isSelected = false;
                            }
                            m_objects[closestIndex].isSelected = true;
                            m_selectedIndex = closestIndex;
                        }
                    }
                    else
                    {
                        if (!m_multiSelectTapMode)
                        {
                            for (auto& obj : m_objects)
                            {
                                obj.isSelected = false;
                            }
                            m_selectedIndex = -1;
                        }
                    }

                    LOGI("Ray-picking tap at (%.1f, %.1f): selected object %d (%s)", x0, y0,
                         m_selectedIndex,
                         (m_selectedIndex >= 0 ? m_objects[m_selectedIndex].name.c_str()
                                               : "None / Background"));
                }
            }
        }
        m_activePointers = 0;
        m_lastPinchDist = 0.0f;
        m_maxDragDist = 0.0f;
        return;
    }

    if (action == AMOTION_EVENT_ACTION_CANCEL)
    {
        m_activePointers = 0;
        m_lastPinchDist = 0.0f;
        m_maxDragDist = 0.0f;
        return;
    }

    if (action == AMOTION_EVENT_ACTION_POINTER_UP)
    {
        m_activePointers = std::max(0, pointerCount - 1);
        m_lastTouchX = x0;
        m_lastTouchY = y0;
        m_lastPinchDist = 0.0f;
        return;
    }

    if (action == AMOTION_EVENT_ACTION_MOVE)
    {
        if (pointerCount == 1)
        {
            float drag = std::hypot(x0 - m_downX, y0 - m_downY);
            m_maxDragDist = std::max(m_maxDragDist, drag);

            if (m_sketchMode && m_sketchTool == SketchTool::Freehand && m_swapchain)
            {
                float screenW = static_cast<float>(getSwapchainExtentW());
                float screenH = static_cast<float>(getSwapchainExtentH());
                if (screenW > 0.0f && screenH > 0.0f)
                {
                    float aspect = screenW / screenH;
                    auto viewProj = m_camera.getViewProjectionMatrix(aspect);
                    auto ray =
                        utils::math::Ray::screenPointToRay(x0, y0, screenW, screenH, viewProj);
                    if (std::abs(ray.dir.y) > 1e-4f)
                    {
                        float t = -ray.origin.y / ray.dir.y;
                        if (t > 0.0f)
                        {
                            float hitX = ray.origin.x + t * ray.dir.x;
                            float hitZ = ray.origin.z + t * ray.dir.z;
                            if (m_sketchPoints.empty())
                            {
                                m_sketchPoints.push_back({hitX, 0.005f, hitZ});
                                rebuildSketchMesh();
                            }
                            else
                            {
                                float dx = hitX - m_sketchPoints.back().x;
                                float dz = hitZ - m_sketchPoints.back().z;
                                if (std::hypot(dx, dz) >= 0.10f)
                                {
                                    m_sketchPoints.push_back({hitX, 0.005f, hitZ});
                                    rebuildSketchMesh();
                                }
                            }
                        }
                    }
                }
                m_lastTouchX = x0;
                m_lastTouchY = y0;
                return;
            }

            float dx = x0 - m_lastTouchX;
            float dy = y0 - m_lastTouchY;
            m_camera.orbit(dx, dy);
            m_lastTouchX = x0;
            m_lastTouchY = y0;
        }
        else if (pointerCount >= 2)
        {
            m_maxDragDist = 999.0f;  // Multi-touch gestures are never single-tap selections
            float dist = std::hypot(x1 - x0, y1 - y0);
            float midX = (x0 + x1) * 0.5f;
            float midY = (y0 + y1) * 0.5f;

            if (m_lastPinchDist > 10.0f && dist > 10.0f)
            {
                m_camera.zoom(m_lastPinchDist / dist);
                m_camera.pan(midX - m_lastMidX, midY - m_lastMidY,
                             static_cast<float>(getSwapchainExtentH()));
            }

            m_lastPinchDist = dist;
            m_lastMidX = midX;
            m_lastMidY = midY;
            m_lastTouchX = x0;
            m_lastTouchY = y0;
        }
    }
}

bool CADApp::drawFrame()
{
    if (!m_vkContext || !m_swapchain || !m_pipeline || !m_ghostPipeline || !m_linePipeline ||
        !m_pipelineLayout || !m_renderPass)
    {
        LOGE(
            "FATAL: drawFrame #%u — null resource (vkCtx=%p swap=%p pipe=%p linePipe=%p "
            "layout=%p "
            "rp=%p)",
            m_drawFrameCount + 1, (void*)m_vkContext.get(), (void*)m_swapchain.get(),
            (void*)m_pipeline, (void*)m_linePipeline, (void*)m_pipelineLayout, (void*)m_renderPass);
        return false;
    }

    auto device = m_vkContext->getDevice();

    if (m_vsyncChanged)
    {
        LOGI("VSync mode changed to %s — recreating swapchain",
             m_vsync ? "120Hz FIFO" : "Uncapped Mailbox");
        vkDeviceWaitIdle(device);
        cleanupSwapchain();
        m_swapchain.reset();
        initSwapchain();
        initFramebuffers();
        m_vsyncChanged = false;
    }

    uint32_t frame = m_currentFrame % m_vkContext->getMaxFrames();

    VkFence fence = m_vkContext->getFence(frame);
    vkWaitForFences(device, 1, &fence, VK_TRUE, UINT64_MAX);
    vkResetFences(device, 1, &fence);

    VkSemaphore waitSem = m_vkContext->getWaitSemaphore(frame);
    VkSemaphore signalSem = m_vkContext->getSignalSemaphore(frame);
    VkCommandBuffer cmdBuf = m_vkContext->getCmdBuffer(frame);

    uint32_t imageIndex = 0;
    auto result = vkAcquireNextImageKHR(device, m_swapchain->getSwapchain(), UINT64_MAX, waitSem,
                                        VK_NULL_HANDLE, &imageIndex);

    if (result == VK_ERROR_OUT_OF_DATE_KHR || result == VK_SUBOPTIMAL_KHR)
    {
        LOGI("swapchain out of date on acquire, recreating");
        cleanupSwapchain();
        m_swapchain.reset();
        initSwapchain();
        initFramebuffers();
        return true;  // swapchain recreated; caller will continue on next frame
    }
    else if (result != VK_SUCCESS)
    {
        LOGE("vkAcquireNextImageKHR failed: %d", result);
        m_deviceLost = true;
        return false;
    }

    if (m_uiScaleDirty)  // style changes only between frames
    {
        m_uiScaleDirty = false;
        applyUiScale(m_uiConfig.densityScale * m_uiSize);
    }
    {
        // ImGui keeps popups (combo lists, tooltips) inside the display minus this padding; it is
        // symmetric, so use the larger inset per axis
        const ImVec2 lo = uiAreaMin();
        const ImVec2 hi = uiAreaMax();
        const ImVec2 display = ImGui::GetIO().DisplaySize;
        ImGui::GetStyle().DisplaySafeAreaPadding =
            ImVec2(std::max(lo.x, display.x - hi.x), std::max(lo.y, display.y - hi.y));
    }

    ImGui_ImplVulkan_NewFrame();
    ImGui_ImplAndroid_NewFrame();
    ImGui::NewFrame();

    renderImGui();

    ImGui::Render();

    vkResetCommandBuffer(cmdBuf, 0);
    recordCommandBuffer(cmdBuf, imageIndex);

    VkSubmitInfo submitInfo{};
    submitInfo.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;

    VkPipelineStageFlags waitStages[] = {VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT};
    submitInfo.waitSemaphoreCount = 1;
    submitInfo.pWaitSemaphores = &waitSem;
    submitInfo.pWaitDstStageMask = waitStages;
    submitInfo.commandBufferCount = 1;
    submitInfo.pCommandBuffers = &cmdBuf;
    submitInfo.signalSemaphoreCount = 1;
    submitInfo.pSignalSemaphores = &signalSem;

    try
    {
        VkResult submitResult =
            vkQueueSubmit(m_vkContext->getGraphicsQueue(), 1, &submitInfo, fence);
        if (submitResult == VK_ERROR_DEVICE_LOST)
        {
            LOGE("drawFrame: vkQueueSubmit VK_ERROR_DEVICE_LOST — GPU was lost, exiting");
            m_deviceLost = true;
            return false;
        }
        if (submitResult != VK_SUCCESS)
        {
            LOGE("FATAL: vkQueueSubmit FAILED (result=%d)", submitResult);
            m_deviceLost = true;
            return false;
        }

        VkPresentInfoKHR presentInfo{};
        presentInfo.sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR;
        presentInfo.waitSemaphoreCount = 1;
        presentInfo.pWaitSemaphores = &signalSem;
        VkSwapchainKHR swapchains[] = {m_swapchain->getSwapchain()};
        presentInfo.swapchainCount = 1;
        presentInfo.pSwapchains = swapchains;
        presentInfo.pImageIndices = &imageIndex;

        result = vkQueuePresentKHR(m_vkContext->getPresentQueue(), &presentInfo);
        if (result == VK_ERROR_OUT_OF_DATE_KHR || result == VK_SUBOPTIMAL_KHR)
        {
            LOGI("swapchain out of date on present, recreating (image=%u)", imageIndex);
            cleanupSwapchain();
            m_swapchain.reset();
            initSwapchain();
            initFramebuffers();
            return true;  // caller continues to next drawFrame
        }
        else if (result != VK_SUCCESS)
        {
            LOGE("vkQueuePresentKHR failed: %d", result);
            m_deviceLost = true;
            return false;
        }
    }
    catch (const std::exception& e)
    {
        LOGE("EXCEPTION in drawFrame: %s", e.what());
        return false;
    }
    catch (...)
    {
        LOGE("UNKNOWN EXCEPTION in drawFrame");
        return false;
    }

    m_drawFrameCount++;
    m_currentFrame = (m_currentFrame + 1) % m_vkContext->getMaxFrames();
    return true;
}

void CADApp::recordCommandBuffer(VkCommandBuffer commandBuffer, uint32_t imageIndex)
{
    if (!m_renderPass || !m_swapchainFramebuffers[imageIndex] || !m_swapchain || !m_pipeline ||
        !m_ghostPipeline || !m_linePipeline || !m_pipelineLayout)
    {
        LOGE(
            "recordCommandBuffer: null resource — rp=%p fb=%p swap=%p pipe=%p linePipe=%p "
            "layout=%p",
            (void*)m_renderPass, (void*)m_swapchainFramebuffers[imageIndex],
            (void*)m_swapchain.get(), (void*)m_pipeline, (void*)m_linePipeline,
            (void*)m_pipelineLayout);
        throw std::runtime_error("recordCommandBuffer: null pipeline resource");
    }

    VkCommandBufferBeginInfo beginInfo{};
    beginInfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    beginInfo.flags = 0;
    beginInfo.pInheritanceInfo = nullptr;

    if (vkBeginCommandBuffer(commandBuffer, &beginInfo) != VK_SUCCESS)
    {
        throw std::runtime_error("Failed to begin recording command buffer");
    }

    VkRenderPassBeginInfo renderPassInfo{};
    renderPassInfo.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
    renderPassInfo.renderPass = m_renderPass;
    renderPassInfo.framebuffer = m_swapchainFramebuffers[imageIndex];
    renderPassInfo.renderArea.offset = {0, 0};
    renderPassInfo.renderArea.extent = m_swapchain->getExtent();

    std::array<VkClearValue, 2> clearValues{};
    clearValues[0].color = {{0.08f, 0.15f, 0.28f, 1.0f}};
    clearValues[1].depthStencil = {1.0f, 0};
    renderPassInfo.clearValueCount = static_cast<uint32_t>(clearValues.size());
    renderPassInfo.pClearValues = clearValues.data();

    vkCmdBeginRenderPass(commandBuffer, &renderPassInfo, VK_SUBPASS_CONTENTS_INLINE);

    VkExtent2D extent = m_swapchain->getExtent();
    VkViewport viewport{};
    viewport.x = 0.0f;
    viewport.y = 0.0f;
    viewport.width = static_cast<float>(extent.width);
    viewport.height = static_cast<float>(extent.height);
    viewport.minDepth = 0.0f;
    viewport.maxDepth = 1.0f;
    vkCmdSetViewport(commandBuffer, 0, 1, &viewport);

    VkRect2D scissor{};
    scissor.offset = {0, 0};
    scissor.extent = extent;
    vkCmdSetScissor(commandBuffer, 0, 1, &scissor);

    float aspect = static_cast<float>(extent.width) / static_cast<float>(extent.height);
    utils::math::Mat4f viewProj = m_camera.getViewProjectionMatrix(aspect);
    utils::math::Mat4f view = m_camera.getViewMatrix();

    // 1. Draw CAD Reference Grid and XYZ Origin Triad (LINE_LIST)
    if (m_showGrid && m_gridMesh && m_gridMesh->getVertexCount() > 0)
    {
        vkCmdBindPipeline(commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, m_linePipeline);
        VkBuffer vertexBuffers[] = {m_gridMesh->getVertexBuffer()};
        VkDeviceSize offsets[] = {0};
        vkCmdBindVertexBuffers(commandBuffer, 0, 1, vertexBuffers, offsets);
        PushConstantData pcData{};
        pcData.mvp = viewProj;
        vkCmdPushConstants(commandBuffer, m_pipelineLayout, VK_SHADER_STAGE_VERTEX_BIT, 0,
                           sizeof(PushConstantData), &pcData);
        vkCmdDraw(commandBuffer, m_gridMesh->getVertexCount(), 1, 0, 0);
    }

    // 2. Draw 2D Sketch Profile Lines (LINE_LIST)
    if (m_sketchLineMesh && m_sketchLineMesh->getVertexCount() > 0)
    {
        vkCmdBindPipeline(commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, m_linePipeline);
        VkBuffer vertexBuffers[] = {m_sketchLineMesh->getVertexBuffer()};
        VkDeviceSize offsets[] = {0};
        vkCmdBindVertexBuffers(commandBuffer, 0, 1, vertexBuffers, offsets);
        PushConstantData pcData{};
        pcData.mvp = viewProj;
        vkCmdPushConstants(commandBuffer, m_pipelineLayout, VK_SHADER_STAGE_VERTEX_BIT, 0,
                           sizeof(PushConstantData), &pcData);
        vkCmdDraw(commandBuffer, m_sketchLineMesh->getVertexCount(), 1, 0, 0);
    }

    // 3. Draw 3D Solid CAD Parts (TRIANGLE_LIST)
    if (m_showSolid)
    {
        // Pass 1: Opaque +ve Solids (m_pipeline, alpha = 1.0f)
        vkCmdBindPipeline(commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, m_pipeline);
        for (const auto& obj : m_objects)
        {
            if (obj.isNegative || !obj.solidMesh || obj.solidMesh->getVertexCount() == 0)
                continue;

            auto model = obj.getModelMatrix();
            auto normalMatView = (view * model).inverted().transposed();

            PushConstantData pcData{};
            pcData.mvp = viewProj * model;

            // Row 0 of normal matrix + materialColor.r
            pcData.normalRow0[0] = normalMatView(0, 0);
            pcData.normalRow0[1] = normalMatView(0, 1);
            pcData.normalRow0[2] = normalMatView(0, 2);
            pcData.normalRow0[3] = obj.materialColor.x;

            // Row 1 of normal matrix + materialColor.g
            pcData.normalRow1[0] = normalMatView(1, 0);
            pcData.normalRow1[1] = normalMatView(1, 1);
            pcData.normalRow1[2] = normalMatView(1, 2);
            pcData.normalRow1[3] = obj.materialColor.y;

            // Row 2 of normal matrix + materialColor.b
            pcData.normalRow2[0] = normalMatView(2, 0);
            pcData.normalRow2[1] = normalMatView(2, 1);
            pcData.normalRow2[2] = normalMatView(2, 2);
            pcData.normalRow2[3] = obj.materialColor.z;

            // PBR parameters: metallic, roughness, useMaterialColor (0 = vertex colors, 1 =
            // material preset), alpha
            pcData.pbrParams[0] = obj.metallic;
            pcData.pbrParams[1] = obj.roughness;
            pcData.pbrParams[2] = (obj.materialPreset > 0) ? 1.0f : 0.0f;
            pcData.pbrParams[3] = 1.0f;

            VkBuffer vertexBuffers[] = {obj.solidMesh->getVertexBuffer()};
            VkDeviceSize offsets[] = {0};
            vkCmdBindVertexBuffers(commandBuffer, 0, 1, vertexBuffers, offsets);

            if (obj.solidMesh->hasIndices())
            {
                vkCmdBindIndexBuffer(commandBuffer, obj.solidMesh->getIndexBuffer(), 0,
                                     VK_INDEX_TYPE_UINT32);
                vkCmdPushConstants(commandBuffer, m_pipelineLayout, VK_SHADER_STAGE_VERTEX_BIT, 0,
                                   sizeof(PushConstantData), &pcData);
                vkCmdDrawIndexed(commandBuffer, obj.solidMesh->getIndexCount(), 1, 0, 0, 0);
            }
            else
            {
                vkCmdPushConstants(commandBuffer, m_pipelineLayout, VK_SHADER_STAGE_VERTEX_BIT, 0,
                                   sizeof(PushConstantData), &pcData);
                vkCmdDraw(commandBuffer, obj.solidMesh->getVertexCount(), 1, 0, 0);
            }
        }

        // Pass 2: Transparent -ve Ghost Cutters (m_ghostPipeline, alpha = 0.38f)
        vkCmdBindPipeline(commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, m_ghostPipeline);
        for (const auto& obj : m_objects)
        {
            if (!obj.isNegative || !obj.solidMesh || obj.solidMesh->getVertexCount() == 0)
                continue;

            auto model = obj.getModelMatrix();
            auto normalMatView = (view * model).inverted().transposed();

            PushConstantData pcData{};
            pcData.mvp = viewProj * model;

            // Red cutter tint
            pcData.normalRow0[0] = normalMatView(0, 0);
            pcData.normalRow0[1] = normalMatView(0, 1);
            pcData.normalRow0[2] = normalMatView(0, 2);
            pcData.normalRow0[3] = 0.95f;

            pcData.normalRow1[0] = normalMatView(1, 0);
            pcData.normalRow1[1] = normalMatView(1, 1);
            pcData.normalRow1[2] = normalMatView(1, 2);
            pcData.normalRow1[3] = 0.35f;

            pcData.normalRow2[0] = normalMatView(2, 0);
            pcData.normalRow2[1] = normalMatView(2, 1);
            pcData.normalRow2[2] = normalMatView(2, 2);
            pcData.normalRow2[3] = 0.30f;

            pcData.pbrParams[0] = 0.10f;
            pcData.pbrParams[1] = 0.60f;
            pcData.pbrParams[2] = 1.0f;
            pcData.pbrParams[3] = 0.38f;

            VkBuffer vertexBuffers[] = {obj.solidMesh->getVertexBuffer()};
            VkDeviceSize offsets[] = {0};
            vkCmdBindVertexBuffers(commandBuffer, 0, 1, vertexBuffers, offsets);

            if (obj.solidMesh->hasIndices())
            {
                vkCmdBindIndexBuffer(commandBuffer, obj.solidMesh->getIndexBuffer(), 0,
                                     VK_INDEX_TYPE_UINT32);
                vkCmdPushConstants(commandBuffer, m_pipelineLayout, VK_SHADER_STAGE_VERTEX_BIT, 0,
                                   sizeof(PushConstantData), &pcData);
                vkCmdDrawIndexed(commandBuffer, obj.solidMesh->getIndexCount(), 1, 0, 0, 0);
            }
            else
            {
                vkCmdPushConstants(commandBuffer, m_pipelineLayout, VK_SHADER_STAGE_VERTEX_BIT, 0,
                                   sizeof(PushConstantData), &pcData);
                vkCmdDraw(commandBuffer, obj.solidMesh->getVertexCount(), 1, 0, 0);
            }
        }
    }

    // 4. Draw Wireframe Feature Lines & Selected Part Highlighting (LINE_LIST)
    vkCmdBindPipeline(commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, m_linePipeline);
    for (size_t i = 0; i < m_objects.size(); ++i)
    {
        const auto& obj = m_objects[i];
        bool isSelected = (obj.isSelected || static_cast<int>(i) == m_selectedIndex);

        if (!m_showWireframe && !isSelected && !obj.isNegative)
            continue;

        auto* meshToDraw = (isSelected && obj.selectedWireframeMesh)
                               ? obj.selectedWireframeMesh.get()
                               : obj.wireframeMesh.get();

        if (!meshToDraw || meshToDraw->getVertexCount() == 0)
            continue;

        auto model = obj.getModelMatrix();
        PushConstantData pcData{};
        pcData.mvp = viewProj * model;
        VkBuffer vertexBuffers[] = {meshToDraw->getVertexBuffer()};
        VkDeviceSize offsets[] = {0};
        vkCmdBindVertexBuffers(commandBuffer, 0, 1, vertexBuffers, offsets);
        vkCmdPushConstants(commandBuffer, m_pipelineLayout, VK_SHADER_STAGE_VERTEX_BIT, 0,
                           sizeof(PushConstantData), &pcData);
        vkCmdDraw(commandBuffer, meshToDraw->getVertexCount(), 1, 0, 0);
    }

    // 4. Render Dear ImGui Viewport Overlay
    ImDrawData* drawData = ImGui::GetDrawData();
    if (drawData)
    {
        ImGui_ImplVulkan_RenderDrawData(drawData, commandBuffer);
    }

    vkCmdEndRenderPass(commandBuffer);

    if (vkEndCommandBuffer(commandBuffer) != VK_SUCCESS)
    {
        throw std::runtime_error("Failed to record command buffer");
    }
}

}  // namespace app
