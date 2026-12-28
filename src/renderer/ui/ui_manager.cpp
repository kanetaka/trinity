#include "renderer/ui/ui_manager.h"
#include "core/logger.h"
#include "graphics/graphics_context.h"
#include "graphics/swapchain.h"
#include "graphics/command_buffer.h"
#include "scene/io/colmap_reconstructor.h"
#include "scene/io/kinect_capture.h"
#include "scene/io/rgbd_video_player.h"
#include <algorithm>
#include <chrono>
#include <ctime>

#include <SDL3/SDL.h>
#include <SDL3/SDL_vulkan.h>
#include "imgui.h"
#include "imgui_impl_sdl3.h"
#include "imgui_impl_vulkan.h"

#if defined(_WIN32)
#include <windows.h>
#include <commdlg.h>
#include <shobjidl.h>
#include <codecvt>
#include <locale>
#endif

namespace tri
{
    UiManager::UiManager()
        : kinect_depth_mode_(KinectDepthMode::NarrowBinned)
    {
    }

    UiManager::~UiManager()
    {
        Shutdown();
    }

    void UiManager::Initialize(SDL_Window* window, GraphicsContext& graphics_ctx)
    {
        if (is_initialized_) return;

        IMGUI_CHECKVERSION();
        ImGui::CreateContext();
        ImGuiIO& io = ImGui::GetIO(); (void)io;
        io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
        
        // Set Dark Red Theme
        auto& style = ImGui::GetStyle();
        auto* colors = style.Colors;

        colors[ImGuiCol_Text]                   = ImVec4(0.95f, 0.96f, 0.98f, 1.00f);
        colors[ImGuiCol_TextDisabled]           = ImVec4(0.36f, 0.42f, 0.47f, 1.00f);
        colors[ImGuiCol_WindowBg]               = ImVec4(0.12f, 0.04f, 0.04f, 0.94f);
        colors[ImGuiCol_ChildBg]                = ImVec4(0.15f, 0.05f, 0.05f, 0.00f);
        colors[ImGuiCol_PopupBg]                = ImVec4(0.08f, 0.03f, 0.03f, 0.94f);
        colors[ImGuiCol_Border]                 = ImVec4(0.40f, 0.10f, 0.10f, 0.50f);
        colors[ImGuiCol_BorderShadow]           = ImVec4(0.00f, 0.00f, 0.00f, 0.00f);
        colors[ImGuiCol_FrameBg]                = ImVec4(0.20f, 0.05f, 0.05f, 0.54f);
        colors[ImGuiCol_FrameBgHovered]         = ImVec4(0.40f, 0.10f, 0.10f, 0.40f);
        colors[ImGuiCol_FrameBgActive]          = ImVec4(0.50f, 0.12f, 0.12f, 0.67f);
        colors[ImGuiCol_TitleBg]                = ImVec4(0.15f, 0.05f, 0.05f, 1.00f);
        colors[ImGuiCol_TitleBgActive]          = ImVec4(0.40f, 0.08f, 0.08f, 1.00f);
        colors[ImGuiCol_TitleBgCollapsed]       = ImVec4(0.00f, 0.00f, 0.00f, 0.51f);
        colors[ImGuiCol_MenuBarBg]              = ImVec4(0.60f, 0.12f, 0.12f, 1.00f);
        colors[ImGuiCol_ScrollbarBg]            = ImVec4(0.02f, 0.01f, 0.01f, 0.53f);
        colors[ImGuiCol_ScrollbarGrab]          = ImVec4(0.31f, 0.08f, 0.08f, 1.00f);
        colors[ImGuiCol_ScrollbarGrabHovered]   = ImVec4(0.41f, 0.10f, 0.10f, 1.00f);
        colors[ImGuiCol_ScrollbarGrabActive]    = ImVec4(0.51f, 0.12f, 0.12f, 1.00f);
        colors[ImGuiCol_CheckMark]              = ImVec4(0.90f, 0.20f, 0.20f, 1.00f);
        colors[ImGuiCol_SliderGrab]             = ImVec4(0.70f, 0.15f, 0.15f, 1.00f);
        colors[ImGuiCol_SliderGrabActive]       = ImVec4(0.90f, 0.20f, 0.20f, 1.00f);
        colors[ImGuiCol_Button]                 = ImVec4(0.40f, 0.08f, 0.08f, 0.40f);
        colors[ImGuiCol_ButtonHovered]          = ImVec4(0.60f, 0.12f, 0.12f, 1.00f);
        colors[ImGuiCol_ButtonActive]           = ImVec4(0.75f, 0.15f, 0.15f, 1.00f);
        colors[ImGuiCol_Header]                 = ImVec4(0.40f, 0.08f, 0.08f, 0.31f);
        colors[ImGuiCol_HeaderHovered]          = ImVec4(0.85f, 0.20f, 0.20f, 1.00f);
        colors[ImGuiCol_HeaderActive]           = ImVec4(0.95f, 0.25f, 0.25f, 1.00f);
        colors[ImGuiCol_Separator]              = ImVec4(0.43f, 0.10f, 0.10f, 0.50f);
        colors[ImGuiCol_SeparatorHovered]       = ImVec4(0.75f, 0.15f, 0.15f, 0.78f);
        colors[ImGuiCol_SeparatorActive]        = ImVec4(0.75f, 0.15f, 0.15f, 1.00f);
        colors[ImGuiCol_ResizeGrip]             = ImVec4(0.40f, 0.08f, 0.08f, 0.20f);
        colors[ImGuiCol_ResizeGripHovered]      = ImVec4(0.60f, 0.12f, 0.12f, 0.67f);
        colors[ImGuiCol_ResizeGripActive]       = ImVec4(0.75f, 0.15f, 0.15f, 0.95f);
        colors[ImGuiCol_Tab]                    = ImVec4(0.25f, 0.06f, 0.06f, 0.86f);
        colors[ImGuiCol_TabHovered]             = ImVec4(0.60f, 0.12f, 0.12f, 0.80f);
        colors[ImGuiCol_TabActive]              = ImVec4(0.50f, 0.10f, 0.10f, 1.00f);
        colors[ImGuiCol_TabUnfocused]           = ImVec4(0.12f, 0.04f, 0.04f, 0.97f);
        colors[ImGuiCol_TabUnfocusedActive]    = ImVec4(0.20f, 0.06f, 0.06f, 1.00f);
        colors[ImGuiCol_PlotLines]              = ImVec4(0.61f, 0.61f, 0.61f, 1.00f);
        colors[ImGuiCol_PlotLinesHovered]       = ImVec4(1.00f, 0.43f, 0.35f, 1.00f);
        colors[ImGuiCol_PlotHistogram]          = ImVec4(0.90f, 0.70f, 0.00f, 1.00f);
        colors[ImGuiCol_PlotHistogramHovered]   = ImVec4(1.00f, 0.60f, 0.00f, 1.00f);
        colors[ImGuiCol_TextSelectedBg]         = ImVec4(0.75f, 0.15f, 0.15f, 0.35f);
        colors[ImGuiCol_DragDropTarget]         = ImVec4(1.00f, 1.00f, 0.00f, 0.90f);
        colors[ImGuiCol_NavHighlight]           = ImVec4(0.75f, 0.15f, 0.15f, 1.00f);
        colors[ImGuiCol_NavWindowingHighlight]  = ImVec4(1.00f, 1.00f, 1.00f, 0.70f);
        colors[ImGuiCol_NavWindowingDimBg]      = ImVec4(0.80f, 0.80f, 0.80f, 0.20f);
        colors[ImGuiCol_ModalWindowDimBg]       = ImVec4(0.80f, 0.80f, 0.80f, 0.35f);

        style.WindowRounding    = 6.0f;
        style.ChildRounding     = 4.0f;
        style.FrameRounding     = 3.0f;
        style.PopupRounding     = 4.0f;
        style.ScrollbarRounding = 9.0f;
        style.GrabRounding      = 3.0f;
        style.TabRounding       = 4.0f;
        style.WindowBorderSize  = 1.0f;
        style.WindowPadding     = ImVec2(10, 10);
        style.FramePadding      = ImVec2(5, 5);
        style.ItemSpacing       = ImVec2(10, 8);

        ImGui_ImplSDL3_InitForVulkan(window);

        ImGui_ImplVulkan_InitInfo init_info = {};
        init_info.Instance = graphics_ctx.GetVkInstance();
        init_info.PhysicalDevice = graphics_ctx.GetVkPhysicalDevice();
        init_info.Device = graphics_ctx.GetVkDevice();
        init_info.QueueFamily = graphics_ctx.GetGraphicsFamily();
        init_info.Queue = graphics_ctx.GetGraphicsQueue();
        init_info.PipelineCache = VK_NULL_HANDLE;
        init_info.DescriptorPoolSize = 1000;
        init_info.MinImageCount = 2;
        init_info.ImageCount = graphics_ctx.GetSwapchain()->GetImageCount();
        init_info.PipelineInfoMain.MSAASamples = VK_SAMPLE_COUNT_1_BIT;
        
        init_info.UseDynamicRendering = true;
        VkFormat color_format = graphics_ctx.GetSwapchain()->GetFormat().format;
        init_info.PipelineInfoMain.PipelineRenderingCreateInfo = { VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO };
        init_info.PipelineInfoMain.PipelineRenderingCreateInfo.colorAttachmentCount = 1;
        init_info.PipelineInfoMain.PipelineRenderingCreateInfo.pColorAttachmentFormats = &color_format;

        ImGui_ImplVulkan_Init(&init_info);

        is_initialized_ = true;
    }

