#pragma once

#include <QString>

#include <functional>
#include <memory>

namespace synapsys::voice::lk {

    /**
     * @brief A stream's own sound, from PipeWire or Windows: one program's, or every program's but this app's.
     *
     * On Linux a capture node of this app's that PipeWire links the programs' playback into; on Windows a process
     * loopback of the program's process tree, or of every process but this app's. What this app plays (the call's
     * voices) is never taken, so a shared screen never sends the call back into it.
     *
     * Frames arrive on a capture thread, as stereo floats at 48 kHz, left and right interleaved.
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

        /** @return Whether this build and system read a program's sound at all. */
        static bool available();

        /** @return The program file name of process @p pid, as PipeWire would list it; empty when unknown. */
        static QString binaryOf(qint64 pid);

        /** @return The process of the shown window titled @p title, for a window Qt lists; 0 when unknown or off Windows. */
        static qint64 windowProcess(const QString& title);

        explicit SoundCapture(Sink sink);
        ~SoundCapture();

        /** @brief Starts reading @p target's sound; false with @p why when the system's sound cannot be reached. */
        bool start(const Target& target, QString* why = nullptr);
        void stop();

    private:
        struct State;
        Sink sink_;
        std::unique_ptr<State> d_;
    };

}
