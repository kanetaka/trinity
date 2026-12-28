#ifndef GLM_FORCE_DEPTH_ZERO_TO_ONE
#define GLM_FORCE_DEPTH_ZERO_TO_ONE
#endif
#include "app/application.h"
#include "core/logger.h"
#include "renderer/renderer.h"
#include "scene/object.h"
#include "scene/component/splat_component.h"
#include "scene/component/point_cloud_component.h"
#include "scene/io/colmap_reconstructor.h"
#include "scene/io/kinect_capture.h"
#include "scene/io/rgbd_video_player.h"
#include "graphics/graphics_context.h"
#include "graphics/surface/sdl3_surface_provider.h"
#include <SDL3/SDL.h>
#include <iostream>
#include <algorithm>
#include <chrono>
#include <nlohmann/json.hpp>

using namespace tri;

Application::Application()
    : camera_(glm::dvec3(0.0, -5.0, 0.0), glm::dvec3(0.0, 0.0, 1.0), 0.0f, 0.0f)
{
    graphics_context_ = std::make_unique<GraphicsContext>();
    scene_ = std::make_unique<Scene>();
    ui_manager_ = std::make_unique<UiManager>();
    colmap_reconstructor_ = std::make_unique<ColmapReconstructor>();
    kinect_capture_ = std::make_unique<KinectCapture>();
    rgbd_player_ = std::make_unique<RgbdVideoPlayer>();
}

void Application::StartColmapReconstruction(const std::string& input_dir, int quality_index)
{
    if (!colmap_reconstructor_)
    {
        return;
    }

    TRI_LOG_INFO("App", "Initiating COLMAP reconstruction for: " + input_dir);
    colmap_loaded_ = false;
    ColmapQuality quality = ColmapQuality::Medium;
    switch (quality_index)
    {
        case 0:
            quality = ColmapQuality::Low;
            break;
        case 1:
            quality = ColmapQuality::Medium;
            break;
        case 2:
            quality = ColmapQuality::High;
            break;
        case 3:
            quality = ColmapQuality::Extreme;
            break;
    }

    colmap_reconstructor_->Start(input_dir, quality);
}

void Application::StartKinect(KinectDepthMode mode)
{
    CloseRgbdVideo();
    // The current scene is kept until the first frame arrives, so a failed start does not lose it.
    if (kinect_capture_->Start(mode))
    {
        kinect_component_ = nullptr;
        kinect_idle_time_ = 0.0f;
        kinect_has_points_ = false;
    }
}

void Application::StopKinect()
{
    kinect_capture_->RequestStop();
    if (ui_manager_ && ui_manager_->ShouldClearStreamWhenNoData() && kinect_component_ && kinect_has_points_)
    {
        kinect_points_.clear();
        if (renderer_)
        {
            renderer_->WaitIdle();
        }
        kinect_component_->SetPoints(kinect_points_);
        kinect_has_points_ = false;
    }
}

void Application::StartKinectRecording(const std::string& output_path, const KinectRecordingOptions& options)
{
    kinect_capture_->StartRecording(output_path, options);
}

void Application::StopKinectRecording()
{
    kinect_capture_->StopRecording();
}

void Application::LoadRgbdVideo(const std::string& path)
{
    TRI_LOG_INFO("App", "Loading RGB-D video: " + path);
    StopKinect();
    CloseRgbdVideo();

    std::string error;
    if (!rgbd_player_->Open(path, rgbd_points_, error))
    {
        TRI_LOG_ERROR("App", "Failed to open RGB-D video: " + error);
        return;
    }

    ClearScene();

    const size_t max_points = rgbd_player_->GetMaxPoints();
    const float default_point_size = (max_points <= 320 * 288) ? 0.010f : 0.005f;
    Object& video_object = scene_->CreateObject(scene_->GetRoot(), "RGB-D Video");
    rgbd_component_ = &video_object.AddComponent<PointCloudComponent>(*graphics_context_, max_points, default_point_size);
    renderer_->RegisterComponent(*rgbd_component_);
    ui_manager_->SetPointSizePtr(rgbd_component_->GetPointSizePtr());

    renderer_->WaitIdle();
    rgbd_component_->SetPoints(rgbd_points_);

    // Look in the same direction as the recorded sensor from slightly behind it
    camera_.SetYaw(0.0f);
    camera_.SetPitch(0.0f);
    camera_.SetDistance(2.0);
    camera_.SetTarget(glm::dvec3(0.0, 1.5, 0.0));

    rgbd_player_->SetPlaying(true);
    ui_manager_->ShowRgbdPlayback();
    TRI_LOG_INFO(
        "App",
        "RGB-D video opened: RGB " + std::to_string(rgbd_player_->GetRgbWidth()) + "x" +
            std::to_string(rgbd_player_->GetRgbHeight()) + ", Depth " +
            std::to_string(rgbd_player_->GetDepthWidth()) + "x" +
            std::to_string(rgbd_player_->GetDepthHeight()));
}

