#if defined(_WIN32)
#define NOMINMAX
#include <windows.h>
#endif

#ifndef GLM_FORCE_DEPTH_ZERO_TO_ONE
#define GLM_FORCE_DEPTH_ZERO_TO_ONE
#endif

#include <filesystem>
#include <iostream>
#include <thread>
#include <chrono>
#include <CLI/CLI.hpp>
#include <nlohmann/json.hpp>
#include "core/asset_path.h"
#include "app/application.h"
#include "scene/io/colmap_reconstructor.h"

int main(int argc, char* argv[])
{
    CLI::App app{"Trinity Rendering Engine"};

    std::string title = "Trinity Sample";
    app.add_option("-t,--title", title, "Application title");

    std::string reconstruct_path = "";
    app.add_option("--reconstruct", reconstruct_path, "Run COLMAP reconstruction on folder and exit");

    bool start_kinect = false;
    app.add_flag("--kinect", start_kinect, "Start streaming from an Azure Kinect on launch");

    std::string mkv_path = "";
    app.add_option("--mkv", mkv_path, "Open and play an RGB-D MKV recording on launch");

    CLI11_PARSE(app, argc, argv);

    if (!reconstruct_path.empty())
    {
        std::cout << "Testing COLMAP reconstruction on: " << reconstruct_path << std::endl;
        tri::ColmapReconstructor reconstructor;
        reconstructor.Start(reconstruct_path, tri::ColmapQuality::Low);
        while (reconstructor.IsRunning())
        {
            std::this_thread::sleep_for(std::chrono::milliseconds(500));
        }
        std::cout << "Reconstruction Status: " << static_cast<int>(reconstructor.GetStatus()) << std::endl;
        std::cout << "Status Message: " << reconstructor.GetStatusMessage() << std::endl;
        std::cout << "Result PLY Path: " << reconstructor.GetFusedPlyPath() << std::endl;
        return (reconstructor.GetStatus() == tri::ColmapStatus::Success) ? 0 : 1;
    }

    // Create JSON
    nlohmann::json args;
    args["title"] = title;
    args["kinect"] = start_kinect;
    if (!mkv_path.empty())
    {
        auto u8_path = std::filesystem::absolute(mkv_path).u8string();
        args["mkv"] = std::string(reinterpret_cast<const char*>(u8_path.data()), u8_path.size());
    }
    std::string json_str = args.dump();

#if defined(_WIN32)
    // Change current directory
    wchar_t exe_path[MAX_PATH];
    GetModuleFileNameW(nullptr, exe_path, MAX_PATH);
    std::filesystem::path exe_dir = std::filesystem::path(exe_path).parent_path();
    SetCurrentDirectoryW(exe_dir.c_str());

    std::filesystem::path asset_dir = exe_dir / "asset";
    if (!std::filesystem::exists(asset_dir)) {
        asset_dir = exe_dir / "../asset";
    }
    if (!std::filesystem::exists(asset_dir)) {
        asset_dir = exe_dir / "../../asset";
    }
    if (!std::filesystem::exists(asset_dir)) {
        asset_dir = exe_dir / "../../../asset";
    }
    tri::SetAssetRootPath(asset_dir);
#elif defined(__linux__)
    #include <unistd.h>
    #include <limits.h>
    // Change current directory
    char exe_path[PATH_MAX] = {0};
    ssize_t len = readlink("/proc/self/exe", exe_path, sizeof(exe_path) - 1);
    if (len != -1)
    {
        exe_path[len] = '\0'; // Null-terminate
        std::filesystem::path exe_dir = std::filesystem::path(exe_path).parent_path();
        chdir(exe_dir.string().c_str());

        std::filesystem::path asset_dir = exe_dir / "asset";
        if (!std::filesystem::exists(asset_dir)) {
            asset_dir = exe_dir / "../asset";
        }
        tri::SetAssetRootPath(asset_dir);
    }
#endif

    return tri::Application::Run(json_str);
}
