// U-LOWEAK (Ultimate): the heart of the pedal (sound + controls), with no dependency on the board.
// So it also compiles on a desktop computer, where it gets tested.
#pragma once
#include "tuner.h"
#include "uloweak_fx.h"

namespace uloweak
{
constexpr int    kSampleRate = 48000;
constexpr size_t kMaxDelay   = kSampleRate * 4;  // 4 s per echo line
constexpr size_t kLoopMax    = kSampleRate * 90; // 90 s of stereo looper
constexpr size_t kFxMem      = Reverb::kMem + 2 * Pitch::kSize; // reverb + octaves
constexpr int    kProtocol   = 2; // 1 = LOWEAK, 2 = U-LOWEAK

// ---- MIDI message numbers (Control Change). The web page uses the same ones. ----
enum Cc : uint8_t
{
    CC_VR1 = 20, // ... up to 25 = VR6
    CC_ENGINE    = 26, // 0 DUB, 1 LUMIERE, 2 PARANO, 3 ENVERS, 4 BITS, 5 SUB
    CC_PINGPONG  = 27, // 0 / 127
    CC_USETAP    = 28, // 0 = time from the VR1 knob, 127 = time from tap tempo
    CC_EFFECT    = 29, // 0 / 127
    CC_SPIRAL    = 30, // 127 for as long as it is held
    CC_LOOP      = 31, // 127 = one press on the looper
    CC_LOOPSTOP  = 32, // 127 = stop / play
    CC_LOOPCLEAR = 33, // 127 = clear
    CC_TAP       = 34, // 127 = one tap
    CC_TEMPO_MSB = 36, // tap time in ms, upper 7 bits...
    CC_TEMPO_LSB = 37, // ... then lower 7 bits (this message commits the value)
    // From the pedal to the page only:
    CC_LEVEL_IN  = 40,
    CC_LEVEL_OUT = 41,
    CC_LOOPSTATE = 42, // 0 empty, 1 recording, 2 playing, 3 overdubbing, 4 stopped
    CC_LOOPPOS   = 43, // 0..127 along the loop
    CC_LOOPSECS  = 44, // length in seconds
    CC_CPU       = 45, // processor load in %
    CC_VERSION   = 46,
    // Second layer of settings: the amp and the reverb
    CC_X1 = 50, // amp gain, tone, volume, then reverb level, size, shimmer
    CC_AMP       = 56, // 0 / 127
    CC_AMPMODEL  = 57, // 0 CLEAN, 1 CRUNCH, 2 LEAD
    CC_FREEZE    = 58, // 0 / 127: reverb frozen
    CC_NOTE      = 62, // tuner: MIDI note number, 0 = silence
    CC_CENTS     = 63, // tuner: 64 = in tune, 14 = 50 cents flat
    CC_ASKSTATE  = 119, // the page asks for the whole state
};

// What the pedal reports to the page, in this order.
constexpr uint8_t kStateCc[] = {20, 21, 22, 23, 24, 25, 26, 27, 28, 29,
                                30, 36, 37, 40, 41, 42, 43, 44, 46,
                                50, 51, 52, 53, 54, 55, 56, 57, 58, 45,
                                62, 63};
constexpr int     kNumState  = sizeof(kStateCc);

enum Engine
{
    DUB,
    LUMIERE,
    PARANO,
    ENVERS,
    BITS,
    SUB,
    NUM_ENGINES
};
// The six settings of the second layer
enum Extra
{
    X_GAIN,
    X_TONE,
    X_VOLUME,
    X_REVERB,
    X_SIZE,
    X_SHIMMER
};
struct Memory // what the pedal remembers when powered off
{
    float extra[6]  = {0.35f, 0.5f, 0.5f, 0.35f, 0.5f, 0.f};
    int   amp_on    = 1;
    int   amp_model = Amp::CLEAN;
    int   bank      = 0; // 0 = the LOWEAK engines, 1 = the new engines
};
enum LoopState
{
    LOOP_EMPTY,
    LOOP_REC,
    LOOP_PLAY,
    LOOP_OVERDUB,
    LOOP_STOP
};

typedef daisysp::DelayLine<float, kMaxDelay> Echo;

struct HwIn // the physical state of the pedal, read once per block
{
    float pot[6];
    int   engine;             // SW1 position: 0, 1 or 2
    bool  pingpong, use_tap;  // SW2, SW3
    bool  shift;              // SW4 down: a short press is a tap, holding it opens the second layer
    bool  stop_rise;          // SW5
    bool  fsw1, fsw2;         // pressed or not
};

class Core
{
  public:
    void Init(float sr, Echo* l, Echo* r, float* loop_l, float* loop_r, float* fx_mem)
    {
        sr_ = sr;
        dl_ = l;
        dr_ = r;
        ll_ = loop_l;
        lr_ = loop_r;
        dl_->Init();
        dr_->Init();
        for(auto f : {&lpl_, &lpr_, &hpl_, &hpr_})
        {
            f->Init(sr);
            f->SetRes(0.f); // no bump: the echo loop must never amplify itself
        }
        hpl_.SetFreq(120.f);
        hpr_.SetFreq(120.f);
        wow_.Init(sr);
        wow_.SetWaveform(daisysp::Oscillator::WAVE_SIN);
        wow_.SetFreq(0.7f);
        wow_.SetAmp(1.f);
        trem_.Init(sr);
        trem_.SetWaveform(daisysp::Oscillator::WAVE_SIN);
        trem_.SetAmp(1.f);
        chorus_.Init(sr);
        amp_.Init(sr);
        reverb_.Init(sr, fx_mem);
        down_.Init(fx_mem + Reverb::kMem);
        up_.Init(fx_mem + Reverb::kMem + Pitch::kSize);
        down_.SetRatio(0.5f);
        up_.SetRatio(2.f);
    }

