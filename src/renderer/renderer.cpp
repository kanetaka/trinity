#include "renderer/renderer.h"
#include "graphics/graphics_context.h"
#include "graphics/swapchain.h"
#include "scene/io/shader_loader.h"
#include "core/asset_path.h"
#include "graphics/pipeline/graphics_pipeline_builder.h"
#include "graphics/resource/buffer_resource.h"
#include "scene/object.h"
#include "scene/scene.h"
#include "scene/component/i_renderable.h"
#include "scene/component/point_cloud_component.h"
#include "renderer/ui/ui_manager.h"
#include "geometry/camera.h"
#include <stdexcept>
#include <algorithm>

using namespace tri;

Renderer::Renderer(GraphicsContext& context, Scene* scene)
    : context_(context)
    , scene_(scene)
    , screen_width_(0)
    , screen_height_(0)
{
}

Renderer::~Renderer()
{
}

bool Renderer::Initialize(float screen_width, float screen_height)
{
    if (screen_width <= 0.0f || screen_height <= 0.0f)
    {
        auto extent = context_.GetSwapchain()->GetExtent();
        screen_width_ = static_cast<float>(extent.width);
        screen_height_ = static_cast<float>(extent.height);
    }
    else
    {
        screen_width_ = screen_width;
        screen_height_ = screen_height;
    }

    // Create uniform buffer for camera data
    uniform_buffer_ = UniformBuffer::Create(context_, 256); // Assuming sizeof(CameraUBO)

    // Create storage buffer for entity transforms (batch transfer)
    // Assuming max 1024 entities for now
    transform_buffer_ = StorageBuffer::Create(context_, sizeof(glm::mat4) * 1024, StorageBuffer::AccessMode::CpuAccessible);

    CreateDescriptorSetLayout();
    CreateDescriptorPool();
    InitializeGraphicsPipeline();

    return true;
}

void Renderer::WaitIdle()
{
    context_.WaitIdle();
}

void Renderer::Shutdown()
{
    context_.WaitIdle();
    auto device = context_.GetVkDevice();

    if (uniform_buffer_)
    {
        uniform_buffer_->Cleanup();
        uniform_buffer_.reset();
    }

    if (transform_buffer_)
    {
        transform_buffer_->Cleanup();
        transform_buffer_.reset();
    }

    if (splat_pipeline_)
    {
        vkDestroyPipeline(device, splat_pipeline_, nullptr);
        splat_pipeline_ = VK_NULL_HANDLE;
    }
    if (point_cloud_pipeline_)
    {
        vkDestroyPipeline(device, point_cloud_pipeline_, nullptr);
        point_cloud_pipeline_ = VK_NULL_HANDLE;
    }
    if (pipeline_layout_)
    {
        vkDestroyPipelineLayout(device, pipeline_layout_, nullptr);
        pipeline_layout_ = VK_NULL_HANDLE;
    }
    if (descriptor_set_layout_)
    {
        vkDestroyDescriptorSetLayout(device, descriptor_set_layout_, nullptr);
        descriptor_set_layout_ = VK_NULL_HANDLE;
    }
    if (descriptor_pool_)
    {
        vkDestroyDescriptorPool(device, descriptor_pool_, nullptr);
        descriptor_pool_ = VK_NULL_HANDLE;
    }
}

void Renderer::UpdateCamera(float aspect)
{
    assert(camera_ != nullptr);
    if (camera_)
    {
        UpdateCamera(*camera_, aspect);
    }
}

void Renderer::UpdateCamera(const Camera& camera, float aspect)
{
    camera_ = &camera;
    view_ = camera.GetViewMatrix();
    projection_ = camera.GetProjectionMatrix(aspect);
    camera_pos_ = camera.GetPosition();
    UpdateUniformBuffer();
}

void Renderer::PreRender()
{
    assert(scene_ != nullptr);
    assert(camera_ != nullptr);
    if (scene_ && camera_)
    {
        scene_->PreRender(*camera_);
    }
}

void Renderer::PreRender(const Camera& camera)
{
    assert(scene_ != nullptr);
    if (scene_)
    {
        scene_->PreRender(camera);
    }
}

void Renderer::PreRender(Scene& scene, const Camera& camera)
{
    scene.PreRender(camera);
}

void Renderer::Draw()
{
    assert(scene_ != nullptr);
    Draw(ui_manager_);
}

