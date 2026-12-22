# U-LOWEAK

**weak signal, strong echoes // feedback > 1.0**

An open guitar multi-effect for the Electrosmith Daisy Seed3 Pedal DevKit: an amp, six echo engines, a reverb that can last 25 seconds, a 90-second looper, and a web page that turns your computer into the pedal's front panel.

![The U-LOWEAK web panel](docs/screenshot.png)

## The story

It started with guitars gathering dust, and a bare green circuit board on a desk.

The board was a Daisy Seed3 Pedal DevKit: six knobs, three toggles, two footswitches, and nothing inside. It needed a sound, and it needed a name.

The name is two words pushed together: **low** and **weak**. I like those words, and I like the contradiction even more, because nothing this pedal does is low or weak. A guitar is a **weak signal**. Feed it back on itself with a gain above one and it comes back as **strong echoes**, until it eats everything.

That is exactly what happened the first evening. With the resonance and the repeats both turned all the way up, the delay started to scream. The pedal keeps a guard against that squeal now, and one footswitch that deliberately removes it for as long as you hold it. That one is called the spiral.

Then came the question every builder asks sooner or later: *doesn't this already exist?* It does, in pieces. There are wonderful open Daisy pedals out there, and even Linus Torvalds has built a guitar pedal that is tuned from a web page. But none of them ran on this board, with these sounds. So LOWEAK grew a **U**, for Ultimate: an amp in front, a cathedral behind, three stranger engines, a tuner, and a memory.

It likes its echoes dark and a little unstable, but it is not locked to a style. Turn the knobs.

## What is inside

Signal path: guitar → amp → engine → echoes → reverb → looper → output.

| Block | What it does |
|---|---|
| **Amp** | Clean, Crunch or Lead, with gain, tone, volume, a soft noise gate and a speaker cabinet. The tubes are computed at 192 kHz to keep them free of digital fizz. |
| **Six engines** | **Dub** (tape echo with wow and a resonant filter), **Lumière** (chorus), **Parano** (saturation and tremolo), **Envers** (the echoes come back reversed), **8-bit** (bit and sample-rate crusher), **Sub** (one octave down, one octave up). |
| **Echo** | Stereo, 50 ms to 2 s, ping-pong, tap tempo, and the spiral. |
| **Reverb** | Eight delay lines feeding each other, from a small room to a 25 s tail, with shimmer (a rising octave) and freeze. |
| **Looper** | 90 seconds, stereo, overdub. |
| **Tuner** | Shown on the web page. |
| **Memory** | Amp and reverb settings survive a power cycle. |

Listen to [docs/demo.mp3](docs/demo.mp3): five seconds of dry signal, then the eight factory sounds. It was rendered on a computer from a synthetic plucked string, not recorded from a real guitar.

## Status: read this first

Version 1.0 has been verified **in simulation only**. The sound engine and the controls run through an automated test bench on a desktop computer, and the web panel is tested against that simulated pedal. It has **not yet been confirmed on the real board**: USB, the physical controls, the audio jacks, the settings memory and the bootloader route are still to be proven on hardware.

So turn your volume down before the first note, and please open an issue to say how it went.

## What you need

- An Electrosmith Daisy Seed3 Pedal DevKit and its 9 V supply
- Two footswitches on the FSW_1 and FSW_2 connectors
- A USB-C cable, plugged into the **Seed module** (the small board), not the carrier board
- Chrome or Edge (Firefox cannot talk to USB devices)

## Flashing

U-LOWEAK is loaded through the **Daisy bootloader**. A program flashed the classic way has to fit in 128 KB, and U-LOWEAK already fills 93 % of that. The bootloader is a small program that lives in those 128 KB and loads the real one from the 8 MB flash chip next to it. You install it once.

### Once: install the bootloader

