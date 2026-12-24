// G.721 ADPCM: see kernel/g721.h. The ITU reference algorithm (Sun Microsystems' public-domain g72x.c / g721.c).

#include "kernel/g721.h"

#include <algorithm>
#include <cstdlib>

namespace kernel::g721
{
    namespace
    {
        constexpr int16_t kPower2[15] = { 1, 2, 4, 8, 0x10, 0x20, 0x40, 0x80, 0x100, 0x200, 0x400, 0x800, 0x1000, 0x2000, 0x4000 };
        constexpr int16_t kQuantizer[7] = { -124, 80, 178, 246, 300, 349, 400 };
        constexpr int16_t kDqln[16] = { -2048, 4, 135, 213, 273, 323, 373, 425, 425, 373, 323, 273, 213, 135, 4, -2048 };
        constexpr int16_t kWi[16] = { -12, 18, 41, 64, 112, 198, 355, 1122, 1122, 355, 198, 112, 64, 41, 18, -12 };
        constexpr int16_t kFi[16] = { 0, 0, 0, 0x200, 0x200, 0x200, 0x600, 0xE00, 0xE00, 0x600, 0x200, 0x200, 0x200, 0, 0, 0 };

        int Quan(int value, const int16_t* table, int size)
        {
            int i = 0;
            while (i < size && value >= table[i])
                i++;
            return i;
        }

        int Fmult(int an, int srn)
        {
            const int16_t anmag = int16_t(an > 0 ? an : (-an) & 0x1FFF);
            const int16_t anexp = int16_t(Quan(anmag, kPower2, 15) - 6);
            const int16_t anmant = int16_t(anmag == 0 ? 32 : anexp >= 0 ? anmag >> anexp : anmag << -anexp);
            const int16_t wanexp = int16_t(anexp + ((srn >> 6) & 0xF) - 13);
            const int16_t wanmant = int16_t((anmant * (srn & 077) + 0x30) >> 4);
            const int16_t r = int16_t(wanexp >= 0 ? (wanmant << wanexp) & 0x7FFF : wanmant >> -wanexp);
            return (an ^ srn) < 0 ? -r : r;
        }

        int PredictorZero(const State& s)
        {
            int sezi = Fmult(s.b[0] >> 2, s.dq[0]);
            for (int i = 1; i < 6; i++)
                sezi += Fmult(s.b[i] >> 2, s.dq[i]);
            return sezi;
        }

        int PredictorPole(const State& s) { return Fmult(s.a[1] >> 2, s.sr[1]) + Fmult(s.a[0] >> 2, s.sr[0]); }

        int StepSize(const State& s)
        {
            if (s.ap >= 256)
                return s.yu;
            int y = s.yl >> 6;
            const int dif = s.yu - y;
            const int al = s.ap >> 2;
            if (dif > 0)
                y += (dif * al) >> 6;
            else if (dif < 0)
                y += (dif * al + 0x3F) >> 6;
            return y;
        }

        int Quantize(int d, int y)
        {
            const int16_t dqm = int16_t(std::abs(d));
            const int16_t exp = int16_t(Quan(dqm >> 1, kPower2, 15));
            const int16_t mant = int16_t(((dqm << 7) >> exp) & 0x7F);
            const int16_t dl = int16_t((exp << 7) + mant);
            const int16_t dln = int16_t(dl - (y >> 2));
            const int i = Quan(dln, kQuantizer, 7);
            if (d < 0)
                return 15 - i;
            return i == 0 ? 15 : i;
        }

        int Reconstruct(bool sign, int dqln, int y)
        {
            const int16_t dql = int16_t(dqln + (y >> 2));
            if (dql < 0)
                return sign ? -0x8000 : 0;
            const int16_t dex = int16_t((dql >> 7) & 15);
            const int16_t dqt = int16_t(128 + (dql & 127));
            const int16_t dq = int16_t((dqt << 7) >> (14 - dex));
            return sign ? dq - 0x8000 : dq;
        }