void Renderer::Draw(UiManager* ui_manager)
{
    assert(scene_ != nullptr);
    if (scene_)
    {
        Draw(*scene_, ui_manager ? ui_manager : ui_manager_);
    }
}

void Renderer::Draw(const Scene& scene, UiManager* ui_manager)
{
    if (render_items_dirty_ || scene.IsRenderDirty())
    {
        render_items_.clear();
        const auto& entries = scene.GetRenderEntries();
        render_items_.reserve(entries.size());

        for (const auto& entry : entries)
        {
            int order = 0;
            if (entry.component)
            {
                order = entry.component->GetRenderOrder();
                auto it = type_orders_.find(std::type_index(typeid(*entry.component)));
                if (it != type_orders_.end())
                {
                    order += it->second;
                }
            }
            render_items_.push_back(RenderItem{ entry.renderable, entry.object, order });
        }

        std::stable_sort(render_items_.begin(), render_items_.end(),
            [](const RenderItem& a, const RenderItem& b)
            {
                return a.render_order < b.render_order;
            });

        render_items_dirty_ = false;
        scene.ClearRenderDirty();
    }

    RenderInternal(ui_manager ? ui_manager : ui_manager_);
}

void Renderer::Draw(Object& root, UiManager* ui_manager)
{
    if (auto* scene = root.GetScene())
    {
        Draw(*scene, ui_manager);
        return;
    }

    render_items_.clear();
    CollectRenderItems(root, render_items_);
    std::stable_sort(render_items_.begin(), render_items_.end(),
        [](const RenderItem& a, const RenderItem& b)
        {
            return a.render_order < b.render_order;
        });
    RenderInternal(ui_manager ? ui_manager : ui_manager_);
}

void Renderer::RenderInternal(UiManager* ui_manager)
{
    auto& graphics_ctx = context_;

    if (graphics_ctx.AcquireNextImage() != VK_SUCCESS)
    {
        return;
    }

    auto* frame_ctx = graphics_ctx.GetCurrentFrameContext();
    auto& command_buffer = frame_ctx->commandBuffer;
    command_buffer->Begin();

    auto& swapchain = graphics_ctx.GetSwapchain();
    auto image_view = swapchain->GetCurrentView();
    auto extent = swapchain->GetExtent();

    VkImageSubresourceRange range{ VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };

    command_buffer->TransitionLayout(
        swapchain->GetCurrentImage(), range,
        ImageLayoutTransition::FromUndefinedToColorAttachment());

    VkRenderingAttachmentInfo color_attachment{};
    color_attachment.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
    color_attachment.imageView = image_view;
    color_attachment.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    color_attachment.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
    color_attachment.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    VkClearValue clear_color = { {{0.1f, 0.1f, 0.1f, 1.0f}} };
    color_attachment.clearValue = clear_color;

    VkRenderingInfo rendering_info{};
    rendering_info.sType = VK_STRUCTURE_TYPE_RENDERING_INFO;
    rendering_info.renderArea.offset = { 0, 0 };
    rendering_info.renderArea.extent = extent;
    rendering_info.layerCount = 1;
    rendering_info.colorAttachmentCount = 1;
    rendering_info.pColorAttachments = &color_attachment;

    vkCmdBeginRendering(command_buffer->Get(), &rendering_info);

    VkPipeline current_pipeline = VK_NULL_HANDLE;

    for (const auto& item : render_items_)
    {
        VkPipeline needed_pipeline = splat_pipeline_;
        if (dynamic_cast<PointCloudComponent*>(item.renderable))
        {
            needed_pipeline = point_cloud_pipeline_;
        }

        if (needed_pipeline != current_pipeline && needed_pipeline != VK_NULL_HANDLE)
        {
            vkCmdBindPipeline(command_buffer->Get(), VK_PIPELINE_BIND_POINT_GRAPHICS, needed_pipeline);
            current_pipeline = needed_pipeline;
        }

        item.renderable->Render(*command_buffer, pipeline_layout_, item.object->GetTransformIndex());
    }

    if (ui_manager)
    {
        ui_manager->Render(*command_buffer);
    }

    vkCmdEndRendering(command_buffer->Get());

    command_buffer->TransitionLayout(swapchain->GetCurrentImage(),
        range, ImageLayoutTransition::FromColorToPresent());

    command_buffer->End();

    graphics_ctx.SubmitPresent();
}