    void Recall(const Memory& m) // call before starting the audio
    {
        for(int i = 0; i < 6; i++)
            extra_[i] = Clamp(m.extra[i], 0.f, 1.f);
        amp_on_    = m.amp_on != 0;
        amp_model_ = m.amp_model >= 0 && m.amp_model < 3 ? m.amp_model : 0;
        bank_      = m.bank == 1;
    }
    Memory Snapshot() const
    {
        Memory m;
        for(int i = 0; i < 6; i++)
            m.extra[i] = extra_[i];
        m.amp_on    = amp_on_;
        m.amp_model = amp_model_;
        m.bank      = engine_ / 3;
        return m;
    }
    void SetCpu(float load) { cpu_ = load; }

    // One incoming MIDI message (USB or DIN). Call from the same place as Process.
    void HandleCc(uint8_t cc, uint8_t v)
    {
        const bool on = v >= 64;
        if(cc >= CC_VR1 && cc < CC_VR1 + 6)
        {
            const int i  = cc - CC_VR1;
            web_owns_[i] = true;
            held_[i]     = phys_[i]; // the knob takes over again if it moves from here
            param_[i]    = v / 127.f;
            return;
        }
        if(cc >= CC_X1 && cc < CC_X1 + 6)
        {
            const int i    = cc - CC_X1;
            shift_grab_[i] = false;
            shift_held_[i] = phys_[i];
            extra_[i]      = v / 127.f;
            return;
        }
        switch(cc)
        {
            case CC_ENGINE: engine_ = v < NUM_ENGINES ? v : NUM_ENGINES - 1; break;
            case CC_AMP: amp_on_ = on; break;
            case CC_AMPMODEL: amp_model_ = v < 3 ? v : 2; break;
            case CC_FREEZE: freeze_ = on; break;
            case CC_PINGPONG: pingpong_ = on; break;
            case CC_USETAP: use_tap_ = on; break;
            case CC_EFFECT: effect_ = on; break;
            case CC_SPIRAL: web_spiral_ = on; break;
            case CC_LOOP:
                if(on)
                    LoopPress();
                break;
            case CC_LOOPSTOP:
                if(on)
                    LoopStop();
                break;
            case CC_LOOPCLEAR:
                if(on)
                    LoopClear();
                break;
            case CC_TAP:
                if(on)
                    Tap(now_);
                break;
            case CC_TEMPO_MSB: tempo_msb_ = v; break;
            case CC_TEMPO_LSB:
                tap_time_ = daisysp::fclamp(
                    ((tempo_msb_ << 7) | v) * 0.001f, 0.08f, 2.f);
                break;
            default: break;
        }
    }

