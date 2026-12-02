#pragma once

#include "device.h"
#include "swap_chain.h"

namespace Pathfinder {

class SwapChain;

class Window {
    friend class WindowBuilder;
    friend class WindowBuilderGl;

public:
    Window(const Vec2I& size, void* window_handle);

    virtual ~Window() = default;

    virtual void destroy() = 0;

    virtual std::shared_ptr<SwapChain> get_swap_chain(const std::shared_ptr<Device>& device,
                                                      PresentMode present_mode) = 0;

    Vec2I get_physical_size() const;

    Vec2I get_logical_size() const;

    Vec2I get_position() const;

    void hide();

    void show();

    bool get_resize_flag() const;

    void clear_resize_flag();

    bool is_minimized() const;

    void* get_glfw_handle() const;

    bool should_close();

    std::shared_ptr<SwapChain> swapchain_;

    float get_dpi_scaling_factor() const;

    void set_dpi_scaling_factor(float scale);

    void set_window_title(const std::string& title) const;

    void update_window_size(bool resized, Vec2I physical_size);

    void set_user_pointer(void* pointer) {
        user_pointer_ = pointer;
    }

    void* get_user_pointer() const {
        return user_pointer_;
    }

    uint8_t window_index{};

protected:
    Vec2I physical_size_;

    bool just_resized_ = false;
    bool fullscreen_ = false;
    bool minimized_ = false;
    bool hidden_ = false;

    float dpi_scaling_factor_ = 1.0f;

#ifndef __ANDROID__
    void* glfw_window_{};
#endif

    void* user_pointer_{};
};

} // namespace Pathfinder
