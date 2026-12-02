#include "color.h"

namespace Pathfinder {

// ColorU
// --------------------
ColorU::ColorU(const ColorF& color) {
    auto to_u8 = [](float c) -> uint8_t { return static_cast<uint8_t>(std::clamp(c, 0.0f, 1.0f) * 255.0f + 0.5f); };
    r_ = to_u8(color.r_);
    g_ = to_u8(color.g_);
    b_ = to_u8(color.b_);
    a_ = to_u8(color.a_);
}

ColorU::ColorU(uint8_t r, uint8_t g, uint8_t b, uint8_t a) : r_(r), g_(g), b_(b), a_(a) {}

ColorU::ColorU(uint8_t r, uint8_t g, uint8_t b) : r_(r), g_(g), b_(b), a_(255) {}

ColorU ColorU::from_rgba(uint32_t color) {
    ColorU c;
    c.r_ = (color >> 24u) & 0xFF;
    c.g_ = (color >> 16u) & 0xFF;
    c.b_ = (color >> 8u) & 0xFF;
    c.a_ = color & 0xFF;
    return c;
}

uint32_t ColorU::to_rgba() const {
    uint32_t rgba = (r_ << 24u) + (g_ << 16u) + (b_ << 8u) + a_;

    return rgba;
}

ColorU ColorU::from_abgr(uint32_t color) {
    ColorU c;
    c.a_ = (color >> 24u) & 0xFF;
    c.b_ = (color >> 16u) & 0xFF;
    c.g_ = (color >> 8u) & 0xFF;
    c.r_ = color & 0xFF;
    return c;
}

uint32_t ColorU::to_abgr() const {
    return uint32_t(r_) | (uint32_t(g_) << 8u) | (uint32_t(b_) << 16u) | (uint32_t(a_) << 24u);
}

ColorF ColorU::to_f32() const {
    float factor = 1.f / 255.f;

    return {static_cast<float>(r_) * factor,
            static_cast<float>(g_) * factor,
            static_cast<float>(b_) * factor,
            static_cast<float>(a_) * factor};
}

bool ColorU::is_opaque() const {
    return a_ == 255;
}

bool ColorU::is_visible() const {
    return a_ != 0;
}

ColorU ColorU::lerp(const ColorU& other, float t) const {
    auto ret = ColorU(to_f32().lerp(other.to_f32(), t));
    return ret;
}

// --------------------

// ColorF
// --------------------
ColorF::ColorF(float r, float g, float b, float a) : r_(r), g_(g), b_(b), a_(a) {}

ColorF ColorF::lerp(const ColorF& other, float t) const {
    assert(t >= 0 && t <= 1);
    t = clamp(t, 0.0f, 1.0f);

    auto ret = ColorF{
        r_ + (other.r_ - r_) * t,
        g_ + (other.g_ - g_) * t,
        b_ + (other.b_ - b_) * t,
        a_ + (other.a_ - a_) * t,
    };

    return ret;
}
// --------------------

} // namespace Pathfinder