    void Process(const HwIn&  hw,
                 const float* in,
                 float*       outl,
                 float*       outr,
                 size_t       size,
                 uint32_t     now_ms)
    {
        now_ = now_ms;
        ReadHardware(hw);

        const float p1 = param_[0], p2 = param_[1], p3 = param_[2],
                    p5 = param_[4], p6 = param_[5];
        const float target     = use_tap_ ? tap_time_ : 0.05f + p1 * 1.95f;
        float       feedback   = p2 * 0.95f;
        float       res        = 0.02f;
        float       wow_depth  = 0.f;
        float       trem_depth = 0.f;
        // Engine or amp change: a short fade to silence, so no click
        if(engine_ != sounding_ && duck_ < 0.01f)
            sounding_ = engine_;
        if(amp_model_ != amp_sounding_ && amp_duck_ < 0.01f)
            amp_sounding_ = amp_model_;
        const float duck_target     = engine_ == sounding_ ? 1.f : 0.f;
        const float amp_duck_target = amp_model_ == amp_sounding_ ? 1.f : 0.f;
        amp_.Set(amp_sounding_, extra_[X_GAIN], extra_[X_TONE], extra_[X_VOLUME]);
        reverb_.Set(extra_[X_SIZE], extra_[X_SHIMMER], freeze_);
        const float reverb_level = extra_[X_REVERB] * extra_[X_REVERB] * 1.6f;
        float       crush = 1.f, hold_inc = 1.f;

        switch(sounding_)
        {
            case DUB:
                res = 0.02f + p6 * 0.48f;
                wow_depth = p5 * p5 * 0.006f;
                break;
            case LUMIERE:
                chorus_.SetLfoDepth(p5);
                chorus_.SetLfoFreq(0.1f + p6 * p6 * 2.9f);
                break;
            case ENVERS: wow_depth = p6 * p6 * 0.006f; break;
            case BITS:
                crush    = powf(2.f, 11.f - p5 * 9.5f); // from 12 bits down to 2.5 bits
                hold_inc = powf(2.f, -p6 * 5.6f);       // from 48 kHz down to 1 kHz
                break;
            case SUB: break;
            default:
                // Loudness stays steady as the saturation goes up
                drive_     = 2.f * powf(40.f, p5);
                drive_out_ = 1.35f * sqrtf(1.f + drive_ * drive_ * 0.0144f) / drive_;
                trem_.SetFreq(1.f + p6 * 9.f);
                trem_depth = 0.6f;
                break;
        }
        // Anti-squeal guard: a resonant filter boosts one frequency.
        // Repeats are capped so that the loop gain always stays below 1.
        feedback = fminf(feedback, 0.96f / FilterPeak(res));
        if(Spiral())
            feedback = 1.05f; // here the foot decides

        const float cutoff = 300.f + p3 * p3 * 7700.f;
        daisysp::fonepole(cutoff_, cutoff, 0.05f);
        daisysp::fonepole(res_, res, 0.05f);
        lpl_.SetFreq(cutoff_);
        lpr_.SetFreq(cutoff_);
        lpl_.SetRes(res_);
        lpr_.SetRes(res_);

        for(size_t i = 0; i < size; i++)
        {
            daisysp::fonepole(time_, target, 0.00005f);
            daisysp::fonepole(mix_, param_[3], 0.001f);
            daisysp::fonepole(fb_, feedback, 0.001f);
            daisysp::fonepole(wow_amt_, wow_depth, 0.001f);
            daisysp::fonepole(on_, effect_ ? 1.f : 0.f, 0.002f);
            const float t = (time_ + wow_.Process() * wow_amt_) * sr_;
            dl_->SetDelay(t);
            dr_->SetDelay(t);

            daisysp::fonepole(duck_, duck_target, 0.004f);
            daisysp::fonepole(amp_duck_, amp_duck_target, 0.004f);
            daisysp::fonepole(amp_mix_, amp_on_ ? 1.f : 0.f, 0.002f);
            daisysp::fonepole(rev_, reverb_level, 0.001f);

            float dry = in[i];
            if(amp_on_ || amp_mix_ > 0.0001f)
                dry += (amp_.Process(in[i]) * amp_duck_ - in[i]) * amp_mix_;
            float       x     = dry;
            const float chorus = chorus_.Process(dry); // always fed, so no click
            if(sounding_ == LUMIERE)
                x = 0.6f * dry + 0.6f * chorus;
            else if(sounding_ == PARANO)
            {
                const float lfo = 0.5f + 0.5f * trem_.Process();
                x = Shape(dry * drive_) * drive_out_ * (1.f - trem_depth * lfo);
            }
            else if(sounding_ == BITS)
            {
                hold_ph_ += hold_inc;
                if(hold_ph_ >= 1.f)
                {
                    hold_ph_ -= 1.f;
                    // x3 before, /3 after: a guitar then uses the whole scale
                    hold_ = roundf(daisysp::SoftClip(dry * 3.f) * crush) / (crush * 3.f);
                }
                x = hold_;
            }
            else if(sounding_ == SUB)
            {
                daisysp::fonepole(sub_lo_, p5 * 1.2f, 0.001f);
                daisysp::fonepole(sub_hi_, p6 * 0.8f, 0.001f);
                x = 0.8f * dry + sub_lo_ * down_.Process(dry) + sub_hi_ * up_.Process(dry);
            }
            if(sounding_ != SUB)
            {
                down_.Feed(dry);
                up_.Feed(dry);
            }
            x *= duck_;
            const float sound = dry + (x - dry) * on_;
            const float send  = x * on_;

            const float wl = dl_->Read();
            const float wr = dr_->Read();
            lpl_.Process(wl);
            hpl_.Process(lpl_.Low());
            lpr_.Process(wr);
            hpr_.Process(lpr_.Low());
            const float fl = hpl_.High() * fb_;
            const float fr = hpr_.High() * fb_;
            if(pingpong_)
            {
                dl_->Write(daisysp::SoftClip(send + fr));
                dr_->Write(daisysp::SoftClip(fl));
            }
            else
            {
                dl_->Write(daisysp::SoftClip(send + fl));
                dr_->Write(daisysp::SoftClip(send + fr));
            }

            float el = wl, er = wr;
            daisysp::fonepole(back_, sounding_ == ENVERS ? p5 : 0.f, 0.001f);
            if(back_ > 0.0001f)
            {
                // Two heads read the echo backwards and hand over with a crossfade
                const float len = fminf(time_ * sr_, kMaxDelay * 0.5f - 400.f);
                rev_ph_ += 1.f / len;
                if(rev_ph_ >= 1.f)
                    rev_ph_ -= 1.f;
                const float ph2 = rev_ph_ < 0.5f ? rev_ph_ + 0.5f : rev_ph_ - 0.5f;
                const float t = rev_ph_ < 0.5f ? 2.f * rev_ph_ : 2.f - 2.f * rev_ph_;
                const float g = t * t * (3.f - 2.f * t);
                const float a = 1.f + rev_ph_ * 2.f * len, b = 1.f + ph2 * 2.f * len;
                const float bl = dl_->Read(a) * g + dl_->Read(b) * (1.f - g);
                const float br = dr_->Read(a) * g + dr_->Read(b) * (1.f - g);
                el += (bl - el) * back_;
                er += (br - er) * back_;
            }
            el *= mix_;
            er *= mix_;
            // The reverb is fed the sound and its echoes; its tail outlives the bypass
            float rl, rr;
            reverb_.Process(send + el, send + er, rl, rr);
            float ol = sound + el + rl * rev_;
            float or_ = sound + er + rr * rev_;
            Looper(ol, or_);
            outl[i] = ol = OutLimit(ol);
            outr[i] = or_ = OutLimit(or_);

            tuner.Push(in[i]);
            Peak(peak_in_, in[i]);
            Peak(peak_out_, fabsf(ol) > fabsf(or_) ? ol : or_);
        }
        UpdateState();
    }

