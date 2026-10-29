#include "SoundCapture.h"

#include <QFile>
#include <QFileInfo>

#if defined(SYNAPSYS_HAVE_PIPEWIRE)

#include <pipewire/pipewire.h>
#include <pipewire/client.h>
#include <spa/param/audio/format-utils.h>
#include <spa/utils/result.h>

#include <unistd.h>

#include <cstring>
#include <map>
#include <mutex>
#include <set>
#include <string>
#include <vector>

namespace synapsys::voice::lk {

namespace {
    constexpr int kRate = 48000;

    /** @brief The most programs whose sound is linked in at once; past it, new ones are left out. */
    constexpr std::size_t kMaxSources = 64;

    std::once_flag initOnce;

    QString property(const spa_dict* props, const char* key) {
        const char* v = props ? spa_dict_lookup(props, key) : nullptr;
        return v ? QString::fromUtf8(v) : QString();
    }
}

struct SoundCapture::State {
    SoundCapture* owner = nullptr;
    Target target;
    qint64 ownPid = 0;

    pw_thread_loop* loop = nullptr;
    pw_context* context = nullptr;
    pw_core* core = nullptr;
    pw_registry* registry = nullptr;
    spa_hook registryListener{};
    pw_stream* stream = nullptr;
    spa_hook streamListener{};
    std::vector<float> mono;

    /** @brief A port of the graph, as the registry lists it. */
    struct Port {
        quint32 node = 0;
        bool output = false;
        QString channel;  ///< FL, FR, MONO, …
    };
    std::map<quint32, Port> ports;      ///< By port id.

    /** @brief Who a playback node or a client belongs to; a node may say it itself or leave it to its client. */
    struct Owner {
        qint64 pid = 0;
        QString binary;
        quint32 client = 0;  ///< A node's client, by id; 0 for a client itself.
    };
    std::map<quint32, Owner> playback;  ///< Every playback stream, by node id.
    std::map<quint32, Owner> clients;   ///< By client id, once its full properties came.

    /** @brief A client bound to read its full properties: the registry's short list leaves out its process. */
    struct BoundClient {
        State* state = nullptr;
        quint32 id = 0;
        pw_client* proxy = nullptr;
        spa_hook listener{};
    };
    std::map<quint32, std::unique_ptr<BoundClient>> bound;

    void unbind(quint32 id) {
        const auto it = bound.find(id);
        if (it == bound.end()) return;
        spa_hook_remove(&it->second->listener);
        pw_proxy_destroy(reinterpret_cast<pw_proxy*>(it->second->proxy));
        bound.erase(it);
    }

    static void onClientInfo(void* data, const pw_client_info* info) {
        auto* b = static_cast<BoundClient*>(data);
        if (!info || !info->props) return;
        b->state->clients[b->id] = { property(info->props, PW_KEY_APP_PROCESS_ID).toLongLong(),
                                     property(info->props, PW_KEY_APP_PROCESS_BINARY), 0 };
        b->state->linkAll();
    }
    std::multimap<quint32, pw_proxy*> links;  ///< The links made, by the source's port id (a mono one has two).

    quint32 ownNode() const { return stream ? pw_stream_get_node_id(stream) : SPA_ID_INVALID; }

