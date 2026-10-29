#pragma once

#include <QString>

#include <functional>
#include <memory>

namespace synapsys::voice::lk {

    /**
     * @class SoundCapture
     * @brief A stream's own sound, read from PipeWire: one program's, or every program's but this app's.
     *
     * One capture node of this app's; the programs' playback streams are
     * linked into it as they come and go, and PipeWire mixes them there. What
     * this app plays (the call's voices) is never linked, so a whole screen
     * shared with its sound never sends the call back into the call. Nothing
     * is changed on the system: the links go with the node.
     *
     * Frames arrive on PipeWire's own thread, as stereo floats at 48 kHz, left
     * and right interleaved.
     */
    class SoundCapture {
    public:
        /** @brief Whose sound: a program (its process, or any process of the same program), or 0 for all but this app. */
        struct Target {
            qint64 pid = 0;
            QString binary;  ///< The program's file name, as PipeWire lists it; empty to match by process alone.
        };

        /** @brief @p frames stereo frames, left and right interleaved. */
        using Sink = std::function<void(const float* stereo, std::size_t frames)>;

        /** @return Whether this build reads sound from PipeWire at all. */
        static bool available();

        /** @return The program file name of process @p pid, as PipeWire would list it; empty when unknown. */
        static QString binaryOf(qint64 pid);

        explicit SoundCapture(Sink sink);
        ~SoundCapture();

        /** @brief Starts reading @p target's sound; false with @p why when PipeWire cannot be reached. */
        bool start(const Target& target, QString* why = nullptr);
        void stop();

    private:
        struct State;
        Sink sink_;
        std::unique_ptr<State> d_;
    };

}
