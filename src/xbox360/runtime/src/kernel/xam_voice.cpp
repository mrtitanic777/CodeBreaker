// XAM voice (headset) and Kinect (NUI) exports. The PC's microphone and speakers are user 0's headset; no Kinect is
// attached.

#include "kernel/kernel.h"
#include "kernel/g721.h"
#include "pool.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <mmsystem.h>

#include <algorithm>
#include <atomic>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <map>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

namespace
{
    // Voice objects (XamVoiceCreate): opaque to the title, a zeroed kernel-pool block per object.
    constexpr uint32_t kVoiceObjectSize = 0x40;
    constexpr DWORD kRate = 16000;            // XHV2's voice rate (its detector's 16000)
    constexpr size_t kBlock = 320;            // 20 ms, XHV2's frame
    constexpr size_t kMaxQueued = kRate / 5;  // OURS: at most 200 ms of microphone or speaker audio waits

    // XHV2's voice detector (Minecraft 0x82935B..., XAM 0x81A47428; Native's voice.cpp has the same port): after a
    // microphone packet is decoded, the mean |sample| against 600 (300 while talking) with 500 ms of hangover; a talk
    // spurt's start, or 30 s of talking, resets the capture codec's state to 0x81652AE0 (g721::State{}). The encoder
    // here runs the same detector on what the title will decode, so both reset together.
    struct Detector
    {
        uint32_t talking = 0;
        int32_t threshold = 600, hang = 0;
        uint32_t talkTime = 0;
        bool Frame(const int16_t* pcm, size_t n)   // true: the codec state starts again
        {
            const uint32_t was = talking;
            uint64_t sum = 0;
            for (size_t i = 0; i < n; i++)
                sum += uint64_t(std::abs(int32_t(pcm[i])));
            talking = n && uint32_t(threshold) < sum / n ? 1 : 0;
            const int32_t ms = int32_t(uint32_t(n) * 1000 / kRate);
            if (talking == 1)
                hang = 500, threshold = 300;
            else if (hang < 1)
                threshold = 600;
            else
                talking = 1, hang -= ms;
            const bool reset = (talking == 1 && was == 0) || talkTime > 30000;
            if (reset)
                talkTime = 0;
            if (talking == 1)
                talkTime += uint32_t(ms);
            return reset;
        }
    };

    // A headset (XVoiced, the kernel's driver; its XVoicedSubmitPacket read in the 9328 kernel 0x8010F5E0): packets
    // the title hands in are 0x18 bytes, big-endian: +0 status (0x103 pending, 0 done), +4 bytes done, +8 the buffer,
    // +0xC its length, +0x10 cleared, +0x14 the format (1 or 2; Minecraft's XHV2 sets 1: G.721, two codes a byte;
    // 2: TODO, refused as no device does). Kind 1 = to fill from the microphone, kind 0 = to play.
    struct Voice
    {
        uint32_t user = 0;
        bool headset = false;               // the PC's microphone and speakers (user 0's)
        std::deque<uint32_t> micPackets;
        kernel::g721::State encoder, mirror, speaker;
        Detector detector;
    };
    std::mutex g_voiceMutex;
    std::map<uint32_t, Voice> g_voices;

    bool IsVoice(uint32_t voice)
    {
        std::lock_guard lock(g_voiceMutex);
        return g_voices.count(voice) != 0;
    }

    // The PC's audio (OURS): waveIn / waveOut at 16 kHz mono 16-bit, polled by one thread every 5 ms.
    struct Audio
    {
        HWAVEIN in = nullptr;
        HWAVEOUT out = nullptr;
        std::vector<std::vector<int16_t>> inBuffers;
        std::vector<WAVEHDR> inHeaders;
        std::deque<int16_t> captured;
        struct Played
        {
            std::vector<int16_t> pcm;
            WAVEHDR header{};
        };
        std::deque<std::unique_ptr<Played>> playing;
        size_t playingSamples = 0;
        bool started = false;
    };
    Audio g_audio;

    WAVEFORMATEX VoiceFormat()
    {
        WAVEFORMATEX f{};
        f.wFormatTag = WAVE_FORMAT_PCM;
        f.nChannels = 1;
        f.nSamplesPerSec = kRate;
        f.wBitsPerSample = 16;
        f.nBlockAlign = 2;
        f.nAvgBytesPerSec = kRate * 2;
        return f;
    }