    bool      Effect() const { return effect_; }
    int       CurrentEngine() const { return engine_; }
    LoopState Loop() const { return loop_; }
    bool      Shift() const { return shift_ && now_ - shift_down_ >= 300; }
    bool      Frozen() const { return freeze_; }
    float     TapTime() const { return tap_time_; }
    uint8_t   State(int i) const { return state_[i]; }
    bool Spiral() const { return web_spiral_ || (fsw1_ && fsw1_long_); }

    Tuner tuner; // call tuner.Compute() outside the audio callback

  private:
    // Peak gain of the DaisySP Svf low-pass for a given resonance
    static float FilterPeak(float res)
    {
        const float q = 1.f / (2.f * (1.f - powf(res, 0.25f)));
        return q > 0.7072f ? q / sqrtf(1.f - 0.25f / (q * q)) : 1.f;
    }
    void ReadHardware(const HwIn& hw)
    {
        const bool boot = blocks_ < 300; // 0.3 s: time for the knobs to settle
        if(boot)
            blocks_++;
        // SW4: short press = tap tempo. Held = second layer: right column (VR1-3)
        // for the amp, left column (VR4-6) for the reverb.
        if(hw.shift && !shift_)
        {
            shift_down_ = now_;
            shift_used_ = false;
            for(int i = 0; i < 6; i++)
            {
                shift_held_[i] = hw.pot[i];
                shift_grab_[i] = false;
            }
        }
        if(!hw.shift && shift_)
        {
            if(!shift_used_ && now_ - shift_down_ < 300)
                Tap(shift_down_);
            // The knobs were used for something else: the first layer keeps its values
            // until they are moved again.
            for(int i = 0; i < 6; i++)
                if(shift_grab_[i])
                {
                    web_owns_[i] = true;
                    held_[i]     = hw.pot[i];
                }
        }
        shift_ = hw.shift;

        for(int i = 0; i < 6; i++)
        {
            phys_[i] = hw.pot[i];
            if(shift_)
            {
                if(fabsf(phys_[i] - shift_held_[i]) > 0.02f)
                    shift_grab_[i] = shift_used_ = true;
                if(shift_grab_[i])
                    extra_[i] = Clamp(phys_[i], 0.f, 1.f);
                continue;
            }
            // Last one to move wins: the page keeps its value until
            // the real knob has turned by more than 2 %.
            if(web_owns_[i] && fabsf(phys_[i] - held_[i]) > 0.02f)
                web_owns_[i] = false;
            if(!web_owns_[i])
                param_[i] = daisysp::fclamp(phys_[i], 0.f, 1.f);
        }

        if(boot)
        {
            engine_     = bank_ * 3 + hw.engine;
            pingpong_   = hw.pingpong;
            use_tap_    = hw.use_tap;
        }
        else if(shift_) // SW4 held: the toggles change role
        {
            if(hw.engine != last_engine_)
                amp_model_ = hw.engine;
            if(hw.pingpong != last_pp_)
                amp_on_ = !amp_on_;
            if(hw.use_tap != last_tapsw_)
                engine_ = (engine_ + 3) % NUM_ENGINES;
            if(hw.stop_rise)
                freeze_ = !freeze_;
            if(hw.engine != last_engine_ || hw.pingpong != last_pp_
               || hw.use_tap != last_tapsw_ || hw.stop_rise)
                shift_used_ = true;
        }
        else
        {
            if(hw.engine != last_engine_)
                engine_ = engine_ / 3 * 3 + hw.engine;
            if(hw.pingpong != last_pp_)
                pingpong_ = hw.pingpong;
            if(hw.use_tap != last_tapsw_)
                use_tap_ = hw.use_tap;
            if(hw.stop_rise)
                LoopStop();
        }
        last_engine_ = hw.engine;
        last_pp_     = hw.pingpong;
        last_tapsw_  = hw.use_tap;

        // FSW1: short press = ON/OFF, held = spiral
        if(hw.fsw1 && !fsw1_)
        {
            fsw1_down_  = now_;
            fsw1_long_  = false;
            web_spiral_ = false; // the foot always takes over
        }
        if(hw.fsw1 && now_ - fsw1_down_ >= 400)
            fsw1_long_ = true;
        if(!hw.fsw1 && fsw1_ && !fsw1_long_)
            effect_ = !effect_;
        fsw1_ = hw.fsw1;

        // FSW2: looper, held 1.5 s = clear
        if(hw.fsw2 && !fsw2_)
        {
            fsw2_down_    = now_;
            fsw2_cleared_ = false;
            LoopPress();
        }
        if(hw.fsw2 && !fsw2_cleared_ && now_ - fsw2_down_ > 1500)
        {
            LoopClear();
            fsw2_cleared_ = true;
        }
        fsw2_ = hw.fsw2;
    }

