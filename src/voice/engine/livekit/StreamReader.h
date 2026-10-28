#pragma once

#include <functional>
#include <memory>
#include <thread>

namespace synapsys::voice::lk {

    /**
     * @class StreamReader
     * @brief Reads a livekit::AudioStream or VideoStream on a thread of its own and hands each event on.
     *
     * Destroying it closes the stream, which wakes the blocking read, and joins
     * the thread. Used instead of Room::setOn{Audio,Video}FrameCallback: in SDK
     * 1.12.2 those only start a reader for subscriptions made after they were
     * set, and the client learns of a subscription only once the SDK made it.
     */
    template <class Stream, class Event>
    class StreamReader {
    public:
        StreamReader(std::shared_ptr<Stream> stream, std::function<void(const Event&)> onEvent)
            : stream_(std::move(stream)), onEvent_(std::move(onEvent)), thread_([this] { run(); }) {}

        ~StreamReader() {
            stream_->close();
            if (thread_.joinable()) thread_.join();
        }

        StreamReader(const StreamReader&) = delete;
        StreamReader& operator=(const StreamReader&) = delete;

    private:
        void run() {
            Event event;
            while (stream_->read(event)) onEvent_(event);
        }

        std::shared_ptr<Stream> stream_;
        std::function<void(const Event&)> onEvent_;
        std::thread thread_;  ///< Last: starts once the members it uses exist.
    };

}