    // Completes the microphone packets that have their audio (g_voiceMutex held).
    void ServeMicrophone()
    {
        auto& mem = guest::g_memory;
        for (auto& [handle, v] : g_voices)
            while (v.headset && !v.micPackets.empty())
            {
                const uint32_t p = v.micPackets.front();
                const uint32_t bytes = mem.Read32(p + 0xC);
                const size_t samples = size_t(bytes) * 2;
                if (g_audio.captured.size() < samples)
                    return;
                v.micPackets.pop_front();
                uint8_t* out = mem.Translate(mem.Read32(p + 8));
                std::vector<int16_t> decoded(samples);
                for (size_t i = 0; i < samples; i++)
                {
                    const int code = kernel::g721::Encode(g_audio.captured.front(), v.encoder);
                    g_audio.captured.pop_front();
                    decoded[i] = kernel::g721::Decode(code, v.mirror);
                    if (i & 1)
                        out[i / 2] = uint8_t(out[i / 2] | code << 4);
                    else
                        out[i / 2] = uint8_t(code);
                }
                if (v.detector.Frame(decoded.data(), samples))
                    v.encoder = v.mirror = {};
                mem.Write32(p + 4, bytes);
                std::atomic_thread_fence(std::memory_order_release);
                mem.Write32(p + 0, 0);   // done: XHV2 polls it
            }
    }

    void AudioThread()
    {
        for (;;)
        {
            Sleep(5);
            std::lock_guard lock(g_voiceMutex);
            for (size_t i = 0; g_audio.in && i < g_audio.inHeaders.size(); i++)
            {
                WAVEHDR& h = g_audio.inHeaders[i];
                if (!(h.dwFlags & WHDR_DONE))
                    continue;
                const auto* pcm = reinterpret_cast<const int16_t*>(h.lpData);
                g_audio.captured.insert(g_audio.captured.end(), pcm, pcm + h.dwBytesRecorded / 2);
                h.dwFlags &= ~WHDR_DONE;
                h.dwBytesRecorded = 0;
                waveInAddBuffer(g_audio.in, &h, sizeof(h));
            }
            while (g_audio.captured.size() > kMaxQueued)
                g_audio.captured.pop_front();   // nothing asked for it: the newest is kept
            ServeMicrophone();
            while (!g_audio.playing.empty() && (g_audio.playing.front()->header.dwFlags & WHDR_DONE))
            {
                waveOutUnprepareHeader(g_audio.out, &g_audio.playing.front()->header, sizeof(WAVEHDR));
                g_audio.playingSamples -= g_audio.playing.front()->pcm.size();
                g_audio.playing.pop_front();
            }
        }
    }

    // The PC's microphone and speakers, opened once (g_voiceMutex held): false without a microphone.
    bool OpenAudio()
    {
        if (g_audio.started)
            return g_audio.in != nullptr;
        g_audio.started = true;
        WAVEFORMATEX f = VoiceFormat();
        if (waveInOpen(&g_audio.in, WAVE_MAPPER, &f, 0, 0, CALLBACK_NULL) != MMSYSERR_NOERROR)
        {
            g_audio.in = nullptr;
            Log("XamVoice: no microphone: no headset");
            return false;
        }
        g_audio.inBuffers.assign(8, std::vector<int16_t>(kBlock));
        g_audio.inHeaders.assign(8, WAVEHDR{});
        for (size_t i = 0; i < 8; i++)
        {
            WAVEHDR& h = g_audio.inHeaders[i];
            h.lpData = reinterpret_cast<LPSTR>(g_audio.inBuffers[i].data());
            h.dwBufferLength = DWORD(kBlock * 2);
            waveInPrepareHeader(g_audio.in, &h, sizeof(h));
            waveInAddBuffer(g_audio.in, &h, sizeof(h));
        }
        waveInStart(g_audio.in);
        // NATIVE_DASH_VOICE_SILENT (the dashboard's test switch): nothing is played.
        if (!std::getenv("NATIVE_DASH_VOICE_SILENT") &&
            waveOutOpen(&g_audio.out, WAVE_MAPPER, &f, 0, 0, CALLBACK_NULL) != MMSYSERR_NOERROR)
            g_audio.out = nullptr;
        std::thread(AudioThread).detach();
        Log("XamVoice: the PC's microphone{} are user 0's headset", g_audio.out ? " and speakers" : "");
        return true;
    }