void Application::CloseRgbdVideo()
{
    if (rgbd_player_)
    {
        rgbd_player_->Close();
    }
    if (ui_manager_ && ui_manager_->ShouldClearStreamWhenNoData() && rgbd_component_)
    {
        rgbd_points_.clear();
        if (renderer_)
        {
            renderer_->WaitIdle();
        }
        rgbd_component_->SetPoints(rgbd_points_);
    }
    rgbd_component_ = nullptr;
}

void Application::SeekRgbdVideo(double time_sec)
{
    if (!rgbd_player_ || !rgbd_component_)
    {
        return;
    }
    if (rgbd_player_->SeekToTime(time_sec, rgbd_points_))
    {
        renderer_->WaitIdle();
        rgbd_component_->SetPoints(rgbd_points_);
    }
}

void Application::StepRgbdVideo()
{
    if (!rgbd_player_ || !rgbd_component_)
    {
        return;
    }
    if (rgbd_player_->StepForward(rgbd_points_))
    {
        renderer_->WaitIdle();
        rgbd_component_->SetPoints(rgbd_points_);
    }
}

void Application::UpdateRgbdVideo(float delta_time)
{
    if (!rgbd_player_ || !rgbd_component_)
    {
        return;
    }
    if (rgbd_player_->Update(static_cast<double>(delta_time), rgbd_points_))
    {
        renderer_->WaitIdle();
        rgbd_component_->SetPoints(rgbd_points_);
    }
}

void Application::UpdateKinect(float delta_time)
{
    if (!kinect_capture_->ConsumeFrame(kinect_points_))
    {
        if (kinect_component_ && kinect_has_points_ && ui_manager_ && ui_manager_->ShouldClearStreamWhenNoData())
        {
            constexpr float STREAM_NO_DATA_TIMEOUT_SEC = 1.0f;
            kinect_idle_time_ += delta_time;
            if (!kinect_capture_->IsRunning() || kinect_idle_time_ >= STREAM_NO_DATA_TIMEOUT_SEC)
            {
                kinect_points_.clear();
                renderer_->WaitIdle();
                kinect_component_->SetPoints(kinect_points_);
                kinect_has_points_ = false;
            }
        }
        return;
    }

    kinect_idle_time_ = 0.0f;

    if (!kinect_component_)
    {
        ClearScene();

        const KinectDepthModeInfo& info = KinectCapture::GetDepthModeInfo(kinect_capture_->GetDepthMode());
        Object& kinect_object = scene_->CreateObject(scene_->GetRoot(), "Azure Kinect");
        kinect_component_ = &kinect_object.AddComponent<PointCloudComponent>(*graphics_context_, info.max_points, info.point_size);
        renderer_->RegisterComponent(*kinect_component_);
        ui_manager_->SetPointSizePtr(kinect_component_->GetPointSizePtr());

        // Look in the same direction as the sensor from slightly behind it
        camera_.SetYaw(0.0f);
        camera_.SetPitch(0.0f);
        camera_.SetDistance(2.0);
        camera_.SetTarget(glm::dvec3(0.0, 1.5, 0.0));
    }

    // The buffers may still be read by frames in flight
    renderer_->WaitIdle();
    kinect_component_->SetPoints(kinect_points_);
    kinect_has_points_ = !kinect_points_.empty();
}

void Application::ClearScene()
{
    if (renderer_)
    {
        renderer_->WaitIdle();
    }

    if (ui_manager_)
    {
        ui_manager_->SetPointSizePtr(nullptr);
    }

    kinect_component_ = nullptr;
    kinect_idle_time_ = 0.0f;
    kinect_has_points_ = false;
    rgbd_component_ = nullptr;
    scene_->DestroyChildren(scene_->GetRoot());

    if (renderer_)
    {
        renderer_->ReleaseComponentResources();
    }
}

void Application::LoadPly(const std::string& path)
{
    Load3dgs(path);
}

void Application::Load3dgs(const std::string& path)
{
    TRI_LOG_INFO("App", "Loading 3DGS model: " + path);
    StopKinect();
    CloseRgbdVideo();
    ClearScene();

    Object& splat_object = scene_->CreateObject(scene_->GetRoot(), "Splat");
    auto& splat = splat_object.AddComponent<SplatComponent>(*graphics_context_, path);
    renderer_->RegisterComponent(splat);

    if (splat.HasBounds())
    {
        camera_.FocusOn(splat.GetCenter(), splat.GetBoundingRadius());
    }
}