    void Tap(uint32_t when)
    {
        const uint32_t dt = when - last_tap_;
        if(dt > 80 && dt <= 2000)
            tap_time_ = dt * 0.001f;
        last_tap_ = when;
    }

    void LoopPress()
    {
        switch(loop_)
        {
            case LOOP_EMPTY:
                pos_ = len_ = 0;
                loop_       = LOOP_REC;
                break;
            case LOOP_REC:
                if(pos_ < 4800)
                    LoopClear(); // under 0.1 s: cancel
                else
                {
                    len_  = pos_;
                    pos_  = 0;
                    loop_ = LOOP_PLAY;
                }
                break;
            case LOOP_PLAY: loop_ = LOOP_OVERDUB; break;
            case LOOP_OVERDUB: loop_ = LOOP_PLAY; break;
            case LOOP_STOP:
                pos_  = 0;
                loop_ = LOOP_PLAY;
                break;
        }
    }
    void LoopStop()
    {
        if(loop_ == LOOP_PLAY || loop_ == LOOP_OVERDUB)
            loop_ = LOOP_STOP;
        else if(loop_ == LOOP_STOP)
        {
            pos_  = 0;
            loop_ = LOOP_PLAY;
        }
    }
    void LoopClear()
    {
        loop_ = LOOP_EMPTY;
        pos_ = len_ = 0;
    }

