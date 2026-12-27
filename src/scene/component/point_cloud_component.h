#pragma once
#include <string>
#include <vector>
#include <memory>
#include <vulkan/vulkan.h>
#include <glm/glm.hpp>
#include "scene/component.h"
#include "scene/component/i_renderable.h"
#include "scene/component/i_pre_renderable.h"
#include "scene/io/point_cloud_types.h"

namespace tri
{
    class Camera;
    class StorageBuffer;
    class CommandBuffer;
    class GraphicsContext;

    // Component that represents and renders a point cloud, either loaded from a file or
    // replaced at runtime (e.g. by a depth sensor).
    // Renders camera-facing quad billboard polygons via GPU instancing.
    class PointCloudComponent : public IComponent, public IRenderable, public IPreRenderable
    {
    public:
        PointCloudComponent(GraphicsContext& context, const std::string& ply_file);
        // Creates an empty point cloud that can hold up to max_points points.
        PointCloudComponent(GraphicsContext& context, size_t max_points, float point_size);
        ~PointCloudComponent() override;

        void PreRender(const Camera& camera, const glm::dmat4& world_transform) override;

        void Render(CommandBuffer& command_buffer, VkPipelineLayout pipeline_layout, uint32_t transform_index) const override;

        void SetupResources(VkDescriptorSet descriptor_set, VkBuffer ubo, VkBuffer transform_buffer) override;

        // Replaces all points. Points beyond the capacity are dropped.
        // The GPU must not be using this component when this is called.
        void SetPoints(const std::vector<PointCloudVertex>& vertices);

        void SetPointSize(float size) { point_size_ = size; }
        float GetPointSize() const { return point_size_; }
        float* GetPointSizePtr() { return &point_size_; }

        void SetDescriptorSet(VkDescriptorSet descriptor_set) { descriptor_set_ = descriptor_set; }
        const std::shared_ptr<StorageBuffer>& GetPointCloudBuffer() const { return point_cloud_buffer_; }
        const std::shared_ptr<StorageBuffer>& GetIndexBuffer() const { return index_buffer_; }

        // Bounding volume for framing & orbit center
        glm::dvec3 GetCenter() const { return center_; }
        double GetBoundingRadius() const { return bounding_radius_; }
        bool HasBounds() const { return has_bounds_; }

    private:
        void LoadPointCloud();
        void StorePoints(const std::vector<PointCloudVertex>& vertices, size_t count);
        void CreateBuffers(size_t max_points);
        void UploadPoints();
        void SortPoints(const glm::mat4& view, const glm::dmat4& world_transform, const glm::dvec3& camera_position);

        std::string ply_file_;
        std::vector<GpuPoint> gpu_points_;
        std::vector<PointSortEntry> point_indices_;

        std::shared_ptr<StorageBuffer> point_cloud_buffer_;
        std::shared_ptr<StorageBuffer> index_buffer_;
        VkDescriptorSet descriptor_set_ = VK_NULL_HANDLE;
        GraphicsContext& context_;
        float point_size_ = 0.015f;

        // Bounding volume
        glm::dvec3 bounds_min_{ 0.0 };
        glm::dvec3 bounds_max_{ 0.0 };
        glm::dvec3 center_{ 0.0 };
        double bounding_radius_{ 1.0 };
        bool has_bounds_{ false };
    };
} // namespace tri

