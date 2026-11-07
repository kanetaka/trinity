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

void Application::LoadPly(const std::string& path)
{
    Load3dgs(path);
}

void Application::Load3dgs(const std::string& path)
{
    TRI_LOG_INFO("App", "Loading 3DGS model: " + path);
    if (renderer_)
    {
        renderer_->WaitIdle();
    }

    if (ui_manager_)
    {
        ui_manager_->SetPointSizePtr(nullptr);
    }

    Object& root = scene_->GetRoot();
    scene_->DestroyChildren(root);

    Object& splat_object = scene_->CreateObject(root, "Splat");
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
    if (renderer_)
    {
        renderer_->WaitIdle();
    }

    if (ui_manager_)
    {
        ui_manager_->SetPointSizePtr(nullptr);
    }

    Object& root = scene_->GetRoot();
    scene_->DestroyChildren(root);

    Object& pc_object = scene_->CreateObject(root, "PointCloud");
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

    float fps = (delta_time > 0.0f) ? (1.0f / delta_time) : 0.0f;
    ui_manager_->SetFps(fps);

    if (colmap_reconstructor_ && !colmap_loaded_ && colmap_reconstructor_->GetStatus() == ColmapStatus::Success)
    {
        const std::string& ply_path = colmap_reconstructor_->GetFusedPlyPath();
        if (!ply_path.empty())
        {
            colmap_loaded_ = true;
            LoadPointCloud(ply_path);
        }
    }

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
    try
    {
        auto args = nlohmann::json::parse(json_args);
        if (args.contains("title"))
        {
            app_title = args["title"];
        }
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