    void UiManager::Shutdown()
    {
        if (!is_initialized_) return;

        ImGui_ImplVulkan_Shutdown();
        ImGui_ImplSDL3_Shutdown();
        ImGui::DestroyContext();

        is_initialized_ = false;
    }

    void UiManager::BeginFrame()
    {
        if (!is_initialized_) return;

        ImGui_ImplVulkan_NewFrame();
        ImGui_ImplSDL3_NewFrame();
        ImGui::NewFrame();

        ShowMenu();

        if (show_fps_)
        {
            ImGui::SetNextWindowPos(ImVec2(ImGui::GetIO().DisplaySize.x - 10.0f, 40.0f), ImGuiCond_Always, ImVec2(1.0f, 0.0f));
            ImGui::SetNextWindowBgAlpha(0.35f);
            if (ImGui::Begin("FPS Overlay", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoMove))
            {
                ImGui::Text("%6.1f FPS", fps_);
                ImGui::End();
            }
        }

        ShowPointCloudSettings();
        ShowColmapDialog();
        ShowKinectWindow();
        ShowRgbdPlaybackWindow();
        ShowOutputWindow();
    }

    void UiManager::ShowPointCloudSettings()
    {
        if (show_point_cloud_settings_ && point_size_ptr_)
        {
            ImGui::SetNextWindowPos(ImVec2(10.0f, 40.0f), ImGuiCond_FirstUseEver);
            if (ImGui::Begin("Point Cloud", &show_point_cloud_settings_, ImGuiWindowFlags_AlwaysAutoResize))
            {
                ImGui::SliderFloat("Point Size", point_size_ptr_, 0.001f, 0.1f, "%.4f");
                ImGui::End();
            }
        }
    }