    /** @brief Links every wanted output port to this node's input of the same channel; MONO to both. */
    void linkAll() {
        const quint32 own = ownNode();
        if (own == SPA_ID_INVALID) return;

        std::map<QString, quint32> inputs;
        for (const auto& [id, port] : ports)
            if (port.node == own && !port.output) inputs[port.channel] = id;
        if (inputs.empty()) return;

        // Whose sound is wanted, up to the cap; those linked already stay.
        std::set<quint32> sources;
        for (const auto& [id, port] : ports)
            if (links.count(id)) sources.insert(port.node);
        for (const auto& [node, owner] : playback) {
            if (sources.size() >= kMaxSources) break;
            if (wanted(node)) sources.insert(node);
        }

        // A stream of one channel (MONO, or AUX0 when it names no position) goes to both sides;
        // unnamed channels of a stereo one (AUX0, AUX1) to left and right.
        std::map<quint32, int> outputs;
        for (const auto& [id, port] : ports)
            if (port.output) ++outputs[port.node];
        const quint32 left = inputs.count(QStringLiteral("FL")) ? inputs[QStringLiteral("FL")] : 0;
        const quint32 right = inputs.count(QStringLiteral("FR")) ? inputs[QStringLiteral("FR")] : 0;

        for (const auto& [id, port] : ports) {
            if (!port.output || sources.find(port.node) == sources.end() || links.count(id)) continue;
            QList<quint32> to;
            if (outputs[port.node] == 1 || port.channel == QLatin1String("MONO")) to = { left, right };
            else if (port.channel == QLatin1String("AUX0")) to = { left };
            else if (port.channel == QLatin1String("AUX1")) to = { right };
            else if (inputs.count(port.channel)) to = { inputs[port.channel] };
            for (const quint32 in : to) {
                if (in == 0) continue;
                pw_properties* props = pw_properties_new(nullptr, nullptr);
                pw_properties_setf(props, PW_KEY_LINK_OUTPUT_NODE, "%u", port.node);
                pw_properties_setf(props, PW_KEY_LINK_OUTPUT_PORT, "%u", id);
                pw_properties_setf(props, PW_KEY_LINK_INPUT_NODE, "%u", own);
                pw_properties_setf(props, PW_KEY_LINK_INPUT_PORT, "%u", in);
                pw_properties_set(props, PW_KEY_OBJECT_LINGER, "false");
                auto* link = static_cast<pw_proxy*>(pw_core_create_object(core, "link-factory", PW_TYPE_INTERFACE_Link,
                                                                          PW_VERSION_LINK, &props->dict, 0));
                pw_properties_free(props);
                if (link) links.emplace(id, link);
            }
        }
    }

    /** @return Whether playback node @p node is one whose sound is wanted; its client says whose it is when it does not. */
    bool wanted(quint32 node) const {
        const auto it = playback.find(node);
        if (it == playback.end()) return false;
        qint64 pid = it->second.pid;
        QString binary = it->second.binary;
        if (const auto c = clients.find(it->second.client); c != clients.end()) {
            if (pid == 0) pid = c->second.pid;
            if (binary.isEmpty()) binary = c->second.binary;
        }
        if (pid != 0 && pid == ownPid) return false;  // Never this app's own sound: the call's voices.
        if (target.pid == 0) return true;
        return pid == target.pid || (!target.binary.isEmpty() && binary == target.binary);
    }

    static void onGlobal(void* data, uint32_t id, uint32_t, const char* type, uint32_t, const spa_dict* props) {
        auto* d = static_cast<State*>(data);
        if (std::strcmp(type, PW_TYPE_INTERFACE_Client) == 0) {
            static const pw_client_events clientEvents = [] {
                pw_client_events e{};
                e.version = PW_VERSION_CLIENT_EVENTS;
                e.info = &State::onClientInfo;
                return e;
            }();
            auto b = std::make_unique<BoundClient>();
            b->state = d;
            b->id = id;
            b->proxy = static_cast<pw_client*>(pw_registry_bind(d->registry, id, PW_TYPE_INTERFACE_Client, PW_VERSION_CLIENT, 0));
            if (!b->proxy) return;
            pw_client_add_listener(b->proxy, &b->listener, &clientEvents, b.get());
            d->bound[id] = std::move(b);
            return;
        }
        if (std::strcmp(type, PW_TYPE_INTERFACE_Node) == 0) {
            if (property(props, PW_KEY_MEDIA_CLASS) != QLatin1String("Stream/Output/Audio")) return;
            d->playback[id] = { property(props, PW_KEY_APP_PROCESS_ID).toLongLong(), property(props, PW_KEY_APP_PROCESS_BINARY),
                                property(props, PW_KEY_CLIENT_ID).toUInt() };
            d->linkAll();
            return;
        }
        if (std::strcmp(type, PW_TYPE_INTERFACE_Port) == 0) {
            Port port;
            port.node = property(props, PW_KEY_NODE_ID).toUInt();
            port.output = property(props, PW_KEY_PORT_DIRECTION) == QLatin1String("out");
            port.channel = property(props, PW_KEY_AUDIO_CHANNEL);
            if (property(props, PW_KEY_PORT_MONITOR) == QLatin1String("true")) return;
            d->ports.emplace(id, port);
            d->linkAll();
        }
    }

