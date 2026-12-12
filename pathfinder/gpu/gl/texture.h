#pragma once

#include "../texture.h"
#include "base.h"

#ifdef PATHFINDER_USE_AHB
#include <EGL/egl.h>
#include <EGL/eglext.h>
#endif

namespace Pathfinder {

/// Use Texture via smart pointers as its de-constructor will release its GL resources.
class TextureGl : public Texture {
    friend class DeviceGl;

public:
    ~TextureGl() override;

    uint32_t get_texture_id() const;

    /// Returns the GL texture target (GL_TEXTURE_2D, or GL_TEXTURE_EXTERNAL_OES for AHardwareBuffer imports).
    uint32_t get_target() const;

    uint32_t get_pbo_id() const;

    void prepare_pbo();

private:
    explicit TextureGl(const TextureDescriptor& desc);

    TextureGl(uint32_t external_gl_id, const TextureDescriptor& desc);

    bool wrapped = false;

    uint32_t gl_id_ = 0;

    /// GL texture binding target (defaults to GL_TEXTURE_2D).
    uint32_t target_ = GL_TEXTURE_2D;

    uint32_t pbo_id_ = 0;

#ifdef PATHFINDER_USE_AHB
    /// Backing EGLImageKHR handle for textures imported from Android AHardwareBuffer.
    EGLImageKHR egl_image_ = EGL_NO_IMAGE_KHR;
#endif
};

} // namespace Pathfinder