    bool UiManager::ProcessEvent(const SDL_Event* event)
    {
        if (!is_initialized_) return false;
        return ImGui_ImplSDL3_ProcessEvent(event);
    }

    void UiManager::Render(CommandBuffer& command_buffer)
    {
        if (!is_initialized_) return;

        ImGui::Render();
        ImDrawData* draw_data = ImGui::GetDrawData();
        if (draw_data)
        {
            ImGui_ImplVulkan_RenderDrawData(draw_data, command_buffer.Get());
        }
    }

    void UiManager::ShowMenu()
    {
        if (ImGui::BeginMainMenuBar())
        {
            if (ImGui::BeginMenu("File"))
            {
                if (ImGui::BeginMenu("Import"))
                {
                    if (ImGui::MenuItem("Import Point Cloud(*.ply)"))
                    {
                        OpenFileDialog(on_open_point_cloud_);
                    }
                    if (ImGui::MenuItem("Import 3DGS(*.ply)"))
                    {
                        if (on_open_3dgs_)
                        {
                            OpenFileDialog(on_open_3dgs_);
                        }
                        else
                        {
                            OpenFileDialog(on_file_open_);
                        }
                    }
                    if (ImGui::MenuItem("Import RGB-D Video(*.mkv)"))
                    {
                        OpenMkvFileDialog(on_open_rgbd_video_);
                    }
                    ImGui::EndMenu();
                }
                ImGui::Separator();
                if (ImGui::MenuItem("Reconstruct Dense Point Cloud (COLMAP)..."))
                {
                    OpenFolderDialog([this](const std::string& folder)
                    {
                        colmap_selected_folder_ = folder;
                        show_colmap_dialog_ = true;
                    });
                }
                ImGui::EndMenu();
            }
            if (ImGui::BeginMenu("Device"))
            {
                ShowKinectMenu();
                ImGui::EndMenu();
            }
            if (ImGui::BeginMenu("View"))
            {
                ImGui::MenuItem("Show FPS", nullptr, &show_fps_);
                if (point_size_ptr_)
                {
                    ImGui::MenuItem("Point Cloud Settings", nullptr, &show_point_cloud_settings_);
                }
                ImGui::MenuItem("Azure Kinect Status", nullptr, &show_kinect_window_);
                ImGui::MenuItem("RGB-D Playback", nullptr, &show_rgbd_playback_window_);
                ImGui::MenuItem("Output Window", nullptr, &show_output_window_);
                ImGui::Separator();
                ImGui::MenuItem("Clear Stream When No Data", nullptr, &clear_stream_when_no_data_);
                ImGui::EndMenu();
            }
            ImGui::EndMainMenuBar();
        }
    }