    inline void Looper(float& l, float& r)
    {
        if(loop_ == LOOP_REC)
        {
            ll_[pos_] = l;
            lr_[pos_] = r;
            if(++pos_ >= kLoopMax) // memory full: close the loop
            {
                len_  = kLoopMax;
                pos_  = 0;
                loop_ = LOOP_PLAY;
            }
        }
        else if(loop_ == LOOP_PLAY || loop_ == LOOP_OVERDUB)
        {
            // 5 ms fade at both ends to avoid a click
            const size_t edge = pos_ < len_ - pos_ ? pos_ : len_ - 1 - pos_;
            const float  g    = edge < 240 ? edge / 240.f : 1.f;
            const float  pl   = ll_[pos_] * g;
            const float  pr   = lr_[pos_] * g;
            if(loop_ == LOOP_OVERDUB)
            {
                ll_[pos_] = daisysp::SoftClip(ll_[pos_] + l);
                lr_[pos_] = daisysp::SoftClip(lr_[pos_] + r);
            }
            l += pl;
            r += pr;
            if(++pos_ >= len_)
                pos_ = 0;
        }
    }

    static inline void Peak(float& p, float x)
    {
        const float a = fabsf(x);
        p             = a > p ? a : p * 0.99985f;
    }
    static uint8_t To7(float v)
    {
        return (uint8_t)daisysp::fclamp(v * 127.f + 0.5f, 0.f, 127.f);
    }

