// SanpOS audio output for the Meridien engine: WebCore AudioDestination on top of AHI.
// One pthread per destination owns its own message port + AHI request pair (Exec ports belong to the task
// that created them), renders 128-frame quanta from WebCore and streams 16-bit stereo with double buffering.
#include "config.h"

#include <WebCore/AudioBus.h>
#include <WebCore/AudioChannel.h>
#include <WebCore/AudioDestination.h>
#include <WebCore/AudioIOCallback.h>
#include <atomic>
#include <pthread.h>
#include <string.h>
#include <unistd.h>
#include <wtf/MonotonicTime.h>

#include <exec/types.h>
#include <exec/io.h>
#include <exec/memory.h>
#include <devices/ahi.h>
#include <proto/exec.h>

namespace WebCore {

static const unsigned kQuantum = 128;
static const unsigned kBlockFrames = 1024; // one AHI write
static const unsigned kHardwareRate = 44100;

class AudioDestinationAHI final : public AudioDestination {
public:
    explicit AudioDestinationAHI(const CreationOptions& options)
        : AudioDestination(options)
        , m_channels(std::max(1u, std::min(options.numberOfOutputChannels, 2u)))
    {
    }
    ~AudioDestinationAHI() final { stopThread(); }

    void ref() const final { ++m_refs; }
    void deref() const final { if (!--m_refs) delete this; }

    void start(Function<void(Function<void()>&&)>&&, CompletionHandler<void(bool)>&& done) final
    {
        if (!m_running.exchange(true)) {
            m_stop = false;
            if (pthread_create(&m_thread, nullptr, &AudioDestinationAHI::threadMain, this)) {
                m_running = false;
                done(false);
                return;
            }
            m_joinable = true;
        }
        done(true);
    }

    void stop(CompletionHandler<void(bool)>&& done) final
    {
        stopThread();
        done(true);
    }

    bool isPlaying() final { return m_running; }
    unsigned framesPerBuffer() const final { return kQuantum; }
    float sampleRate() const final { return kHardwareRate; }

private:
    void stopThread()
    {
        m_stop = true;
        if (m_joinable) {
            pthread_join(m_thread, nullptr);
            m_joinable = false;
        }
        m_running = false;
    }

    static void* threadMain(void* self) { static_cast<AudioDestinationAHI*>(self)->run(); return nullptr; }

    void run()
    {
        struct MsgPort* port = CreateMsgPort();
        struct AHIRequest* io[2] = { nullptr, nullptr };
        bool open = false;
        if (port) {
            io[0] = (struct AHIRequest*)CreateIORequest(port, sizeof(struct AHIRequest));
            if (io[0]) {
                io[0]->ahir_Version = 4;
                open = !OpenDevice((CONST_STRPTR)AHINAME, AHI_DEFAULT_UNIT, (struct IORequest*)io[0], 0);
            }
            if (open) {
                io[1] = (struct AHIRequest*)AllocVec(sizeof(struct AHIRequest), MEMF_PUBLIC | MEMF_CLEAR);
                if (io[1])
                    CopyMem(io[0], io[1], sizeof(struct AHIRequest));
            }
        }
        if (!open || !io[1]) {
            // No sound hardware / driver: keep the clock running so the page's audio graph keeps its timing.
            runSilent();
        } else {
            int16_t* buf[2];
            buf[0] = (int16_t*)AllocVec(kBlockFrames * 4, MEMF_PUBLIC | MEMF_CLEAR);
            buf[1] = (int16_t*)AllocVec(kBlockFrames * 4, MEMF_PUBLIC | MEMF_CLEAR);
            auto bus = AudioBus::create(m_channels, kQuantum);
            bool queued[2] = { false, false };
            struct AHIRequest* link = nullptr;
            int cur = 0;
            double position = 0;
            while (!m_stop && buf[0] && buf[1]) {
                // render one block
                for (unsigned q = 0; q < kBlockFrames / kQuantum; ++q) {
                    AudioIOPosition pos { Seconds(position), MonotonicTime::now() };
                    callRenderCallback(bus.get(), kQuantum, pos);
                    position += double(kQuantum) / kHardwareRate;
                    const float* l = bus->channel(0)->data();
                    const float* r = m_channels > 1 ? bus->channel(1)->data() : l;
                    int16_t* out = buf[cur] + q * kQuantum * 2;
                    for (unsigned i = 0; i < kQuantum; ++i) {
                        float a = std::max(-1.f, std::min(1.f, l[i]));
                        float b = std::max(-1.f, std::min(1.f, r[i]));
                        out[i * 2] = (int16_t)(a * 32767.f);
                        out[i * 2 + 1] = (int16_t)(b * 32767.f);
                    }
                }
                struct AHIRequest* req = io[cur];
                req->ahir_Std.io_Message.mn_Node.ln_Pri = 0;
                req->ahir_Std.io_Command = CMD_WRITE;
                req->ahir_Std.io_Data = buf[cur];
                req->ahir_Std.io_Length = kBlockFrames * 4;
                req->ahir_Std.io_Offset = 0;
                req->ahir_Type = AHIST_S16S;
                req->ahir_Frequency = kHardwareRate;
                req->ahir_Volume = 0x10000;
                req->ahir_Position = 0x8000;
                req->ahir_Link = link;
                SendIO((struct IORequest*)req);
                queued[cur] = true;
                if (link) {
                    // wait until the older block is done (keeps at most two in flight)
                    WaitIO((struct IORequest*)link);
                    queued[1 - cur] = false;
                }
                link = req;
                cur = 1 - cur;
            }
            for (int i = 0; i < 2; ++i)
                if (queued[i]) { AbortIO((struct IORequest*)io[i]); WaitIO((struct IORequest*)io[i]); }
            if (buf[0]) FreeVec(buf[0]);
            if (buf[1]) FreeVec(buf[1]);
        }
        if (open) CloseDevice((struct IORequest*)io[0]);
        if (io[1]) FreeVec(io[1]);
        if (io[0]) DeleteIORequest((struct IORequest*)io[0]);
        if (port) DeleteMsgPort(port);
    }

    void runSilent()
    {
        auto bus = AudioBus::create(m_channels, kQuantum);
        double position = 0;
        while (!m_stop) {
            AudioIOPosition pos { Seconds(position), MonotonicTime::now() };
            callRenderCallback(bus.get(), kQuantum, pos);
            position += double(kQuantum) / kHardwareRate;
            usleep(1000000.0 * kQuantum / kHardwareRate);
        }
    }

    mutable std::atomic<unsigned> m_refs { 1 };
    unsigned m_channels;
    pthread_t m_thread { };
    bool m_joinable { false };
    std::atomic<bool> m_running { false };
    std::atomic<bool> m_stop { false };
};

Ref<AudioDestination> AudioDestination::create(const CreationOptions& options)
{
    return adoptRef(*new AudioDestinationAHI(options));
}

float AudioDestination::hardwareSampleRate() { return float(kHardwareRate); }
unsigned long AudioDestination::maxChannelCount() { return 2; }

} // namespace WebCore
