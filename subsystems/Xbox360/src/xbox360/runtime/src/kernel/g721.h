#pragma once

// The voice headset's codec: G.721 (G.726 at 32 kbit/s) ADPCM, 4 bits a sample, as XHV2 decodes a headset's
// microphone packets and encodes its speaker packets (XAM 17559 0x81A45DE8, the title's own copy in Minecraft
// 0x829342D0): linear samples in and out as 16-bit (the codec works on 14 bits: the input >> 2, clamped to +-7880 as
// 0x81A45DE8 clamps it; the output << 2). Its tables (0x81A98150 _dqlntab, 0x81A98170 _fitab, 0x81A98180 _witab, the
// quantizer's -124 / 80 / 178 / 246 / 300 / 349 / 400) and its reset state (0x81652AE0: yl 34816, yu 544, dq and sr 32,
// the rest 0) are ITU G.721's, so this is the ITU reference algorithm (Sun's public-domain g72x.c / g721.c), packed two
// codes a byte, the first in the low nibble (0x81A45DE8).

#include <cstdint>

namespace kernel::g721
{
    struct State
    {
        int32_t yl = 34816;
        int16_t yu = 544, dms = 0, dml = 0, ap = 0;
        int16_t a[2]{}, b[6]{}, pk[2]{};
        int16_t dq[6]{ 32, 32, 32, 32, 32, 32 };
        int16_t sr[2]{ 32, 32 };
        int8_t td = 0;
    };

    // One 16-bit sample -> a 4-bit code (the state moves on as the decoder's will).
    int Encode(int16_t sample, State& s);
    // One 4-bit code -> a 16-bit sample.
    int16_t Decode(int code, State& s);
}
