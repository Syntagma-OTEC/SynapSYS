#include "LiveKitEngine.h"
#include "src/voice/engine/TrackPermissions.h"

#include "AudioPath.h"
#include "HardwareEncoder.h"
#include "StreamReader.h"
#include "VideoPublisher.h"

#include <livekit/livekit.h>

#include <QDebug>
#include <QRandomGenerator>
#include <QTimer>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <string>
#include <thread>
#include <variant>
#include <vector>

namespace synapsys::voice {

bool VoiceEngine::available() {
    return true;
}

bool VoiceEngine::streamSoundAvailable() {
    return lk::SoundCapture::available();
}

QString VoiceEngine::hardwareVideoEncoder() {
    return lk::hardwareEncoder();
}

std::unique_ptr<VoiceEngine> VoiceEngine::create(QObject* parent) {
    return std::make_unique<lk::LiveKitEngine>(parent);
}

}

namespace synapsys::voice::lk {

/**
 * @brief Takes the stream sound from PipeWire's thread and hands it to LiveKit from a thread of its own,
 *        in 10 ms frames: PipeWire's graph never waits on the call.
 */
class SoundFeed {
public:
    /** @brief The stream sound's bitrate: well above a voice's, for music and games. */
    static constexpr int kKbps = 128;

    SoundFeed() : source_(std::make_shared<livekit::AudioSource>(kRate, 2, 50)), thread_([this] { run(); }) {}

    ~SoundFeed() {
        {
            std::lock_guard lock(mutex_);
            stop_ = true;
        }
        wake_.notify_all();
        thread_.join();
    }

    std::shared_ptr<livekit::AudioSource> source() const { return source_; }

    /** @brief @p frames stereo frames at 48 kHz, left and right interleaved, from any thread; never waits long. At most a second queues. */
    void push(const float* stereo, std::size_t frames) {
        {
            std::lock_guard lock(mutex_);
            queue_.insert(queue_.end(), stereo, stereo + 2 * frames);
            while (queue_.size() > 2 * std::size_t(kRate)) queue_.pop_front();
        }
        wake_.notify_one();
    }

private:
    static constexpr int kRate = 48000;
    static constexpr std::size_t kFrame = kRate / 100;

    void run() {
        std::vector<std::int16_t> pcm(2 * kFrame);
        for (;;) {
            {
                std::unique_lock lock(mutex_);
                wake_.wait(lock, [this] { return stop_ || queue_.size() >= 2 * kFrame; });
                if (stop_) return;
                for (std::size_t i = 0; i < 2 * kFrame; ++i) {
                    const float v = std::clamp(queue_.front(), -1.0f, 1.0f);
                    pcm[i] = std::int16_t(v * 32767.0f);
                    queue_.pop_front();
                }
            }
            try {
                source_->captureFrame(livekit::AudioFrame(std::vector<std::int16_t>(pcm), kRate, 2, int(kFrame)));
            } catch (const std::exception&) {
            }
        }
    }

    std::shared_ptr<livekit::AudioSource> source_;
    std::mutex mutex_;
    std::condition_variable wake_;
    std::deque<float> queue_;
    bool stop_ = false;
    std::thread thread_;
};


namespace {
    /** @brief After a voice is allowed again: the wait before asking for it once more, and the longest wait for LiveKit's own subscription. */
    constexpr int kReaskDelayMs = 100;
    constexpr int kReaskFallbackMs = 1500;

    /** @brief The highest key index LiveKit's key ring holds. */
    constexpr int kMaxKeyIndex = 15;

    /** @brief What a call's key is long. */
    constexpr int kKeyBytes = 32;

    /**
     * @brief The largest remote picture taken in: the senders here never exceed 1920 x 1080, so anything beyond
     * 4K is hostile, and a frame costs 4 bytes a pixel to copy. After kOversizedFrames such frames the picture is let go.
     */
    constexpr int kMaxFrameSide = 4096;
    constexpr qint64 kMaxFramePixels = qint64(3840) * 2160;
    constexpr int kOversizedFrames = 5;

    /** @brief How often finish() looks again for the SDK's threads to be done. */
    constexpr int kFinishPollMs = 50;

    /** @brief How often the round trip is measured. */
    constexpr int kRoundTripEveryMs = 3000;

    /** @brief How often, and how many times, the stats are asked whether voice goes out at a constant bitrate. */
    constexpr int kBitrateCheckEveryMs = 250;
    constexpr int kBitrateChecks = 40;

    /**
     * @return The number behind a LiveKit identity (CallPeers.h): "u<id>", "u<id>.<device>" in a direct-message call
     *         (one identity per device, linked devices), or "r<tag>-<id>.<slot>" for a linked server's person (17g-4);
     *         0 for anything else. @p tags: the hosting server's tag when it is not this one, and this server's in a hub
     *         call hosted elsewhere (17g-6c).
     */
    quint64 userOf(const std::string& whole, const callpeers::IdentityTags& tags) {
        if (whole.size() > 128) return 0;
        return callpeers::numberOfIdentity(QString::fromStdString(whole), tags.host, tags.own);
    }

    QString reasonText(livekit::DisconnectReason reason) {
        using R = livekit::DisconnectReason;
        switch (reason) {
            case R::ClientInitiated:    return QStringLiteral("left");
            case R::DuplicateIdentity:  return QStringLiteral("elsewhere");
            case R::ParticipantRemoved: return QStringLiteral("removed");
            case R::ServerShutdown:
            case R::RoomDeleted:
            case R::RoomClosed:         return QStringLiteral("closed");
            default:                    return QStringLiteral("lost");
        }
    }

    std::vector<std::uint8_t> bytesOf(const QByteArray& a) {
        return std::vector<std::uint8_t>(a.begin(), a.end());
    }

    /** @brief Zeroes @p bytes in a way the compiler may not leave out. */
    void wipe(std::vector<std::uint8_t>& bytes) {
        volatile std::uint8_t* p = bytes.data();
        for (std::size_t i = 0; i < bytes.size(); ++i) p[i] = 0;
    }

    /** @brief The SDK is set up once for the process, while any engine lives, and taken down after the last. */
    std::mutex sdkMutex;
    int sdkUsers = 0;

    void holdSdk() {
        std::lock_guard<std::mutex> lock(sdkMutex);
        if (sdkUsers++ == 0) livekit::initialize(livekit::LogLevel::Warn);
    }

