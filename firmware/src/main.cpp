// U-LOWEAK: amp, 6 engines, stereo echo, big reverb, 90 s looper,
// all driven over USB by the U-LOWEAK.html web page
#include "pedal_devkit.h"
#include "usbd_core.h"
#include <cstring>
#include "uloweak_core.h"

using namespace daisy;
using namespace daisy::pedal_devkit;

extern "C" USBD_HandleTypeDef hUsbDeviceFS;
extern "C" uint8_t            usbd_mode; // 0 = serial port, 1 = MIDI

Hardware     hw;
uloweak::Core core;
CpuLoadMeter  cpu;

uloweak::Echo DSY_SDRAM_BSS echo_l;
uloweak::Echo DSY_SDRAM_BSS echo_r;
float DSY_SDRAM_BSS        loop_l[uloweak::kLoopMax];
float DSY_SDRAM_BSS        loop_r[uloweak::kLoopMax];
float DSY_SDRAM_BSS        fx_mem[uloweak::kFxMem];

// ---- Queues: one writer and one reader each ----
struct CcQueue
{
    static constexpr uint32_t kSize = 256;
    volatile uint8_t          cc[kSize], val[kSize];
    volatile uint32_t         w = 0, r = 0;
    void                      Push(uint8_t c, uint8_t v)
    {
        if(w - r >= kSize)
            return;
        cc[w % kSize]  = c;
        val[w % kSize] = v;
        __DMB();
        w = w + 1;
    }
    bool Pop(uint8_t& c, uint8_t& v)
    {
        if(r == w)
            return false;
        c = cc[r % kSize];
        v = val[r % kSize];
        __DMB();
        r = r + 1;
        return true;
    }
};
CcQueue       from_usb, from_din;
volatile bool send_all = true;

// ---- USB MIDI ----
UsbHandle usb;

// 4-byte packets: [type, status, number, value]
void UsbReceive(uint8_t* buf, uint32_t* len)
{
    for(uint32_t i = 0; i + 4 <= *len; i += 4)
    {
        if((buf[i] & 0x0F) != 0x0B || (buf[i + 1] & 0xF0) != 0xB0)
            continue; // only Control Change is kept
        if(buf[i + 2] == uloweak::CC_ASKSTATE)
            send_all = true;
        else
            from_usb.Push(buf[i + 2] & 0x7F, buf[i + 3] & 0x7F);
    }
}

// Sends the page whatever changed. Never blocks, even when nobody listens.
void UsbSendState()
{
    static uint8_t sent[uloweak::kNumState];
    static bool    known[uloweak::kNumState];
    static uint8_t bufs[2][60];
    static int     which = 0;

    if(hUsbDeviceFS.dev_state != USBD_STATE_CONFIGURED)
    {
        send_all = true;
        return;
    }
    if(send_all)
    {
        send_all = false;
        for(auto& k : known)
            k = false;
    }
    // Two buffers: never write into the one USB is busy sending.
    uint8_t* b = bufs[which];
    int      n = 0;
    int      idx[15];
    uint8_t  v[15];
    for(int i = 0; i < uloweak::kNumState && n < 15; i++)
    {
        const uint8_t s = core.State(i);
        if(known[i] && sent[i] == s)
            continue;
        b[n * 4 + 0] = 0x0B;
        b[n * 4 + 1] = 0xB0;
        b[n * 4 + 2] = uloweak::kStateCc[i];
        b[n * 4 + 3] = s;
        idx[n]       = i;
        v[n]         = s;
        n++;
    }
    if(n && usb.TransmitInternal(b, n * 4) == UsbHandle::Result::OK)
    {
        which ^= 1;
        for(int k = 0; k < n; k++)
        {
            sent[idx[k]]  = v[k];
            known[idx[k]] = true;
        }
    }
}

// ---- Audio ----
void AudioCallback(AudioHandle::InputBuffer  in,
                   AudioHandle::OutputBuffer out,
                   size_t                    size)
{
    cpu.OnBlockStart();
    hw.UpdateAllControls();
    uint8_t c, v;
    while(from_usb.Pop(c, v))
        core.HandleCc(c, v);
    while(from_din.Pop(c, v))
        core.HandleCc(c, v);

    uloweak::HwIn h;
    for(int i = 0; i < 6; i++)
        h.pot[i] = hw.pot[i].Value();
    switch(hw.sw1.Read())
    {
        case Switch3::POS_UP: h.engine = 0; break;
        case Switch3::POS_DOWN: h.engine = 2; break;
        default: h.engine = 1; break;
    }
    h.pingpong  = hw.sw2.Pressed();
    h.use_tap   = hw.sw3.Pressed();
    h.shift     = hw.sw4.Pressed();
    h.stop_rise = hw.sw5.RisingEdge();
    h.fsw1      = hw.fsw_1.Pressed();
    h.fsw2      = hw.fsw_2.Pressed();
    core.Process(h, in[0], out[0], out[1], size, System::GetNow());
    cpu.OnBlockEnd();
}

