// The console's 5.1 mix to the platform's output device (see host_output.h): a queue the render driver fills and the
// device's thread drains, mapped onto the device's speakers.

#include "audio/host_output.h"

#include "gpu/gpu.h"
#include "log.h"
#include "platform/platform.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <format>
#include <mutex>
#include <thread>
#include <vector>

namespace audio
{
    namespace
    {
        // Source speakers in render-driver order.
        namespace sp = platform::speaker;
        constexpr std::array<uint32_t, kChannels> kSourceSpeakers = {
            sp::kFrontLeft, sp::kFrontRight, sp::kFrontCenter, sp::kLowFrequency, sp::kBackLeft, sp::kBackRight,
        };
        constexpr uint32_t kQueueCapacity = kSampleRate / 2; // samples (0.5 s)

        struct Output
        {
            uint32_t deviceChannels = 0;
            uint32_t deviceMask = 0;
            uint32_t deviceRate = 0;
            uint32_t bufferFrames = 0;
            // matrix[device channel][source channel]
            std::vector<std::array<float, kChannels>> matrix;
            std::string mapping;
        };

        Output g_output;
        std::atomic<bool> g_active = false;
        std::mutex g_queueMutex;
        std::vector<float> g_queue = std::vector<float>(size_t(kQueueCapacity) * kChannels);
        uint32_t g_queueRead = 0, g_queueCount = 0; // in samples
        uint64_t g_dropped = 0;
        uint64_t g_underrun = 0;   // device samples played as silence because the queue ran dry (after the start)
        uint64_t g_played = 0;
        // The device starts, and starts again after the queue ran dry, with this much queued: a queue that is played as
        // soon as a frame is in it runs dry again at the next hitch.
        constexpr uint32_t kStartSamples = 6 * kFrameSamples;
        constexpr uint32_t kFadeSamples = 128;      // into and out of a gap, so that it does not click

        std::string SpeakerName(uint32_t speaker)
        {
            switch (speaker)
            {
            case sp::kFrontLeft: return "FL";
            case sp::kFrontRight: return "FR";
            case sp::kFrontCenter: return "FC";
            case sp::kLowFrequency: return "LFE";
            case sp::kBackLeft: return "BL";
            case sp::kBackRight: return "BR";
            case sp::kSideLeft: return "SL";
            case sp::kSideRight: return "SR";
            case sp::kBackCenter: return "BC";
            default: return std::format("0x{:X}", speaker);
            }
        }

        // Maps the 5.1 source onto the device's speakers. Speakers the device has are passed through unchanged (back
        // channels go to the side speakers when the device has no back pair). Missing speakers are folded down with
        // the ITU-R BS.775 coefficients (centre and surround at -3 dB into the front pair, LFE dropped).
        void BuildMatrix(Output& o)
        {
            std::vector<uint32_t> speakers;
            for (uint32_t bit = 1; bit != 0 && speakers.size() < o.deviceChannels; bit <<= 1)
                if (o.deviceMask & bit)
                    speakers.push_back(bit);
            while (speakers.size() < o.deviceChannels)
                speakers.push_back(0); // channels without a position stay silent
            o.matrix.assign(o.deviceChannels, {});
            auto index = [&](uint32_t speaker) -> int {
                for (size_t i = 0; i < speakers.size(); i++)
                    if (speakers[i] == speaker)
                        return int(i);
                return -1;
            };
            constexpr float kMinus3dB = 0.70710678f;
            const bool mono = o.deviceChannels == 1;
            for (uint32_t source = 0; source < kChannels; source++)
            {
                const uint32_t speaker = kSourceSpeakers[source];
                int target = index(speaker);
                if (target < 0 && speaker == sp::kBackLeft)
                    target = index(sp::kSideLeft);
                if (target < 0 && speaker == sp::kBackRight)
                    target = index(sp::kSideRight);
                if (target >= 0)
                {
                    o.matrix[target][source] = 1.0f;
                    continue;
                }
                if (speaker == sp::kLowFrequency)
                    continue;
                const int left = index(sp::kFrontLeft), right = index(sp::kFrontRight);
                const int center = mono ? 0 : -1;
                if (center >= 0)
                {
                    o.matrix[center][source] += speaker == sp::kFrontCenter ? 1.0f : kMinus3dB;
                    continue;
                }
                const bool toLeft = speaker == sp::kFrontCenter || speaker == sp::kBackLeft;
                const bool toRight = speaker == sp::kFrontCenter || speaker == sp::kBackRight;
                if (toLeft && left >= 0)
                    o.matrix[left][source] += kMinus3dB;
                if (toRight && right >= 0)
                    o.matrix[right][source] += kMinus3dB;
            }
            for (uint32_t d = 0; d < o.deviceChannels; d++)
            {
                std::string terms;
                for (uint32_t s = 0; s < kChannels; s++)
                    if (o.matrix[d][s] != 0.0f)
                        terms += std::format("{}{}{}", terms.empty() ? "" : "+",
                            o.matrix[d][s] == 1.0f ? "" : std::format("{:.3f}*", o.matrix[d][s]), SpeakerName(kSourceSpeakers[s]));
                o.mapping += std::format("{}{}={}", d ? " " : "", speakers[d] ? SpeakerName(speakers[d]) : "?",
                    terms.empty() ? "0" : terms);
            }
        }