    void releaseSdk() {
        std::lock_guard<std::mutex> lock(sdkMutex);
        if (--sdkUsers == 0) livekit::shutdown();
    }
}

// --- SDK threads to the GUI thread --------------------------------------------

/**
 * @brief Copies what an SDK event carries and replays it on the GUI thread.
 *
 * Never touches the engine's state here. If the engine is gone by the time
 * the call is delivered, Qt drops it.
 */
class LiveKitEngine::Delegate final : public livekit::RoomDelegate {
public:
    Delegate(LiveKitEngine* engine, const callpeers::IdentityTags& tags) : e_(engine), hostTag_(tags) {}

    void onTrackPublished(livekit::Room&, const livekit::TrackPublishedEvent& ev) override {
        // SDK 1.12.2 reports the publication empty more often than not: who published is
        // enough, their publications are looked up instead (LiveKitEngine::lookUp()).
        if (!ev.participant) return;
        post([identity = ev.participant->identity()](LiveKitEngine* e) { e->lookUp(identity); });
    }

    void onTrackUnpublished(livekit::Room&, const livekit::TrackUnpublishedEvent& ev) override {
        if (!ev.publication) return;
        post([sid = QString::fromStdString(ev.publication->sid())](LiveKitEngine* e) { e->onUnpublished(sid); });
    }

    void onTrackSubscribed(livekit::Room&, const livekit::TrackSubscribedEvent& ev) override {
        if (!ev.publication || !ev.participant) return;
        post([sid = QString::fromStdString(ev.publication->sid()), user = userOf(ev.participant->identity(), hostTag_),
              track = ev.track](LiveKitEngine* e) { e->onSubscribed(sid, user, track); });
    }

    void onTrackUnsubscribed(livekit::Room&, const livekit::TrackUnsubscribedEvent& ev) override {
        if (!ev.publication) return;
        post([sid = QString::fromStdString(ev.publication->sid())](LiveKitEngine* e) { e->onUnsubscribed(sid); });
    }

    void onParticipantConnected(livekit::Room&, const livekit::ParticipantConnectedEvent& ev) override {
        if (!ev.participant) return;
        post([identity = QString::fromStdString(ev.participant->identity()), user = userOf(ev.participant->identity(), hostTag_)](
                 LiveKitEngine* e) { e->onPeer(identity, user, true); });
    }

    void onParticipantDisconnected(livekit::Room&, const livekit::ParticipantDisconnectedEvent& ev) override {
        if (!ev.participant) return;
        post([identity = QString::fromStdString(ev.participant->identity()), user = userOf(ev.participant->identity(), hostTag_)](
                 LiveKitEngine* e) { e->onPeer(identity, user, false); });
    }

    void onActiveSpeakersChanged(livekit::Room&, const livekit::ActiveSpeakersChangedEvent& ev) override {
        QStringList ids;
        for (const livekit::Participant* p : ev.speakers)
            if (p) ids.append(QString::fromStdString(p->identity()));
        post([ids](LiveKitEngine* e) { e->onSpeakers(ids); });
    }

    void onReconnecting(livekit::Room&, const livekit::ReconnectingEvent&) override {
        post([](LiveKitEngine* e) { if (e->state_ == State::Connected) e->setState(State::Reconnecting); });
    }

    void onReconnected(livekit::Room&, const livekit::ReconnectedEvent&) override {
        post([](LiveKitEngine* e) {
            if (e->state_ == State::Reconnecting) e->setState(State::Connected);

            // Said again in full: a rejoin may have left LiveKit with none of them.
            e->lastPermissions_.reset();
            e->applyPermissions();
        });
    }

    void onDisconnected(livekit::Room&, const livekit::DisconnectedEvent& ev) override {
        post([reason = reasonText(ev.reason)](LiveKitEngine* e) { e->onDisconnected(reason); });
    }

    void onE2eeStateChanged(livekit::Room&, const livekit::E2eeStateChangedEvent& ev) override {
        if (ev.state != livekit::EncryptionState::DecryptionFailed && ev.state != livekit::EncryptionState::MissingKey) return;
        const quint64 user = ev.participant ? userOf(ev.participant->identity(), hostTag_) : 0;
        if (user != 0) post([user](LiveKitEngine* e) { emit e->decryptionFailed(user); });
    }

private:
    template <typename F>
    void post(F f) {
        LiveKitEngine* e = e_;
        QMetaObject::invokeMethod(e, [e, f = std::move(f)]() mutable { f(e); }, Qt::QueuedConnection);
    }