// ---- Memory: amp and reverb settings survive a power cycle ----
struct Saved
{
    uint32_t        magic = 0x554C5731; // "ULW1": recognises our own data
    uloweak::Memory mem;
    bool            operator!=(const Saved& o) const
    {
        return memcmp(this, &o, sizeof(Saved)) != 0;
    }
};
PersistentStorage<Saved> storage(hw.seed.qspi);

void LoadMemory()
{
    storage.Init(Saved());
    if(storage.GetSettings().magic != Saved().magic)
        storage.RestoreDefaults(); // something else was stored there
    core.Recall(storage.GetSettings().mem);
}

// Saves 4 s after the last change, to spare the flash memory.
void SaveMemoryIfQuiet(uint32_t now)
{
    static Saved    last = storage.GetSettings();
    static uint32_t changed = 0;
    static bool     pending = false;
    Saved           s;
    s.mem = core.Snapshot();
    if(s != last)
    {
        last    = s;
        changed = now;
        pending = true;
    }
    else if(pending && now - changed > 4000)
    {
        pending               = false;
        storage.GetSettings() = s;
        storage.Save();
    }
}

int main(void)
{
    hw.Init();
    hw.seed.SetAudioBlockSize(48);
    core.Init(hw.seed.AudioSampleRate(), &echo_l, &echo_r, loop_l, loop_r, fx_mem);
    LoadMemory();
    cpu.Init(hw.seed.AudioSampleRate(), hw.seed.AudioBlockSize());

    // USB-C port of the Seed module, seen by the computer as a MIDI device
    usbd_mode = 1;
    usb.Init(UsbHandle::FS_INTERNAL);
    System::Delay(10);
    usb.SetReceiveCallback(UsbReceive, UsbHandle::FS_INTERNAL);

    hw.midi.StartReceive(); // the MIDI IN socket understands the same messages
    hw.seed.StartAudio(AudioCallback);

    uint32_t last_send = 0, last_tune = 0;
    while(true)
    {
        const uint32_t now = System::GetNow();

        hw.midi.Listen();
        while(hw.midi.HasEvents())
        {
            MidiEvent e = hw.midi.PopEvent();
            if(e.type == ControlChange)
            {
                const ControlChangeEvent cc = e.AsControlChange();
                from_din.Push(cc.control_number, cc.value);
            }
        }

        if(now - last_send >= 25)
        {
            last_send = now;
            core.SetCpu(cpu.GetAvgCpuLoad());
            UsbSendState();
            SaveMemoryIfQuiet(now);
        }

        if(now - last_tune >= 100)
        {
            last_tune = now;
            core.tuner.Compute();
        }

        // LED2: green = bypass, otherwise the engine colour. It blinks fast while
        // SW4 is held (second layer), slowly while the reverb is frozen.
        static constexpr uint8_t kColor[7][3] = {{1, 0, 0},  // DUB: red
                                                 {0, 0, 1},  // LUMIERE: blue
                                                 {1, 0, 1},  // PARANO: purple
                                                 {0, 1, 1},  // ENVERS: cyan
                                                 {1, 1, 0},  // BITS: yellow
                                                 {1, 1, 1},  // SUB: white
                                                 {0, 1, 0}}; // bypass: green
        const uint8_t* c = kColor[core.Effect() ? core.CurrentEngine() : 6];
        const bool lit = core.Shift() ? (now / 80) & 1 : !core.Frozen() || (now / 400) & 1;
        hw.led2.Set(lit * c[0], lit * c[1], lit * c[2]);

        // LED1: the looper
        bool on = false;
        switch(core.Loop())
        {
            case uloweak::LOOP_REC: on = true; break;
            case uloweak::LOOP_OVERDUB: on = (now / 125) & 1; break;
            case uloweak::LOOP_PLAY: on = (now / 500) & 1; break;
            default: break;
        }
        hw.led1.Set(on ? 1.f : 0.f);
        hw.led1.Update();
        hw.led2.Update();

        // LED on the Seed module: beats in tempo
        const uint32_t beat = (uint32_t)(core.TapTime() * 1000.f);
        hw.seed.SetLed(beat && (now % beat) < 60);
        System::Delay(1);
    }
}
