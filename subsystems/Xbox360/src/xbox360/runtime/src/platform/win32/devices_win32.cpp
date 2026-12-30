// platform.h's controllers (XInput) and sound (WASAPI) on Windows.
#include "platform/platform.h"

#include "log.h"

#include <windows.h>
#include <Xinput.h>
#include <audioclient.h>
#include <mmdeviceapi.h>
#include <ksmedia.h>

#include <array>
#include <atomic>
#include <chrono>
#include <cstring>
#include <format>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace platform
{
    // ---- controllers ----

    namespace
    {
        // XInputGetStateEx (xinput1_4.dll ordinal 100): XInputGetState with the Guide button (0x0400) reported.
        using GetStateEx = DWORD(WINAPI*)(DWORD, XINPUT_STATE*);
        GetStateEx StateEx()
        {
            static const GetStateEx f = [] {
                HMODULE dll = LoadLibraryW(L"xinput1_4.dll");
                return dll ? reinterpret_cast<GetStateEx>(GetProcAddress(dll, MAKEINTRESOURCEA(100))) : nullptr;
            }();
            return f;
        }

        // XInputGetState on a slot without a controller opens the device stack each call (~0.1-1 ms; asked every frame
        // for each of 4 users), so an empty slot is asked twice a second (Microsoft's guidance) instead.
        std::mutex g_padMutex;
        std::array<bool, 4> g_connected{};
        std::array<std::chrono::steady_clock::time_point, 4> g_probe{};
    }

    bool ReadPad(int index, Pad& pad)
    {
        pad = {};
        if (index < 0 || index >= 4)
            return false;
        const auto now = std::chrono::steady_clock::now();
        {
            std::lock_guard lock(g_padMutex);
            if (!g_connected[index] && now < g_probe[index])
                return false;
        }
        XINPUT_STATE state{};
        const bool connected = (StateEx() ? StateEx()(index, &state) : XInputGetState(index, &state)) == ERROR_SUCCESS;
        {
            std::lock_guard lock(g_padMutex);
            g_connected[index] = connected;
            if (!connected)
                g_probe[index] = now + std::chrono::milliseconds(500);
        }
        if (!connected)
            return false;
        pad.buttons = state.Gamepad.wButtons;
        pad.leftTrigger = state.Gamepad.bLeftTrigger;
        pad.rightTrigger = state.Gamepad.bRightTrigger;
        pad.leftX = state.Gamepad.sThumbLX;
        pad.leftY = state.Gamepad.sThumbLY;
        pad.rightX = state.Gamepad.sThumbRX;
        pad.rightY = state.Gamepad.sThumbRY;
        return true;
    }

    bool SetRumble(int index, uint16_t left, uint16_t right)
    {
        XINPUT_VIBRATION vibration{ left, right };
        return index >= 0 && index < 4 && XInputSetState(index, &vibration) == ERROR_SUCCESS;
    }

    // ---- sound ----

    namespace
    {
        struct Output
        {
            IMMDeviceEnumerator* enumerator = nullptr;
            std::wstring endpoint;              // the ID of the device that is open
            IAudioClient* client = nullptr;
            IAudioRenderClient* render = nullptr;
            HANDLE event = nullptr;
            WAVEFORMATEXTENSIBLE format{};      // what the title's sound is given in: the first device's channels, kept on
            uint32_t bufferFrames = 0;          // later ones (Windows converts to the new device's)
            AudioDevice device;
            bool mute = false;
            std::function<void(float*, uint32_t)> fill;
        };
        Output g_output;

        bool Fail(std::string& error, const char* what, HRESULT hr)
        {
            error = std::format("{} failed, 0x{:08X}", what, uint32_t(hr));
            return false;
        }

        std::wstring EndpointId(IMMDevice* endpoint)
        {
            LPWSTR id = nullptr;
            std::wstring text;
            if (SUCCEEDED(endpoint->GetId(&id)) && id)
                text = id;
            CoTaskMemFree(id);
            return text;
        }

        std::wstring DefaultEndpoint(IMMDeviceEnumerator* enumerator)
        {
            IMMDevice* endpoint = nullptr;
            if (FAILED(enumerator->GetDefaultAudioEndpoint(eRender, eConsole, &endpoint)))
                return {};
            std::wstring id = EndpointId(endpoint);
            endpoint->Release();
            return id;
        }

        void CloseDevice(Output& o)
        {
            if (o.client)
                o.client->Stop();
            if (o.render)
                o.render->Release();
            if (o.client)
                o.client->Release();
            o.render = nullptr;
            o.client = nullptr;
        }

        // Windows' default output, started. The first one that opens gives o.format its channels.
        bool OpenDevice(Output& o, uint32_t rate, std::string& error)
        {
            IMMDevice* endpoint = nullptr;
            HRESULT hr = o.enumerator->GetDefaultAudioEndpoint(eRender, eConsole, &endpoint);
            if (FAILED(hr))
                return Fail(error, "GetDefaultAudioEndpoint", hr);
            o.endpoint = EndpointId(endpoint);
            hr = endpoint->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, reinterpret_cast<void**>(&o.client));
            endpoint->Release();
            if (FAILED(hr))
                return Fail(error, "IAudioClient", hr);
            if (o.format.Format.nChannels == 0)
            {
                WAVEFORMATEX* mix = nullptr;
                hr = o.client->GetMixFormat(&mix);
                if (FAILED(hr))
                    return Fail(error, "GetMixFormat", hr);
                o.device.channels = mix->nChannels;
                o.device.deviceRate = mix->nSamplesPerSec;
                o.device.positions = mix->wFormatTag == WAVE_FORMAT_EXTENSIBLE
                                         ? reinterpret_cast<WAVEFORMATEXTENSIBLE*>(mix)->dwChannelMask
                                     : o.device.channels == 1 ? SPEAKER_FRONT_CENTER
                                                              : SPEAKER_FRONT_LEFT | SPEAKER_FRONT_RIGHT;
                CoTaskMemFree(mix);

                // Float at `rate` in the device's channel layout; Windows resamples to the device rate when they differ.
                WAVEFORMATEXTENSIBLE& format = o.format;
                format.Format.wFormatTag = WAVE_FORMAT_EXTENSIBLE;
                format.Format.nChannels = WORD(o.device.channels);
                format.Format.nSamplesPerSec = rate;
                format.Format.wBitsPerSample = 32;
                format.Format.nBlockAlign = WORD(o.device.channels * 4);
                format.Format.nAvgBytesPerSec = rate * format.Format.nBlockAlign;
                format.Format.cbSize = sizeof(WAVEFORMATEXTENSIBLE) - sizeof(WAVEFORMATEX);
                format.Samples.wValidBitsPerSample = 32;
                format.dwChannelMask = o.device.positions;
                format.SubFormat = KSDATAFORMAT_SUBTYPE_IEEE_FLOAT;
            }
            constexpr REFERENCE_TIME kBufferDuration = 20 * 10000; // 20 ms device buffer
            hr = o.client->Initialize(AUDCLNT_SHAREMODE_SHARED,
                AUDCLNT_STREAMFLAGS_EVENTCALLBACK | AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM | AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY,
                kBufferDuration, 0, &o.format.Format, nullptr);
            if (FAILED(hr))
                return Fail(error, "IAudioClient::Initialize", hr);
            UINT32 bufferFrames = 0;
            if (FAILED(hr = o.client->SetEventHandle(o.event)) || FAILED(hr = o.client->GetBufferSize(&bufferFrames)))
                return Fail(error, "SetEventHandle/GetBufferSize", hr);
            o.bufferFrames = bufferFrames;
            hr = o.client->GetService(IID_PPV_ARGS(&o.render));
            if (FAILED(hr))
                return Fail(error, "IAudioRenderClient", hr);
            hr = o.client->Start();
            if (FAILED(hr))
                return Fail(error, "IAudioClient::Start", hr);
            return true;
        }

        // One buffer of the title's sound to the device; false when the device no longer answers.
        bool Render(Output& o)
        {
            UINT32 padding = 0;
            if (FAILED(o.client->GetCurrentPadding(&padding)))
                return false;
            const uint32_t frames = o.bufferFrames - padding;
            if (frames == 0)
                return true;
            BYTE* data = nullptr;
            if (FAILED(o.render->GetBuffer(frames, &data)))
                return false;
            const size_t bytes = size_t(frames) * o.device.channels * sizeof(float);
            std::memset(data, 0, bytes);
            o.fill(reinterpret_cast<float*>(data), frames);
            // Muted here and not in Windows' mixer, which remembers a program's mute for its later runs.
            if (o.mute)
                std::memset(data, 0, bytes);
            return SUCCEEDED(o.render->ReleaseBuffer(frames, 0));
        }

        void RenderThread()
        {
            using Clock = std::chrono::steady_clock;
            CoInitializeEx(nullptr, COINIT_MULTITHREADED);
            SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_TIME_CRITICAL);
            // Windows' scheduling class for sound, where the system has it (above any other program's threads).
            using JoinClass = HANDLE(WINAPI*)(LPCWSTR, LPDWORD);
            if (HMODULE avrt = LoadLibraryW(L"avrt.dll"))
                if (const auto join = reinterpret_cast<JoinClass>(GetProcAddress(avrt, "AvSetMmThreadCharacteristicsW")))
                {
                    DWORD task = 0;
                    join(L"Pro Audio", &task);
                }
            Output& o = g_output;
            const uint32_t rate = o.format.Format.nSamplesPerSec;
            Clock::time_point nextCheck = Clock::now() + std::chrono::seconds(1);
            for (;;)
            {
                // The device tells every 10 ms that it wants sound; one that has been silent for half a second is gone.
                bool lost = WaitForSingleObject(o.event, 500) != WAIT_OBJECT_0 || !Render(o);
                if (!lost && Clock::now() >= nextCheck)
                {
                    nextCheck = Clock::now() + std::chrono::seconds(1);
                    const std::wstring now = DefaultEndpoint(o.enumerator);
                    lost = !now.empty() && now != o.endpoint;
                }
                if (!lost)
                    continue;

                // Unplugged, or another output chosen in Windows: the default device again. The title's sound is taken at
                // its own pace meanwhile, as its audio clock follows it.
                Log("Audio: the output device was lost or changed; opening Windows' default device");
                CloseDevice(o);
                std::vector<float> discarded(size_t(rate / 100) * o.device.channels);
                Clock::time_point pace = Clock::now(), nextTry = pace;
                for (std::string error; ;)
                {
                    if (Clock::now() >= nextTry)
                    {
                        if (OpenDevice(o, rate, error))
                            break;
                        CloseDevice(o);
                        nextTry = Clock::now() + std::chrono::seconds(1);
                    }
                    pace += std::chrono::milliseconds(10);
                    std::this_thread::sleep_until(pace);
                    o.fill(discarded.data(), rate / 100);
                }
                Log("Audio: the output device is open again");
                nextCheck = Clock::now() + std::chrono::seconds(1);
            }
        }
    }

    bool StartAudio(uint32_t rate, bool mute, AudioDevice& device, std::function<void(float* out, uint32_t frames)> fill,
                    std::string& error)
    {
        HRESULT hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        if (FAILED(hr) && hr != RPC_E_CHANGED_MODE)
            return Fail(error, "CoInitializeEx", hr);
        Output& o = g_output;
        hr = CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&o.enumerator));
        if (FAILED(hr))
            return Fail(error, "MMDeviceEnumerator", hr);
        o.event = CreateEventW(nullptr, FALSE, FALSE, nullptr);
        o.mute = mute;
        o.fill = std::move(fill);
        if (!OpenDevice(o, rate, error))
        {
            CloseDevice(o);
            return false;
        }
        o.device.bufferFrames = o.bufferFrames;
        // Muted in Windows' volume mixer, by the user or by a run of an earlier version with CB_AUDIO_MUTE=1.
        ISimpleAudioVolume* volume = nullptr;
        if (SUCCEEDED(o.client->GetService(IID_PPV_ARGS(&volume))))
        {
            BOOL muted = FALSE;
            if (SUCCEEDED(volume->GetMute(&muted)) && muted)
                Log("Audio: this program is muted in Windows' volume mixer: no sound until it is unmuted there");
            volume->Release();
        }
        device = o.device;
        std::thread(RenderThread).detach();
        return true;
    }
}
