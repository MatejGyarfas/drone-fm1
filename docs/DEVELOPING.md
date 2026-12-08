# Building DRⓄNE

To play DRⓄNE, read the [README](../README.md). This page is for building it yourself or changing it.

## The three commands

```sh
./dev.sh host [script]   # run the firmware on this computer: build/host/drone.wav and the screens as PNG
./dev.sh build           # the FM-1 package: build/drone.fwsc
./dev.sh plugin          # the VST3 plugin: build/plugin/Drone_artefacts/Release/VST3/DRONE.vst3
```

## Set up once

You need Python 3 with Pillow, a C compiler for the host mode, and for the FM-1 package the JieLi toolchain and three
files of the JieLi AC79 SDK. On macOS the build runs the toolchain in a `linux/amd64` Docker container by itself (have
Docker running); on Linux x86-64 it runs directly.

```sh
pip3 install Pillow mido python-rtmidi
tools/get_toolchain.sh                      # JieLi's clang for the chip, to ~/.jieli/toolchain
git clone --depth 1 --branch AC79NN_SDK_V1.2.1_2023-12-13 \
    https://gitee.com/Jieli-Tech/fw-AC79_AIoT_SDK.git ~/fw-AC79_AIoT_SDK
```

`JIELI_TOOLCHAIN` and `AC79_SDK` point elsewhere if your copies live somewhere else. The plugin needs CMake; it
fetches JUCE by itself.

## Where things are

| | |
|---|---|
| `firmware/src/drone.c` | The instrument: the nine engines, ABYSS, DOOM, CHORALE, the limiters, the screen, the main loop |
| `firmware/src/drone_fx.h` | The space: the reverb and FREEZE |
| `firmware/src/platform.c`, `firmware/hal/`, `firmware/loader/` | The platform: updates, the USB rescue, MIDI, USB audio, keys, the screen, flash |
| `tools/gen_font.py` | Draws the screen's fonts (and the circled O) into `firmware/gen/felucca_font.h` |
| `tools/build.py` | The build; it refuses what would brick an FM-1. The package's identity (`FM-1_9460`) is set here |
| `tests/host.c`, `tests/scripts/` | The host mode and a script for every engine |
| `plugin/` | The same firmware in a JUCE shell |

## Host mode

`./dev.sh host tests/scripts/engine_d.txt` runs the firmware with a script of key presses and knob turns and writes the
sound as a WAV and the screen as PNGs. A script line is a time in milliseconds and what happens:

```
200 enc 6 3        # PRESETS three clicks: CHOIR  (encoders: 0 SELECT, 1 ALGORITHM, 2..5 KNOB 1..4, 6 PRESETS)
1000 keys 0x80     # the keys as a bit mask
1300 keys 0
2500 shot          # the screen as build/host/drone-2500.png
3000 btn 4         # a tap (buttons: 0 OCT-, 1 OCT+, 2 FX, 3 SEL, 4 ENV, 5 LFO, 6 EDIT, 7 GLO, 8 HOME, 9 SAVE, 10 ARP)
9000 end
```

## Onto the FM-1

```sh
./dev.sh build
python3 tools/fm1_install.py build/drone.fwsc   # over USB; asks before it writes, restarts into your build
python3 tools/fm1_install.py --info             # what runs on the connected FM-1
```

- **It crashes:** the screen shows where, then the FM-1 restarts. Twice at boot and it goes to the USB rescue by itself.
- **It won't start at all:** hold **OCT-** while switching on: the USB rescue, no sound, only the updater.
- **The build refuses:** it checks for a 64-bit division, a call into the chip ROM, too much RAM, a register touched
  outside `hal/`. [RULES.md](RULES.md) says why each one matters.

## The rules of the chip

Integers only, no float, no 64-bit division; the sound runs in an interrupt, 256 stereo frames at a time. All of it in
[RULES.md](RULES.md); what the platform offers in [API.md](API.md).

One thing learned on the hardware: the FM-1 has the time for about thirty of CHOIR's noise bands at once, and writing
to flash stops the sound for about 50 ms. The emulator shows neither.
