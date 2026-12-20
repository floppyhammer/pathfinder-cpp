#pragma once

#include <algorithm>
#include <cstdint>

#include "color.h"
#include "math/basic.h"

namespace Pathfinder {

/// Color(0~1, 0~1, 0~1, 0~1).
struct ColorF {
    float r_ = 0;
    float g_ = 0;
    float b_ = 0;
    float a_ = 0;

    ColorF() = default;

    ColorF(float r, float g, float b, float a);

    ColorF lerp(const ColorF& other, float t) const;

    static ColorF red() {
        return {1, 0, 0, 1};
    }

    static ColorF green() {
        return {0, 1, 0, 1};
    }

    static ColorF blue() {
        return {0, 0, 1, 1};
    }

    static ColorF white() {
        return {1, 1, 1, 1};
    }

    static ColorF black() {
        return {0, 0, 0, 1};
    }

    ColorF operator*(ColorF other) const {
        return {r_ * other.r_, g_ * other.g_, b_ * other.b_, a_ * other.a_};
    }

    ColorF operator*(float alpha) const {
        return {r_ * alpha, g_ * alpha, b_ * alpha, a_ * alpha};
    }
};

/// Color(0~255, 0~255, 0~255, 0~255).
struct ColorU {
    uint8_t r_ = 0;
    uint8_t g_ = 0;
    uint8_t b_ = 0;
    uint8_t a_ = 0;

    ColorU() = default;

    explicit ColorU(const ColorF& color);

    ColorU(uint8_t r, uint8_t g, uint8_t b, uint8_t a);

    ColorU(uint8_t r, uint8_t g, uint8_t b);

    static ColorU from_rgba(uint32_t color);
    // 0xRRGGBBAA
    uint32_t to_rgba() const;

    static ColorU from_abgr(uint32_t color);
    // 0xAABBGGRR
    uint32_t to_abgr() const;

    ColorF to_f32() const;

    std::string to_hex() const {
        char hex_color[8]; // #RRGGBB\0
        std::snprintf(hex_color, sizeof(hex_color), "#%02x%02x%02x", r_, g_, b_);
        return hex_color;
    }

    ColorU apply_alpha(float alpha) const {
        ColorF f = this->to_f32();
        f.a_ *= alpha;
        return ColorU(f);
    }

    ColorU apply_value(float value) const {
        ColorF f = this->to_f32();
        return ColorU(ColorF{f.r_ * value, f.g_ * value, f.b_ * value, f.a_});
    }

    ColorU modulate(const ColorU& other) const {
        if (other == white()) {
            return *this;
        }
        return ColorU(this->to_f32() * other.to_f32());
    }

    bool is_opaque() const;

    bool is_visible() const;

    ColorU lerp(const ColorU& other, float t) const;

    bool operator==(const ColorU& rhs) const {
        return to_rgba() == rhs.to_rgba();
    }

    bool operator!=(const ColorU& rhs) const {
        return to_rgba() != rhs.to_rgba();
    }

    bool operator<(const ColorU& rhs) const {
        return to_rgba() < rhs.to_rgba();
    }

    static ColorU red() {
        return {255, 0, 0, 255};
    }

    static ColorU green() {
        return {0, 255, 0, 255};
    }

    static ColorU blue() {
        return {0, 0, 255, 255};
    }

    static ColorU yellow() {
        return {255, 255, 0, 255};
    }

    static ColorU white() {
        return {255, 255, 255, 255};
    }

    static ColorU black() {
        return {0, 0, 0, 255};
    }

    static ColorU transparent_black() {
        return {0, 0, 0, 0};
    }
};

inline std::ostream& operator<<(std::ostream& os, const ColorU& obj) {
    os << "ColorU(" << (int)obj.r_ << "," << (int)obj.g_ << "," << (int)obj.b_ << "," << (int)obj.a_ << ")";
    return os;
}

} // namespace Pathfinder