    void UiManager::StartKinect()
    {
        show_kinect_window_ = true;
        if (on_start_kinect_)
        {
            on_start_kinect_(kinect_depth_mode_);
        }
    }

    void UiManager::ShowKinectMenu()
    {
        if (!kinect_capture_ || !KinectCapture::IsSupported())
        {
            ImGui::MenuItem("Azure Kinect (not included in this build)", nullptr, false, false);
            return;
        }

        if (!ImGui::BeginMenu("Azure Kinect"))
        {
            return;
        }

        bool is_running = kinect_capture_->IsRunning();
        if (ImGui::MenuItem("Start Streaming", nullptr, false, !is_running))
        {
            StartKinect();
        }
        if (ImGui::MenuItem("Stop Streaming", nullptr, false, is_running) && on_stop_kinect_)
        {
            on_stop_kinect_();
        }
        ImGui::Separator();
        if (ImGui::BeginMenu("Depth Mode", !is_running))
        {
            for (int i = 0; i < static_cast<int>(KinectDepthMode::Count); ++i)
            {
                KinectDepthMode mode = static_cast<KinectDepthMode>(i);
                if (ImGui::MenuItem(KinectCapture::GetDepthModeInfo(mode).name, nullptr, mode == kinect_depth_mode_))
                {
                    kinect_depth_mode_ = mode;
                }
            }
            ImGui::EndMenu();
        }
        ImGui::EndMenu();
    }

    void UiManager::ShowKinectWindow()
    {
        if (!show_kinect_window_ || !kinect_capture_)
        {
            return;
        }

        ImGui::SetNextWindowPos(ImVec2(10.0f, 130.0f), ImGuiCond_FirstUseEver);
        if (ImGui::Begin("Azure Kinect", &show_kinect_window_, ImGuiWindowFlags_AlwaysAutoResize))
        {
            switch (kinect_capture_->GetStatus())
            {
                case KinectStatus::Idle:
                    ImGui::Text("Status: Stopped");
                    break;
                case KinectStatus::Starting:
                    ImGui::TextColored(ImVec4(1.0f, 0.8f, 0.2f, 1.0f), "Status: Starting...");
                    break;
                case KinectStatus::Streaming:
                    ImGui::TextColored(ImVec4(0.2f, 1.0f, 0.2f, 1.0f), "Status: Streaming");
                    ImGui::Text("Sensor: %7.1f FPS", kinect_capture_->GetFps());
                    ImGui::Text("Points: %7zu", kinect_capture_->GetPointCount());
                    break;
                case KinectStatus::Stopping:
                    ImGui::TextColored(ImVec4(1.0f, 0.8f, 0.2f, 1.0f), "Status: Stopping...");
                    break;
                case KinectStatus::Failed:
                    ImGui::TextColored(ImVec4(1.0f, 0.2f, 0.2f, 1.0f), "Status: %s", kinect_capture_->GetErrorMessage().c_str());
                    break;
            }

            if (kinect_capture_->IsRunning())
            {
                if (ImGui::Button("Stop") && on_stop_kinect_)
                {
                    on_stop_kinect_();
                }
            }
            else if (ImGui::Button("Start"))
            {
                StartKinect();
            }

            const bool is_streaming = (kinect_capture_->GetStatus() == KinectStatus::Streaming);
            const bool is_recording = kinect_capture_->IsRecording();
            const std::string rec_error = kinect_capture_->GetRecordingError();
            if (is_streaming || is_recording || !rec_error.empty())
            {
                ImGui::Separator();
                if (is_recording)
                {
                    const KinectRecordingOptions rec_opt = kinect_capture_->GetRecordingOptions();
                    ImGui::TextColored(ImVec4(1.0f, 0.25f, 0.25f, 1.0f), "Recording: %zu frames", kinect_capture_->GetRecordedFrameCount());
                    ImGui::TextDisabled(
                        "Mode: %s, %s",
                        rec_opt.align_to_depth ? "Aligned" : "Raw",
                        rec_opt.undistort ? "Undistorted (Pinhole)" : "Distorted");
                    const std::string rec_path = kinect_capture_->GetRecordingPath();
                    if (!rec_path.empty())
                    {
                        const size_t sep = rec_path.find_last_of("/\\");
                        const std::string filename = (sep == std::string::npos) ? rec_path : rec_path.substr(sep + 1);
                        ImGui::TextDisabled("%s", filename.c_str());
                    }
                    if (ImGui::Button("Stop Recording") && on_stop_kinect_recording_)
                    {
                        on_stop_kinect_recording_();
                    }
                }
                else if (is_streaming)
                {
                    ImGui::Checkbox("Align RGB to Depth", &kinect_rec_align_to_depth_);
                    ImGui::Checkbox("Undistort (Pinhole)", &kinect_rec_undistort_);
                    if (ImGui::Button("Record MKV..."))
                    {
                        const KinectRecordingOptions options{ kinect_rec_align_to_depth_, kinect_rec_undistort_ };
                        SaveMkvFileDialog([this, options](const std::string& path)
                        {
                            if (on_start_kinect_recording_)
                            {
                                on_start_kinect_recording_(path, options);
                            }
                        });
                    }
                }

                if (!rec_error.empty())
                {
                    ImGui::TextColored(ImVec4(1.0f, 0.2f, 0.2f, 1.0f), "Record Error: %s", rec_error.c_str());
                }
            }
        }
        ImGui::End();
    }

