#include "SoundCapture.h"

#if defined(_WIN32)

#include <QOperatingSystemVersion>

#include <windows.h>
#include <audioclient.h>
#include <audioclientactivationparams.h>
#include <mmdeviceapi.h>

#include <atomic>
#include <future>
#include <string>
#include <thread>
#include <vector>

namespace synapsys::voice::lk {

namespace {
    constexpr DWORD kRate = 48000;
    constexpr REFERENCE_TIME kBuffer = 200 * 10000;
    constexpr DWORD kActivationMs = 5000;

    template <class T>
    struct Com {
        T* p = nullptr;
        ~Com() { if (p) p->Release(); }
        T* operator->() const { return p; }
    };

    class Activation final : public IActivateAudioInterfaceCompletionHandler, public IAgileObject {
    public:
        HANDLE done = CreateEventW(nullptr, TRUE, FALSE, nullptr);

        ~Activation() { CloseHandle(done); }

        STDMETHODIMP QueryInterface(REFIID id, void** out) override {
            void* found = nullptr;
            if (id == __uuidof(IUnknown) || id == __uuidof(IActivateAudioInterfaceCompletionHandler))
                found = static_cast<IActivateAudioInterfaceCompletionHandler*>(this);
            else if (id == __uuidof(IAgileObject))
                found = static_cast<IAgileObject*>(this);
            if ((*out = found) == nullptr) return E_NOINTERFACE;
            AddRef();
            return S_OK;
        }
        STDMETHODIMP_(ULONG) AddRef() override { return ++refs_; }
        STDMETHODIMP_(ULONG) Release() override {
            const ULONG left = --refs_;
            if (left == 0) delete this;
            return left;
        }
        STDMETHODIMP ActivateCompleted(IActivateAudioInterfaceAsyncOperation*) override {
            SetEvent(done);
            return S_OK;
        }

    private:
        std::atomic<ULONG> refs_{1};
    };

    /** @return A loopback client for @p target's process tree, or every process but this app's; empty with @p why on failure. */
    IAudioClient* activate(const SoundCapture::Target& target, QString& why) {
        AUDIOCLIENT_ACTIVATION_PARAMS params{};
        params.ActivationType = AUDIOCLIENT_ACTIVATION_TYPE_PROCESS_LOOPBACK;
        params.ProcessLoopbackParams.TargetProcessId = target.pid > 0 ? DWORD(target.pid) : GetCurrentProcessId();
        params.ProcessLoopbackParams.ProcessLoopbackMode = target.pid > 0 ? PROCESS_LOOPBACK_MODE_INCLUDE_TARGET_PROCESS_TREE
                                                                          : PROCESS_LOOPBACK_MODE_EXCLUDE_TARGET_PROCESS_TREE;
        PROPVARIANT blob{};
        blob.vt = VT_BLOB;
        blob.blob.cbSize = sizeof params;
        blob.blob.pBlobData = reinterpret_cast<BYTE*>(&params);

        Com<Activation> handler{ new Activation };
        Com<IActivateAudioInterfaceAsyncOperation> op;
        if (FAILED(ActivateAudioInterfaceAsync(VIRTUAL_AUDIO_DEVICE_PROCESS_LOOPBACK, __uuidof(IAudioClient), &blob,
                                               handler.p, &op.p))
            || WaitForSingleObject(handler->done, kActivationMs) != WAIT_OBJECT_0) {
            why = QStringLiteral("the sound loopback could not be opened");
            return nullptr;
        }

        HRESULT result = E_FAIL;
        Com<IUnknown> made;
        IAudioClient* client = nullptr;
        if (FAILED(op->GetActivateResult(&result, &made.p)) || FAILED(result)
            || FAILED(made->QueryInterface(__uuidof(IAudioClient), reinterpret_cast<void**>(&client)))) {
            why = QStringLiteral("the sound loopback was refused");
            return nullptr;
        }
        return client;
    }
}

struct SoundCapture::State {
    HANDLE quit = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    std::thread thread;

    ~State() {
        SetEvent(quit);
        if (thread.joinable()) thread.join();
        CloseHandle(quit);
    }

