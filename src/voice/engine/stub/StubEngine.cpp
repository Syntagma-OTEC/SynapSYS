#include "src/voice/engine/VoiceEngine.h"

namespace synapsys::voice {

namespace {
    /**
     * @brief The engine of a build without voice: every call fails at once, and there is nothing to hear.
     */
    class StubEngine final : public VoiceEngine {
    public:
        using VoiceEngine::VoiceEngine;

        void connectTo(const QString&, const QString&) override {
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
    };
}

bool VoiceEngine::available() {
    return false;
}

std::unique_ptr<VoiceEngine> VoiceEngine::create(QObject* parent) {
    return std::make_unique<StubEngine>(parent);
}

}