        // The device's thread: `frames` frames of the queue, mapped onto its speakers.
        void Fill(float* out, uint32_t frames)
        {
            Output& o = g_output;
            static std::vector<float> source;
            {
                // Underruns play silence for the missing samples, faded into and out of.
                static bool playing = false;
                static uint32_t fadeIn = 0;                    // samples of the fade still to come
                static uint32_t fadeOut = 0;
                static std::array<float, kChannels> last{};    // the last sample played
                source.assign(size_t(frames) * kChannels, 0.0f);
                {
                    std::lock_guard lock(g_queueMutex);
                    if (!playing && g_queueCount >= kStartSamples)
                    {
                        playing = true;
                        fadeIn = kFadeSamples;
                    }
                    const uint32_t take = playing ? std::min(frames, g_queueCount) : 0;
                    for (uint32_t i = 0; i < take; i++)
                    {
                        const uint32_t slot = (g_queueRead + i) % kQueueCapacity;
                        std::memcpy(&source[size_t(i) * kChannels], &g_queue[size_t(slot) * kChannels], kChannels * sizeof(float));
                    }
                    g_queueRead = (g_queueRead + take) % kQueueCapacity;
                    g_queueCount -= take;
                    for (uint32_t i = 0; i < take && fadeIn > 0; i++, fadeIn--)
                        for (uint32_t c = 0; c < kChannels; c++)
                            source[size_t(i) * kChannels + c] *= 1.0f - float(fadeIn) / kFadeSamples;
                    if (take > 0)
                        std::memcpy(last.data(), &source[size_t(take - 1) * kChannels], sizeof(last));
                    if (g_played > 0 && take < frames)
                    {
                        // Every gap can be heard: logged with its time (the first 200).
                        static uint32_t logged = 0;
                        if (playing)
                        {
                            if (logged++ < 200)
                                Log("Audio: host underrun at {:.3f} s of output", double(g_played) / kSampleRate);
                            playing = false;
                            fadeOut = kFadeSamples;
                        }
                        for (uint32_t i = take; i < frames && fadeOut > 0; i++, fadeOut--)
                            for (uint32_t c = 0; c < kChannels; c++)
                                source[size_t(i) * kChannels + c] = last[c] * float(fadeOut) / kFadeSamples;
                        g_underrun += frames - take;
                    }
                    // The first sound (the boot animation's): when it reaches the device, on the frames' clock (its
                    // picture's sync).
                    static bool heard = false;
                    for (uint32_t i = 0; !heard && i < take * kChannels; i++)
                        if (std::abs(source[i]) > 0.001f)
                        {
                            heard = true;
                            Log("Audio: first sound at {:.3f} s of output (vblank {}, frame {})",
                                double(g_played + i / kChannels) / kSampleRate, gpu::VblankCount(), gpu::SwapCount());
                        }
                    g_played += take;
                    // Every 10 s of output: queue level, silence inserted, samples dropped.
                    static uint64_t nextReport = 10 * kSampleRate;
                    if (g_played >= nextReport)
                    {
                        nextReport += 10 * kSampleRate;
                        Log("Audio: host output: {} samples queued, {} underrun and {} dropped samples so far",
                            g_queueCount, g_underrun, g_dropped);
                    }
                }
                // The channels a device lacks are added to the ones it has, which can pass full scale: turned down at once
                // where they do, and back up over about 0.1 s.
                static float gain = 1.0f;
                for (uint32_t i = 0; i < frames; i++)
                {
                    const float* in = &source[size_t(i) * kChannels];
                    float peak = 0.0f;
                    for (uint32_t d = 0; d < o.deviceChannels; d++)
                    {
                        float v = 0.0f;
                        for (uint32_t s = 0; s < kChannels; s++)
                            v += o.matrix[d][s] * in[s];
                        out[size_t(i) * o.deviceChannels + d] = v;
                        peak = std::max(peak, std::abs(v));
                    }
                    gain += (1.0f - gain) * (10.0f / kSampleRate);
                    if (peak * gain > 1.0f)
                        gain = 1.0f / peak;
                    for (uint32_t d = 0; gain < 1.0f && d < o.deviceChannels; d++)
                        out[size_t(i) * o.deviceChannels + d] *= gain;
                }
            }
        }

    }

