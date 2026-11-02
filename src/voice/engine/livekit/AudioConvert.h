#pragma once

#include <QAudioFormat>
#include <QByteArray>

#include <cstdint>
#include <vector>

namespace synapsys::voice::audio {

    /** @brief The rate everything inside runs at. */
    constexpr int kRate = 48000;

    /** @brief 10 ms of it: what WebRTC's audio processing takes at a time. */
    constexpr int kFrameSamples = kRate / 100;

    /** @brief Linear interpolation between two rates; enough for voice, and cheap. */
    class LinearResampler {
    public:
        void setRates(int inRate, int outRate);
        bool passthrough() const { return inRate_ == outRate_; }
        void process(const float* in, std::size_t n, std::vector<float>& out);

    private:
        int inRate_ = kRate;
        int outRate_ = kRate;
        double step_ = 1.0;
        double pos_ = 1.0;  ///< Position in [prev, in...]; 1.0 is the first new sample.
        float prev_ = 0.0f;
    };

    /** @brief A device's samples, any channels and format, as one mono float signal appended to @p out. */
    void deviceToMono(const char* data, qsizetype bytes, const QAudioFormat& format, std::vector<float>& out);

    /**
     * @brief A stereo float signal as the device takes it: left and right on the first two channels,
     *        their mean on a one-channel device, any further channels silent.
     */
    QByteArray stereoToDevice(const float* left, const float* right, std::size_t n, const QAudioFormat& format);

    inline std::int16_t toInt16(float v) {
        if (v > 1.0f) v = 1.0f;
        else if (v < -1.0f) v = -1.0f;
        return static_cast<std::int16_t>(v * 32767.0f);
    }

}
