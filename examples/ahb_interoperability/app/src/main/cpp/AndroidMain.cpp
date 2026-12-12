#include <android/log.h>

#include "VulkanMain.hpp"

// Process the next main command.
void handle_cmd(android_app *app, int32_t cmd) {
    switch (cmd) {
        case APP_CMD_INIT_WINDOW:
            // The window is being shown, get it ready.
            InitVulkan(app);
            break;
        case APP_CMD_TERM_WINDOW:
            // The window is being hidden or closed, clean it up.
            DeleteVulkan();
            break;
        default:
            __android_log_print(ANDROID_LOG_INFO, "RHI",
                                "Event not handled: %d", cmd);
    }
}

// Entry point.
void android_main(struct android_app *app) {
    // Set the callback to process system events.
    app->onAppCmd = handle_cmd;

    // Used to poll the events in the main loop.
    int events;
    android_poll_source *source;

    // Main loop.
    do {
        if (ALooper_pollAll(IsVulkanReady() ? 1 : 0, nullptr,
                            &events, (void **) &source) >= 0) {
            if (source != NULL) {
                source->process(app, source);
            }
        }

        // Render if Vulkan is ready.
        if (IsVulkanReady()) {
            VulkanDrawFrame();
        }
    } while (app->destroyRequested == 0);
}
