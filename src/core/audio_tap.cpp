#include "core/audio_tap.h"
#include "core/hooks.h"
#include "core/log.h"
#include "core/twin.h"
#include <windows.h>
#include <mmdeviceapi.h>
#include <audioclient.h>
#include <atomic>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>

namespace aimp { namespace {
constexpr unsigned kSeconds = 60;
using GetBufferFn = HRESULT(STDMETHODCALLTYPE*)(void*, UINT32, BYTE**);
using ReleaseBufferFn = HRESULT(STDMETHODCALLTYPE*)(void*, UINT32, DWORD);
GetBufferFn getOriginal = nullptr; ReleaseBufferFn releaseOriginal = nullptr;
unsigned rate = 0, channels = 0; bool ready = false;
std::atomic<int> kind{0};        // 0 not known yet, 1 float, 2 16 bits, 3 32 bits, the last two stereo: the client's own format cannot be asked for here
std::vector<int16_t> pcm; std::atomic<size_t> filled{0};      // stereo frames
std::atomic<bool> on{false}; std::atomic<int64_t> firstUs{0}; std::atomic<void*> client{nullptr}; std::atomic<unsigned> others{0};
std::atomic<long> inside{0};
thread_local BYTE* given = nullptr; thread_local void* givenBy = nullptr;

int64_t Us() { LARGE_INTEGER n, s; QueryPerformanceCounter(&n); QueryPerformanceFrequency(&s); return n.QuadPart * 1000 / (s.QuadPart / 1000); }
int16_t Sample(float v) { v *= 32767.f; return int16_t(v > 32767.f ? 32767.f : v < -32768.f ? -32768.f : v); }
bool Mix(const BYTE* data, UINT32 frames, bool silent) {
    const size_t at = filled.load(), room = pcm.size() / 2; if (at >= room) return false;
    const size_t n = frames < room - at ? frames : room - at; int16_t* out = pcm.data() + 2 * at;
    __try {
        const float* in = reinterpret_cast<const float*>(data);
        if (!silent && !kind.load()) {      // 16-bit pairs read as floats are far outside +-4 or far below a 24-bit step
            size_t odd = 0, any = 0;
            for (size_t i = 0; i < n; ++i) { const float v = in[i]; if (v != 0) { ++any; odd += !(v > -4.f && v < 4.f) || (v > -1e-8f && v < 1e-8f); } }
            if (any > 32) kind = odd * 4 > any ? 2 : 1;
        }
        const int16_t* words = reinterpret_cast<const int16_t*>(data);
        if (!silent && kind.load() == 2) {      // of 32-bit numbers the lower halves are noise at full level, the upper ones the sound
            double low = 0, high = 0; for (size_t i = 0; i < n; ++i) { low += words[2 * i] < 0 ? -double(words[2 * i]) : words[2 * i]; high += words[2 * i + 1] < 0 ? -double(words[2 * i + 1]) : words[2 * i + 1]; }
            if (low > 10000.0 * double(n) && high < low / 2) kind = 3;
        }
        if (kind.load() != 1) { const bool wide = kind.load() == 3; for (size_t i = 0; i < 2 * n; ++i) out[i] = silent || !kind.load() ? int16_t(0) : wide ? words[2 * i + 1] : words[i]; filled = at + n; return true; }
        for (size_t i = 0; i < n; ++i, in += channels) {
            float l = 0, r = 0;
            if (!silent) {
                l = in[0]; r = channels > 1 ? in[1] : in[0];
                if (channels >= 6) { l += .7f * (in[2] + in[4]); r += .7f * (in[2] + in[5]); }      // FL FR FC LFE and two behind
                if (channels >= 8) { l += .7f * in[6]; r += .7f * in[7]; }
            }
            out[2 * i] = Sample(l); out[2 * i + 1] = Sample(r);
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
    filled = at + n; return true;
}
HRESULT STDMETHODCALLTYPE GetHook(void* self, UINT32 frames, BYTE** data) {
    const HRESULT hr = getOriginal(self, frames, data); given = SUCCEEDED(hr) && data ? *data : nullptr; givenBy = self; return hr;
}
HRESULT STDMETHODCALLTYPE ReleaseHook(void* self, UINT32 frames, DWORD flags) {
    ++inside;
    if (on.load() && frames && given && givenBy == self) {
        void* none = nullptr; client.compare_exchange_strong(none, self);
        if (client.load() == self) { if (!firstUs.load()) firstUs = Us(); Mix(given, frames, (flags & AUDCLNT_BUFFERFLAGS_SILENT) != 0); } else ++others;
    }
    --inside; given = nullptr; return releaseOriginal(self, frames, flags);
}
// The two methods' addresses, from a client of our own that is never started.
const char* Prepare() {
    if (ready) return nullptr;
    const HRESULT co = CoInitializeEx(nullptr, COINIT_MULTITHREADED); const char* error = "audio_tap_no_device";
    IMMDeviceEnumerator* devices = nullptr; IMMDevice* device = nullptr; IAudioClient* own = nullptr; IAudioRenderClient* render = nullptr; WAVEFORMATEX* format = nullptr;
    if (SUCCEEDED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, __uuidof(IMMDeviceEnumerator), reinterpret_cast<void**>(&devices))) &&
        SUCCEEDED(devices->GetDefaultAudioEndpoint(eRender, eConsole, &device)) &&
        SUCCEEDED(device->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, reinterpret_cast<void**>(&own))) && SUCCEEDED(own->GetMixFormat(&format)) &&
        SUCCEEDED(own->Initialize(AUDCLNT_SHAREMODE_SHARED, 0, 2000000, 0, format, nullptr)) && SUCCEEDED(own->GetService(__uuidof(IAudioRenderClient), reinterpret_cast<void**>(&render)))) {
        rate = format->nSamplesPerSec; channels = format->nChannels; error = "audio_tap_format";
        if (format->wBitsPerSample == 32 && channels >= 1 && channels <= 8) {
            void** table = *reinterpret_cast<void***>(render);
            const FunctionHook hooks[] = {{table[3], reinterpret_cast<void*>(&GetHook), reinterpret_cast<void**>(&getOriginal)}, {table[4], reinterpret_cast<void*>(&ReleaseHook), reinterpret_cast<void**>(&releaseOriginal)}};
            ready = HookFunctionBatch(hooks, 2); error = ready ? nullptr : "audio_tap_no_hook";
        }
    }
    if (format) CoTaskMemFree(format); if (render) render->Release(); if (own) own->Release(); if (device) device->Release(); if (devices) devices->Release();
    if (SUCCEEDED(co)) CoUninitialize();
    AIMP_INFO("audio tap: %s, %u Hz, %u channels", error ? error : "ready", rate, channels); return error;
}
}
const char* AudioTapCommand(const std::string& command) {
    const std::string what = command.substr(15);         // twin-audio-tap:
    if (what == "start") {
        if (const char* error = Prepare()) return error;
        on = false; while (inside.load()) Sleep(0);
        pcm.assign(size_t(rate) * 2 * kSeconds, 0); filled = 0; firstUs = 0; client = nullptr; others = 0; kind = 0; on = true; return "audio_tap_started";
    }
    if (what.rfind("stop:", 0) != 0 || !ready) return "audio_tap_bad_command";
    const std::string label = what.substr(5); if (label.empty() || label.size() > 32) return "audio_tap_bad_label";
    for (char ch : label) if (!isalnum(static_cast<unsigned char>(ch)) && ch != '_' && ch != '-') return "audio_tap_bad_label";
    on = false; while (inside.load()) Sleep(0);
    const std::string path = std::string(twin::ModuleDirectory()) + "\\aimp-agent\\audio-" + label;
    FILE* f = nullptr; if (fopen_s(&f, (path + ".wav").c_str(), "wb") || !f) return "audio_tap_no_file";
    const uint32_t bytes = uint32_t(filled.load() * 4), riff = bytes + 36, sixteen = 16, perSecond = rate * 4; const uint16_t pcmTag = 1, two = 2, align = 4, bits = 16;
    fwrite("RIFF", 1, 4, f); fwrite(&riff, 4, 1, f); fwrite("WAVEfmt ", 1, 8, f); fwrite(&sixteen, 4, 1, f); fwrite(&pcmTag, 2, 1, f); fwrite(&two, 2, 1, f);
    fwrite(&rate, 4, 1, f); fwrite(&perSecond, 4, 1, f); fwrite(&align, 2, 1, f); fwrite(&bits, 2, 1, f); fwrite("data", 1, 4, f); fwrite(&bytes, 4, 1, f); fwrite(pcm.data(), 1, bytes, f); fclose(f);
    if (!fopen_s(&f, (path + ".txt").c_str(), "w") && f) { fprintf(f, "firstUs %lld\nrate %u\nchannels %u\nframes %u\notherClients %u\nkind %d\n", static_cast<long long>(firstUs.load()), rate, channels, unsigned(filled.load()), others.load(), kind.load()); fclose(f); }
    std::vector<int16_t>().swap(pcm); return "audio_tap_written";
}
}