    void UpdateState()
    {
        const int ms = (int)(tap_time_ * 1000.f + 0.5f);
        uint8_t   s[kNumState];
        for(int i = 0; i < 6; i++)
        {
            // small dead zone so that an idle knob stays quiet
            const float scaled = param_[i] * 127.f;
            s[i] = fabsf(scaled - state_[i]) > 0.7f ? To7(param_[i]) : state_[i];
            const uint8_t old = state_[19 + i];
            s[19 + i] = fabsf(extra_[i] * 127.f - old) > 0.7f ? To7(extra_[i]) : old;
        }
        s[6]  = engine_;
        s[7]  = pingpong_ ? 127 : 0;
        s[8]  = use_tap_ ? 127 : 0;
        s[9]  = effect_ ? 127 : 0;
        s[10] = Spiral() ? 127 : 0;
        s[11] = (ms >> 7) & 127;
        s[12] = ms & 127;
        s[13] = To7(sqrtf(peak_in_));
        s[14] = To7(sqrtf(peak_out_));
        s[15] = loop_;
        s[16] = len_ ? (uint8_t)((uint64_t)pos_ * 127 / len_) : 0;
        s[17] = (len_ ? len_ : loop_ == LOOP_REC ? pos_ : 0) / kSampleRate;
        s[18] = kProtocol;
        s[25] = amp_on_ ? 127 : 0;
        s[26] = amp_model_;
        s[27] = freeze_ ? 127 : 0;
        s[29] = tuner.Note();
        s[30] = tuner.Cents();
        s[28] = (uint8_t)Clamp(cpu_ * 100.f + 0.5f, 0.f, 127.f);
        for(int i = 0; i < kNumState; i++)
            state_[i] = s[i];
    }

    float                sr_ = 48000.f;
    Echo *               dl_ = nullptr, *dr_ = nullptr;
    float *              ll_ = nullptr, *lr_ = nullptr;
    daisysp::Svf         lpl_, lpr_, hpl_, hpr_;
    daisysp::Oscillator  wow_, trem_;
    daisysp::Chorus       chorus_;
    Amp                  amp_;
    Reverb               reverb_;
    Pitch                down_, up_;

    float extra_[6]      = {0.35f, 0.5f, 0.5f, 0.35f, 0.5f, 0.f};
    float shift_held_[6] = {0};
    bool  shift_grab_[6] = {false};
    bool  shift_ = false, shift_used_ = false;
    bool  amp_on_ = true, freeze_ = false;
    int   amp_model_ = 0, amp_sounding_ = 0, sounding_ = DUB, bank_ = 0;
    float duck_ = 1.f, amp_duck_ = 1.f, amp_mix_ = 1.f, rev_ = 0.f;
    float drive_ = 2.f, drive_out_ = 0.5f, back_ = 0.f, sub_lo_ = 0.f, sub_hi_ = 0.f;
    float hold_ = 0.f, hold_ph_ = 0.f, rev_ph_ = 0.f;
    float cpu_           = 0.f;
    uint32_t shift_down_ = 0;

    float param_[6]    = {0.3f, 0.4f, 0.4f, 0.5f, 0.f, 0.f};
    float phys_[6]     = {0};
    float held_[6]     = {0};
    bool  web_owns_[6] = {false};
    int   engine_ = DUB, last_engine_ = DUB, blocks_ = 0;
    bool  pingpong_ = false, use_tap_ = false, effect_ = false;
    bool  last_pp_ = false, last_tapsw_ = false, web_spiral_ = false;
    bool  fsw1_ = false, fsw1_long_ = false, fsw2_ = false,
         fsw2_cleared_  = false;
    uint32_t now_ = 0, last_tap_ = 0, fsw1_down_ = 0, fsw2_down_ = 0;
    uint8_t  tempo_msb_ = 0;
    float    tap_time_ = 0.5f, time_ = 0.4f, mix_ = 0.f, fb_ = 0.f, on_ = 0.f;
    float    wow_amt_ = 0.f, cutoff_ = 1000.f, res_ = 0.02f;
    float    peak_in_ = 0.f, peak_out_ = 0.f;
    LoopState        loop_ = LOOP_EMPTY;
    size_t           pos_ = 0, len_ = 0;
    volatile uint8_t state_[kNumState] = {0};
};
} // namespace uloweak
