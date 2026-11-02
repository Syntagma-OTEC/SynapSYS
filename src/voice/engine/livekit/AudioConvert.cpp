#include "AudioConvert.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace synapsys::voice::audio {

    void LinearResampler::setRates(int inRate, int outRate) {
        inRate_ = inRate > 0 ? inRate : kRate;
        outRate_ = outRate > 0 ? outRate : kRate;
        step_ = static_cast<double>(inRate_) / static_cast<double>(outRate_);
        pos_ = 1.0;
        prev_ = 0.0f;
    }

    void LinearResampler::process(const float* in, std::size_t n, std::vector<float>& out) {
        if (n == 0)
            return;
        if (passthrough()) {
            out.insert(out.end(), in, in + n);
            return;
        }
        // Virtual input v[0] = prev_, v[k] = in[k - 1]; interpolate at pos_.
        const auto at = [&](std::size_t k) { return k == 0 ? prev_ : in[k - 1]; };
        while (pos_ < static_cast<double>(n)) {
            const auto i = static_cast<std::size_t>(pos_);
            const auto f = static_cast<float>(pos_ - static_cast<double>(i));
            out.push_back(at(i) * (1.0f - f) + at(i + 1) * f);
            pos_ += step_;
        }
        pos_ -= static_cast<double>(n);
        prev_ = in[n - 1];
    }

    void deviceToMono(const char* data, qsizetype bytes, const QAudioFormat& format, std::vector<float>& out) {
        const int channels = std::max(1, format.channelCount());
        const int bytesPerSample = format.bytesPerSample();
        if (bytesPerSample <= 0)
            return;
        const qsizetype frames = bytes / (bytesPerSample * channels);
        out.reserve(out.size() + static_cast<std::size_t>(frames));

        for (qsizetype f = 0; f < frames; ++f) {
            float sum = 0.0f;
            for (int c = 0; c < channels; ++c) {
                const char* p = data + (f * channels + c) * bytesPerSample;
                switch (format.sampleFormat()) {
                case QAudioFormat::Int16: {
                    std::int16_t v;
                    std::memcpy(&v, p, sizeof v);
                    sum += static_cast<float>(v) / 32768.0f;
                    break;
                }
                case QAudioFormat::Int32: {
                    std::int32_t v;
                    std::memcpy(&v, p, sizeof v);
                    sum += static_cast<float>(static_cast<double>(v) / 2147483648.0);
                    break;
                }
                case QAudioFormat::Float: {
                    float v;
                    std::memcpy(&v, p, sizeof v);
                    sum += v;
                    break;
                }
                case QAudioFormat::UInt8:
                    sum += (static_cast<float>(static_cast<unsigned char>(*p)) - 128.0f) / 128.0f;
                    break;
                default:
                    break;
                }
            }
            out.push_back(sum / static_cast<float>(channels));
        }
    }

    namespace {

        void writeSample(char* p, float v, const QAudioFormat& format) {
            v = std::clamp(v, -1.0f, 1.0f);
            switch (format.sampleFormat()) {
            case QAudioFormat::Int16: {
                const auto s = static_cast<std::int16_t>(v * 32767.0f);
                std::memcpy(p, &s, sizeof s);
                break;
            }
            case QAudioFormat::Int32: {
                const auto s = static_cast<std::int32_t>(static_cast<double>(v) * 2147483647.0);
                std::memcpy(p, &s, sizeof s);
                break;
            }
            case QAudioFormat::Float:
                std::memcpy(p, &v, sizeof v);
                break;
            case QAudioFormat::UInt8:
                *p = static_cast<char>(static_cast<unsigned char>(std::lround(v * 127.0f + 128.0f)));
                break;
            default:
                std::memset(p, 0, static_cast<std::size_t>(format.bytesPerSample()));
                break;
            }
        }

    }

    QByteArray stereoToDevice(const float* left, const float* right, std::size_t n, const QAudioFormat& format) {
        const int channels = std::max(1, format.channelCount());
        const int bytesPerSample = format.bytesPerSample();
        QByteArray out(static_cast<qsizetype>(n) * channels * bytesPerSample, Qt::Uninitialized);
        char* p = out.data();

        for (std::size_t i = 0; i < n; ++i) {
            for (int c = 0; c < channels; ++c) {
                float v = 0.0f;
                if (channels == 1)
                    v = 0.5f * (left[i] + right[i]);
                else if (c == 0)
                    v = left[i];
                else if (c == 1)
                    v = right[i];
                writeSample(p, v, format);
                p += bytesPerSample;
            }
        }
        return out;
    }

}
