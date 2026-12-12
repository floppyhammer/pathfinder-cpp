#pragma once

#include <android/asset_manager.h>
#include <android/hardware_buffer.h>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

#include "decoder.h"
#include "pathfinder/gpu/buffer.h"
#include "pathfinder/gpu/command_encoder.h"
#include "pathfinder/gpu/descriptor_set.h"
#include "pathfinder/gpu/device.h"
#include "pathfinder/gpu/queue.h"
#include "pathfinder/gpu/render_pipeline.h"
#include "pathfinder/gpu/swap_chain.h"
#include "pathfinder/gpu/texture.h"
#include "pathfinder/gpu/window_builder.h"

class App {
public:
    explicit App(const std::shared_ptr<Pathfinder::WindowBuilder> &window_builder,
                 AAssetManager *asset_manager = nullptr);

    ~App();

    void setup();

    void render();

    void set_viewport(int width, int height);

protected:
    std::shared_ptr<Pathfinder::WindowBuilder> window_builder_;
    std::shared_ptr<Pathfinder::Device> device_;
    std::shared_ptr<Pathfinder::Queue> queue_;
    std::shared_ptr<Pathfinder::SwapChain> swap_chain_;

    std::unordered_map<std::string, std::vector<char>> resources_;

    std::shared_ptr<Pathfinder::RenderPipeline> graphics_pipeline_;
    std::shared_ptr<Pathfinder::Buffer> uniform_buffer_;
    std::shared_ptr<Pathfinder::Sampler> sampler_;

    std::shared_ptr<Pathfinder::DescriptorSetLayout> descriptor_set_layout_;
    std::shared_ptr<Pathfinder::DescriptorSet> descriptor_set_;

    Pathfinder::RectI viewport_;

    AHardwareBuffer *hardware_buffer_{};
    std::shared_ptr<Pathfinder::Texture> imported_texture_;

    bool pipeline_setup_ = false;
    bool decoder_initialized_ = false;

    std::shared_ptr<Decoder> decoder_;
};