    static void onGlobalRemove(void* data, uint32_t id) {
        auto* d = static_cast<State*>(data);
        d->playback.erase(id);
        d->clients.erase(id);
        d->unbind(id);
        d->ports.erase(id);
        // A link whose source port went is gone with it; its proxies are let go.
        const auto [from, to] = d->links.equal_range(id);
        for (auto it = from; it != to; ++it) pw_proxy_destroy(it->second);
        d->links.erase(from, to);
    }

    static void onProcess(void* data) {
        auto* d = static_cast<State*>(data);
        pw_buffer* b = pw_stream_dequeue_buffer(d->stream);
        if (!b) return;
        spa_buffer* buf = b->buffer;
        if (buf->datas[0].data && buf->datas[0].chunk) {
            const auto* in = static_cast<const float*>(SPA_PTROFF(buf->datas[0].data, buf->datas[0].chunk->offset, void));
            const std::size_t frames = buf->datas[0].chunk->size / (sizeof(float) * 2);
            d->mono.resize(frames);
            for (std::size_t i = 0; i < frames; ++i) d->mono[i] = 0.5f * (in[2 * i] + in[2 * i + 1]);
            if (frames > 0 && d->owner->sink_) d->owner->sink_(d->mono.data(), frames);
        }
        pw_stream_queue_buffer(d->stream, b);
    }

