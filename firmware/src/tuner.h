// The tuner: the audio callback fills a buffer, the main loop works out the note.
#pragma once
#include <cmath>
#include <cstdint>

namespace uloweak
{
class Tuner
{
  public:
    inline void Push(float x) // at 48 kHz
    {
        // filter, then keep one sample out of four (12 kHz is enough)
        a_ += (x - a_) * 0.15f;
        b_ += (a_ - b_) * 0.15f;
        if(++n_ & 3)
            return;
        ring_[w_ & kMask] = b_;
        w_                = w_ + 1;
    }
    void Compute() // outside the audio callback, about ten times a second
    {
        const uint32_t start = w_ - kWin;
        float          energy = 0.f;
        for(int i = 0; i < kWin; i++)
        {
            snap_[i] = ring_[(start + i) & kMask];
            energy += snap_[i] * snap_[i];
        }
        if(energy / kWin < 1e-6f)
        {
            note_ = 0;
            return;
        }
        // "YIN" method: look for the smallest shift at which the signal matches itself
        float sum = 0.f;
        int   best = 0;
        d_[0]      = 1.f;
        for(int t = 1; t < kLags; t++)
        {
            float s = 0.f;
            for(int i = 0; i < kWin - kLags; i++)
            {
                const float e = snap_[i] - snap_[i + t];
                s += e * e;
            }
            sum += s;
            d_[t] = sum > 0.f ? s * t / sum : 1.f;
        }
        for(int t = 14; t < kLags - 1; t++)
            if(d_[t] < 0.15f && d_[t] <= d_[t + 1])
            {
                best = t;
                break;
            }
        if(!best)
        {
            note_ = 0;
            return;
        }
        const float l = d_[best - 1], m = d_[best], r = d_[best + 1];
        const float k = l - 2.f * m + r;
        const float f = 12000.f / (best + (k > 0.f ? 0.5f * (l - r) / k : 0.f));
        const float n = 69.f + 12.f * log2f(f / 440.f);
        const int   q = (int)floorf(n + 0.5f);
        cents_        = (uint8_t)(64 + (int)floorf((n - q) * 100.f + 0.5f));
        note_         = (uint8_t)q;
    }
    uint8_t Note() const { return note_; }
    uint8_t Cents() const { return cents_; }

  private:
    static constexpr int      kLags = 180, kWin = 780; // from 67 Hz upwards
    static constexpr uint32_t kMask = 2047;
    float                     a_ = 0.f, b_ = 0.f;
    uint32_t                  n_ = 0;
    volatile uint32_t         w_ = 0;
    volatile uint8_t          note_ = 0, cents_ = 64;
    float                     ring_[kMask + 1] = {0}, snap_[kWin], d_[kLags];
};
} // namespace uloweak
