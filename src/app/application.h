#pragma once
#include <SDL3/SDL.h>
#include <memory>
#include <vector>
#include <string>
#include <chrono>
#ifndef GLM_FORCE_DEPTH_ZERO_TO_ONE
#define GLM_FORCE_DEPTH_ZERO_TO_ONE
#endif
#include "app/i_application.h"
#include "geometry/camera.h"
#include "renderer/ui/ui_manager.h"
#include "scene/scene.h"
#include "scene/io/point_cloud_types.h"

namespace tri
{
    class Renderer;
    class GraphicsContext;
    class ColmapReconstructor;
    class KinectCapture;
    class RgbdVideoPlayer;
    class PointCloudComponent;
    enum class KinectDepthMode;
    struct KinectRecordingOptions;

    class Application : public IApplication
    {
    public:
        Application();
        virtual ~Application() override;

        void OnInitialize() override;
        void OnDrawFrame() override;
        void OnCleanup() override;

        static int Run(const std::string& json_args);

        void LoadPly(const std::string& path);
        void LoadPointCloud(const std::string& path);
        void Load3dgs(const std::string& path);
        void LoadRgbdVideo(const std::string& path);
        void CloseRgbdVideo();
        void SeekRgbdVideo(double time_sec);
        void StepRgbdVideo();
        void StartColmapReconstruction(const std::string& input_dir, int quality_index);
        void StartKinect(KinectDepthMode mode);
        void StopKinect();
        void StartKinectRecording(const std::string& output_path, const KinectRecordingOptions& options);
        void StopKinectRecording();

        Object& GetRootObject() { return scene_->GetRoot(); }

        tri::Renderer* GetRenderer() { return renderer_.get(); }
        tri::Camera& GetCamera() { return camera_; }
        tri::Scene& GetScene() { return *scene_; }
        tri::UiManager& GetUiManager() { return *ui_manager_; }
        tri::GraphicsContext& GetGraphicsContext() { return *graphics_context_; }
        const tri::GraphicsContext& GetGraphicsContext() const { return *graphics_context_; }


#if defined(__ANDROID__)
        void OnSurfaceChanged() override;
#endif

        void ProcessInput(const Uint8* state, float delta_time);
        void ProcessMouseMotion(float xrel, float yrel);
        void ProcessMouseScroll(float yoffset);
        void ProcessMousePanning(float xrel, float yrel);

    private:
        void ClearScene();
        void UpdateKinect(float delta_time);
        void UpdateRgbdVideo(float delta_time);

        std::string ply_file_;
        tri::Camera camera_;

        std::unique_ptr<tri::Renderer> renderer_;
        std::unique_ptr<tri::Scene> scene_;
        std::unique_ptr<tri::UiManager> ui_manager_;
        std::unique_ptr<tri::GraphicsContext> graphics_context_;
        std::unique_ptr<tri::ColmapReconstructor> colmap_reconstructor_;
        bool colmap_loaded_{ false };

        std::unique_ptr<tri::KinectCapture> kinect_capture_;
        std::vector<PointCloudVertex> kinect_points_;
        tri::PointCloudComponent* kinect_component_{ nullptr }; // Owned by the scene
        float kinect_idle_time_{ 0.0f };
        bool kinect_has_points_{ false };

        std::unique_ptr<tri::RgbdVideoPlayer> rgbd_player_;
        std::vector<PointCloudVertex> rgbd_points_;
        tri::PointCloudComponent* rgbd_component_{ nullptr }; // Owned by the scene

        float fps_elapsed_time_ = 0.0f;
        int fps_frame_count_ = 0;

        float width_ = 1280.0f;
        float height_ = 720.0f;
    };
} // namespace tri
