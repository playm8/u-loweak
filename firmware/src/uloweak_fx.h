// U-LOWEAK: the new effects (amp, big reverb, octaves).
// Original code with no dependency on the board: it also compiles on a desktop computer.
#pragma once
#include "daisysp.h"
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace uloweak
{
inline float Clamp(float x, float lo, float hi) { return daisysp::fclamp(x, lo, hi); }
inline float DbToGain(float db) { return powf(10.f, db * 0.05f); }

// Soft saturation, close to tanh. Output always within -1 and 1.
inline float Shape(float x)
{
    x             = Clamp(x, -3.f, 3.f);
    const float s = x * x;
    return x * (27.f + s) / (27.f + 9.f * s);
}

// Output limiter: transparent up to 0.7, then rounded, never beyond 1.
inline float OutLimit(float x)
{
    const float a = fabsf(x);
    if(a <= 0.7f)
        return x;
    const float y = 0.7f + 0.3f * Shape((a - 0.7f) / 0.3f);
    return x < 0.f ? -y : y;
}

// ---- Second-order filter (RBJ formulas) ----
class Biquad
{
  public:
    void LowPass(float sr, float f, float q) { Pass(sr, f, q, false); }
    void HighPass(float sr, float f, float q) { Pass(sr, f, q, true); }
    void Peak(float sr, float f, float q, float db)
    {
        const float a = DbToGain(db * 0.5f), w = TWOPI_F * f / sr;
        const float al = sinf(w) / (2.f * q), c = cosf(w), n = 1.f / (1.f + al / a);
        b0_ = (1.f + al * a) * n;
        b1_ = a1_ = -2.f * c * n;
        b2_ = (1.f - al * a) * n;
        a2_ = (1.f - al / a) * n;
    }
    inline float Process(float x)
    {
        const float y = b0_ * x + z1_;
        z1_           = b1_ * x - a1_ * y + z2_;
        z2_           = b2_ * x - a2_ * y;
        return y;
    }

  private:
    void Pass(float sr, float f, float q, bool high)
    {
        const float w = TWOPI_F * f / sr, c = cosf(w), al = sinf(w) / (2.f * q);
        const float n = 1.f / (1.f + al), k = high ? 1.f + c : 1.f - c;
        b0_ = b2_ = 0.5f * k * n;
        b1_       = (high ? -k : k) * n;
        a1_       = -2.f * c * n;
        a2_       = (1.f - al) * n;
    }
    float b0_ = 1.f, b1_ = 0.f, b2_ = 0.f, a1_ = 0.f, a2_ = 0.f, z1_ = 0.f, z2_ = 0.f;
};

// ---- 2x oversampling: two all-pass chains in parallel ----
constexpr float kHalfBand[2][4]
    = {{0.07711507983f, 0.48207062506f, 0.79682047133f, 0.94125142777f},
       {0.26596852652f, 0.66510415326f, 0.88410150855f, 0.98200541418f}};
class HalfBand
{
  public:
    inline void Up(float x, float& a, float& b)
    {
        a = Chain(x, 0);
        b = Chain(x, 1);
    }
    inline float Down(float a, float b) { return 0.5f * (Chain(a, 1) + Chain(b, 0)); }

  private:
    inline float Chain(float x, int k)
    {
        for(int i = 0; i < 4; i++)
        {
            const float y = x_[k][i] + kHalfBand[k][i] * (x - y_[k][i]);
            x_[k][i]      = x;
            y_[k][i]      = y;
            x             = y;
        }
        return x;
    }
    float x_[2][4] = {}, y_[2][4] = {};
};

// ---- Amp + cabinet ----
class Amp
{
  public:
    enum Model
    {
        CLEAN,
        CRUNCH,
        LEAD
    };
    void Init(float sr)
    {
        sr_ = sr;
        cab_[0].HighPass(sr, 85.f, 0.8f);
        cab_[1].Peak(sr, 130.f, 1.f, 3.f);
        cab_[2].Peak(sr, 420.f, 0.9f, -4.f);
        cab_[3].Peak(sr, 2700.f, 1.1f, 5.f);
        cab_[4].LowPass(sr, 4800.f, 0.55f);
        cab_[5].LowPass(sr, 5200.f, 1.3f);
        Set(CLEAN, 0.3f, 0.5f, 0.5f);
    }
    // gain, tone and volume from 0 to 1
    void Set(int model, float gain, float tone, float vol)
    {
        if(model == model_ && gain == gain_ && tone == tone_ && vol == vol_)
            return;
        const bool new_model = model != model_;
        if(new_model)
            pre_.HighPass(sr_, model == CLEAN ? 50.f : model == CRUNCH ? 110.f : 170.f, 0.7f);
        model_ = model;
        gain_  = gain;
        tone_  = tone;
        vol_   = vol;
        static constexpr float lo[3] = {1.2f, 4.f, 14.f}, span[3] = {6.f, 18.f, 16.f};
        static constexpr float second[3] = {0.6f, 1.6f, 4.f}, bias[3] = {0.12f, 0.25f, 0.18f};
        static constexpr float thresh[3] = {0.f, 0.0008f, 0.002f};
        static constexpr float level[3]  = {0.12f, 0.115f, 0.098f};
        g1_t_             = lo[model] * powf(span[model], gain);
        g2_               = second[model];
        bias_             = bias[model];
        bias_out_         = Shape(bias_);
        gate2_            = thresh[model] * thresh[model];
        // Perceived loudness must stay steady while the gain is turned
        const float drive = g1_t_ * g2_ * 0.12f;
        makeup_t_         = 4.f * vol * vol * level[model] * sqrtf(1.f + drive * drive) / drive;
        lo_t_             = DbToGain((0.5f - tone) * 16.f);
        hi_t_             = DbToGain((tone - 0.5f) * 16.f);
        if(new_model) // the switch happens in silence: no need to glide
        {
            g1_     = g1_t_;
            makeup_ = makeup_t_;
        }
    }
    inline float Process(float in)
    {
        g1_ += 0.001f * (g1_t_ - g1_);
        makeup_ += 0.001f * (makeup_t_ - makeup_);
        lo_ += 0.001f * (lo_t_ - lo_);
        hi_ += 0.001f * (hi_t_ - hi_);

        // Soft noise gate: when nobody plays, the gain does not lift the hiss
        const float a = fabsf(in);
        env_ += (a > env_ ? 0.02f : 0.00015f) * (a - env_);
        const float e2 = env_ * env_;
        const float x  = pre_.Process(in) * (gate2_ > 0.f ? e2 / (e2 + gate2_) : 1.f);

        float u[2], v[4];
        up1_.Up(x, u[0], u[1]);
        up2_.Up(u[0], v[0], v[1]);
        up2_.Up(u[1], v[2], v[3]);
        for(float& s : v) // the tubes, at 192 kHz to avoid aliasing
        {
            const float y = Shape(s * g1_ + bias_) - bias_out_;
            dc_ += 0.002f * (y - dc_);
            mid_ += 0.25f * (y - dc_ - mid_); // as between two tubes: the top end rounds off
            s = Shape(mid_ * g2_);
        }
        u[0]    = dn2_.Down(v[0], v[1]);
        u[1]    = dn2_.Down(v[2], v[3]);
        float y = dn1_.Down(u[0], u[1]);

        low_ += 0.088f * (y - low_); // bass/treble hinge around 700 Hz
        y = low_ * lo_ + (y - low_) * hi_;
        for(auto& f : cab_)
            y = f.Process(y);
        return y * makeup_;
    }

  private:
    float    sr_ = 48000.f;
    int      model_ = -1;
    float    gain_ = 0.f, tone_ = 0.f, vol_ = 0.f;
    Biquad   pre_, cab_[6];
    HalfBand up1_, up2_, dn1_, dn2_;
    float    g1_ = 1.f, g1_t_ = 1.f, g2_ = 1.f, bias_ = 0.f, bias_out_ = 0.f, dc_ = 0.f, mid_ = 0.f;
    float    makeup_ = 0.f, makeup_t_ = 0.f, lo_ = 1.f, lo_t_ = 1.f, hi_ = 1.f, hi_t_ = 1.f;
    float    gate2_ = 0.f, env_ = 0.f, low_ = 0.f;
};

// ---- Pitch shifting: two read heads that hand over with a crossfade ----
class Pitch
{
  public:
    static constexpr size_t kSize = 4096; // size of the buffer to provide, in samples
    void Init(float* mem)
    {
        buf_ = mem;
        for(size_t i = 0; i < kSize; i++)
            buf_[i] = 0.f;
    }
    void         SetRatio(float r) { inc_ = (1.f - r) / kWin; }
    // While the effect sleeps the buffer keeps filling: no click on wake-up
    inline void  Feed(float in) { buf_[w_++ & kMask] = in; }
    inline float Process(float in)
    {
        buf_[w_ & kMask] = in;
        ph_ += inc_;
        ph_ -= floorf(ph_);
        const float ph2 = ph_ < 0.5f ? ph_ + 0.5f : ph_ - 0.5f;
        const float g   = Window(ph_);
        const float y   = Tap(ph_) * g + Tap(ph2) * (1.f - g);
        w_++;
        return y;
    }

  private:
    static constexpr size_t kMask = kSize - 1;
    static constexpr float  kWin = 2400.f; // 50 ms
    static inline float     Window(float p) // 0 at the edges, 1 in the middle, without a cosine
    {
        const float t = p < 0.5f ? 2.f * p : 2.f - 2.f * p;
        return t * t * (3.f - 2.f * t);
    }
    inline float Tap(float p) const
    {
        const float  d = p * kWin + 1.f;
        const size_t i = (size_t)d;
        const float  f = d - i;
        return buf_[(w_ - i) & kMask] * (1.f - f) + buf_[(w_ - i - 1) & kMask] * f;
    }
    float* buf_ = nullptr;
    size_t w_ = 0;
    float  ph_ = 0.f, inc_ = 0.f;
};

// ---- Big reverb: 8 delay lines that keep mixing into each other ----
constexpr int kLen[8] = {1709, 2113, 2593, 3049, 3607, 4211, 5003, 5987}; // prime numbers
constexpr int kAp[4]  = {229, 373, 541, 797};
class Reverb
{
  public:
    // Memory to provide, in samples (it lives in the board's large RAM)
    static constexpr size_t kMem = 8 * 8192 + 4 * 1024 + Pitch::kSize;
    void Init(float sr, float* mem)
    {
        sr_ = sr;
        for(size_t i = 0; i < kMem; i++)
            mem[i] = 0.f;
        for(int i = 0; i < kN; i++)
            line_[i] = mem + i * (kMask + 1);
        for(int i = 0; i < 4; i++)
            ap_[i] = mem + kN * (kMask + 1) + i * (kApMask + 1);
        shim_.Init(mem + kN * (kMask + 1) + 4 * (kApMask + 1));
        shim_.SetRatio(2.f);
        hp_.HighPass(sr, 90.f, 0.7f);
        shim_hp_.HighPass(sr, 250.f, 0.7f);
        Set(0.5f, 0.f, false);
        for(int i = 0; i < kN; i++)
            g_[i] = g_t_[i];
    }
    // size: 0 = small room, 1 = cathedral (25 s). shimmer: an octave that keeps rising.
    void Set(float size, float shimmer, bool freeze)
    {
        if(size == size_ && shimmer == shimmer_ && freeze == freeze_)
            return;
        size_           = size;
        shimmer_        = shimmer;
        freeze_         = freeze;
        const float t60 = 0.6f * powf(42.f, size);
        for(int i = 0; i < kN; i++)
            g_t_[i] = freeze ? 1.f : powf(10.f, -3.f * kLen[i] / (sr_ * t60));
        const float g = powf(10.f, -3.f * kLen[3] / (sr_ * t60));
        // The longer the reverb, the more energy builds up: input and octave are
        // scaled to keep a steady level and a loop that always dies out.
        const float room = sqrtf(1.f - g * g);
        in_t_            = freeze ? 0.f : 0.35f * powf(room, 0.6f);
        shim_t_          = freeze ? 0.f : shimmer * 1.1f * room / 0.35f / powf(room, 0.6f);
        damp_t_          = freeze ? 1.f : 0.42f + 0.2f * size;
        depth_t_         = freeze ? 0.f : 10.f;
    }
    inline void Process(float l, float r, float& ol, float& or_)
    {
        in_ += 0.0008f * (in_t_ - in_);
        shim_amt_ += 0.0008f * (shim_t_ - shim_amt_);
        damp_ += 0.0008f * (damp_t_ - damp_);
        depth_ += 0.0008f * (depth_t_ - depth_);
        if(freeze_ && depth_ < 0.01f) // frozen: no loss left in the loop
        {
            depth_ = 0.f;
            damp_  = 1.f;
        }

        // Input diffusion: the attack turns into a cloud
        float x = hp_.Process(0.5f * (l + r)) + shim_amt_ * shim_fb_;
        x *= in_;
        for(int i = 0; i < 4; i++)
        {
            float*      b = ap_[i];
            const float d = b[(w_ - kAp[i]) & kApMask];
            const float v = x - 0.65f * d;
            b[w_ & kApMask] = v;
            x             = d + 0.65f * v;
        }

        // Two LFOs in quadrature, without a sine (rotation)
        lfo_s_ += kLfo * lfo_c_;
        lfo_c_ -= kLfo * lfo_s_;

        float s[kN];
        for(int i = 0; i < kN; i++)
        {
            const float  m = i & 1 ? lfo_c_ : lfo_s_;
            const float  d = kLen[i] + (i & 2 ? -m : m) * depth_;
            const size_t n = (size_t)d;
            const float  f = d - n;
            const float  y = line_[i][(w_ - n) & kMask] * (1.f - f)
                            + line_[i][(w_ - n - 1) & kMask] * f;
            lp_[i] += damp_ * (y - lp_[i]);
            g_[i] += 0.0008f * (g_t_[i] - g_[i]);
            s[i] = lp_[i] * g_[i];
        }
        ol  = s[0] + s[2] - s[4] + s[6];
        or_ = s[1] + s[3] - s[5] + s[7];

        for(int step = 1; step < kN; step <<= 1) // Hadamard mix: energy is preserved
            for(int i = 0; i < kN; i += step << 1)
                for(int j = i; j < i + step; j++)
                {
                    const float a = s[j], b = s[j + step];
                    s[j]        = a + b;
                    s[j + step] = a - b;
                }
        for(int i = 0; i < kN; i++)
            line_[i][w_ & kMask] = s[i] * 0.35355339f + (i & 1 ? -x : x);
        w_++;

        shim_fb_ = shim_hp_.Process(shim_.Process(0.25f * (ol + or_)));
    }

  private:
    static constexpr int    kN = 8;
    static constexpr size_t kMask = 8191, kApMask = 1023;
    static constexpr float  kLfo = 0.00006f; // about 0.45 Hz
    float *line_[kN] = {}, *ap_[4] = {};
    float  lp_[kN] = {}, g_[kN] = {}, g_t_[kN] = {};
    size_t w_ = 0;
    float  sr_ = 48000.f, size_ = -1.f, shimmer_ = -1.f;
    bool   freeze_ = false;
    float  in_ = 0.f, in_t_ = 0.f, shim_amt_ = 0.f, shim_t_ = 0.f, shim_fb_ = 0.f;
    float  damp_ = 0.5f, damp_t_ = 0.5f, depth_ = 0.f, depth_t_ = 0.f;
    float  lfo_s_ = 0.f, lfo_c_ = 1.f;
    Pitch  shim_;
    Biquad hp_, shim_hp_;
};
} // namespace uloweak
