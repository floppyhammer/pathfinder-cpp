#ifndef DECODER_H
#define DECODER_H

#include <android/asset_manager.h>
#include <media/NdkMediaCodec.h>
#include <media/NdkMediaExtractor.h>
#include <media/NdkMediaFormat.h>

#include <memory>

class ImageReader;

class Decoder {
public:
    Decoder() = default;

    ~Decoder();

    void release();

    bool init(AAssetManager *asset_manager = nullptr);

    bool seek(int to_sec = 0);

    bool play();

    std::shared_ptr<ImageReader> image_reader_;

private:
    AMediaFormat *format_ = nullptr;
    AMediaExtractor *extractor_ = nullptr;
    AMediaCodec *codec_ = nullptr;

    int try_again_cnt_ = 0;
    int read_time_ = 0;

    int video_track_idx_ = -1;
    bool ever_play_ = false;

    bool extractor_eos_ = false;
    bool decoder_eos_ = false;
};

#endif // DECODER_H