    void UiManager::ShowRgbdPlaybackWindow()
    {
        if (!show_rgbd_playback_window_ || !rgbd_player_)
        {
            return;
        }

        ImGui::SetNextWindowPos(ImVec2(10.0f, 130.0f), ImGuiCond_FirstUseEver);
        if (ImGui::Begin("RGB-D Playback", &show_rgbd_playback_window_, ImGuiWindowFlags_AlwaysAutoResize))
        {
            if (!rgbd_player_->IsOpen())
            {
                ImGui::TextDisabled("No RGB-D video loaded.");
                if (ImGui::Button("Open MKV..."))
                {
                    OpenMkvFileDialog(on_open_rgbd_video_);
                }
            }
            else
            {
                const std::string& path = rgbd_player_->GetFilePath();
                const size_t sep = path.find_last_of("/\\");
                const std::string filename = (sep == std::string::npos) ? path : path.substr(sep + 1);
                ImGui::Text("%s", filename.c_str());
                const int rgb_w = rgbd_player_->GetRgbWidth();
                const int rgb_h = rgbd_player_->GetRgbHeight();
                const int depth_w = rgbd_player_->GetDepthWidth();
                const int depth_h = rgbd_player_->GetDepthHeight();
                if (rgb_w == depth_w && rgb_h == depth_h)
                {
                    ImGui::TextDisabled(
                        "%dx%d  %.1f FPS  |  Frame: %zu  |  Points: %zu",
                        depth_w,
                        depth_h,
                        rgbd_player_->GetFps(),
                        rgbd_player_->GetCurrentFrameIndex(),
                        rgbd_player_->GetPointCount());
                }
                else
                {
                    ImGui::TextDisabled(
                        "RGB %dx%d / Depth %dx%d  %.1f FPS  |  Frame: %zu  |  Points: %zu",
                        rgb_w,
                        rgb_h,
                        depth_w,
                        depth_h,
                        rgbd_player_->GetFps(),
                        rgbd_player_->GetCurrentFrameIndex(),
                        rgbd_player_->GetPointCount());
                }
                ImGui::TextDisabled(
                    "Mode: %s, %s",
                    rgbd_player_->IsAligned() ? "Aligned" : "Raw",
                    rgbd_player_->IsUndistorted() ? "Undistorted (Pinhole)" : "Distorted");

                const double duration = rgbd_player_->GetDurationSec();
                float current_time = static_cast<float>(rgbd_player_->GetCurrentTimeSec());
                const float max_time = static_cast<float>((std::max)(duration, 0.001));
                ImGui::SetNextItemWidth(280.0f);
                if (ImGui::SliderFloat("##RgbdSeek", &current_time, 0.0f, max_time, "%.2fs"))
                {
                    if (on_seek_rgbd_video_)
                    {
                        on_seek_rgbd_video_(static_cast<double>(current_time));
                    }
                }
                ImGui::SameLine();
                ImGui::Text("/ %.2fs", static_cast<float>(duration));

                const bool is_playing = rgbd_player_->IsPlaying();
                if (ImGui::Button(is_playing ? "Pause" : "Play"))
                {
                    rgbd_player_->SetPlaying(!is_playing);
                }
                ImGui::SameLine();
                if (ImGui::Button("Step") && on_step_rgbd_video_)
                {
                    on_step_rgbd_video_();
                }
                ImGui::SameLine();
                bool is_looping = rgbd_player_->IsLooping();
                if (ImGui::Checkbox("Loop", &is_looping))
                {
                    rgbd_player_->SetLooping(is_looping);
                }

                float speed = rgbd_player_->GetPlaybackSpeed();
                ImGui::SetNextItemWidth(160.0f);
                if (ImGui::SliderFloat("Speed", &speed, 0.25f, 2.0f, "%.2fx"))
                {
                    rgbd_player_->SetPlaybackSpeed(speed);
                }

                ImGui::Separator();
                if (ImGui::Button("Open MKV..."))
                {
                    OpenMkvFileDialog(on_open_rgbd_video_);
                }
                ImGui::SameLine();
                if (ImGui::Button("Close") && on_close_rgbd_video_)
                {
                    on_close_rgbd_video_();
                }
            }
        }
        ImGui::End();
    }