1. Hold **BOOT**, press and release **RESET**, release **BOOT**.
2. Open the [Daisy Web Programmer](https://flash.daisy.audio) and connect to the board.
3. Choose the file `bin/dsy_bootloader_v6_4-intdfu-2000ms.bin` and program it.
4. Press **RESET**. The LED on the Seed now pulses slowly for about two seconds at each start-up: that is the bootloader waiting for a program.

### Every update: load U-LOWEAK

1. Press **RESET**, then press **BOOT** while the LED pulses. It blinks quickly to say it will keep waiting.
2. In the Web Programmer, connect again, choose `bin/U-Loweak.bin` and program it.
3. The pedal starts on its own. The RGB LED turns green.

If the LED flashes an SOS pattern, the bootloader was given a program that was not built for it.

### Fallback: no bootloader

`bin/U-Loweak-no-bootloader.bin` is the same firmware built the classic way. Flash it like any Daisy example (BOOT + RESET, then program the file). It needs no bootloader, and it overwrites the bootloader if one is installed.

## Playing it

Open `web/U-LOWEAK.html` in Chrome or Edge, click **Connect the pedal**, and allow MIDI access. The page needs no internet connection and no installation. The real controls stay live: the last one to move wins.

| Control | Normal | While SW4 is held |
|---|---|---|
| VR1 | echo time | amp gain |
| VR2 | repeats | amp tone |
| VR3 | colour (filter) | amp volume |
| VR4 | echo level | reverb level |
| VR5 | depends on the engine | reverb size |
| VR6 | depends on the engine | shimmer |
| SW1 | engine (three per bank) | amp model |
| SW2 | ping-pong | amp on / off |
| SW3 | echoes in tempo | switch engine bank |
| SW4 | short press: tap tempo | |
| SW5 | looper stop / play | freeze the reverb |
| FSW1 | short: effect on / off. Held: spiral | |
| FSW2 | looper: record, play, overdub. Held 1.5 s: clear | |

| Engine | LED | VR5 | VR6 |
|---|---|---|---|
| Dub | red | wow | resonance |
| Lumière | blue | chorus depth | chorus speed |
| Parano | purple | saturation | tremolo speed |
| Envers | cyan | reverse amount | wow |
| 8-bit | yellow | resolution | sample rate |
| Sub | white | octave down | octave up |

Green means the effect is off. Fast blinking means SW4 is held. Slow blinking means the reverb is frozen.

## MIDI

Everything the page does is plain MIDI Control Change, on any channel, over USB or the MIDI IN socket. Any controller or DAW can drive the pedal.

| CC | Function |
|---|---|
| 20 to 25 | VR1 to VR6 |
| 26 | engine, 0 to 5 |
| 27, 28 | ping-pong, echoes in tempo |
| 29, 30 | effect on, spiral (while 127) |
| 31, 32, 33 | looper press, stop / play, clear |
| 34 | tap |
| 36 + 37 | tempo in ms, upper then lower 7 bits |
| 50 to 52 | amp gain, tone, volume |
| 53 to 55 | reverb level, size, shimmer |
| 56, 57 | amp on, amp model (0 to 2) |
| 58 | reverb freeze |
| 119 | ask the pedal for its full state |

## Building from source

You need the ARM GNU toolchain, plus [libDaisy](https://github.com/electro-smith/libDaisy) and [DaisySP](https://github.com/electro-smith/DaisySP), both built.

```sh
cd firmware
make LIBDAISY_DIR=/path/to/libDaisy DAISYSP_DIR=/path/to/DaisySP
make APP_TYPE=BOOT_NONE ...   # the no-bootloader variant
```

`uloweak_core.h` and `uloweak_fx.h` hold all the sound and the control logic, with no dependency on the board. `main.cpp` is the thin layer that wires them to the hardware.

## Credits and licence

U-LOWEAK is released under the MIT licence. It is built on libDaisy and DaisySP by Electrosmith, both MIT. The bootloader binary in `bin/` comes unmodified from libDaisy.

U-LOWEAK is an independent project. It is not affiliated with or endorsed by Electrosmith.
