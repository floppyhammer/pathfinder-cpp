#include "decoder.h"

#include <fcntl.h>
#include <cstdio>
#include <string>
#include <cerrno>
#include <unistd.h>
#include <media/NdkImageReader.h>

#include "image_reader.h"
#include "ultis.h"

Decoder::~Decoder() { release(); }

void Decoder::release() {
    if (codec_) {
        AMediaCodec_stop(codec_);
        AMediaCodec_delete(codec_);
        codec_ = nullptr;
    }
    if (extractor_) {
        AMediaExtractor_delete(extractor_);
        extractor_ = nullptr;
    }
    if (format_) {
        AMediaFormat_delete(format_);
        format_ = nullptr;
    }
}

bool Decoder::init(AAssetManager *asset_manager) {
    if (!asset_manager) {
        LOGE("AssetManager is null.");
        return false;
    }

    AAsset *asset = AAssetManager_open(asset_manager, "test.mp4", AASSET_MODE_UNKNOWN);
    if (!asset) {
        LOGE("Failed to open assets/test.mp4.");
        return false;
    }

    off_t start = 0;
    off_t length = 0;
    int fd = AAsset_openFileDescriptor(asset, &start, &length);
    if (fd < 0) {
        LOGE("AAsset_openFileDescriptor failed for assets/test.mp4 (ensure mp4 is uncompressed in APK).");
        AAsset_close(asset);
        return false;
    }

    extractor_ = AMediaExtractor_new();
    ssize_t ret = AMediaExtractor_setDataSourceFd(extractor_, fd, start, length);
    close(fd);
    AAsset_close(asset);
    if (ret < 0) {
        LOGE("Error when set data source fd from assets/test.mp4. Return %zd.", ret);
        AMediaExtractor_delete(extractor_);
        extractor_ = nullptr;
        return false;
    }

    // Usually, a video file contains two tracks (video and audio).
    size_t track_cnt = AMediaExtractor_getTrackCount(extractor_);

    // Find video track info.
    const char *info;
    for (int i = 0; i < track_cnt; i++) {
        format_ = AMediaExtractor_getTrackFormat(extractor_, i);
        AMediaFormat_getString(format_, AMEDIAFORMAT_KEY_MIME, &info);
        std::string str(info);

        const char *s = AMediaFormat_toString(format_);
        LOGE("Track %d format: %s", i, s);

        if (str.find("video") == 0) {
            AMediaExtractor_selectTrack(extractor_, i);
            video_track_idx_ = i;
            break;
        }
        AMediaFormat_delete(format_);
        format_ = nullptr;
    }
    if (video_track_idx_ < 0) {
        LOGE("There is no video stream in test.mp4.");
        AMediaExtractor_delete(extractor_);
        extractor_ = nullptr;
        return false;
    }

    int32_t width = 0;
    AMediaFormat_getInt32(format_, AMEDIAFORMAT_KEY_WIDTH, &width);
    int32_t height = 0;
    AMediaFormat_getInt32(format_, AMEDIAFORMAT_KEY_HEIGHT, &height);

    int64_t duration = 0;
    AMediaFormat_getInt64(format_, AMEDIAFORMAT_KEY_DURATION, &duration);
    float duration_in_sec = duration * 1.0e-6;

    int32_t frame_rate = 0;
    AMediaFormat_getInt32(format_, AMEDIAFORMAT_KEY_FRAME_RATE, &frame_rate);

    int32_t frame_count = 0;
    AMediaFormat_getInt32(format_, AMEDIAFORMAT_KEY_FRAME_COUNT, &frame_count);

    AMediaFormat_getString(format_, AMEDIAFORMAT_KEY_MIME, &info);
    codec_ = AMediaCodec_createDecoderByType(info);
    if (!codec_) {
        LOGE("Failed to create codec for %s.", info);
        return false;
    }

    image_reader_ =
            std::make_shared<ImageReader>(width, height, AIMAGE_FORMAT_PRIVATE,
                                          AHARDWAREBUFFER_USAGE_GPU_SAMPLED_IMAGE, 3);

    LOGD("AMediaCodec_configure...");
    media_status_t status = AMediaCodec_configure(codec_, format_, image_reader_->get_window(),
                                                  nullptr, 0);
    if (status) {
        LOGE("Error when configure mediacodec decoder, return %d", status);
        return false;
    }

    LOGD("AMediaCodec_start...");
    status = AMediaCodec_start(codec_);
    if (status) {
        LOGE("Error when start mediacodec decoder, return %d", status);
        return false;
    }

    return true;
}

