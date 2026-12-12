#ifndef IMAGE_READER_HPP
#define IMAGE_READER_HPP

#include <media/NdkImage.h>
#include <media/NdkImageReader.h>
#include <memory>

#include <vector>

class ImageReader {
public:
    using ImagePtr = std::unique_ptr<AImage, decltype(&AImage_delete)>;
    using ImgReaderPtr = std::unique_ptr<AImageReader, decltype(&AImageReader_delete)>;

    ImageReader(uint32_t width, uint32_t height, uint32_t format, uint64_t usage, uint32_t max_images);

    ~ImageReader();

    AHardwareBuffer *get_latest_buffer();

    ANativeWindow *get_window() const;

private:
    uint32_t current_index_;
    ANativeWindow *window_ = nullptr;
    std::vector<AHardwareBuffer *> buffers_;

    ImgReaderPtr reader_;
    std::vector<ImagePtr> images_;
};

#endif // IMAGE_READER_HPP