    void UiManager::ShowColmapDialog()
    {
        if (!show_colmap_dialog_)
        {
            return;
        }

        ImGui::SetNextWindowSize(ImVec2(520, 200), ImGuiCond_FirstUseEver);
        if (ImGui::Begin("COLMAP Dense Reconstruction", &show_colmap_dialog_, ImGuiWindowFlags_AlwaysAutoResize))
        {
            ImGui::Text("Input Folder:");
            ImGui::SameLine();
            ImGui::TextColored(ImVec4(0.4f, 0.8f, 1.0f, 1.0f), "%s", colmap_selected_folder_.c_str());

            ImGui::SameLine();
            if (ImGui::Button("Browse..."))
            {
                OpenFolderDialog([this](const std::string& folder)
                {
                    colmap_selected_folder_ = folder;
                });
            }

            const char* qualities[] = { "Low", "Medium", "High", "Extreme" };
            ImGui::Combo("Quality", &colmap_quality_index_, qualities, IM_ARRAYSIZE(qualities));

            ImGui::Separator();

            bool is_running = colmap_reconstructor_ && colmap_reconstructor_->IsRunning();
            ColmapStatus status = colmap_reconstructor_ ? colmap_reconstructor_->GetStatus() : ColmapStatus::Idle;

            if (is_running)
            {
                ImGui::TextColored(ImVec4(1.0f, 0.8f, 0.2f, 1.0f), "Status: Running COLMAP reconstruction (C++)...");
                if (ImGui::Button("Cancel"))
                {
                    colmap_reconstructor_->Cancel();
                }
            }
            else
            {
                if (status == ColmapStatus::Success)
                {
                    ImGui::TextColored(ImVec4(0.2f, 1.0f, 0.2f, 1.0f), "Status: %s", colmap_reconstructor_->GetStatusMessage().c_str());
                }
                else if (status == ColmapStatus::Failed)
                {
                    ImGui::TextColored(ImVec4(1.0f, 0.2f, 0.2f, 1.0f), "Status: %s", colmap_reconstructor_->GetStatusMessage().c_str());
                }
                else if (status == ColmapStatus::Cancelled)
                {
                    ImGui::TextColored(ImVec4(1.0f, 0.6f, 0.2f, 1.0f), "Status: Cancelled.");
                }
                else
                {
                    ImGui::Text("Status: Ready to reconstruct.");
                }

                if (ImGui::Button("Start Reconstruction") && !colmap_selected_folder_.empty())
                {
                    if (on_reconstruct_colmap_)
                    {
                        on_reconstruct_colmap_(colmap_selected_folder_, colmap_quality_index_);
                    }
                }
                ImGui::SameLine();
                if (ImGui::Button("Close"))
                {
                    show_colmap_dialog_ = false;
                }
            }

            ImGui::Separator();
            ImGui::TextDisabled("Detailed logs are streamed to the Output window below.");
            ImGui::End();
        }
    }

