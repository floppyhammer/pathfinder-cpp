#include "VulkanMain.hpp"

#include <android/log.h>
#include <cassert>
#include <cstring>
#include <string>
#include <vector>

#include "app.h"
#include "pathfinder/gpu/window_builder.h"

static const char *kTAG = "pathfinder_ahb";
#define LOGI(...) ((void)__android_log_print(ANDROID_LOG_INFO, kTAG, __VA_ARGS__))
#define LOGW(...) ((void)__android_log_print(ANDROID_LOG_WARN, kTAG, __VA_ARGS__))
#define LOGE(...) ((void)__android_log_print(ANDROID_LOG_ERROR, kTAG, __VA_ARGS__))

std::shared_ptr<Pathfinder::WindowBuilder> window_builder;
App *demo_app = nullptr;
android_app *androidAppCtx = nullptr;

std::vector<char> load_asset(const std::string &filename) {
    assert(androidAppCtx);
    AAsset *file = AAssetManager_open(androidAppCtx->activity->assetManager, filename.c_str(), AASSET_MODE_BUFFER);
    size_t file_length = AAsset_getLength(file);

    std::vector<char> file_content(file_length);
    AAsset_read(file, file_content.data(), file_length);
    AAsset_close(file);

    return file_content;
}

bool InitVulkan(android_app *app) {
    androidAppCtx = app;

    int32_t width = ANativeWindow_getWidth(app->window);
    int32_t height = ANativeWindow_getHeight(app->window);

    window_builder =
        Pathfinder::WindowBuilder::new_impl(app->window, Pathfinder::BackendType::Vulkan, {width, height});

    demo_app = new App(window_builder, app->activity->assetManager);
    demo_app->set_viewport(width, height);

    return true;
}

bool IsVulkanReady(void) {
    return window_builder != nullptr && demo_app != nullptr;
}

void DeleteVulkan(void) {
    if (demo_app) {
        delete demo_app;
        demo_app = nullptr;
    }

    if (window_builder) {
        window_builder->stop_and_destroy_swapchains();
        window_builder.reset();
    }
}

bool VulkanDrawFrame(void) {
    demo_app->render();
    window_builder->poll_events();
    return true;
}