    static void onStateChanged(void* data, pw_stream_state, pw_stream_state state, const char*) {
        // Once the node is there, its ports can take the links.
        if (state == PW_STREAM_STATE_PAUSED || state == PW_STREAM_STATE_STREAMING) static_cast<State*>(data)->linkAll();
    }
};

bool SoundCapture::available() {
    return true;
}

SoundCapture::SoundCapture(Sink sink) : sink_(std::move(sink)) {}

SoundCapture::~SoundCapture() {
    stop();
}

bool SoundCapture::start(const Target& target, QString* why) {
    stop();
    std::call_once(initOnce, [] { pw_init(nullptr, nullptr); });
    auto fail = [this, why](const char* what) {
        if (why) *why = QString::fromLatin1(what);
        stop();
        return false;
    };

    static const pw_registry_events registryEvents = { PW_VERSION_REGISTRY_EVENTS, &State::onGlobal, &State::onGlobalRemove };
    static const pw_stream_events streamEvents = [] {
        pw_stream_events e{};
        e.version = PW_VERSION_STREAM_EVENTS;
        e.state_changed = &State::onStateChanged;
        e.process = &State::onProcess;
        return e;
    }();

    d_ = std::make_unique<State>();
    d_->owner = this;
    d_->target = target;
    d_->ownPid = qint64(getpid());
    d_->loop = pw_thread_loop_new("synapsys-stream-sound", nullptr);
    if (!d_->loop) return fail("no PipeWire loop");
    d_->context = pw_context_new(pw_thread_loop_get_loop(d_->loop), nullptr, 0);
    if (!d_->context) return fail("no PipeWire context");
    if (pw_thread_loop_start(d_->loop) < 0) return fail("the PipeWire loop did not start");

    pw_thread_loop_lock(d_->loop);
    d_->core = pw_context_connect(d_->context, nullptr, 0);
    if (!d_->core) {
        pw_thread_loop_unlock(d_->loop);
        return fail("PipeWire is not running");
    }

    // Our own node: mixes whatever is linked into it; never linked to anything by the session manager.
    pw_properties* props = pw_properties_new(PW_KEY_MEDIA_TYPE, "Audio", PW_KEY_MEDIA_CATEGORY, "Capture",
                                             PW_KEY_MEDIA_ROLE, "Screen", PW_KEY_NODE_NAME, "synapsys-stream-sound",
                                             PW_KEY_NODE_DESCRIPTION, "SynapSYS stream sound", nullptr);
    d_->stream = pw_stream_new(d_->core, "synapsys-stream-sound", props);
    pw_stream_add_listener(d_->stream, &d_->streamListener, &streamEvents, d_.get());

    std::uint8_t buffer[512];
    spa_pod_builder builder = SPA_POD_BUILDER_INIT(buffer, sizeof buffer);
    spa_audio_info_raw info{};
    info.format = SPA_AUDIO_FORMAT_F32;
    info.rate = kRate;
    info.channels = 2;
    info.position[0] = SPA_AUDIO_CHANNEL_FL;
    info.position[1] = SPA_AUDIO_CHANNEL_FR;
    const spa_pod* params[1] = { spa_format_audio_raw_build(&builder, SPA_PARAM_EnumFormat, &info) };
    const int connected = pw_stream_connect(d_->stream, PW_DIRECTION_INPUT, PW_ID_ANY,
                                            pw_stream_flags(PW_STREAM_FLAG_MAP_BUFFERS), params, 1);
    if (connected < 0) {
        pw_thread_loop_unlock(d_->loop);
        return fail("the capture node could not be made");
    }

    d_->registry = pw_core_get_registry(d_->core, PW_VERSION_REGISTRY, 0);
    pw_registry_add_listener(d_->registry, &d_->registryListener, &registryEvents, d_.get());
    pw_thread_loop_unlock(d_->loop);
    return true;
}

void SoundCapture::stop() {
    if (!d_) return;
    if (d_->loop) {
        pw_thread_loop_lock(d_->loop);
        for (auto& [id, link] : d_->links) pw_proxy_destroy(link);
        d_->links.clear();
        while (!d_->bound.empty()) d_->unbind(d_->bound.begin()->first);
        if (d_->registry) {
            spa_hook_remove(&d_->registryListener);
            pw_proxy_destroy(reinterpret_cast<pw_proxy*>(d_->registry));
        }
        if (d_->stream) pw_stream_destroy(d_->stream);
        if (d_->core) pw_core_disconnect(d_->core);
        pw_thread_loop_unlock(d_->loop);
        pw_thread_loop_stop(d_->loop);
    }
    if (d_->context) pw_context_destroy(d_->context);
    if (d_->loop) pw_thread_loop_destroy(d_->loop);
    d_.reset();
}

}

#else

namespace synapsys::voice::lk {

struct SoundCapture::State {};

bool SoundCapture::available() { return false; }
SoundCapture::SoundCapture(Sink sink) : sink_(std::move(sink)) {}
SoundCapture::~SoundCapture() = default;
bool SoundCapture::start(const Target&, QString* why) {
    if (why) *why = QStringLiteral("no PipeWire in this build");
    return false;
}
void SoundCapture::stop() {}

}

#endif

namespace synapsys::voice::lk {

QString SoundCapture::binaryOf(qint64 pid) {
    // As PipeWire's pulse server lists it: the name of the program's file.
    if (pid <= 0) return {};
    const QString exe = QFileInfo(QStringLiteral("/proc/%1/exe").arg(pid)).symLinkTarget();
    return exe.isEmpty() ? QString() : QFileInfo(exe).fileName();
}

}
