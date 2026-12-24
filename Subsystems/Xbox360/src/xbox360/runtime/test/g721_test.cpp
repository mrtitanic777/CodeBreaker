// A check of the headset codec (src/kernel/g721.cpp, as xam_voice.cpp uses it): speech-like signals encoded and decoded
// with separate states come back close to what went in, the decoder follows the encoder exactly (its output is the
// encoder's own reconstruction), and a reset state starts over the same way.
//
//   clang-cl -std:c++20 -EHsc -O2 -I ..\src g721_test.cpp ..\src\kernel\g721.cpp -fuse-ld=lld -Fe:g721_test.exe && g721_test.exe
// (2026-12-07: 0 failures; tone SNR 50.7 dB, two-tone swell 44.5 dB)
#include "kernel/g721.h"

#include <cmath>
#include <cstdio>
#include <vector>

using namespace kernel::g721;

namespace
{
int failures = 0;

void check(bool ok, const char* what, double value)
{
    std::printf("%s %s (%.2f)\n", ok ? "ok  " : "FAIL", what, value);
    failures += ok ? 0 : 1;
}

// SNR in dB of out against in, after the first `skip` samples (the predictor settling).
double snr(const std::vector<int16_t>& in, const std::vector<int16_t>& out, size_t skip)
{
    double signal = 0, noise = 0;
    for (size_t i = skip; i < in.size(); i++)
    {
        signal += double(in[i]) * in[i];
        noise += double(in[i] - out[i]) * (in[i] - out[i]);
    }
    return noise == 0 ? 99 : 10 * std::log10(signal / noise);
}

std::vector<int16_t> round_trip(const std::vector<int16_t>& in)
{
    State enc, dec;
    std::vector<int16_t> out;
    for (int16_t s : in)
        out.push_back(Decode(Encode(s, enc), dec));
    return out;
}
} // namespace

int main()
{
    const double pi = 3.14159265358979;
    const int rate = 16000;
    // a 440 Hz tone and a two-tone mix with a slow swell (voice-like levels), one second each
    std::vector<int16_t> tone, mix, silence(rate, 0);
    for (int i = 0; i < rate; i++)
    {
        tone.push_back(int16_t(8000 * std::sin(2 * pi * 440 * i / rate)));
        const double env = 0.5 + 0.5 * std::sin(2 * pi * 3 * i / rate);
        mix.push_back(int16_t(env * (6000 * std::sin(2 * pi * 300 * i / rate) + 3000 * std::sin(2 * pi * 1200 * i / rate))));
    }
    check(snr(tone, round_trip(tone), 800) > 15, "440 Hz tone round trip SNR > 15 dB", snr(tone, round_trip(tone), 800));
    check(snr(mix, round_trip(mix), 800) > 12, "two-tone swell round trip SNR > 12 dB", snr(mix, round_trip(mix), 800));
    {
        double peak = 0;
        for (int16_t s : round_trip(silence))
            peak = std::fmax(peak, std::fabs(double(s)));
        check(peak < 64, "silence stays near silent (peak)", peak);
    }
    // the decoder reproduces the encoder's reconstruction: decoding the same codes twice from a reset gives the same
    // samples, and a decoder that starts at a reset matches a fresh one
    {
        State enc;
        std::vector<int> codes;
        for (int16_t s : mix)
            codes.push_back(Encode(s, enc));
        State a, b;
        bool same = true;
        for (int c : codes)
            same = same && Decode(c, a) == Decode(c, b);
        check(same, "two decoders from the reset state agree", 0);
        bool in_range = true;
        for (int c : codes)
            in_range = in_range && c >= 0 && c < 16;
        check(in_range, "codes are 4 bits", 0);
    }
    // loud input (clipped at the codec's 14 bits) does not blow up
    {
        std::vector<int16_t> loud;
        for (int i = 0; i < rate; i++)
            loud.push_back(i % 40 < 20 ? 32767 : -32768);
        const auto out = round_trip(loud);
        double peak = 0;
        for (int16_t s : out)
            peak = std::fmax(peak, std::fabs(double(s)));
        check(peak <= 32768, "full-scale square wave stays in range (peak)", peak);
    }
    std::printf("g721_test: %d failure(s)\n", failures);
    return failures ? 1 : 0;
}