void Renderer::CollectRenderItems(Object& object, std::vector<RenderItem>& out_items)
{
    object.ForEachComponent<IRenderable>([&](IRenderable& renderable)
        {
            int order = 0;
            if (auto* comp = dynamic_cast<IComponent*>(&renderable))
            {
                order = comp->GetRenderOrder();
                auto it = type_orders_.find(std::type_index(typeid(*comp)));
                if (it != type_orders_.end())
                {
                    order += it->second;
                }
            }
            out_items.push_back(RenderItem{ &renderable, &object, order });
        });

    for (auto& child : object.GetChildren())
    {
        CollectRenderItems(*child, out_items);
    }
}

VkDescriptorSet Renderer::AllocateDescriptorSet()
{
    auto device = context_.GetVkDevice();
    VkDescriptorSetAllocateInfo alloc_info{};
    alloc_info.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
    alloc_info.descriptorPool = descriptor_pool_;
    alloc_info.descriptorSetCount = 1;
    alloc_info.pSetLayouts = &descriptor_set_layout_;

    VkDescriptorSet set;
    if (vkAllocateDescriptorSets(device, &alloc_info, &set) != VK_SUCCESS)
    {
        return VK_NULL_HANDLE;
    }
    return set;
}

void Renderer::RegisterComponent(IComponent& component, int render_order)
{
    if (render_order != 0)
    {
        component.SetRenderOrder(render_order);
    }
    else
    {
        auto it = type_orders_.find(std::type_index(typeid(component)));
        if (it != type_orders_.end())
        {
            component.SetRenderOrder(it->second);
        }
    }

    VkDescriptorSet set = AllocateDescriptorSet();
    component.SetupResources(set, uniform_buffer_->GetVkBuffer(), transform_buffer_->GetVkBuffer());
}

void Renderer::ReleaseComponentResources()
{
    vkResetDescriptorPool(context_.GetVkDevice(), descriptor_pool_, 0);
}


struct CameraUbo
{
    glm::mat4 view;
    glm::mat4 proj;
    glm::vec2 viewport;
    glm::vec2 padding;
};

void Renderer::UpdateUniformBuffer()
{
    CameraUbo ubo{};
    ubo.view = view_;
    ubo.proj = projection_;
    ubo.viewport = glm::vec2(screen_width_, screen_height_);

    void* data = uniform_buffer_->Map();
    memcpy(data, &ubo, sizeof(ubo));
    uniform_buffer_->Unmap();
}

void Renderer::UpdateTransformBuffer()
{
    assert(scene_ != nullptr);
    if (scene_)
    {
        UpdateTransformBuffer(*scene_);
    }
}

void Renderer::UpdateTransformBuffer(const Scene& scene)
{
    const auto& objects = scene.GetOrderedObjects();
    if (objects.empty()) return;

    std::vector<glm::mat4> matrices;
    matrices.reserve(objects.size());
    for (const auto* object : objects)
    {
        glm::dmat4 rel = object->GetWorldTransform();
        rel[3][0] -= camera_pos_.x;
        rel[3][1] -= camera_pos_.y;
        rel[3][2] -= camera_pos_.z;
        matrices.push_back(glm::mat4(rel));
    }

    void* data = transform_buffer_->Map();
    memcpy(data, matrices.data(), matrices.size() * sizeof(glm::mat4));
    transform_buffer_->Unmap();
}

bool Renderer::CreateDescriptorSetLayout()
{
    auto device = context_.GetVkDevice();

    VkDescriptorSetLayoutBinding ubo_binding{};
    ubo_binding.binding = 0;
    ubo_binding.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    ubo_binding.descriptorCount = 1;
    ubo_binding.stageFlags = VK_SHADER_STAGE_VERTEX_BIT;

    VkDescriptorSetLayoutBinding splat_binding{};
    splat_binding.binding = 1;
    splat_binding.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    splat_binding.descriptorCount = 1;
    splat_binding.stageFlags = VK_SHADER_STAGE_VERTEX_BIT;

    VkDescriptorSetLayoutBinding idx_binding{};
    idx_binding.binding = 2;
    idx_binding.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    idx_binding.descriptorCount = 1;
    idx_binding.stageFlags = VK_SHADER_STAGE_VERTEX_BIT;

    VkDescriptorSetLayoutBinding transform_binding{};
    transform_binding.binding = 3;
    transform_binding.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    transform_binding.descriptorCount = 1;
    transform_binding.stageFlags = VK_SHADER_STAGE_VERTEX_BIT;

    std::vector<VkDescriptorSetLayoutBinding> bindings = {
            ubo_binding, splat_binding, idx_binding, transform_binding };
    VkDescriptorSetLayoutCreateInfo layout_info{};
    layout_info.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    layout_info.bindingCount = static_cast<uint32_t>(bindings.size());
    layout_info.pBindings = bindings.data();

    if (vkCreateDescriptorSetLayout(
        device, &layout_info, nullptr, &descriptor_set_layout_) != VK_SUCCESS)
    {
        return false;
    }
    return true;
}

