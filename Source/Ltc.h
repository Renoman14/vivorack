#pragma once
#include <atomic>
#include <algorithm>
#include <cmath>
#include <cstdint>

// SMPTE linear timecode decoder (biphase mark). No allocation, no locks: runs in the audio thread.
struct Timecode
{
    int h = 0, m = 0, s = 0, f = 0;
    bool drop = false;
    // Ordered key: comparing two keys compares two times, whatever the frame rate.
    int key() const { return ((h * 60 + m) * 60 + s) * 100 + f; }
    static Timecode fromKey (int k) { Timecode t; t.f = k % 100; k /= 100; t.s = k % 60; k /= 60; t.m = k % 60; t.h = k / 60; return t; }
    void increment (int fps)
    {
        if (++f >= fps) { f = 0; if (++s >= 60) { s = 0; if (++m >= 60) { m = 0; if (++h >= 24) h = 0; }
                                                   if (drop && m % 10 != 0) f = 2; } }
    }
};

class LtcDecoder
{
public:
    void prepare (double sampleRate)
    {
        sr = sampleRate; nominalT = sr / (80.0 * 27.0);
        hpCoef = std::exp (-2.0 * 3.14159265358979 * 40.0 / sr);
        envDecay = std::exp (-1.0 / (0.05 * sr));
        hpX = hpY = env = 0; state = false; resetSync();
        publishedKey.store (-1); lockedFlag.store (false); level.store (0);
    }

    void process (const float* in, int n)
    {
        for (int i = 0; i < n; ++i)
        {
            double x = std::isfinite (in[i]) ? in[i] : 0.0;
            hpY = hpCoef * (hpY + x - hpX); hpX = x;
            const double a = std::abs (hpY);
            env = a > env ? a : env * envDecay;
            ++sinceEdge; ++sinceSync;
            const double th = std::max (0.002, env * 0.25);
            if (state ? hpY < -th : hpY > th) { state = ! state; edge ((double) sinceEdge); sinceEdge = 0; }
        }
        level.store ((float) env, std::memory_order_relaxed);
        if (good > 0 && sinceSync > sr * 0.2) { resetSync(); lockedFlag.store (false); }
    }

    // -1 until timecode is locked. The value is the frame that is starting now.
    std::atomic<int> publishedKey { -1 };
    std::atomic<bool> lockedFlag { false }, dropFlag { false };
    std::atomic<float> fps { 0 }, level { 0 };

private:
    double sr = 48000, nominalT = 22, T = 22, hpCoef = 0, envDecay = 0, hpX = 0, hpY = 0, env = 0, avgFrame = 0;
    bool state = false, halfPending = false;
    int64_t sinceEdge = 0, sinceSync = 0;
    uint8_t bits[80] {}; int pos = 0, count = 0, good = 0; uint32_t last16 = 0;
    Timecode expected;

    void resetSync() { T = nominalT; halfPending = false; count = 0; good = 0; last16 = 0; avgFrame = 0; sinceSync = 0; }
    void dropBits()  { halfPending = false; count = 0; last16 = 0; }

    void edge (double len)
    {
        if (len > T * 1.6 || len < T * 0.25) { dropBits(); T = nominalT; return; }
        if (len > T * 0.75)
        {
            T += 0.05 * (len - T);
            if (halfPending) { dropBits(); return; }
            bit (0);
        }
        else
        {
            T += 0.025 * (2.0 * len - T);
            if (halfPending) { halfPending = false; bit (1); } else halfPending = true;
        }
    }

    void bit (int b)
    {
        bits[pos] = (uint8_t) b; pos = (pos + 1) % 80; if (count < 80) ++count;
        last16 = ((last16 << 1) | (uint32_t) b) & 0xffff;
        if (last16 == 0x3ffd && count == 80) frame();
    }

    int get (int start, int n) const { int v = 0; for (int i = 0; i < n; ++i) v |= bits[(pos + start + i) % 80] << i; return v; }

    void frame()
    {
        Timecode t;
        const int fu = get (0, 4), su = get (16, 4), mu = get (32, 4), hu = get (48, 4);
        t.f = get (8, 2) * 10 + fu; t.drop = get (10, 1) != 0;
        t.s = get (24, 3) * 10 + su; t.m = get (40, 3) * 10 + mu; t.h = get (56, 2) * 10 + hu;
        const double len = (double) sinceSync; sinceSync = 0;
        if (fu > 9 || su > 9 || mu > 9 || hu > 9 || t.f > 29 || t.s > 59 || t.m > 59 || t.h > 23) { good = 0; return; }

        const double measured = sr / std::max (1.0, len);
        const bool plausible = measured > 20 && measured < 34;
        if (plausible) avgFrame = avgFrame == 0 ? len : avgFrame + 0.05 * (len - avgFrame);
        const double rate = avgFrame > 0 ? sr / avgFrame : 0;
        const int nominal = rate < 24.5 ? 24 : rate < 27.5 ? 25 : 30;

        good = (good > 0 && plausible && t.key() == expected.key()) ? std::min (good + 1, 1000) : 1;
        expected = t; expected.increment (nominal);
        if (good >= 3)   // three frames in a row before a scene may move: rejects noise and bad cables
        {
            fps.store ((float) rate); dropFlag.store (t.drop);
            publishedKey.store (expected.key()); lockedFlag.store (true);
        }
    }
};