    void UiManager::ShowOutputWindow()
    {
        if (!show_output_window_)
        {
            return;
        }

        ImGuiViewport* viewport = ImGui::GetMainViewport();
        float default_height = 200.0f;
        ImGui::SetNextWindowPos(ImVec2(viewport->WorkPos.x, viewport->WorkPos.y + viewport->WorkSize.y - default_height), ImGuiCond_FirstUseEver);
        ImGui::SetNextWindowSize(ImVec2(viewport->WorkSize.x, default_height), ImGuiCond_FirstUseEver);

        if (ImGui::Begin("Output", &show_output_window_))
        {
            // Control bar
            if (ImGui::Button("Clear"))
            {
                Logger::Instance().Clear();
            }
            ImGui::SameLine();
            if (ImGui::Button("Copy"))
            {
                std::string all_text;
                auto entries = Logger::Instance().GetEntries();
                for (const auto& e : entries)
                {
                    all_text += "[" + e.tag + "] " + e.message + "\n";
                }
                ImGui::SetClipboardText(all_text.c_str());
            }
            ImGui::SameLine();
            ImGui::Checkbox("Auto-scroll", &output_auto_scroll_);
            ImGui::SameLine();
            ImGui::Checkbox("Info", &output_show_info_);
            ImGui::SameLine();
            ImGui::Checkbox("Warn", &output_show_warn_);
            ImGui::SameLine();
            ImGui::Checkbox("Error", &output_show_error_);
            ImGui::SameLine();
            ImGui::SetNextItemWidth(180.0f);
            ImGui::InputTextWithHint("##OutputFilter", "Filter...", output_filter_, sizeof(output_filter_));

            auto entries = Logger::Instance().GetEntries();
            ImGui::SameLine();
            ImGui::TextDisabled("(%zu entries)", entries.size());

            ImGui::Separator();

            // Log entries scroll region
            if (ImGui::BeginChild("OutputScrollRegion", ImVec2(0, 0), false, ImGuiWindowFlags_HorizontalScrollbar))
            {
                std::string filter_str = output_filter_;
                std::transform(filter_str.begin(), filter_str.end(), filter_str.begin(), ::tolower);

                for (const auto& entry : entries)
                {
                    if (entry.level == LogLevel::Info && !output_show_info_) continue;
                    if (entry.level == LogLevel::Warning && !output_show_warn_) continue;
                    if (entry.level == LogLevel::Error && !output_show_error_) continue;

                    if (!filter_str.empty())
                    {
                        std::string msg_lower = entry.message;
                        std::string tag_lower = entry.tag;
                        std::transform(msg_lower.begin(), msg_lower.end(), msg_lower.begin(), ::tolower);
                        std::transform(tag_lower.begin(), tag_lower.end(), tag_lower.begin(), ::tolower);

                        if (msg_lower.find(filter_str) == std::string::npos && tag_lower.find(filter_str) == std::string::npos)
                        {
                            continue;
                        }
                    }

                    // Format timestamp
                    auto time_t_val = std::chrono::system_clock::to_time_t(entry.timestamp);
                    std::tm tm_buf;
#if defined(_WIN32)
                    localtime_s(&tm_buf, &time_t_val);
#else
                    localtime_r(&time_t_val, &tm_buf);
#endif
                    char time_str[32];
                    std::strftime(time_str, sizeof(time_str), "%H:%M:%S", &tm_buf);

                    ImVec4 color(0.85f, 0.85f, 0.85f, 1.0f);
                    const char* level_prefix = "INFO";
                    switch (entry.level)
                    {
                        case LogLevel::Info:
                            color = ImVec4(0.85f, 0.85f, 0.85f, 1.0f);
                            level_prefix = "INFO";
                            break;
                        case LogLevel::Warning:
                            color = ImVec4(1.0f, 0.85f, 0.25f, 1.0f);
                            level_prefix = "WARN";
                            break;
                        case LogLevel::Error:
                            color = ImVec4(1.0f, 0.35f, 0.35f, 1.0f);
                            level_prefix = "ERROR";
                            break;
                    }

                    ImGui::TextDisabled("[%s]", time_str);
                    ImGui::SameLine();
                    ImGui::TextColored(color, "[%s]", level_prefix);
                    ImGui::SameLine();
                    if (!entry.tag.empty())
                    {
                        ImGui::TextColored(ImVec4(0.45f, 0.75f, 1.0f, 1.0f), "[%s]", entry.tag.c_str());
                        ImGui::SameLine();
                    }
                    ImGui::TextUnformatted(entry.message.c_str());
                }

                if (output_auto_scroll_ && ImGui::GetScrollY() >= ImGui::GetScrollMaxY())
                {
                    ImGui::SetScrollHereY(1.0f);
                }
            }
            ImGui::EndChild();
        }
        ImGui::End();
    }

    void UiManager::OpenFolderDialog(const std::function<void(const std::string&)>& callback)
    {
#if defined(_WIN32)
        HRESULT hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
        bool need_uninit = SUCCEEDED(hr);

        IFileOpenDialog* file_dialog = nullptr;
        hr = CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_ALL, IID_IFileOpenDialog, reinterpret_cast<void**>(&file_dialog));
        if (SUCCEEDED(hr))
        {
            FILEOPENDIALOGOPTIONS options;
            if (SUCCEEDED(file_dialog->GetOptions(&options)))
            {
                file_dialog->SetOptions(options | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST);
            }

            file_dialog->SetTitle(L"Select Image Folder for COLMAP Reconstruction");

            if (SUCCEEDED(file_dialog->Show(nullptr)))
            {
                IShellItem* result_item = nullptr;
                if (SUCCEEDED(file_dialog->GetResult(&result_item)))
                {
                    PWSTR psz_file_path = nullptr;
                    if (SUCCEEDED(result_item->GetDisplayName(SIGDN_FILESYSPATH, &psz_file_path)))
                    {
#pragma warning(push)
#pragma warning(disable: 4996)
                        std::wstring_convert<std::codecvt_utf8<wchar_t>, wchar_t> converter;
                        std::string folder_path = converter.to_bytes(psz_file_path);
#pragma warning(pop)
                        CoTaskMemFree(psz_file_path);
                        if (callback)
                        {
                            callback(folder_path);
                        }
                    }
                    result_item->Release();
                }
            }
            file_dialog->Release();
        }

