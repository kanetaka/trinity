#pragma once
#include <functional>
#include <memory>
#include <string>

union SDL_Event;
struct SDL_Window;

namespace tri
{
    class CommandBuffer;
    class GraphicsContext;
    class ColmapReconstructor;
    class KinectCapture;
    class RgbdVideoPlayer;
    enum class KinectDepthMode;
    struct KinectRecordingOptions;

    class UiManager
    {
    public:
        UiManager();
        ~UiManager();

        void Initialize(SDL_Window* window, GraphicsContext& graphics_ctx);
        void Shutdown();

        void BeginFrame();
        void Render(CommandBuffer& command_buffer);

        bool ProcessEvent(const SDL_Event* event);

        void SetOnFileOpenCallback(std::function<void(const std::string&)> callback)
        {
            on_file_open_ = callback;
        }

        void SetOnOpenPointCloudCallback(std::function<void(const std::string&)> callback)
        {
            on_open_point_cloud_ = callback;
        }

        void SetOnOpen3dgsCallback(std::function<void(const std::string&)> callback)
        {
            on_open_3dgs_ = callback;
        }

        void SetColmapReconstructor(ColmapReconstructor* reconstructor)
        {
            colmap_reconstructor_ = reconstructor;
        }

        void SetOnReconstructColmapCallback(std::function<void(const std::string&, int)> callback)
        {
            on_reconstruct_colmap_ = callback;
        }

        void SetKinectCapture(KinectCapture* capture)
        {
            kinect_capture_ = capture;
        }

        void SetOnStartKinectCallback(std::function<void(KinectDepthMode)> callback)
        {
            on_start_kinect_ = callback;
        }

        void SetOnStopKinectCallback(std::function<void()> callback)
        {
            on_stop_kinect_ = callback;
        }

        void SetOnStartKinectRecordingCallback(std::function<void(const std::string&, const KinectRecordingOptions&)> callback)
        {
            on_start_kinect_recording_ = callback;
        }

        void SetOnStopKinectRecordingCallback(std::function<void()> callback)
        {
            on_stop_kinect_recording_ = callback;
        }

        void SetRgbdVideoPlayer(RgbdVideoPlayer* player)
        {
            rgbd_player_ = player;
        }

        void SetOnOpenRgbdVideoCallback(std::function<void(const std::string&)> callback)
        {
            on_open_rgbd_video_ = callback;
        }

        void SetOnCloseRgbdVideoCallback(std::function<void()> callback)
        {
            on_close_rgbd_video_ = callback;
        }

        void SetOnSeekRgbdVideoCallback(std::function<void(double)> callback)
        {
            on_seek_rgbd_video_ = callback;
        }

        void SetOnStepRgbdVideoCallback(std::function<void()> callback)
        {
            on_step_rgbd_video_ = callback;
        }

        void ShowRgbdPlayback() { show_rgbd_playback_window_ = true; }

        // Starts streaming in the selected depth mode and shows the status window.
        void StartKinect();

        void SetPointSizePtr(float* point_size_ptr)
        {
            point_size_ptr_ = point_size_ptr;
        }

        void SetFps(float fps) { fps_ = fps; }
        bool ShouldClearStreamWhenNoData() const { return clear_stream_when_no_data_; }

    private:
        void ShowMenu();
        void ShowPointCloudSettings();
        void ShowColmapDialog();
        void ShowKinectMenu();
        void ShowKinectWindow();
        void ShowRgbdPlaybackWindow();
        void ShowOutputWindow();
        void OpenFileDialog(const std::function<void(const std::string&)>& callback);
        void OpenMkvFileDialog(const std::function<void(const std::string&)>& callback);
        void OpenFolderDialog(const std::function<void(const std::string&)>& callback);
        void SaveMkvFileDialog(const std::function<void(const std::string&)>& callback);

        std::function<void(const std::string&)> on_file_open_;
        std::function<void(const std::string&)> on_open_point_cloud_;
        std::function<void(const std::string&)> on_open_3dgs_;
        std::function<void(const std::string&, int)> on_reconstruct_colmap_;
        ColmapReconstructor* colmap_reconstructor_{ nullptr };
        bool show_colmap_dialog_{ false };
        std::string colmap_selected_folder_;
        int colmap_quality_index_{ 1 };
        std::function<void(KinectDepthMode)> on_start_kinect_;
        std::function<void()> on_stop_kinect_;
        std::function<void(const std::string&, const KinectRecordingOptions&)> on_start_kinect_recording_;
        std::function<void()> on_stop_kinect_recording_;
        KinectCapture* kinect_capture_{ nullptr };
        KinectDepthMode kinect_depth_mode_;
        bool kinect_rec_align_to_depth_{ true };
        bool kinect_rec_undistort_{ false };
        bool show_kinect_window_{ false };
        RgbdVideoPlayer* rgbd_player_{ nullptr };
        std::function<void(const std::string&)> on_open_rgbd_video_;
        std::function<void()> on_close_rgbd_video_;
        std::function<void(double)> on_seek_rgbd_video_;
        std::function<void()> on_step_rgbd_video_;
        bool show_rgbd_playback_window_{ false };
        float* point_size_ptr_{ nullptr };
        bool is_initialized_{ false };
        bool show_fps_{ true };
        bool show_point_cloud_settings_{ true };
        bool show_output_window_{ true };
        bool clear_stream_when_no_data_{ true };
        bool output_auto_scroll_{ true };
        bool output_show_info_{ true };
        bool output_show_warn_{ true };
        bool output_show_error_{ true };
        char output_filter_[128]{ 0 };
        float fps_{ 0.0f };
    };
}