    void read(const Target& target, const Sink& sink, std::promise<QString>& started) {
        QString why;
        Com<IAudioClient> client{ activate(target, why) };
        if (!client.p) return started.set_value(why);

        // Process loopback has no mix format of its own: the one SoundFeed takes, converted by Windows.
        WAVEFORMATEX format{};
        format.wFormatTag = WAVE_FORMAT_IEEE_FLOAT;
        format.nChannels = 2;
        format.nSamplesPerSec = kRate;
        format.wBitsPerSample = 32;
        format.nBlockAlign = format.nChannels * format.wBitsPerSample / 8;
        format.nAvgBytesPerSec = format.nSamplesPerSec * format.nBlockAlign;

        const HANDLE ready = CreateEventW(nullptr, FALSE, FALSE, nullptr);
        Com<IAudioCaptureClient> capture;
        const DWORD flags = AUDCLNT_STREAMFLAGS_LOOPBACK | AUDCLNT_STREAMFLAGS_EVENTCALLBACK | AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM;
        if (FAILED(client->Initialize(AUDCLNT_SHAREMODE_SHARED, flags, kBuffer, 0, &format, nullptr))
            || FAILED(client->SetEventHandle(ready))
            || FAILED(client->GetService(__uuidof(IAudioCaptureClient), reinterpret_cast<void**>(&capture.p)))
            || FAILED(client->Start())) {
            CloseHandle(ready);
            return started.set_value(QStringLiteral("the sound loopback did not start"));
        }
        started.set_value({});

        std::vector<float> silence;
        bool timed = false;
        const HANDLE waits[2] = { quit, ready };
        while (WaitForMultipleObjects(2, waits, FALSE, INFINITE) == WAIT_OBJECT_0 + 1) {
            BYTE* data = nullptr;
            UINT32 frames = 0;
            DWORD state = 0;
            UINT64 time = 0;
            while (WaitForSingleObject(quit, 0) == WAIT_TIMEOUT
                   && SUCCEEDED(capture->GetBuffer(&data, &frames, &state, nullptr, &time)) && frames > 0) {
                timed = timed || time != 0;
                if (timed && time == 0) {  // Windows 10's padding: untimed packets, far faster than real time.
                    capture->ReleaseBuffer(frames);
                    continue;
                }
                if (state & AUDCLNT_BUFFERFLAGS_SILENT) {
                    silence.assign(2 * std::size_t(frames), 0.0f);
                    sink(silence.data(), frames);
                } else {
                    sink(reinterpret_cast<const float*>(data), frames);
                }
                capture->ReleaseBuffer(frames);
            }
        }
        client->Stop();
        CloseHandle(ready);
    }
};

bool SoundCapture::available() {
    return QOperatingSystemVersion::current() >= QOperatingSystemVersion(QOperatingSystemVersion::Windows, 10, 0, 19041);
}

qint64 SoundCapture::windowProcess(const QString& title) {
    struct Search {
        std::wstring title;
        DWORD pid = 0;
    } search{ title.toStdWString() };
    if (search.title.empty()) return 0;

    EnumWindows([](HWND window, LPARAM arg) -> BOOL {
        auto* s = reinterpret_cast<Search*>(arg);
        wchar_t text[512];
        const int length = IsWindowVisible(window) ? GetWindowTextW(window, text, 512) : 0;
        if (length <= 0 || s->title != std::wstring(text, std::size_t(length))) return TRUE;
        GetWindowThreadProcessId(window, &s->pid);
        return FALSE;
    }, reinterpret_cast<LPARAM>(&search));
    return qint64(search.pid);
}

SoundCapture::SoundCapture(Sink sink) : sink_(std::move(sink)) {}

SoundCapture::~SoundCapture() {
    stop();
}

bool SoundCapture::start(const Target& target, QString* why) {
    stop();
    d_ = std::make_unique<State>();
    if (target.pid == qint64(GetCurrentProcessId())) return true;  // Never this app's own sound: the call's voices.

    std::promise<QString> started;
    std::future<QString> result = started.get_future();
    d_->thread = std::thread([d = d_.get(), target, sink = sink_, started = std::move(started)]() mutable {
        CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        d->read(target, sink, started);
        CoUninitialize();
    });
    const QString failure = result.get();
    if (failure.isEmpty()) return true;
    if (why) *why = failure;
    stop();
    return false;
}

void SoundCapture::stop() {
    d_.reset();
}

}

#endif