    bool StartHostOutput()
    {
        // CB_AUDIO=0 never opens a device; CB_AUDIO=1 opens one even in headless runs.
        const char* setting = std::getenv("CB_AUDIO");
        const char* headless = std::getenv("CB_HEADLESS");
        const bool forced = setting && setting[0] == '1';
        if ((setting && setting[0] == '0') || (!forced && headless && headless[0] == '1'))
        {
            Log("Audio: host output off ({}); the audio clock runs from a timer", setting && setting[0] == '0' ? "CB_AUDIO=0" : "headless");
            return false;
        }
        // CB_AUDIO_MUTE=1 (tests): the stream runs with the device's timing but gives it silence, so
        // measurements do not play through the speakers. Nothing else changes.
        const char* mute = std::getenv("CB_AUDIO_MUTE");
        const bool muted = mute && mute[0] == '1';
        Output& o = g_output;
        // The matrix is built from the device StartAudio reports; until it is (g_active), the device plays the
        // silence the platform hands Fill.
        platform::AudioDevice device;
        std::string error;
        if (!platform::StartAudio(kSampleRate, muted, device,
                                  [](float* out, uint32_t frames) {
                                      if (g_active)
                                          Fill(out, frames);
                                  },
                                  error))
        {
            Log("Audio: no host output ({}); the audio clock runs from a timer", error);
            return false;
        }
        o.deviceChannels = device.channels;
        o.deviceMask = device.positions;
        o.deviceRate = device.deviceRate;
        o.bufferFrames = device.bufferFrames;
        BuildMatrix(o);
        if (muted)
            Log("Audio: host output muted (CB_AUDIO_MUTE=1)");
        g_active = true;
        Log("Audio: host output {}", DescribeHostOutput());
        return true;
    }

    bool HostOutputActive()
    {
        return g_active;
    }

    void QueueHostSamples(const float* interleaved, uint32_t samples)
    {
        if (!g_active)
            return;
        std::lock_guard lock(g_queueMutex);
        for (uint32_t i = 0; i < samples; i++)
        {
            if (g_queueCount == kQueueCapacity)
            {
                static uint32_t logged = 0;
                if (logged++ < 200)
                    Log("Audio: host queue full at {:.3f} s of output: {} samples dropped", double(g_played) / kSampleRate,
                        samples - i);
                g_dropped += samples - i;
                return;
            }
            const uint32_t slot = (g_queueRead + g_queueCount) % kQueueCapacity;
            std::memcpy(&g_queue[size_t(slot) * kChannels], interleaved + size_t(i) * kChannels, kChannels * sizeof(float));
            g_queueCount++;
        }
    }

    uint32_t QueuedHostSamples()
    {
        std::lock_guard lock(g_queueMutex);
        return g_queueCount;
    }

    std::string DescribeHostOutput()
    {
        const Output& o = g_output;
        return std::format("{} channel(s) (mask 0x{:X}), device rate {} Hz (48 kHz converted by Windows: {}), buffer {} "
            "samples; mapping {}", o.deviceChannels, o.deviceMask, o.deviceRate, o.deviceRate != kSampleRate ? "yes" : "no",
            o.bufferFrames, o.mapping);
    }
}