        if (need_uninit)
        {
            CoUninitialize();
        }
#else
        // TODO: Other Platforms folder dialog
#endif
    }

    void UiManager::OpenFileDialog(const std::function<void(const std::string&)>& callback)
    {
#if defined(_WIN32)
        wchar_t szFile[260] = { 0 };
        OPENFILENAMEW ofn = { 0 };
        ofn.lStructSize = sizeof(ofn);
        ofn.hwndOwner = nullptr;  // Application window handle can be passed here if needed
        ofn.lpstrFile = szFile;
        ofn.nMaxFile = sizeof(szFile) / sizeof(wchar_t);
        ofn.lpstrFilter = L"PLY Files\0*.ply\0All Files\0*.*\0";
        ofn.nFilterIndex = 1;
        ofn.lpstrFileTitle = nullptr;
        ofn.nMaxFileTitle = 0;
        ofn.lpstrInitialDir = nullptr;
        ofn.Flags = OFN_PATHMUSTEXIST | OFN_FILEMUSTEXIST | OFN_NOCHANGEDIR;

        if (GetOpenFileNameW(&ofn) == TRUE)
        {
#pragma warning(push)
#pragma warning(disable: 4996)
            std::wstring_convert<std::codecvt_utf8<wchar_t>, wchar_t> converter;
            std::string open_path = converter.to_bytes(ofn.lpstrFile);
#pragma warning(pop)
            if (callback)
            {
                callback(open_path);
            }
        }
#else
        // TODO: Other Platforms file dialog
#endif
    }

    void UiManager::OpenMkvFileDialog(const std::function<void(const std::string&)>& callback)
    {
#if defined(_WIN32)
        wchar_t file_path[MAX_PATH] = { 0 };
        OPENFILENAMEW ofn = { 0 };
        ofn.lStructSize = sizeof(ofn);
        ofn.hwndOwner = nullptr;
        ofn.lpstrFile = file_path;
        ofn.nMaxFile = MAX_PATH;
        ofn.lpstrFilter = L"Matroska Video (*.mkv)\0*.mkv\0All Files (*.*)\0*.*\0";
        ofn.nFilterIndex = 1;
        ofn.Flags = OFN_PATHMUSTEXIST | OFN_FILEMUSTEXIST | OFN_NOCHANGEDIR;

        if (GetOpenFileNameW(&ofn) == TRUE)
        {
            int utf8_size = WideCharToMultiByte(CP_UTF8, 0, ofn.lpstrFile, -1, nullptr, 0, nullptr, nullptr);
            if (utf8_size > 1)
            {
                std::string open_path(static_cast<size_t>(utf8_size - 1), '\0');
                WideCharToMultiByte(CP_UTF8, 0, ofn.lpstrFile, -1, open_path.data(), utf8_size, nullptr, nullptr);
                if (callback)
                {
                    callback(open_path);
                }
            }
        }
#else
        // TODO: Other Platforms file dialog
#endif
    }

    void UiManager::SaveMkvFileDialog(const std::function<void(const std::string&)>& callback)
    {
#if defined(_WIN32)
        auto now = std::chrono::system_clock::now();
        std::time_t now_time = std::chrono::system_clock::to_time_t(now);
        std::tm tm_buf{};
        localtime_s(&tm_buf, &now_time);

        wchar_t default_file[MAX_PATH] = { 0 };
        wcsftime(default_file, MAX_PATH, L"kinect_%Y%m%d_%H%M%S.mkv", &tm_buf);

        OPENFILENAMEW ofn = { 0 };
        ofn.lStructSize = sizeof(ofn);
        ofn.hwndOwner = nullptr;
        ofn.lpstrFile = default_file;
        ofn.nMaxFile = MAX_PATH;
        ofn.lpstrFilter = L"Matroska Video (*.mkv)\0*.mkv\0All Files (*.*)\0*.*\0";
        ofn.nFilterIndex = 1;
        ofn.lpstrDefExt = L"mkv";
        ofn.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;

        if (GetSaveFileNameW(&ofn) == TRUE)
        {
            int utf8_size = WideCharToMultiByte(CP_UTF8, 0, ofn.lpstrFile, -1, nullptr, 0, nullptr, nullptr);
            if (utf8_size > 1)
            {
                std::string save_path(static_cast<size_t>(utf8_size - 1), '\0');
                WideCharToMultiByte(CP_UTF8, 0, ofn.lpstrFile, -1, save_path.data(), utf8_size, nullptr, nullptr);
                if (callback)
                {
                    callback(save_path);
                }
            }
        }
#else
        // TODO: Other Platforms save file dialog
#endif
    }
}