    // A speaker packet's audio to the PC's speakers (g_voiceMutex held).
    void Play(Voice& v, uint32_t p)
    {
        auto& mem = guest::g_memory;
        const uint32_t bytes = mem.Read32(p + 0xC);
        if (!g_audio.out || !bytes || g_audio.playingSamples > kMaxQueued)
            return;   // OURS: past 200 ms waiting, a packet is dropped rather than heard late
        const uint8_t* in = mem.Translate(mem.Read32(p + 8));
        auto played = std::make_unique<Audio::Played>();
        played->pcm.resize(size_t(bytes) * 2);
        for (size_t i = 0; i < played->pcm.size(); i++)
            played->pcm[i] = kernel::g721::Decode(i & 1 ? in[i / 2] >> 4 : in[i / 2] & 0xF, v.speaker);
        played->header.lpData = reinterpret_cast<LPSTR>(played->pcm.data());
        played->header.dwBufferLength = DWORD(played->pcm.size() * 2);
        waveOutPrepareHeader(g_audio.out, &played->header, sizeof(WAVEHDR));
        waveOutWrite(g_audio.out, &played->header, sizeof(WAVEHDR));
        g_audio.playingSamples += played->pcm.size();
        g_audio.playing.push_back(std::move(played));
    }
}

// HRESULT XamVoiceCreate(DWORD UserIndex, DWORD MaxAttachedPackets, PVOID* Voice)
// XHV2's LocalTalkerRegister calls it for a user's controller port. The XDK says IsHeadsetPresent becomes valid only
// some time after RegisterLocalTalker succeeds, so creating the voice object does not depend on a headset; headset
// presence is asked separately (XamVoiceHeadsetPresent). The title tests the result as an HRESULT.
GUEST_IMPORT(XamVoiceCreate)
{
    auto& mem = guest::g_memory;
    const uint32_t user = ctx.r3.u32;
    const uint32_t voicePtr = ctx.r5.u32;
    if (voicePtr == 0)
        Fatal("XamVoiceCreate(user {}, {} packets, {:08X}): unexpected arguments", user, ctx.r4.u32, voicePtr);
    if (user >= 4 || !kernel::UserSignedIn(user))
    {
        // A controller nobody is signed in on (a guest, or a player who signed out): HRESULT_FROM_WIN32(ERROR_NO_SUCH_USER).
        Log("XamVoiceCreate(user {}): not signed in: ERROR_NO_SUCH_USER", user);
        mem.Write32(voicePtr, 0);
        ctx.r3.u64 = 0x80070525;
        return;
    }
    const uint32_t voice = KernelPool().Allocate(kVoiceObjectSize);
    if (voice == 0)
        Fatal("XamVoiceCreate: kernel pool exhausted");
    {
        std::lock_guard lock(g_voiceMutex);
        Voice& v = g_voices[voice];
        v.user = user;
        // The PC has one microphone: user 0's headset (OURS).
        v.headset = user == 0 && OpenAudio();
    }
    mem.Write32(voicePtr, voice);
    ctx.r3.u64 = 0; // S_OK
}

// BOOL XamVoiceHeadsetPresent(PVOID Voice): user 0's voice has the PC's microphone as its headset (OURS: one
// microphone, one headset); the others have none.
GUEST_IMPORT(XamVoiceHeadsetPresent)
{
    std::lock_guard lock(g_voiceMutex);
    const auto it = g_voices.find(ctx.r3.u32);
    if (it == g_voices.end())
        Fatal("XamVoiceHeadsetPresent({:08X}): not a voice object", ctx.r3.u32);
    ctx.r3.u64 = it->second.headset ? 1 : 0;
}

// HRESULT XamVoiceSubmitPacket(PVOID Voice, DWORD Kind, PVOID Packet) (XAM 0x816FB498 -> XVoicedSubmitPacket, read in
// the 9328 kernel 0x8010F5E0): the packet is marked pending (+0 0x103, +4 and +0x10 0) and queued, kind 1 to be filled
// from the microphone (XHV2 MPpSubmitMicPacket), kind 0 to be played (MPpSubmitCodecPacket); XHV2 polls +0. A format
// (+0x14) other than 1 or 2 is the driver's assertion. Here a played packet is done at once (as the driver's answer
// for a process without voice: +4 = its length, +0 0); a microphone packet when 20 ms blocks of the microphone have
// filled it (ServeMicrophone). Without a headset: HRESULT_FROM_WIN32(ERROR_DEVICE_NOT_CONNECTED) (the driver's
// 0xD000009D for no device is an NTSTATUS; XHV2 tests only the sign and marks the packet failed itself).
GUEST_IMPORT(XamVoiceSubmitPacket)
{
    auto& mem = guest::g_memory;
    const uint32_t kind = ctx.r4.u32, p = ctx.r5.u32;
    std::lock_guard lock(g_voiceMutex);
    const auto it = g_voices.find(ctx.r3.u32);
    if (it == g_voices.end() || p == 0)
        Fatal("XamVoiceSubmitPacket({:08X}, {}, {:08X}): not a voice object", ctx.r3.u32, kind, p);
    Voice& v = it->second;
    const uint32_t format = mem.Read32(p + 0x14);
    if (!v.headset || format != 1)
    {
        if (v.headset)
        {
            static bool told = false;
            if (!told)
                told = true, Log("XamVoiceSubmitPacket: format {} (TODO): refused", format);
        }
        ctx.r3.u64 = 0x8007048F;
        return;
    }
    mem.Write32(p + 4, 0);
    mem.Write32(p + 0x10, 0);
    if (kind == 0)
    {
        Play(v, p);
        mem.Write32(p + 4, mem.Read32(p + 0xC));
        mem.Write32(p + 0, 0);
    }
    else
    {
        mem.Write32(p + 0, 0x103);
        v.micPackets.push_back(p);
    }
    ctx.r3.u64 = 0;
}

