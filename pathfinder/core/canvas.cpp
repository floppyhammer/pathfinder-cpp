#include "canvas.h"

#include <cmath>

#include "../common/io.h"
#include "../common/logger.h"
#include "../common/timestamp.h"
#include "d3d11/renderer.h"
#include "d3d11/scene_builder.h"
#include "d3d9/renderer.h"
#include "d3d9/scene_builder.h"
#include "dash.h"
#include "stroke.h"

namespace Pathfinder {

constexpr float SHADOW_DOWNSAMPLING_SCALE = 0.5f;

struct ShadowBlurRenderTargetInfo {
    /// Render target ids.
    RenderTargetId id_x;
    RenderTargetId id_y;
    /// Shadow color.
    ColorU color;
    /// Shadow strength.
    float strength = 1.0f;
    /// Shadow bounds.
    RectI bounds;
    /// Blur size.
    float sigma = 0;
    /// Clip path.
    std::shared_ptr<uint32_t> clip_path;
};

/**
 * Push shadow blur render targets.
 * @param scene Canvas scene.
 * @param current_state Canvas state.
 * @param outline_bounds Original path bounds.
 */
ShadowBlurRenderTargetInfo push_shadow_blur_render_targets(Scene &scene,
                                                           const BrushState &current_state,
                                                           RectF outline_bounds) {
    ShadowBlurRenderTargetInfo shadow_blur_info;

    if (current_state.shadow_blur == 0.f) {
        return shadow_blur_info;
    }

    float sigma_original = current_state.shadow_blur * 0.5f;
    float sigma_scaled = sigma_original * SHADOW_DOWNSAMPLING_SCALE;

    // Bounds expansion caused by blurring.
    auto bounds = outline_bounds.dilate(sigma_original * 3.f).round_out().to_i32();

    Vec2I scaled_size = (bounds.size().to_f32() * SHADOW_DOWNSAMPLING_SCALE).to_i32();
    scaled_size.x = std::max(scaled_size.x, 1);
    scaled_size.y = std::max(scaled_size.y, 1);

    shadow_blur_info.id_y = scene.push_render_target(RenderTargetDesc{scaled_size, "shadow blur x"});
    shadow_blur_info.id_x = scene.push_render_target(RenderTargetDesc{scaled_size, "shadow blur y"});

    shadow_blur_info.sigma = sigma_scaled;
    shadow_blur_info.bounds = bounds;

    shadow_blur_info.color = current_state.shadow_color;
    shadow_blur_info.strength = current_state.shadow_strength;
    shadow_blur_info.clip_path = current_state.clip_path;

    return shadow_blur_info;
}

/**
 * Composite shadow blur render targets.
 * @param scene Canvas scene.
 * @param info Shadow blur render target info.
 */
void composite_shadow_blur_render_targets(Scene &scene, const ShadowBlurRenderTargetInfo &info) {
    if (info.sigma == 0.f) {
        return;
    }

    Vec2I scaled_size = (info.bounds.size().to_f32() * SHADOW_DOWNSAMPLING_SCALE).to_i32();

    // Pass 1: Horizontal blur from id_x to id_y.
    auto pattern_x = Pattern::from_render_target(info.id_x, scaled_size);
    auto filter_x = PatternFilter(BlurPatternFilter{
        BlurDirection::X,
        info.sigma,
        1.0f,
    });
    pattern_x.set_filter(filter_x);

    auto paint_x = Paint::from_pattern(pattern_x);
    paint_x.set_base_color(info.color);
    paint_x.get_overlay()->composite_op = PaintCompositeOp::DestIn;
    auto paint_id_x = scene.push_paint(paint_x);

    DrawPath path_x;
    {
        Path2d path2d;
        path2d.add_rect({{0, 0}, scaled_size.to_f32()});
        path_x.outline = path2d.into_outline();
    }
    path_x.paint = paint_id_x;

    // Pop viewport x (which contains the raw shadow).
    scene.pop_render_target();

    // Now current viewport is id_y. Draw x-blurred shadow to it.
    scene.push_draw_path(path_x);

    // Pass 2: Vertical blur from id_y back to id_x.
    auto pattern_y = Pattern::from_render_target(info.id_y, scaled_size);
    auto filter_y = PatternFilter(BlurPatternFilter{
        BlurDirection::Y,
        info.sigma,
        info.strength,
    });
    pattern_y.set_filter(filter_y);

    auto paint_y = Paint::from_pattern(pattern_y);
    paint_y.set_base_color(info.color);
    paint_y.get_overlay()->composite_op = PaintCompositeOp::DestIn;
    auto paint_id_y = scene.push_paint(paint_y);

    DrawPath path_y_small;
    {
        Path2d path2d;
        path2d.add_rect({{0, 0}, scaled_size.to_f32()});
        path_y_small.outline = path2d.into_outline();
    }
    path_y_small.paint = paint_id_y;

    // Push id_x back to the stack.
    scene.push_render_target(info.id_x);
    scene.push_draw_path(path_y_small);
    scene.pop_render_target();

    // Pass 3: Upsample from id_x to the canvas viewport.
    Transform2 transform = Transform2::from_translation(info.bounds.origin().to_f32()) *
                           Transform2::from_scale(Vec2F(1.0 / SHADOW_DOWNSAMPLING_SCALE));

    auto pattern_final = Pattern::from_render_target(info.id_x, scaled_size);
    pattern_final.apply_transform(transform);

    auto paint_final = Paint::from_pattern(pattern_final);
    paint_final.set_base_color(info.color);
    paint_final.get_overlay()->composite_op = PaintCompositeOp::DestIn;
    // Apply the actual strength here for the final compositing.
    auto paint_id_final = scene.push_paint(paint_final);

    DrawPath path_final;
    {
        Path2d path2d;
        path2d.add_rect(info.bounds.to_f32());
        path_final.outline = path2d.into_outline();
    }
    path_final.paint = paint_id_final;
    path_final.clip_path = info.clip_path;

    // Pop viewport y.
    scene.pop_render_target();

    // This path goes to the canvas viewport.
    scene.push_draw_path(path_final);
}

Canvas::Canvas(Vec2I size,
               const std::shared_ptr<Device> &_device,
               const std::shared_ptr<Queue> &_queue,
               RenderMode _render_mode)
    : device(_device), render_mode(_render_mode) {
    // Create the renderer and scene builder.
    if (render_mode == RenderMode::Hybrid) {
        Logger::info("Created new canvas using Hybrid render mode");
        renderer = std::make_shared<RendererD3D9>(device, _queue);
        scene_builder = std::make_shared<SceneBuilderD3D9>();
    } else {
#ifdef PATHFINDER_ENABLE_COMPUTE
        Logger::info("Created new canvas using GpuDriven render mode");
        renderer = std::make_shared<RendererD3D11>(device, _queue);
        scene_builder = std::make_shared<SceneBuilderD3D11>();
#else
        throw std::runtime_error(std::string("Pathfinder GpuDriven render mode is selected but not enabled!"));
#endif
    }

    Logger::info("Canvas size: " + std::to_string(size.x) + "x" + std::to_string(size.y));

    // Set up pipelines.
    renderer->set_up_pipelines();

    // An empty scene.
    scene = std::make_shared<Scene>(0, RectF({0, 0}, size.to_f32()));
}

void Canvas::push_path(Outline &outline, PathOp path_op, FillRule fill_rule) {
    // Get paint and push it to the scene's palette.
    Paint paint = path_op == PathOp::Fill ? fill_paint() : stroke_paint();
    auto paint_id = scene->push_paint(paint);

    auto transform = current_state.transform;
    auto clip_path = current_state.clip_path;
    auto blend_mode = current_state.global_composite_operation;

    // Apply transform to the outline.
    outline.transform(transform);

    // Add shadow.
    if (current_state.shadow_color.is_visible()) {
        // Shadow should be of pure color.
        auto shadow_paint = Paint::from_color(ColorU(current_state.shadow_color));
        auto shadow_paint_id = scene->push_paint(shadow_paint);

        // Copy outline.
        Outline shadow_outline = outline;

        // Set shadow offset.
        shadow_outline.transform(Transform2::from_translation(current_state.shadow_offset));

        if (current_state.shadow_blur > 0.f) {
            auto shadow_blur_info = push_shadow_blur_render_targets(*scene, current_state, shadow_outline.bounds);

            Vec2I scaled_size = (shadow_blur_info.bounds.size().to_f32() * SHADOW_DOWNSAMPLING_SCALE).to_i32();
            float inv_scale_x = (float)shadow_blur_info.bounds.width() / (float)scaled_size.x;
            float inv_scale_y = (float)shadow_blur_info.bounds.height() / (float)scaled_size.y;

            // Inverse transform of the shadow render target.
            auto shadow_rt_transform = Transform2::from_scale(Vec2F(1.0f / inv_scale_x, 1.0f / inv_scale_y)) *
                                       Transform2::from_translation(-shadow_blur_info.bounds.origin().to_f32());

            shadow_outline.transform(shadow_rt_transform);

            // Create a new draw path from the outline.
            DrawPath shadow_path;
            shadow_path.outline = shadow_outline;
            shadow_path.paint = shadow_paint_id;
            shadow_path.fill_rule = fill_rule;
            shadow_path.blend_mode = blend_mode;

            if (clip_path) {
                ClipPath shadow_clip = scene->clip_paths[*clip_path];
                shadow_clip.outline.transform(shadow_rt_transform);
                shadow_path.clip_path = std::make_shared<uint32_t>(scene->push_clip_path(shadow_clip));
            }

            // This path goes to the blur viewport x.
            scene->push_draw_path(shadow_path);

            composite_shadow_blur_render_targets(*scene, shadow_blur_info);
        } else {
            // Create a new draw path from the outline.
            DrawPath shadow_path;
            shadow_path.outline = shadow_outline;
            shadow_path.paint = shadow_paint_id;

            if (clip_path) {
                ClipPath shadow_clip = scene->clip_paths[*clip_path];
                shadow_path.clip_path = std::make_shared<uint32_t>(scene->push_clip_path(shadow_clip));
            }

            shadow_path.fill_rule = fill_rule;
            shadow_path.blend_mode = blend_mode;

            // Where blur is zero, we just draw a pure color copy.
            scene->push_draw_path(shadow_path);
        }
    }

    if (paint.get_base_color().is_visible()) {
        DrawPath path;
        path.outline = outline;
        path.paint = paint_id;
        path.clip_path = clip_path;
        path.fill_rule = fill_rule;
        path.blend_mode = blend_mode;

        scene->push_draw_path(path);
    }
}

void Canvas::fill_path(Path2d &path2d, FillRule fill_rule) {
    if (current_state.fill_paint.is_visible() || current_state.shadow_color.is_visible()) {
        auto outline = path2d.into_outline();
        push_path(outline, PathOp::Fill, fill_rule);
    }
}

void Canvas::stroke_path(Path2d &path2d) {
    // Set stroke style.
    auto style = StrokeStyle();
    style.line_width = line_width();
    style.line_join = line_join();
    style.miter_limit = miter_limit();
    style.line_cap = line_cap();

    // No need to draw an invisible stroke.
    if ((current_state.stroke_paint.is_visible() && style.line_width > 0) || current_state.shadow_color.is_visible()) {
        auto outline = path2d.into_outline();

        // Do dash before converting stroke to fill.
        // Invalid patterns (negative, non-finite, or all zero) are ignored, as in the canvas spec.
        bool dash_valid = !current_state.line_dash.empty();
        float dash_total = 0;
        for (float d : current_state.line_dash) {
            if (!std::isfinite(d) || d < 0) {
                dash_valid = false;
            }
            dash_total += d;
        }
        if (!(dash_total > 0) || !std::isfinite(dash_total)) {
            dash_valid = false;
        }

        if (dash_valid) {
            auto dasher = OutlineDash(outline, current_state.line_dash, current_state.line_dash_offset);
            dasher.dash();
            outline = dasher.into_outline();
        }

        auto stroke_to_fill = OutlineStrokeToFill(outline, style);

        // Do stroking.
        stroke_to_fill.offset();

        auto stroke_outline = stroke_to_fill.into_outline();

        // Even-Odd fill rule is not applicable for strokes.
        push_path(stroke_outline, PathOp::Stroke, FillRule::Winding);
    }
}

void Canvas::clip_path(Path2d &path, FillRule fill_rule) {
    auto outline = path.into_outline();
    outline.transform(current_state.transform);

    ClipPath clip_path;
    clip_path.outline = outline;
    clip_path.fill_rule = fill_rule;
    clip_path.clip_path = current_state.clip_path;

    uint32_t clip_path_id = scene->push_clip_path(clip_path);
    current_state.clip_path = std::make_shared<uint32_t>(clip_path_id);
}

Paint Canvas::fill_paint() const {
    return current_state.fill_paint;
}

void Canvas::set_fill_paint(const Paint &new_fill_paint) {
    current_state.fill_paint = new_fill_paint;
}

Paint Canvas::stroke_paint() const {
    return current_state.stroke_paint;
}

void Canvas::set_stroke_paint(const Paint &new_stroke_paint) {
    current_state.stroke_paint = new_stroke_paint;
}

float Canvas::line_width() const {
    return current_state.line_width;
}

void Canvas::set_line_width(float new_line_width) {
    current_state.line_width = new_line_width;
}

LineCap Canvas::line_cap() const {
    return current_state.line_cap;
}

void Canvas::set_line_cap(LineCap new_line_cap) {
    current_state.line_cap = new_line_cap;
}

LineJoin Canvas::line_join() const {
    return current_state.line_join;
}

void Canvas::set_line_join(LineJoin new_line_join) {
    current_state.line_join = new_line_join;
}

float Canvas::miter_limit() const {
    return current_state.miter_limit;
}

void Canvas::set_miter_limit(float new_miter_limit) {
    current_state.miter_limit = new_miter_limit;
}

float Canvas::shadow_blur() const {
    return current_state.shadow_blur;
}

void Canvas::set_shadow_blur(float new_shadow_blur) {
    current_state.shadow_blur = new_shadow_blur;
}

ColorU Canvas::shadow_color() const {
    return current_state.shadow_color;
}

void Canvas::set_shadow_color(const ColorU &new_shadow_color) {
    current_state.shadow_color = new_shadow_color;
}

float Canvas::shadow_strength() const {
    return current_state.shadow_strength;
}

void Canvas::set_shadow_strength(float new_shadow_strength) {
    current_state.shadow_strength = new_shadow_strength;
}

Vec2F Canvas::shadow_offset() const {
    return current_state.shadow_offset;
}

void Canvas::set_shadow_offset(const Vec2F &new_shadow_offset) {
    current_state.shadow_offset = new_shadow_offset;
}

std::vector<float> Canvas::line_dash() const {
    return current_state.line_dash;
}

void Canvas::set_line_dash(const std::vector<float> &new_line_dash) {
    current_state.line_dash = new_line_dash;
}

float Canvas::line_dash_offset() const {
    return current_state.line_dash_offset;
}

void Canvas::set_line_dash_offset(float new_line_dash_offset) {
    current_state.line_dash_offset = new_line_dash_offset;
}

Transform2 Canvas::get_transform() const {
    return current_state.transform;
}

void Canvas::set_transform(const Transform2 &new_transform) {
    current_state.transform = new_transform;
}

void Canvas::set_global_alpha(float new_global_alpha) {
    current_state.global_alpha = new_global_alpha;
}

void Canvas::set_global_composite_operation(BlendMode new_composite_operation) {
    current_state.global_composite_operation = new_composite_operation;
}

void Canvas::fill_rect(const RectF &rect) {
    Path2d path;
    path.add_rect(rect);
    fill_path(path, FillRule::Winding);
}

void Canvas::stroke_rect(const RectF &rect) {
    Path2d path;
    path.add_rect(rect);
    stroke_path(path);
}

void Canvas::clear_rect(const RectF &rect) {
    Path2d path;
    path.add_rect(rect);

    auto paint = Paint::from_color(ColorU::transparent_black());
    auto paint_id = scene->push_paint(paint);

    auto outline = path.into_outline();
    outline.transform(current_state.transform);

    DrawPath draw_path;
    draw_path.outline = outline;
    draw_path.paint = paint_id;
    draw_path.blend_mode = BlendMode::Clear;
    scene->push_draw_path(draw_path);
}

void Canvas::draw_image(const std::shared_ptr<Image> &image, const RectF &dst_rect) {
    // Set the whole image as the src rect.
    auto src_rect = RectF({}, image->size.to_f32());

    draw_subimage(image, src_rect, dst_rect);
}

void Canvas::draw_subimage(const std::shared_ptr<Image> &image, const RectF &src_rect, const RectF &dst_rect) {
    auto dst_size = dst_rect.size();
    auto scale = dst_size / src_rect.size();
    auto offset = dst_rect.origin() - src_rect.origin() * scale;
    auto transform = Transform2::from_scale(scale).translate(offset);

    auto pattern = Pattern::from_image(image);
    pattern.apply_transform(current_state.transform * transform);

    // Save the current fill paint.
    auto old_fill_paint = current_state.fill_paint;

    current_state.fill_paint = Paint::from_pattern(pattern);
    fill_rect(dst_rect);

    // Restore the previous fill paint.
    current_state.fill_paint = old_fill_paint;
}

void Canvas::draw_render_target(const RenderTargetId &render_target_id, const RectF &dst_rect) {
    auto render_target_size = scene->palette.get_render_target(render_target_id).size;
    auto src_rect = RectF({}, render_target_size.to_f32());

    draw_sub_render_target(render_target_id, src_rect, dst_rect);
}

void Canvas::draw_sub_render_target(const RenderTargetId &render_target_id,
                                    const RectF &src_rect,
                                    const RectF &dst_rect) {
    auto dst_size = dst_rect.size();
    auto scale = dst_size / src_rect.size();
    auto offset = dst_rect.origin() - src_rect.origin() * scale;
    auto transform = Transform2::from_scale(scale).translate(offset);

    auto render_target_size = scene->palette.get_render_target(render_target_id).size;

    auto pattern = Pattern::from_render_target(render_target_id, render_target_size);
    pattern.apply_transform(current_state.transform * transform);

    // Save the current fill paint.
    auto old_fill_paint = current_state.fill_paint;

    current_state.fill_paint = Paint::from_pattern(pattern);
    fill_rect(dst_rect);

    // Restore the previous fill paint.
    current_state.fill_paint = old_fill_paint;
}

void Canvas::draw_raw_texture(std::shared_ptr<Texture> texture, const RectF &dst_rect) {
    auto src_rect = RectF({}, texture->get_size().to_f32());

    auto dst_size = dst_rect.size();
    auto scale = dst_size / src_rect.size();
    auto offset = dst_rect.origin() - src_rect.origin() * scale;
    auto transform = Transform2::from_scale(scale).translate(offset);

    auto pattern = Pattern::from_raw_texture(texture);
    pattern.apply_transform(current_state.transform * transform);

    // Save the current fill paint.
    auto old_fill_paint = current_state.fill_paint;

    current_state.fill_paint = Paint::from_pattern(pattern);
    fill_rect(dst_rect);

    // Restore the previous fill paint.
    current_state.fill_paint = old_fill_paint;
}

std::shared_ptr<Scene> Canvas::get_scene() const {
    return scene;
}

void Canvas::set_dst_texture(const std::shared_ptr<Texture> &new_dst_texture) {
    renderer->set_dest_texture(new_dst_texture);
}

std::shared_ptr<Texture> Canvas::get_dst_texture() {
    return renderer->get_dest_texture();
}

void Canvas::save_state() {
    saved_states.push_back(current_state);
}

void Canvas::restore_state() {
    if (!saved_states.empty()) {
        current_state = saved_states.back();
        saved_states.pop_back();
    }
}

void Canvas::draw(bool clear_dst_texture) {
    if (!scene) {
        return;
    }

    scene_builder->build(scene.get(), renderer.get());

    renderer->draw(scene_builder, clear_dst_texture);

    renderer->reset();
}

void Canvas::set_scene(const std::shared_ptr<Scene> &new_scene) {
    if (!new_scene) {
        Logger::warn("Attempted to set a NULL scene!");
    }

    scene = new_scene;

    // Only clear clip paths, not the entire canvas state.
    // Clip paths are scene-dependent and could cause crashes if used with a different scene.
    // Other state (transform, paint, line width, etc.) is safe to preserve across scene switches.
    current_state.clip_path = nullptr;
    for (auto &state : saved_states) {
        state.clip_path = nullptr;
    }
}

std::shared_ptr<Scene> Canvas::take_scene() {
    auto taken_scene = scene;

    set_scene(std::make_shared<Scene>(0, scene->get_view_box()));

    return taken_scene;
}

void Canvas::set_size(const Vec2I &new_size) {
    auto new_view_box = RectI({}, new_size).to_f32();
    scene->set_bounds(new_view_box);
    scene->set_view_box(new_view_box);
}

Vec2I Canvas::get_size() const {
    return scene->get_view_box().size().ceil().to_i32();
}

Pattern Canvas::create_pattern_from_canvas(Canvas &canvas, const Transform2 &transform) {
    auto subscene = canvas.get_scene();
    auto subscene_size = subscene->get_view_box().size().ceil();

    auto render_target_desc = RenderTargetDesc{subscene_size, "Pattern Render Pass"};
    auto render_target_id = scene->push_render_target(render_target_desc);

    // Keep the subscene as is. The tiling process handles coordinate alignment.
    scene->append_scene(*subscene, Transform2());
    scene->pop_render_target();

    auto pattern = Pattern::from_render_target(render_target_id, subscene_size);
    pattern.apply_transform(transform);

    return pattern;
}

} // namespace Pathfinder
