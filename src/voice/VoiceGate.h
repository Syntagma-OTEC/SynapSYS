#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace synapsys::voice {

    /**
     * @class VoiceGate
     * @brief When the microphone is open: past the voice-activity mark, or while the push-to-talk key is held.
     *
     * Fed one 10 ms frame at a time. Voice activity stays open kActivityHoldMs
     * after the level falls under the mark, so the ends of words are not cut;
     * push to talk stays open kPushReleaseMs after the key is let go, for the
     * same reason. A closed gate sends silence rather than nothing, so the
     * packets keep their pace whether anyone talks or not.
     */
    class VoiceGate {
    public:
        static constexpr int kFrameMs = 10;
        static constexpr int kActivityHoldMs = 300;
        static constexpr int kPushReleaseMs = 200;

        /** @brief The quietest level reported, in dBFS: silence. */
        static constexpr double kFloorDb = -100.0;

        void setVoiceActivity(bool on) {
            voiceActivity_ = on;
            holdMs_ = 0;
        }

        void setThresholdDb(double db) { thresholdDb_ = std::clamp(db, kFloorDb, 0.0); }

        void setPushHeld(bool held) {
            if (pushHeld_ && !held) holdMs_ = kPushReleaseMs;
            pushHeld_ = held;
        }

        /** @return Whether the gate is open for a frame at @p levelDb. */
        bool frame(double levelDb) {
            if (voiceActivity_) {
                if (levelDb >= thresholdDb_) holdMs_ = kActivityHoldMs;
                else holdMs_ = std::max(0, holdMs_ - kFrameMs);
                return levelDb >= thresholdDb_ || holdMs_ > 0;
            }

            if (pushHeld_) return true;
            holdMs_ = std::max(0, holdMs_ - kFrameMs);
            return holdMs_ > 0;
        }

        /** @return The RMS level of @p n samples in [-1, 1], in dBFS, no lower than kFloorDb. */
        static double levelDb(const float* samples, std::size_t n) {
            if (n == 0) return kFloorDb;
            double sum = 0.0;
            for (std::size_t i = 0; i < n; ++i) sum += double(samples[i]) * double(samples[i]);
            const double rms = std::sqrt(sum / double(n));
            return rms <= 0.0 ? kFloorDb : std::max(kFloorDb, 20.0 * std::log10(rms));
        }

    private:
        bool voiceActivity_ = true;
        bool pushHeld_ = false;
        double thresholdDb_ = -50.0;
        int holdMs_ = 0;
    };

}
