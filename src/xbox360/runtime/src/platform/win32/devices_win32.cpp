// platform.h's controllers (XInput) and sound (WASAPI) on Windows.
#include "platform/platform.h"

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
#include <thread>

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
            IAudioClient* client = nullptr;
            IAudioRenderClient* render = nullptr;
            HANDLE event = nullptr;
            AudioDevice device;
            std::function<void(float*, uint32_t)> fill;
        };
        Output g_output;

        void RenderThread()
        {
            SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_TIME_CRITICAL);
            Output& o = g_output;
            for (;;)
            {
                WaitForSingleObject(o.event, INFINITE);
                UINT32 padding = 0;
                if (FAILED(o.client->GetCurrentPadding(&padding)))
                    continue;
                const uint32_t frames = o.device.bufferFrames - padding;
                if (frames == 0)
                    continue;
                BYTE* data = nullptr;
                if (FAILED(o.render->GetBuffer(frames, &data)))
                    continue;
                std::memset(data, 0, size_t(frames) * o.device.channels * sizeof(float));
                o.fill(reinterpret_cast<float*>(data), frames);
                o.render->ReleaseBuffer(frames, 0);
            }
        }

        bool Fail(std::string& error, const char* what, HRESULT hr)
        {
            error = std::format("{} failed, 0x{:08X}", what, uint32_t(hr));
            return false;
        }
    }

    bool StartAudio(uint32_t rate, bool mute, AudioDevice& device, std::function<void(float* out, uint32_t frames)> fill,
                    std::string& error)
    {
        HRESULT hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        if (FAILED(hr) && hr != RPC_E_CHANGED_MODE)
            return Fail(error, "CoInitializeEx", hr);
        IMMDeviceEnumerator* enumerator = nullptr;
        hr = CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&enumerator));
        if (FAILED(hr))
            return Fail(error, "MMDeviceEnumerator", hr);
        IMMDevice* endpoint = nullptr;
        hr = enumerator->GetDefaultAudioEndpoint(eRender, eConsole, &endpoint);
        enumerator->Release();
        if (FAILED(hr))
            return Fail(error, "GetDefaultAudioEndpoint", hr);
        Output& o = g_output;
        hr = endpoint->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, reinterpret_cast<void**>(&o.client));
        endpoint->Release();
        if (FAILED(hr))
            return Fail(error, "IAudioClient", hr);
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
        WAVEFORMATEXTENSIBLE format{};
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
        constexpr REFERENCE_TIME kBufferDuration = 20 * 10000; // 20 ms device buffer
        hr = o.client->Initialize(AUDCLNT_SHAREMODE_SHARED,
            AUDCLNT_STREAMFLAGS_EVENTCALLBACK | AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM | AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY,
            kBufferDuration, 0, &format.Format, nullptr);
        if (FAILED(hr))
            return Fail(error, "IAudioClient::Initialize", hr);
        o.event = CreateEventW(nullptr, FALSE, FALSE, nullptr);
        UINT32 bufferFrames = 0;
        if (FAILED(hr = o.client->SetEventHandle(o.event)) || FAILED(hr = o.client->GetBufferSize(&bufferFrames)))
            return Fail(error, "SetEventHandle/GetBufferSize", hr);
        o.device.bufferFrames = bufferFrames;
        hr = o.client->GetService(IID_PPV_ARGS(&o.render));
        if (FAILED(hr))
            return Fail(error, "IAudioRenderClient", hr);
        if (mute)
        {
            ISimpleAudioVolume* volume = nullptr;
            if (SUCCEEDED(o.client->GetService(IID_PPV_ARGS(&volume))))
            {
                volume->SetMute(TRUE, nullptr);
                volume->Release();
            }
        }
        o.fill = std::move(fill);
        std::thread(RenderThread).detach();
        hr = o.client->Start();
        if (FAILED(hr))
            return Fail(error, "IAudioClient::Start", hr);
        device = o.device;
        return true;
    }
}
