#include "image_reader.h"

#include "ultis.h"

ImageReader::ImageReader(uint32_t width, uint32_t height, uint32_t format, uint64_t usage, uint32_t max_images)
    : current_index_{max_images - 1}, reader_{nullptr, AImageReader_delete} {
    if (max_images < 2) {
        throw std::runtime_error("Max images must be at least 2.");
    }

    for (uint32_t i = 0; i < max_images; ++i) {
        images_.push_back({nullptr, AImage_delete});
    }

    buffers_ = std::vector<AHardwareBuffer *>(max_images, nullptr);

    auto pt = reader_.release();
    AImageReader_newWithUsage(width, height, format, usage, images_.size() + 1, &pt);
    reader_.reset(pt);

    if (!reader_) {
        throw std::runtime_error("Failed to create image reader.");
    }

    auto result = AImageReader_getWindow(reader_.get(), &window_);

    if (result != AMEDIA_OK || window_ == nullptr) {
        throw std::runtime_error("Failed to obtain window handle.");
    }

    LOGE("Image reader created.");
}

ImageReader::~ImageReader() { LOGE("Destroying image reader..."); }

AHardwareBuffer *ImageReader::get_latest_buffer() {
    AImage *image = nullptr;
    auto result = AImageReader_acquireLatestImage(reader_.get(), &image);
    if (result != AMEDIA_OK || !image) {
        LOGE("Failed to acquire image from AImageReader.");
    } else {
        AHardwareBuffer *buffer = nullptr;
        result = AImage_getHardwareBuffer(image, &buffer);
        if (result != AMEDIA_OK || !buffer) {
            LOGE("Failed to acquire hardware buffer.");
        } else {
            current_index_++;
            if (current_index_ == images_.size()) {
                current_index_ = 0;
            }
            images_[current_index_].reset(image);
            buffers_[current_index_] = buffer;
        }
    }

    return buffers_[current_index_];
}

ANativeWindow *ImageReader::get_window() const { return window_; }