        void Update(int y, int wi, int fi, int dq, int sr, int dqsez, State& s)
        {
            const int16_t pk0 = dqsez < 0 ? 1 : 0;
            int16_t mag = int16_t(dq & 0x7FFF);
            const int16_t ylint = int16_t(s.yl >> 15);
            const int16_t ylfrac = int16_t((s.yl >> 10) & 0x1F);
            const int16_t thr1 = int16_t((32 + ylfrac) << ylint);
            const int16_t thr2 = int16_t(ylint > 9 ? 31 << 10 : thr1);
            const int16_t dqthr = int16_t((thr2 + (thr2 >> 1)) >> 1);
            const bool tr = s.td != 0 && mag > dqthr;

            s.yu = int16_t(y + ((wi - y) >> 5));
            s.yu = std::clamp<int16_t>(s.yu, 544, 5120);
            s.yl += s.yu + ((-s.yl) >> 6);

            int16_t a2p = 0;
            if (tr)
            {
                s.a[0] = s.a[1] = 0;
                for (int16_t& b : s.b)
                    b = 0;
            }
            else
            {
                const int16_t pks1 = int16_t(pk0 ^ s.pk[0]);
                a2p = int16_t(s.a[1] - (s.a[1] >> 7));
                if (dqsez != 0)
                {
                    const int16_t fa1 = pks1 ? s.a[0] : int16_t(-s.a[0]);
                    if (fa1 < -8191)
                        a2p -= 0x100;
                    else if (fa1 > 8191)
                        a2p += 0xFF;
                    else
                        a2p += fa1 >> 5;
                    if (pk0 ^ s.pk[1])
                    {
                        if (a2p <= -12160)
                            a2p = -12288;
                        else if (a2p >= 12416)
                            a2p = 12288;
                        else
                            a2p -= 0x80;
                    }
                    else if (a2p <= -12416)
                        a2p = -12288;
                    else if (a2p >= 12160)
                        a2p = 12288;
                    else
                        a2p += 0x80;
                }
                s.a[1] = a2p;
                s.a[0] -= s.a[0] >> 8;
                if (dqsez != 0)
                    s.a[0] += pks1 == 0 ? 192 : -192;
                const int16_t a1ul = int16_t(15360 - a2p);
                s.a[0] = std::clamp<int16_t>(s.a[0], int16_t(-a1ul), a1ul);
                for (int i = 0; i < 6; i++)
                {
                    s.b[i] -= s.b[i] >> 8;
                    if (dq & 0x7FFF)
                        s.b[i] += (dq ^ s.dq[i]) >= 0 ? 128 : -128;
                }
            }

            for (int i = 5; i > 0; i--)
                s.dq[i] = s.dq[i - 1];
            if (mag == 0)
                s.dq[0] = int16_t(dq >= 0 ? 0x20 : 0xFC20);
            else
            {
                const int16_t exp = int16_t(Quan(mag, kPower2, 15));
                s.dq[0] = int16_t((exp << 6) + ((mag << 6) >> exp) - (dq >= 0 ? 0 : 0x400));
            }

            s.sr[1] = s.sr[0];
            if (sr == 0)
                s.sr[0] = 0x20;
            else if (sr > 0)
            {
                const int16_t exp = int16_t(Quan(sr, kPower2, 15));
                s.sr[0] = int16_t((exp << 6) + ((sr << 6) >> exp));
            }
            else if (sr > -32768)
            {
                mag = int16_t(-sr);
                const int16_t exp = int16_t(Quan(mag, kPower2, 15));
                s.sr[0] = int16_t((exp << 6) + ((mag << 6) >> exp) - 0x400);
            }
            else
                s.sr[0] = int16_t(0xFC20);

            s.pk[1] = s.pk[0];
            s.pk[0] = pk0;
            s.td = tr ? 0 : a2p < -11776 ? 1 : 0;
            s.dms += (fi - s.dms) >> 5;
            s.dml += ((fi << 2) - s.dml) >> 7;
            if (tr)
                s.ap = 256;
            else if (y < 1536 || s.td == 1 || std::abs((s.dms << 2) - s.dml) >= (s.dml >> 3))
                s.ap += (0x200 - s.ap) >> 4;
            else
                s.ap += (-s.ap) >> 4;
        }
    }

    int Encode(int16_t sample, State& s)
    {
        const int sl = std::clamp(sample >> 2, -7880, 7880);   // 0x81A45DE8's clamp of its input
        const int sezi = PredictorZero(s);
        const int16_t sez = int16_t(sezi >> 1);
        const int16_t se = int16_t((sezi + PredictorPole(s)) >> 1);
        const int16_t d = int16_t(sl - se);
        const int y = StepSize(s);
        const int i = Quantize(d, y);
        const int16_t dq = int16_t(Reconstruct((i & 8) != 0, kDqln[i], y));
        const int16_t sr = int16_t(dq < 0 ? se - (dq & 0x3FFF) : se + dq);   // shorts, as the reference's
        const int16_t dqsez = int16_t(sr + sez - se);
        Update(y, kWi[i] << 5, kFi[i], dq, sr, dqsez, s);
        return i;
    }

    int16_t Decode(int code, State& s)
    {
        const int i = code & 0xF;
        const int sezi = PredictorZero(s);
        const int16_t sez = int16_t(sezi >> 1);
        const int16_t se = int16_t((sezi + PredictorPole(s)) >> 1);
        const int y = StepSize(s);
        const int16_t dq = int16_t(Reconstruct((i & 8) != 0, kDqln[i], y));
        const int16_t sr = int16_t(dq < 0 ? se - (dq & 0x3FFF) : se + dq);   // shorts, as the reference's
        const int16_t dqsez = int16_t(sr - se + sez);
        Update(y, kWi[i] << 5, kFi[i], dq, sr, dqsez, s);
        return int16_t(std::clamp<int>(sr, -8192, 8191) << 2);   // 0x81A45DE8: clamped to 14 bits, << 2
    }
}