bool Renderer::CreateDescriptorPool()
{
    auto device = context_.GetVkDevice();

    std::vector<VkDescriptorPoolSize> pool_sizes =
    {
        { VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 10 },
        { VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 20 } };

    VkDescriptorPoolCreateInfo pool_info{};
    pool_info.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
    pool_info.poolSizeCount = static_cast<uint32_t>(pool_sizes.size());
    pool_info.pPoolSizes = pool_sizes.data();
    pool_info.maxSets = 10;

    if (vkCreateDescriptorPool(device, &pool_info, nullptr, &descriptor_pool_) != VK_SUCCESS)
    {
        return false;
    }
    return true;
}

bool Renderer::InitializeGraphicsPipeline()
{
    auto& graphics_ctx = context_;
    auto device = graphics_ctx.GetVkDevice();
    auto extent = graphics_ctx.GetSwapchain()->GetExtent();

    // Load Shaders
    auto vert_module =
        LoadShaderModule(device, GetAssetRootPath() / "shader" / "splat" / "splat.vert.spv");
    auto frag_module =
        LoadShaderModule(device, GetAssetRootPath() / "shader" / "splat" / "splat.frag.spv");

    VkPushConstantRange pushRange{};
    pushRange.stageFlags = VK_SHADER_STAGE_VERTEX_BIT;
    pushRange.offset = 0;
    pushRange.size = sizeof(uint32_t) * 2; // matrixIndex + pointSize

    VkPipelineLayoutCreateInfo pipeline_layout_info{};
    pipeline_layout_info.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    pipeline_layout_info.setLayoutCount = 1;
    pipeline_layout_info.pSetLayouts = &descriptor_set_layout_;
    pipeline_layout_info.pushConstantRangeCount = 1;
    pipeline_layout_info.pPushConstantRanges = &pushRange;

    if (vkCreatePipelineLayout(device, &pipeline_layout_info, nullptr, &pipeline_layout_) != VK_SUCCESS)
    {
        return false;
    }

    GraphicsPipelineBuilder builder;
    splat_pipeline_ = builder.AddShaderStage(VK_SHADER_STAGE_VERTEX_BIT, vert_module, "main")
        .AddShaderStage(VK_SHADER_STAGE_FRAGMENT_BIT, frag_module, "main")
        .SetVertexInput(nullptr, 0, nullptr, 0)
        .SetViewport(extent)
        .SetPipelineLayout(pipeline_layout_)
        .UseDynamicRendering(graphics_ctx.GetSwapchain()->GetFormat().format, VK_FORMAT_UNDEFINED)
        .EnableAlphaBlend()
        .Build(device);

    vkDestroyShaderModule(device, vert_module, nullptr);
    vkDestroyShaderModule(device, frag_module, nullptr);

    // Load PointCloud Shaders
    auto pc_vert_module =
        LoadShaderModule(device, GetAssetRootPath() / "shader" / "point_cloud" / "point_cloud.vert.spv");
    auto pc_frag_module =
        LoadShaderModule(device, GetAssetRootPath() / "shader" / "point_cloud" / "point_cloud.frag.spv");

    if (pc_vert_module != VK_NULL_HANDLE && pc_frag_module != VK_NULL_HANDLE)
    {
        GraphicsPipelineBuilder pc_builder;
        point_cloud_pipeline_ = pc_builder.AddShaderStage(VK_SHADER_STAGE_VERTEX_BIT, pc_vert_module, "main")
            .AddShaderStage(VK_SHADER_STAGE_FRAGMENT_BIT, pc_frag_module, "main")
            .SetVertexInput(nullptr, 0, nullptr, 0)
            .SetViewport(extent)
            .SetPipelineLayout(pipeline_layout_)
            .UseDynamicRendering(graphics_ctx.GetSwapchain()->GetFormat().format, VK_FORMAT_UNDEFINED)
            .EnableAlphaBlend()
            .Build(device);

        vkDestroyShaderModule(device, pc_vert_module, nullptr);
        vkDestroyShaderModule(device, pc_frag_module, nullptr);
    }

    return true;
}