bool Decoder::seek(int to_sec) {
    if (ever_play_) {
        ever_play_ = false;
        int ret = AMediaCodec_flush(codec_);
        if (ret != AMEDIA_OK) {
            LOGE("Error with flushing codec: %d.", ret);
            return false;
        }
    }

    int ret = AMediaExtractor_seekTo(extractor_, to_sec * 1000 * 1000,
                                     AMEDIAEXTRACTOR_SEEK_PREVIOUS_SYNC);
    if (ret != AMEDIA_OK) {
        LOGE("Error with seeking: %d.", ret);
        return false;
    }

    return true;
}

bool Decoder::play() {
    ever_play_ = true;

    if (!extractor_eos_) {
        int input_idx = AMediaCodec_dequeueInputBuffer(codec_, 30 * 1000);
        if (input_idx >= 0) {
            size_t input_size = 0;

            // Get an input buffer. The specified buffer index must have been previously obtained from
            // dequeueInputBuffer, and not yet queued.
            uint8_t *input = AMediaCodec_getInputBuffer(codec_, input_idx, &input_size);

            // Read the current sample.
            ssize_t sample_size = AMediaExtractor_readSampleData(extractor_, input, input_size);
            if (sample_size < 0) {
                sample_size = 0;
                extractor_eos_ = true;
                LOGD("Video extractor has got eof. Queue EOS");
            }

            // Returns the current sample's presentation time in microseconds.
            int64_t pts = AMediaExtractor_getSampleTime(extractor_);
            LOGD("read time = %d, sample size = %d, pts = %lld", read_time_++, sample_size, pts);

            // Send the specified buffer to the codec for processing.
            AMediaCodec_queueInputBuffer(codec_, input_idx, 0, sample_size, pts,
                                         extractor_eos_ ? AMEDIACODEC_BUFFER_FLAG_END_OF_STREAM
                                                        : 0);

            // Advance to the next sample.
            AMediaExtractor_advance(extractor_);
        } else {
            LOGE("Dequeue input buffer return %d, try it again later.", input_idx);
        }
    } else {
        LOGE("Video extractor has got eof. Do nothing.");
    }

    if (!decoder_eos_) {
        AMediaCodecBufferInfo buffer_info{};

        // Get the index of the next available buffer of processed data.
        int output_idx = AMediaCodec_dequeueOutputBuffer(codec_, &buffer_info, 30 * 1000);
        if (output_idx >= 0) {
            try_again_cnt_ = 0;
            LOGD("Output succeed.");

            if (buffer_info.flags & AMEDIACODEC_BUFFER_FLAG_END_OF_STREAM) {
                decoder_eos_ = true;
                LOGD("Decoder has got eof.");
                return true;
            }

            // Get an output buffer (on CPU). The specified buffer index must have been previously obtained from
            // dequeueOutputBuffer, and not yet queued. (We don't need this as we are rendering to a surface.)
//            uint8_t *output = AMediaCodec_getOutputBuffer(codec_, output_idx, nullptr);

            // If you are done with a buffer, use this call to return the buffer to
            // the codec. If you previously specified a surface when configuring this
            // video decoder you can optionally render the buffer.
            AMediaCodec_releaseOutputBuffer(codec_, output_idx, true);
        } else if (output_idx == AMEDIACODEC_INFO_OUTPUT_BUFFERS_CHANGED) {
            LOGD("Output buffers changed.");
        } else if (output_idx == AMEDIACODEC_INFO_OUTPUT_FORMAT_CHANGED) {
            LOGD("Output format changed.");
            try_again_cnt_ = 0;
        } else if (output_idx == AMEDIACODEC_INFO_TRY_AGAIN_LATER) {
            LOGD("Try again later. try_again_cnt = %d.", try_again_cnt_);
            try_again_cnt_++;
            if (try_again_cnt_ > 40) {
                LOGE("Tried again 20 times continuously. Consider it failed.");
                return false;
            }
        } else {
            LOGD("Unexpected info code %d", output_idx);
        }
    }

    return true;
}
