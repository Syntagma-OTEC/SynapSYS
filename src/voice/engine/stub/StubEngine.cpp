#include "src/voice/engine/VoiceEngine.h"

namespace synapsys::voice {

namespace {
    /**
     * @brief The engine of a build without voice: every call fails at once, and there is nothing to hear.
     */
    class StubEngine final : public VoiceEngine {
    public:
        using VoiceEngine::VoiceEngine;
        using VoiceEngine::connectTo;

        void connectTo(const QString&, const QString&, const CallReach&) override {
            QMetaObject::invokeMethod(this, [this] { emit failed(QStringLiteral("unsupported")); }, Qt::QueuedConnection);
        }
        void setKey(const QByteArray&, int) override {}
        void disconnectFrom() override {}
        State state() const override { return State::Idle; }
        void setOptions(const VoiceOptions&) override {}
        void setMayTalk(bool) override {}
        void setMicMuted(bool) override {}
        void setDeafened(bool) override {}
        void setPushToTalkHeld(bool) override {}
        void setRoute(const VoiceRoute&) override {}
        void setWithheld(bool) override {}
        void setBitrate(int) override {}
        void setPeerGain(quint64, double) override {}
        void setMicTest(bool) override {}
        void playTestSound() override {}
        QList<AudioDevice> inputDevices() const override { return {}; }
        QList<AudioDevice> outputDevices() const override { return {}; }
        void startScreen(const VideoSource&, const VideoQuality&) override { refuse(VideoKind::Screen); }
        void stopScreen() override {}
        void startCamera(const VideoSource&, const VideoQuality&) override { refuse(VideoKind::Camera); }
        void stopCamera() override {}
        void setWatched(const QList<VideoWant>&) override {}
        void setStreamSound(const QHash<quint64, double>&) override {}
        bool hasStreamSound(quint64) const override { return false; }
        QSet<quint64> peers() const override { return {}; }
        bool sends(quint64, VideoKind) const override { return false; }

    private:
        void refuse(VideoKind kind) {
            QMetaObject::invokeMethod(this, [this, kind] { emit videoStopped(kind, QStringLiteral("unsupported")); }, Qt::QueuedConnection);
        }
    };
}

bool VoiceEngine::available() {
    return false;
}

bool VoiceEngine::streamSoundAvailable() {
    return false;
}

QString VoiceEngine::hardwareVideoEncoder() {
    return {};
}

std::unique_ptr<VoiceEngine> VoiceEngine::create(QObject* parent) {
    return std::make_unique<StubEngine>(parent);
}

}