    LiveKitEngine* e_;
    const callpeers::IdentityTags hostTag_;  ///< Its own copy: read on the SDK's threads.
};

// --- The engine ---------------------------------------------------------------

LiveKitEngine::LiveKitEngine(QObject* parent) : VoiceEngine(parent) {
    holdSdk();
    audio_ = new AudioPath(this);

    sdk_.setMaxThreadCount(1);  // SDK calls stay in order.
    sdk_.setExpiryTimeout(-1);

    // The graphics card is asked once, here, so neither publishing nor the settings wait on its driver.
    sdk_.start([] { hardwareEncoder(); });

    connect(audio_, &AudioPath::level, this, &VoiceEngine::inputLevel);
    connect(audio_, &AudioPath::speaking, this, &VoiceEngine::localSpeaking);

    roundTripTimer_ = new QTimer(this);
    roundTripTimer_->setInterval(kRoundTripEveryMs);
    connect(roundTripTimer_, &QTimer::timeout, this, &LiveKitEngine::pollRoundTrip);

    bitrateTimer_ = new QTimer(this);
    bitrateTimer_->setInterval(kBitrateCheckEveryMs);
    connect(bitrateTimer_, &QTimer::timeout, this, &LiveKitEngine::checkConstantBitrate);
}

LiveKitEngine::~LiveKitEngine() {
    // PipeWire's thread writes into the feed: it stops first.
    sound_.capture.reset();
    sound_.feed.reset();
    sound_.track.reset();

    // The publishers write into the base class's frames, gone before Qt would delete them.
    for (OwnVideo& v : video_) {
        delete v.publisher;
        v.publisher = nullptr;
        v.track.reset();
    }
    readers_.clear();

    roundTripTimer_->stop();
    bitrateTimer_->stop();
    sdk_.waitForDone();
    audio_->clearRemote();
    if (room_) {
        try {
            room_->disconnect();
        } catch (const std::exception&) {
        }
    }
    room_.reset();
    micTrack_.reset();
    audio_->shutdown();
    delete audio_;
    audio_ = nullptr;
    releaseSdk();
}

void LiveKitEngine::setState(State state) {
    if (state == state_) return;
    state_ = state;
    emit stateChanged(state);
}

void LiveKitEngine::connectTo(const QString& url, const QString& token, const CallReach& reach) {
    if (room_) return;
    setState(State::Connecting);

    hostTag_ = callpeers::IdentityTags{ reach.hostTag, reach.ownTag };
    delegate_ = std::make_unique<Delegate>(this, hostTag_);
    room_ = std::make_unique<livekit::Room>();
    lastPermissions_.reset();  // A new room starts with none of them.
    room_->setDelegate(delegate_.get());

    livekit::RoomOptions options;
    options.auto_subscribe = false;
    options.dynacast = false;
    options.adaptive_stream = false;
    options.join_retries = 2;
    options.connect_timeout = std::chrono::milliseconds(10'000);

    // Across servers (17g-4): two peer connections, so the SDK asks /rtc, whose device details the tunnel can drop
    // (/rtc/v1 packs them into its join request). Hosted by the peer's server, media only through this server's relay,
    // and only through it: LiveKit's own ICE servers are taken only when this list is empty.
    if (reach.remote) options.single_peer_connection = false;
    if (!reach.relay.isEmpty()) {
        livekit::RtcConfig rtc;
        rtc.ice_transport_type = 0;          // RELAY
        rtc.continual_gathering_policy = 1;  // GATHER_CONTINUALLY
        for (const RelayServer& r : reach.relay)
            rtc.ice_servers.push_back({ r.url.toStdString(), r.username.toStdString(), r.credential.toStdString() });
        options.rtc_config = rtc;
    }

    // Encrypted from the first frame, under a key nobody else has until the
    // server's arrives: the microphone waits for it anyway (setKey()).
    livekit::E2EEOptions e2ee;
    std::vector<std::uint8_t> placeholder(kKeyBytes);
    QRandomGenerator::system()->generate(placeholder.begin(), placeholder.end());
    e2ee.key_provider_options.shared_key = placeholder;
    // Never give up on a key (the SDK's default, -1): a peer whose frames failed for a while (a key that came late after
    // a rotation) is heard again once the key is there; with a tolerance it stayed silent even under the right key.
    e2ee.key_provider_options.failure_tolerance = -1;
    // No ratchet on a failed frame: keys only change by setKey() (the server rotates them, nobody here ratchets), and a
    // ratchet tried on failures put derived key material over the key set later, so a peer stayed silent under the right key.
    e2ee.key_provider_options.ratchet_window_size = 0;
    e2ee.encryption_type = livekit::EncryptionType::GCM;
    options.encryption = e2ee;

    livekit::Room* room = room_.get();
    sdk_.start([this, room, url = url.toStdString(), token = token.toStdString(), options, hostTag = hostTag_] {
        bool ok = false;
        QString error;
        QList<QPair<QString, Remote>> present;
        QHash<QString, quint64> people;
        try {
            ok = room->connect(url, token, options);
        } catch (const std::exception& e) {
            qWarning() << "Voice: connect failed:" << e.what();
        }

        // What was published before this device came: it gets no events of its own.
        if (ok) {
            for (const auto& weak : room->remoteParticipants()) {
                const auto p = weak.lock();
                if (!p) continue;
                if (const quint64 user = userOf(p->identity(), hostTag)) people.insert(QString::fromStdString(p->identity()), user);
                for (const auto& [sid, pub] : p->trackPublications()) {
                    if (!pub) continue;
                    Remote r;
                    r.userId = userOf(p->identity(), hostTag);
                    r.audio = pub->kind() == livekit::TrackKind::KIND_AUDIO;
                    r.source = int(pub->source());
                    r.publication = pub;
                    present.append({ QString::fromStdString(sid), r });
                }
            }
        } else {
            error = QStringLiteral("connect");
        }

        QMetaObject::invokeMethod(this, [this, ok, error, present, people] { onConnected(ok, error, present, people); },
                                  Qt::QueuedConnection);
    });
}

void LiveKitEngine::onConnected(bool ok, const QString& error, const QList<QPair<QString, Remote>>& present,
                                const QHash<QString, quint64>& people) {
    if (!ok) {
        finish(error, true);
        return;
    }

    identities_ = people;
    peers_.clear();
    for (const quint64 user : people) peers_.insert(user);
    if (!peers_.isEmpty()) emit peersChanged();

    for (const auto& [sid, remote] : present) remotes_.insert(sid, remote);
    for (auto it = remotes_.cbegin(); it != remotes_.cend(); ++it) applySubscription(it.key());

    setState(State::Connected);
    roundTripTimer_->start();
    applySending();
    emit connected();
}

void LiveKitEngine::setKey(const QByteArray& key, int index) {
    if (!room_ || key.size() != kKeyBytes || index < 0 || index > kMaxKeyIndex) return;

    // SDK 1.12.2 cannot move a cryptor to another key index (E2EEManager::frameCryptors() sends
    // an empty request), so every track encrypts with index 0: each key replaces the one there.
    // A change of key may cost the others a moment of sound until theirs arrives too.
    livekit::Room* room = room_.get();
    sdk_.start([room, bytes = bytesOf(key)]() mutable {
        try {
            const auto manager = room->e2eeManager().lock();
            const auto provider = manager ? manager->keyProvider().lock() : nullptr;
            if (provider) provider->setSharedKey(bytes, 0);
        } catch (const std::exception& e) {
            qWarning() << "Voice: setting the call's key failed:" << e.what();
        }

        // This copy of the key goes no further than the SDK's own.
        wipe(bytes);
    });

    if (!keyed_) {
        keyed_ = true;
        publishMic();
        publishVideo(VideoKind::Screen);
        publishVideo(VideoKind::Camera);
        publishSound();
    }
}

void LiveKitEngine::publishMic() {
    if (!room_ || !keyed_ || !mayTalk_ || micTrack_ || bitrateRefused_ || state_ == State::Idle
        || state_ == State::Connecting)
        return;

    micTrack_ = audio_->createMicTrack();
    applyPermissions();

    // Silence until the stats show the constant bitrate was agreed: silence says nothing either way.
    constantBitrate_ = false;
    bitrateChecks_ = 0;
    applyWithheld();
    bitrateTimer_->start();

    livekit::Room* room = room_.get();
    sdk_.start([this, room, mic = micTrack_, kbps = bitrateKbps_] {
        QString sid;
        try {
            livekit::TrackPublishOptions publish;
            publish.source = livekit::TrackSource::SOURCE_MICROPHONE;
            publish.dtx = false;  // A steady packet rate whether anyone talks or not.
            publish.red = true;
            publish.audio_encoding = livekit::AudioEncodingOptions{ std::uint64_t(kbps) * 1000 };
            if (const auto lp = room->localParticipant().lock()) {
                lp->publishTrack(mic, publish);
                sid = QString::fromStdString(mic->sid());
            }
        } catch (const std::exception& e) {
            qWarning() << "Voice: the microphone could not be published:" << e.what();
        }

        // Named in the permissions from now on, for those who hear it without seeing the pictures.
        QMetaObject::invokeMethod(this, [this, mic, sid] {
            if (micTrack_ != mic || sid.isEmpty()) return;
            micSid_ = sid;
            applyPermissions();
        }, Qt::QueuedConnection);
    });
    applySending();
}

void LiveKitEngine::unpublishMic() {
    if (!micTrack_) return;

    livekit::Room* room = room_.get();
    sdk_.start([room] {
        try {
            const auto lp = room->localParticipant().lock();
            if (!lp) return;
            for (const auto& [sid, pub] : lp->trackPublications())
                if (pub && pub->source() == livekit::TrackSource::SOURCE_MICROPHONE) lp->unpublishTrack(sid);
        } catch (const std::exception& e) {
            qWarning() << "Voice: the microphone could not be taken back:" << e.what();
        }
    });
    audio_->dropMicTrack();
    micTrack_.reset();
    micSid_.clear();
    micLive_ = false;
    bitrateTimer_->stop();
    constantBitrate_ = false;
}

void LiveKitEngine::applySending() {
    const bool live = state_ != State::Idle && state_ != State::Connecting && keyed_ && mayTalk_ && micTrack_
                      && !micMuted_ && !deafened_;
    audio_->setSending(live);
    audio_->setPlaying(room_ && state_ != State::Connecting && !deafened_);

    if (!micTrack_ || live == micLive_) return;
    micLive_ = live;
    sdk_.start([mic = micTrack_, live] {
        try {
            live ? mic->unmute() : mic->mute();
        } catch (const std::exception&) {
        }
    });
}

void LiveKitEngine::applyPermissions() {
    if (!room_) return;

    // The voice by the talk route, the pictures and their sound by their own audience (trackPermissions()).
    const bool pictures = video_[0].track || video_[1].track || sound_.track;
    QStringList pictureSids;
    for (const QString& sid : { video_[0].sid, video_[1].sid, sound_.sid })
        if (!sid.isEmpty()) pictureSids.append(sid);

    // What LiveKit already has is not sent again: a move in the call changes the room, often not this.
    const QVector<TrackPermission> wanted = trackPermissions(route_.audience, route_.screenAudience, pictures, micSid_, pictureSids);
    if (lastPermissions_ && *lastPermissions_ == wanted) return;
    lastPermissions_ = wanted;

    std::vector<livekit::ParticipantTrackPermission> allowed;
    for (const TrackPermission& t : wanted) {
        // By each identity of theirs in the room (a DM call's carry a device or slot), else by the channel form u<id>.
        QStringList names = identities_.keys(t.userId);
        if (names.isEmpty()) names.append(QStringLiteral("u") + QString::number(t.userId));
        for (const QString& name : names) {
            livekit::ParticipantTrackPermission p;
            p.participant_identity = name.toStdString();
            p.allow_all = t.all;
            for (const QString& sid : t.sids) p.allowed_track_sids.push_back(sid.toStdString());
            allowed.push_back(p);
        }
    }

    livekit::Room* room = room_.get();
    sdk_.start([room, allowed] {
        try {
            if (const auto lp = room->localParticipant().lock()) lp->setTrackSubscriptionPermissions(false, allowed);
        } catch (const std::exception& e) {
            qWarning() << "Voice: setting who may hear failed:" << e.what();
        }
    });
}

void LiveKitEngine::applySubscription(const QString& sid) {
    auto it = remotes_.find(sid);
    if (it == remotes_.end() || !it->publication) return;

    const bool member = it->userId != 0 && route_.members.contains(it->userId);
    if (!it->audio) {
        // A picture: only as wanted, at the size wanted; LiveKit sends the layer closest to it.
        const VideoWant* wanted = member ? wantFor(*it) : nullptr;
        const bool want = wanted != nullptr && !it->oversized;
        const livekit::VideoQuality quality = !wanted ? livekit::VideoQuality::LOW
            : wanted->size == VideoSize::Full ? livekit::VideoQuality::HIGH
            : wanted->size == VideoSize::Medium ? livekit::VideoQuality::MEDIUM : livekit::VideoQuality::LOW;
        const bool changed = want != it->subscribed;
        it->subscribed = want;
        if (!want) {
            readers_.remove(sid);
            it->quality = -1;
            frames().drop(it->userId, it->source == int(livekit::TrackSource::SOURCE_CAMERA) ? VideoKind::Camera : VideoKind::Screen);
        }
        if (changed) {
            sdk_.start([pub = it->publication, want] {
                try {
                    pub->setSubscribed(want);
                } catch (const std::exception&) {
                }
            });
        }
        if (want && it->quality != int(quality)) {
            it->quality = int(quality);
            if (it->track) askQuality(sid);
        }
        return;
    }

    // A voice, or a stream's sound while it is wanted (setStreamSound()).
    const bool streamSound = it->source == int(livekit::TrackSource::SOURCE_SCREENSHARE_AUDIO);
    const bool want = member && !deafened_
                      && (it->source == int(livekit::TrackSource::SOURCE_MICROPHONE) || (streamSound && streamGains_.contains(it->userId)));
    if (want == it->subscribed) return;
    it->subscribed = want;
    if (!want) audio_->remoteUnsubscribed(sid);

    sdk_.start([pub = it->publication, want] {
        try {
            pub->setSubscribed(want);
        } catch (const std::exception&) {
        }
    });
}

const synapsys::voice::VideoWant* LiveKitEngine::wantFor(const Remote& r) const {
    const VideoKind kind = r.source == int(livekit::TrackSource::SOURCE_CAMERA) ? VideoKind::Camera
                         : r.source == int(livekit::TrackSource::SOURCE_SCREENSHARE) ? VideoKind::Screen
                         : VideoKind(255);
    for (const VideoWant& w : wants_)
        if (w.userId == r.userId && w.kind == kind) return &w;
    return nullptr;
}

void LiveKitEngine::askQuality(const QString& sid) {
    const auto it = remotes_.constFind(sid);
    if (it == remotes_.cend() || it->audio || it->quality < 0 || !it->publication) return;

    sdk_.start([pub = it->publication, quality = livekit::VideoQuality(it->quality)] {
        try {
            pub->setVideoQuality(quality);
        } catch (const std::exception&) {
        }
    });
}

void LiveKitEngine::setWatched(const QList<VideoWant>& wants) {
    if (wants == wants_) return;
    wants_ = wants;
    for (auto it = remotes_.cbegin(); it != remotes_.cend(); ++it)
        if (!it->audio) applySubscription(it.key());
}

void LiveKitEngine::startReader(const QString& sid, quint64 userId, VideoKind kind, const std::shared_ptr<livekit::Track>& track) {
    // The newest frames only; each becomes a picture on the reader's own thread.
    livekit::VideoStream::Options options;
    options.capacity = 2;
    options.format = livekit::VideoBufferType::RGBA;
    VideoFrames* store = &frames();
    auto oversized = std::make_shared<std::atomic<int>>(0);
    readers_.insert(sid, std::make_shared<VideoReader>(livekit::VideoStream::fromTrack(track, options),
        [this, store, userId, kind, sid, oversized](const livekit::VideoFrameEvent& ev) {
            const livekit::VideoFrame& f = ev.frame;
            if (f.width() <= 0 || f.height() <= 0) return;

            // Never copied: a hostile sender could make every frame hundreds of megabytes.
            if (f.width() > kMaxFrameSide || f.height() > kMaxFrameSide || qint64(f.width()) * f.height() > kMaxFramePixels) {
                if (oversized->fetch_add(1) + 1 == kOversizedFrames)
                    QMetaObject::invokeMethod(this, [this, sid] { onOversized(sid); }, Qt::QueuedConnection);
                return;
            }
            const auto planes = f.planeInfos();
            const int stride = planes.empty() ? f.width() * 4 : int(planes.front().stride);
            if (stride < f.width() * 4) return;
            store->offer(userId, kind, QImage(f.data(), f.width(), f.height(), stride, QImage::Format_RGBA8888).copy());
        }));
}

void LiveKitEngine::onOversized(const QString& sid) {
    const auto it = remotes_.find(sid);
    if (!room_ || it == remotes_.end() || it->oversized) return;

    // Let go of the picture for the rest of the call: it is not asked for again.
    qWarning() << "Voice: a picture beyond the size limit was dropped and is no longer received";
    it->oversized = true;
    applySubscription(sid);
    emit videosChanged();
}

void LiveKitEngine::lookUp(const std::string& identity) {
    if (!room_ || userOf(identity, hostTag_) == 0) return;

    livekit::Room* room = room_.get();
    sdk_.start([this, room, identity, hostTag = hostTag_] {
        QList<QPair<QString, Remote>> found;
        try {
            if (const auto p = room->remoteParticipant(identity).lock()) {
                for (const auto& [sid, pub] : p->trackPublications()) {
                    if (!pub) continue;
                    Remote r;
                    r.userId = userOf(identity, hostTag);
                    r.audio = pub->kind() == livekit::TrackKind::KIND_AUDIO;
                    r.source = int(pub->source());
                    r.publication = pub;
                    found.append({ QString::fromStdString(sid), r });
                }
            }
        } catch (const std::exception&) {
        }
        QMetaObject::invokeMethod(this, [this, found] {
            for (const auto& [sid, remote] : found)
                if (!remotes_.contains(sid)) onPublished(sid, remote);
        }, Qt::QueuedConnection);
    });
}

void LiveKitEngine::onPublished(const QString& sid, const Remote& remote) {
    if (!room_) return;
    Remote& r = remotes_[sid];
    const bool subscribed = r.subscribed;
    const bool oversized = r.oversized;
    r = remote;
    r.subscribed = subscribed;
    r.oversized = oversized;
    applySubscription(sid);
    if (!remote.audio || remote.source == int(livekit::TrackSource::SOURCE_SCREENSHARE_AUDIO)) emit videosChanged();
}

void LiveKitEngine::onPeer(const QString& identity, quint64 userId, bool here) {
    if (!room_ || userId == 0 || here == identities_.contains(identity)) return;
    if (here) identities_.insert(identity, userId);
    else identities_.remove(identity);

    // The permissions name identities, so one that came or went is told again.
    lastPermissions_.reset();
    applyPermissions();

    const bool present = std::find(identities_.cbegin(), identities_.cend(), userId) != identities_.cend();
    if (present == peers_.contains(userId)) return;
    if (present) peers_.insert(userId);
    else peers_.remove(userId);
    emit peersChanged();
}

void LiveKitEngine::onUnpublished(const QString& sid) {
    const auto it = remotes_.constFind(sid);
    if (it != remotes_.cend() && !it->audio) {
        frames().drop(it->userId, it->source == int(livekit::TrackSource::SOURCE_CAMERA) ? VideoKind::Camera : VideoKind::Screen);
        emit videosChanged();
    }
    const bool streamSound = it != remotes_.cend() && it->source == int(livekit::TrackSource::SOURCE_SCREENSHARE_AUDIO);
    remotes_.remove(sid);
    audio_->remoteUnsubscribed(sid);
    readers_.remove(sid);
    if (streamSound) emit videosChanged();
}

void LiveKitEngine::onSubscribed(const QString& sid, quint64 userId, const std::shared_ptr<livekit::Track>& track) {
    const auto it = remotes_.find(sid);
    if (!room_ || it == remotes_.end() || !it->subscribed || userId == 0 || userId != it->userId) return;
    it->track = track;
    if (it->audio) audio_->remoteSubscribed(userId, sid, track, it->source == int(livekit::TrackSource::SOURCE_SCREENSHARE_AUDIO));
    else if (track) {
        startReader(sid, userId, it->source == int(livekit::TrackSource::SOURCE_CAMERA) ? VideoKind::Camera : VideoKind::Screen, track);
        askQuality(sid);
    }
    if (it->reask) askAgain(sid, kReaskDelayMs);
}

void LiveKitEngine::onUnsubscribed(const QString& sid) {
    if (auto it = remotes_.find(sid); it != remotes_.end()) it->track.reset();
    audio_->remoteUnsubscribed(sid);
    readers_.remove(sid);
}

void LiveKitEngine::onSpeakers(const QStringList& identities) {
    QSet<quint64> talking;
    for (const QString& identity : identities) {
        const quint64 id = userOf(identity.toStdString(), hostTag_);
        if (id != 0 && route_.sources.contains(id)) talking.insert(id);
    }
    emit speakersChanged(talking);
}

void LiveKitEngine::disconnectFrom() {
    if (!room_ || leaving_) return;
    leaving_ = true;
    roundTripTimer_->stop();

    livekit::Room* room = room_.get();
    sdk_.start([this, room] {
        try {
            room->disconnect();
        } catch (const std::exception&) {
        }
        QMetaObject::invokeMethod(this, [this] { finish(QStringLiteral("left"), false); }, Qt::QueuedConnection);
    });
}

void LiveKitEngine::onDisconnected(const QString& reason) {
    if (!room_ || leaving_) return;
    leaving_ = true;
    finish(reason, false);
}

void LiveKitEngine::finish(const QString& reason, bool failedToJoin) {
    // A connect, a publish or a subscription still on the SDK's threads may be waiting for a reply that can only come
    // through the pinned tunnel, which this thread serves: waiting for it here would stall both until the SDK gave up.
    // So the wait is a look every so often, and this thread goes on with the event loop in between.
    if (!sdk_.waitForDone(0)) {
        QTimer::singleShot(kFinishPollMs, this, [this, reason, failedToJoin] { finish(reason, failedToJoin); });
        return;
    }

    for (VideoKind kind : { VideoKind::Screen, VideoKind::Camera }) {
        OwnVideo& v = video_[int(kind)];
        if (v.publisher && v.publisher->active()) {
            v.publisher->stop();
            emit videoStopped(kind, QString());
        }
        v.track.reset();
        v.sid.clear();
        v.publishing = false;
    }
    sound_.capture.reset();
    sound_.feed.reset();
    sound_.track.reset();
    sound_.sid.clear();
    sound_.publishing = false;
    readers_.clear();
    sdk_.waitForDone();
    roundTripTimer_->stop();
    bitrateTimer_->stop();
    frames().clear();
    audio_->clearRemote();
    audio_->setSending(false);
    audio_->setPlaying(false);
    if (micTrack_) audio_->dropMicTrack();
    micTrack_.reset();
    micSid_.clear();
    room_.reset();
    delegate_.reset();
    remotes_.clear();
    const bool hadPeers = !peers_.isEmpty();
    peers_.clear();
    identities_.clear();
    if (hadPeers) emit peersChanged();
    keyed_ = false;
    micLive_ = false;
    leaving_ = false;
    constantBitrate_ = false;
    bitrateRefused_ = false;
    setState(State::Idle);

    if (failedToJoin) emit failed(reason);
    else emit disconnected(reason);
}

void LiveKitEngine::setOptions(const VoiceOptions& options) {
    audio_->setOptions(options);
    hardwareVideo_ = options.hardwareVideo;
}

void LiveKitEngine::setMayTalk(bool mayTalk) {
    mayTalk_ = mayTalk;
    publishMic();
    applySending();
}

void LiveKitEngine::setMicMuted(bool muted) {
    micMuted_ = muted;
    applySending();
}

void LiveKitEngine::setDeafened(bool deafened) {
    deafened_ = deafened;
    for (auto it = remotes_.cbegin(); it != remotes_.cend(); ++it) applySubscription(it.key());
    applySending();
}

void LiveKitEngine::setPushToTalkHeld(bool held) {
    audio_->setPushHeld(held);
}

void LiveKitEngine::setWithheld(bool withheld) {
    callerWithheld_ = withheld;
    applyWithheld();
}

void LiveKitEngine::applyWithheld() {
    audio_->setWithheld(callerWithheld_ || !constantBitrate_);
}

void LiveKitEngine::setRoute(const VoiceRoute& route) {
    if (route == route_) return;
    const bool audienceChanged = route.audience != route_.audience || route.screenAudience != route_.screenAudience;
    const QSet<quint64> regained = route.sources - route_.sources;
    route_ = route;

    audio_->setRoute(route_.sources, route_.priority);
    for (auto it = remotes_.cbegin(); it != remotes_.cend(); ++it) applySubscription(it.key());
    if ((micTrack_ || video_[0].track || video_[1].track || sound_.track) && audienceChanged) applyPermissions();

    // Someone whose voice was kept from this device and is allowed again:
    // LiveKit subscribes again by itself, but with the 1.12 SDK that new
    // subscription carries no sound until it is asked for once more. So it is
    // asked for right after that subscription comes (onSubscribed()), or
    // after a moment if none does.
    for (auto it = remotes_.begin(); it != remotes_.end(); ++it) {
        if (!it->subscribed || !it->audio || !regained.contains(it->userId)) continue;
        it->reask = true;
        const QString sid = it.key();
        QTimer::singleShot(kReaskFallbackMs, this, [this, sid] {
            const auto r = remotes_.find(sid);
            if (r != remotes_.end() && r->reask) askAgain(sid, 0);
        });
    }
}

void LiveKitEngine::askAgain(const QString& sid, int delayMs) {
    const auto it = remotes_.find(sid);
    if (it == remotes_.end() || !it->publication || !it->subscribed) return;
    it->reask = false;

    sdk_.start([pub = it->publication, delayMs] {
        if (delayMs > 0) std::this_thread::sleep_for(std::chrono::milliseconds(delayMs));
        try {
            pub->setSubscribed(true);
        } catch (const std::exception&) {
        }
    });
}

void LiveKitEngine::setBitrate(int kbps) {
    if (kbps == bitrateKbps_ || kbps < 8 || kbps > 512) return;
    bitrateKbps_ = kbps;

    // The bitrate goes with the publication: the microphone goes out again with the new one.
    if (micTrack_) {
        unpublishMic();
        publishMic();
    }
}

void LiveKitEngine::setPeerGain(quint64 userId, double gain) {
    audio_->setGain(userId, gain);
}

void LiveKitEngine::setMicTest(bool on) {
    audio_->setMicTest(on);
}

void LiveKitEngine::playTestSound() {
    audio_->playTestSound();
}

QList<AudioDevice> LiveKitEngine::inputDevices() const {
    return audio_->inputDevices();
}

QList<AudioDevice> LiveKitEngine::outputDevices() const {
    return audio_->outputDevices();
}

void LiveKitEngine::pollRoundTrip() {
    // Any track carries the connection's round trip: one's own microphone, else a voice heard.
    std::shared_ptr<livekit::Track> track = micTrack_;
    for (auto it = remotes_.cbegin(); !track && it != remotes_.cend(); ++it) track = it->track;
    if (!track || sdk_.activeThreadCount() > 0) return;

    sdk_.start([this, track] {
        double seconds = -1;
        try {
            for (const livekit::RtcStats& s : track->getStats().get()) {
                if (const auto* p = std::get_if<livekit::RtcCandidatePairStats>(&s.stats)) {
                    const bool active = p->candidate_pair.nominated
                                        && p->candidate_pair.state == livekit::IceCandidatePairState::Succeeded;
                    // On the same machine a round trip measures 0: still an answer.
                    if (active && p->candidate_pair.current_round_trip_time >= 0) seconds = p->candidate_pair.current_round_trip_time;
                }
            }
        } catch (const std::exception&) {
        }
        if (seconds >= 0)
            QMetaObject::invokeMethod(this, [this, ms = int(seconds * 1000.0 + 0.5)] { emit roundTrip(ms); }, Qt::QueuedConnection);
    });
}

void LiveKitEngine::checkConstantBitrate() {
    if (!micTrack_ || constantBitrate_) {
        bitrateTimer_->stop();
        return;
    }
    if (sdk_.activeThreadCount() > 0) return;

    // Voice goes out with constant-size packets only when the build asks for it (cmake/LiveKitSdk.cmake):
    // the codec the stats show for this track says whether it was agreed.
    sdk_.start([this, track = micTrack_] {
        bool constant = false;
        try {
            for (const livekit::RtcStats& s : track->getStats().get()) {
                const auto* c = std::get_if<livekit::RtcCodecStats>(&s.stats);
                if (!c || QString::fromStdString(c->codec.mime_type).compare(QLatin1String("audio/opus"), Qt::CaseInsensitive) != 0)
                    continue;
                const QStringList params = QString::fromStdString(c->codec.sdp_fmtp_line).split(QLatin1Char(';'));
                for (const QString& param : params)
                    if (param.trimmed() == QLatin1String("cbr=1")) constant = true;
            }
        } catch (const std::exception&) {
        }
        QMetaObject::invokeMethod(this, [this, track, constant] {
            if (track != micTrack_ || constantBitrate_) return;

            if (constant) {
                constantBitrate_ = true;
                bitrateTimer_->stop();
                applyWithheld();
                return;
            }

            if (++bitrateChecks_ < kBitrateChecks) return;
            qWarning() << "Voice: the microphone goes out at a variable bitrate; it is taken back";
            bitrateRefused_ = true;
            unpublishMic();
            applySending();
            emit constantBitrateMissing();
        }, Qt::QueuedConnection);
    });
}


synapsys::voice::lk::VideoPublisher* LiveKitEngine::publisher(VideoKind kind) {
    OwnVideo& v = video_[int(kind)];
    if (v.publisher) return v.publisher;

    v.publisher = new VideoPublisher(kind, &frames(), this);
    connect(v.publisher, &VideoPublisher::trackReady, this, [this, kind](std::shared_ptr<livekit::LocalVideoTrack> track) {
        video_[int(kind)].track = std::move(track);
        publishVideo(kind);
    });
    connect(v.publisher, &VideoPublisher::failed, this, [this, kind](const QString& reason) { stopVideo(kind, reason); });
    return v.publisher;
}

void LiveKitEngine::startScreen(const VideoSource& source, const VideoQuality& quality) {
    startVideo(VideoKind::Screen, source, quality);
    if (room_ && state_ != State::Idle) startSound(source);
}

void LiveKitEngine::stopScreen() {
    stopVideo(VideoKind::Screen, QString());
}

void LiveKitEngine::startCamera(const VideoSource& source, const VideoQuality& quality) {
    startVideo(VideoKind::Camera, source, quality);
}

void LiveKitEngine::stopCamera() {
    stopVideo(VideoKind::Camera, QString());
}

void LiveKitEngine::startVideo(VideoKind kind, const VideoSource& source, const VideoQuality& quality) {
    if (!room_ || state_ == State::Idle) {
        emit videoStopped(kind, QStringLiteral("not connected"));
        return;
    }

    // Already out at the same quality: only what is shown changes, on the same track.
    OwnVideo& v = video_[int(kind)];
    const bool sameQuality = v.publisher && v.publisher->quality().box == quality.box && v.publisher->quality().fps == quality.fps
                             && v.publisher->quality().maxKbps == quality.maxKbps;
    if (v.publisher && v.publisher->active() && !v.sid.isEmpty() && sameQuality) {
        v.publisher->switchTo(source);
        return;
    }

    // Otherwise what was shown goes first; the new capture brings its own track.
    unpublishVideo(kind);
    v.track.reset();
    publisher(kind)->start(source, quality);
}

void LiveKitEngine::stopVideo(VideoKind kind, const QString& reason) {
    if (kind == VideoKind::Screen) stopSound();
    OwnVideo& v = video_[int(kind)];
    const bool was = v.publisher && (v.publisher->active() || v.track);
    unpublishVideo(kind);
    if (v.publisher) v.publisher->stop();
    v.track.reset();
    applyPermissions();
    if (was) emit videoStopped(kind, reason);
}

void LiveKitEngine::publishVideo(VideoKind kind) {
    OwnVideo& v = video_[int(kind)];
    if (!room_ || !keyed_ || !v.track || v.publishing || !v.sid.isEmpty() || !v.publisher
        || state_ == State::Idle || state_ == State::Connecting)
        return;

    // Several sizes, the full one on top: viewers of small tiles get a small one, text stays sharp in a big one.
    // A screen keeps its resolution when the connection tightens, a camera its smoothness.
    const VideoQuality q = v.publisher->quality();
    livekit::TrackPublishOptions options;
    options.source = kind == VideoKind::Camera ? livekit::TrackSource::SOURCE_CAMERA : livekit::TrackSource::SOURCE_SCREENSHARE;
    // H.264 through the graphics card when it has an encoder (and it may be used); VP8 in software otherwise,
    // which does better than software H.264. Every app decodes both.
    if (hardwareVideo_ && !hardwareEncoder().isEmpty()) {
        options.video_codec = livekit::VideoCodec::H264;
        options.video_encoder = livekit::VideoEncoderBackend::Hardware;
    } else {
        options.video_codec = livekit::VideoCodec::VP8;
    }
    options.video_encoding = livekit::VideoEncodingOptions{ std::uint64_t(q.maxKbps) * 1000, double(q.fps) };
    options.simulcast = true;
    options.degradation_preference = kind == VideoKind::Camera ? livekit::DegradationPreference::Balanced
                                   : q.fps >= 60 ? livekit::DegradationPreference::MaintainFramerate
                                                 : livekit::DegradationPreference::MaintainResolution;

    // Who may take it is set before it goes out: a voice channel's room, not everyone who hears this device.
    applyPermissions();

    v.publishing = true;
    livekit::Room* room = room_.get();
    sdk_.start([this, room, track = v.track, options, kind] {
        QString sid;
        try {
            if (const auto lp = room->localParticipant().lock()) {
                lp->publishTrack(track, options);
                sid = QString::fromStdString(track->sid());
            }
        } catch (const std::exception& e) {
            qWarning() << "Voice: a picture could not be published:" << e.what();
        }
        QMetaObject::invokeMethod(this, [this, kind, track, sid] {
            OwnVideo& own = video_[int(kind)];
            own.publishing = false;
            if (own.track != track) return;  // Replaced or stopped meanwhile.
            if (sid.isEmpty()) {
                stopVideo(kind, QStringLiteral("publish"));
                return;
            }
            own.sid = sid;
            applyPermissions();
            emit videoStarted(kind);
        }, Qt::QueuedConnection);
    });
}

void LiveKitEngine::unpublishVideo(VideoKind kind) {
    OwnVideo& v = video_[int(kind)];
    if (v.sid.isEmpty() || !room_) {
        v.sid.clear();
        return;
    }

    livekit::Room* room = room_.get();
    sdk_.start([room, sid = v.sid.toStdString()] {
        try {
            if (const auto lp = room->localParticipant().lock()) lp->unpublishTrack(sid);
        } catch (const std::exception& e) {
            qWarning() << "Voice: a picture could not be taken back:" << e.what();
        }
    });
    v.sid.clear();
}

void LiveKitEngine::setStreamSound(const QHash<quint64, double>& gains) {
    if (gains == streamGains_) return;
    streamGains_ = gains;
    for (auto it = gains.cbegin(); it != gains.cend(); ++it) audio_->setStreamGain(it.key(), it.value());
    for (auto it = remotes_.cbegin(); it != remotes_.cend(); ++it)
        if (it->source == int(livekit::TrackSource::SOURCE_SCREENSHARE_AUDIO)) applySubscription(it.key());
}

bool LiveKitEngine::sends(quint64 userId, VideoKind kind) const {
    const int source = int(kind == VideoKind::Camera ? livekit::TrackSource::SOURCE_CAMERA : livekit::TrackSource::SOURCE_SCREENSHARE);
    for (const Remote& r : remotes_)
        if (r.userId == userId && !r.audio && r.source == source) return true;
    return false;
}

bool LiveKitEngine::hasStreamSound(quint64 userId) const {
    for (const Remote& r : remotes_)
        if (r.userId == userId && r.source == int(livekit::TrackSource::SOURCE_SCREENSHARE_AUDIO)) return true;
    return false;
}

void LiveKitEngine::startSound(const VideoSource& source) {
    if (!source.sound || source.kind == VideoSource::Kind::Camera || !SoundCapture::available()) {
        stopSound();
        return;
    }

    // A window brings its program's sound; a whole screen everything but this app's.
    SoundCapture::Target target;
    if (source.kind == VideoSource::Kind::Window && source.soundPid > 0) {
        target.pid = source.soundPid;
        target.binary = SoundCapture::binaryOf(source.soundPid);
    }
    sound_.target = target;

    // Out already: only whose sound it is changes, on the same track.
    if (sound_.track) {
        if (sound_.capture && !sound_.sid.isEmpty()) {
            QString why;
            if (!sound_.capture->start(target, &why)) {
                stopSound();
                emit streamSoundFailed(why);
            }
        }
        return;
    }

    sound_.feed = std::make_shared<SoundFeed>();
    sound_.track = livekit::LocalAudioTrack::createLocalAudioTrack("stream-sound", sound_.feed->source());
    publishSound();
}

void LiveKitEngine::stopSound() {
    sound_.capture.reset();
    unpublishSound();
    sound_.feed.reset();
    sound_.track.reset();
}

void LiveKitEngine::publishSound() {
    if (!room_ || !keyed_ || !sound_.track || sound_.publishing || !sound_.sid.isEmpty() || state_ == State::Idle
        || state_ == State::Connecting)
        return;

    livekit::TrackPublishOptions options;
    options.source = livekit::TrackSource::SOURCE_SCREENSHARE_AUDIO;
    options.dtx = false;
    options.red = false;
    options.audio_encoding = livekit::AudioEncodingOptions{ std::uint64_t(SoundFeed::kKbps) * 1000 };

    applyPermissions();

    sound_.publishing = true;
    livekit::Room* room = room_.get();
    sdk_.start([this, room, track = sound_.track, options] {
        QString sid;
        try {
            if (const auto lp = room->localParticipant().lock()) {
                lp->publishTrack(track, options);
                sid = QString::fromStdString(track->sid());
            }
        } catch (const std::exception& e) {
            qWarning() << "Voice: the stream's sound could not be published:" << e.what();
        }
        QMetaObject::invokeMethod(this, [this, track, sid] {
            sound_.publishing = false;
            if (sound_.track != track) return;  // Stopped meanwhile.
            if (sid.isEmpty()) {
                stopSound();
                emit streamSoundFailed(QStringLiteral("publish"));
                return;
            }
            sound_.sid = sid;
            applyPermissions();

            // Reading starts only now: nothing is captured that would not go out.
            sound_.capture = std::make_unique<SoundCapture>([feed = sound_.feed](const float* stereo, std::size_t frames) { feed->push(stereo, frames); });
            QString why;
            if (!sound_.capture->start(sound_.target, &why)) {
                stopSound();
                emit streamSoundFailed(why);
            }
        }, Qt::QueuedConnection);
    });
}

void LiveKitEngine::unpublishSound() {
    if (sound_.sid.isEmpty() || !room_) {
        sound_.sid.clear();
        return;
    }

    livekit::Room* room = room_.get();
    sdk_.start([room, sid = sound_.sid.toStdString()] {
        try {
            if (const auto lp = room->localParticipant().lock()) lp->unpublishTrack(sid);
        } catch (const std::exception& e) {
            qWarning() << "Voice: the stream's sound could not be taken back:" << e.what();
        }
    });
    sound_.sid.clear();
}

}