void Application::LoadPointCloud(const std::string& path)
{
    TRI_LOG_INFO("App", "Loading point cloud: " + path);
    StopKinect();
    CloseRgbdVideo();
    ClearScene();

    Object& pc_object = scene_->CreateObject(scene_->GetRoot(), "PointCloud");
    auto& point_cloud = pc_object.AddComponent<PointCloudComponent>(*graphics_context_, path);
    renderer_->RegisterComponent(point_cloud);

    if (ui_manager_)
    {
        ui_manager_->SetPointSizePtr(point_cloud.GetPointSizePtr());
    }

    if (point_cloud.HasBounds())
    {
        camera_.FocusOn(point_cloud.GetCenter(), point_cloud.GetBoundingRadius());
    }
}

Application::~Application()
{
}


void Application::OnInitialize()
{
    renderer_ = std::make_unique<Renderer>(*graphics_context_, scene_.get());
    renderer_->SetCamera(&camera_);
    renderer_->SetUiManager(ui_manager_.get());
    renderer_->Initialize();
    width_ = renderer_->GetScreenWidth();
    height_ = renderer_->GetScreenHeight();
    TRI_LOG_INFO("App", "Trinity initialized successfully. Screen: " + std::to_string(static_cast<int>(width_)) + "x" + std::to_string(static_cast<int>(height_)));
}

void Application::OnCleanup()
{
    if (colmap_reconstructor_)
    {
        colmap_reconstructor_->Cancel();
    }
    StopKinect();
    CloseRgbdVideo();

    // Vulkan resources must be released before the device is destroyed.
    if (renderer_)
    {
        renderer_->SetScene(nullptr);
        renderer_->SetCamera(nullptr);
        renderer_->SetUiManager(nullptr);
    }
    scene_.reset();

    if (renderer_)
    {
        renderer_->Shutdown();
        renderer_.reset();
    }

    if (graphics_context_)
    {
        graphics_context_->Cleanup();
    }
}

void Application::OnDrawFrame()
{
    static auto last_time = std::chrono::high_resolution_clock::now();
    auto current_time = std::chrono::high_resolution_clock::now();
    std::chrono::duration<float, std::chrono::seconds::period> diff = current_time - last_time;
    float delta_time = diff.count();
    last_time = current_time;

    // Show the average over an interval, because the value of a single frame changes too fast to read
    constexpr float FPS_UPDATE_INTERVAL = 0.5f;
    fps_elapsed_time_ += delta_time;
    ++fps_frame_count_;
    if (fps_elapsed_time_ >= FPS_UPDATE_INTERVAL)
    {
        ui_manager_->SetFps(static_cast<float>(fps_frame_count_) / fps_elapsed_time_);
        fps_elapsed_time_ = 0.0f;
        fps_frame_count_ = 0;
    }

    if (colmap_reconstructor_ && !colmap_loaded_ && colmap_reconstructor_->GetStatus() == ColmapStatus::Success)
    {
        const std::string& ply_path = colmap_reconstructor_->GetFusedPlyPath();
        if (!ply_path.empty())
        {
            colmap_loaded_ = true;
            LoadPointCloud(ply_path);
        }
    }

    UpdateKinect(delta_time);
    UpdateRgbdVideo(delta_time);

    renderer_->UpdateCamera(width_ / height_);

    scene_->Update();
    renderer_->UpdateTransformBuffer();

    renderer_->PreRender();

    renderer_->Draw();
}

void Application::ProcessInput(const Uint8* state, float delta_time)
{
    camera_.ProcessKeyboard(state, delta_time);
}

void Application::ProcessMouseMotion(float xrel, float yrel)
{
    camera_.ProcessMouseMovement(xrel, yrel);
}

void Application::ProcessMouseScroll(float yoffset)
{
    camera_.ProcessMouseScroll(yoffset);
}

void Application::ProcessMousePanning(float xrel, float yrel)
{
    camera_.ProcessMousePanning(xrel, yrel);
}

#if defined(__ANDROID__)
void Application::OnSurfaceChanged()
{
    if (graphics_context_)
    {
        graphics_context_->RecreateSwapchain();
    }
    if (renderer_)
    {
        renderer_->Initialize();
        width_ = renderer_->GetScreenWidth();
        height_ = renderer_->GetScreenHeight();
    }
}
#endif