// HRESULT XamVoiceClose(PVOID Voice): its microphone packets still pending are left so (XVoicedClose: TODO).
GUEST_IMPORT(XamVoiceClose)
{
    const uint32_t voice = ctx.r3.u32;
    {
        std::lock_guard lock(g_voiceMutex);
        if (!g_voices.erase(voice))
            Fatal("XamVoiceClose({:08X}): not a voice object", voice);
    }
    KernelPool().Free(voice);
    ctx.r3.u64 = 0;
}

// BOOL XamVoiceIsActiveProcess(): whether this process owns voice chat. Without Xbox LIVE party chat nothing takes
// voice away from the title, so it does. (Xenia's netplay fork answers FALSE to skip XHV2's voice paths; in TU46
// the answer only routes talker output: XHVEngineSetLocalTalkerOutput, RemoteTalkerSetOutputVolumes,
// LTpUpdateVoiceSettings.)
GUEST_IMPORT(XamVoiceIsActiveProcess)
{
    ctx.r3.u64 = 1;
}

// DWORD XamVoiceGetMicArrayStatus() (ordinal 792; XAM 0x816FBBE8): the Kinect microphone array's state. XAM answers 2
// while the array was never initialised (its status word 0x81AACBF0 is 0), else 1 or 0 from a second status word
// (0x81AACBF8, set while the array runs). Without a Kinect nothing initialises it: 2, "no array".
GUEST_IMPORT(XamVoiceGetMicArrayStatus)
{
    ctx.r3.u64 = 2;
}

// HRESULT XamVoiceGetDirectionalData(PVOID Voice, float* Direction) (ordinal 794; XAM 0x816FB450 hands the voice
// device to the XVoiced driver): the direction a talker's voice comes from, which only the Kinect's array can tell.
// XHV2 (0x81A47380) tests the result for a negative value and, then, reports no direction (a NULL pointer to its
// callback), so the failing answer is an HRESULT: the one XamVoiceSubmitPacket gives without a device, HRESULT_FROM_WIN32(
// ERROR_DEVICE_NOT_CONNECTED), whose exact value is unverified (XVoiced is not among the references). *Direction is
// left alone.
GUEST_IMPORT(XamVoiceGetDirectionalData)
{
    if (!IsVoice(ctx.r3.u32))
        Fatal("XamVoiceGetDirectionalData({:08X}, {:08X}): not a voice object", ctx.r3.u32, ctx.r4.u32);
    ctx.r3.u64 = 0x8007048F;
}

PPC_FUNC(__imp__XamVoiceGetMicArrayStatus);
PPC_FUNC(__imp__XamVoiceGetDirectionalData);
namespace
{
    kernel::DynamicExportRegistrar g_voiceGetMicArrayStatus("xam.xex", 792, __imp__XamVoiceGetMicArrayStatus);
    kernel::DynamicExportRegistrar g_voiceGetDirectionalData("xam.xex", 794, __imp__XamVoiceGetDirectionalData);
}

// DWORD XamNuiGetDeviceStatus(PNUI_DEVICE_STATUS Status): 24-byte status, zeroed first. No Kinect sensor: every
// field stays 0. The title (XNuiGetHardwareStatus) reads only the status word at +0xC and ignores the result;
// 0xC0050006 is what Xenia's netplay fork returns without a sensor.
GUEST_IMPORT(XamNuiGetDeviceStatus)
{
    std::memset(guest::g_memory.Translate(ctx.r3.u32), 0, 24);
    ctx.r3.u64 = 0xC0050006;
}