int Application::Run(const std::string& json_args)
{
    std::string app_title = "Trinity";
    bool start_kinect = false;
    std::string mkv_path;
    try
    {
        auto args = nlohmann::json::parse(json_args);
        if (args.contains("title"))
        {
            app_title = args["title"];
        }
        start_kinect = args.value("kinect", false);
        mkv_path = args.value("mkv", std::string());
    }
    catch (const std::exception& e)
    {
        std::cerr << "JSON Parse error: " << e.what() << std::endl;
    }

    if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_EVENTS))
    {
        std::cerr << "SDL_Init failed: " << SDL_GetError() << std::endl;
        return -1;
    }

    SDL_Window* window = nullptr;

    try
    {
        window = SDL_CreateWindow(app_title.c_str(),
                1280, 720,
                SDL_WINDOW_VULKAN | SDL_WINDOW_HIGH_PIXEL_DENSITY);

        if (!window)
        {
            throw std::runtime_error(std::string("SDL_CreateWindow failed: ") + SDL_GetError());
        }

        Sdl3SurfaceProvider surface_provider(window);

        Application app;
        app.GetGraphicsContext().Initialize(app_title.c_str(), &surface_provider);
        app.GetGraphicsContext().RecreateSwapchain();

        app.OnInitialize();

        app.GetUiManager().Initialize(window, app.GetGraphicsContext());
        app.GetUiManager().SetOnFileOpenCallback([&app](const std::string& path) {
            app.LoadPly(path);
        });
        app.GetUiManager().SetOnOpenPointCloudCallback([&app](const std::string& path) {
            app.LoadPointCloud(path);
        });
        app.GetUiManager().SetOnOpen3dgsCallback([&app](const std::string& path) {
            app.Load3dgs(path);
        });
        app.GetUiManager().SetColmapReconstructor(app.colmap_reconstructor_.get());
        app.GetUiManager().SetOnReconstructColmapCallback([&app](const std::string& folder, int quality_index)
        {
            app.StartColmapReconstruction(folder, quality_index);
        });
        app.GetUiManager().SetKinectCapture(app.kinect_capture_.get());
        app.GetUiManager().SetOnStartKinectCallback([&app](KinectDepthMode mode)
        {
            app.StartKinect(mode);
        });
        app.GetUiManager().SetOnStopKinectCallback([&app]()
        {
            app.StopKinect();
        });
        app.GetUiManager().SetOnStartKinectRecordingCallback([&app](const std::string& path, const KinectRecordingOptions& options)
        {
            app.StartKinectRecording(path, options);
        });
        app.GetUiManager().SetOnStopKinectRecordingCallback([&app]()
        {
            app.StopKinectRecording();
        });
        app.GetUiManager().SetRgbdVideoPlayer(app.rgbd_player_.get());
        app.GetUiManager().SetOnOpenRgbdVideoCallback([&app](const std::string& path)
        {
            app.LoadRgbdVideo(path);
        });
        app.GetUiManager().SetOnCloseRgbdVideoCallback([&app]()
        {
            app.CloseRgbdVideo();
        });
        app.GetUiManager().SetOnSeekRgbdVideoCallback([&app](double time_sec)
        {
            app.SeekRgbdVideo(time_sec);
        });
        app.GetUiManager().SetOnStepRgbdVideoCallback([&app]()
        {
            app.StepRgbdVideo();
        });
        if (!mkv_path.empty())
        {
            app.LoadRgbdVideo(mkv_path);
        }
        else if (start_kinect)
        {
            app.GetUiManager().StartKinect();
        }


        // Dimensions are already set in OnInitialize via Renderer
        app.width_ = app.GetRenderer()->GetScreenWidth();
        app.height_ = app.GetRenderer()->GetScreenHeight();

        bool is_running = true;
        while (is_running)
        {
            SDL_Event event;
            const Uint8* state = (const Uint8*)SDL_GetKeyboardState(nullptr);
            // Rough delta time for now
            app.ProcessInput(state, 0.016f);

            while (SDL_PollEvent(&event))
            {
                app.GetUiManager().ProcessEvent(&event);

                if (event.type == SDL_EVENT_QUIT)
                {
                    is_running = false;
                }
                else if (event.type == SDL_EVENT_MOUSE_MOTION)
                {
                    if (event.motion.state & SDL_BUTTON_LMASK)
                    {
                        app.ProcessMouseMotion(event.motion.xrel, event.motion.yrel);
                    }
                    else if (event.motion.state & SDL_BUTTON_MMASK)
                    {
                        app.ProcessMousePanning(event.motion.xrel, event.motion.yrel);
                    }
                }
                else if (event.type == SDL_EVENT_MOUSE_WHEEL)
                {
                    app.ProcessMouseScroll(event.wheel.y);
                }
            }

            app.GetUiManager().BeginFrame();
            app.OnDrawFrame();
        }
        // cleanup
        app.GetUiManager().Shutdown();
        app.OnCleanup();

    }
    catch (const std::exception &e)
    {
        std::cerr << "Fatal Error: " << e.what() << std::endl;
        SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "Fatal Error", e.what(), window);
    }

    if (window)
    {
        SDL_DestroyWindow(window);
    }
    SDL_Quit();

    return 0;
}
