# DRⓄNE

**A dark ambient drone synthesizer for the M-VAVE FM-1.** Nine engines, four notes at once, and a reverb that runs from
1.5 seconds to for ever. Keys latch: press a few, take your hands off, and shape what stands there.

<p align="center"><img src="docs/img/readme-screens.png" width="740" alt="DRONE's start-up screen, the CHOIR engine and its VOICES page"></p>

- **Try it in the browser:** [the FM-1 emulator with DRⓄNE](https://joakimeriksson.github.io/fm1-emu/?fw=link&package=https://raw.githubusercontent.com/MatejGyarfas/drone-fm1/main/release/drone.fwsc&name=DRONE) (press Start; headphones help)
- **Get it:** [`drone.fwsc` from the releases](https://github.com/MatejGyarfas/drone-fm1/releases)
- **One page of everything:** the [cheat sheet](docs/DRONE-cheatsheet.pdf)
- No samples: every sound is made in code. Made by PHRAGMENTS. GPL-3.0.

> **Status: 1.1.** Tested on a real FM-1: installed from M-VAVE's V15 firmware and left again for V15. Installing
> firmware is at your own risk.

<p align="center"><a href="docs/DRONE-cheatsheet.pdf"><img src="docs/img/cheatsheet.png" width="740" alt="The DRONE cheat sheet: every control and all nine engines on one page"></a></p>

## Install

1. Download `drone.fwsc` from the [releases](https://github.com/MatejGyarfas/drone-fm1/releases).
2. Connect the FM-1 over USB and install the file with your FM-1 flasher (it was installed with M-Flasher from the
   stock V15 firmware), or from a computer with Python: `python3 tools/fm1_install.py drone.fwsc`.
3. The FM-1 restarts into DRⓄNE.

**Leaving it again:** DRⓄNE carries the update loader, so M-VAVE's firmware or any other installs over it the same way.
**If it does not start:** switch off, hold **OCT-** and switch on. That is the USB rescue: no sound, only the updater.
The package's identity is `FM-1_9460`.

## The first drone

1. Switch on. After the start-up screen you are in SWARM, an octave down, with **HOLD** lit.
2. Press a key and let go: the note stays. Press more keys (up to four). Press a sounding key again to end its note.
3. Turn **KNOB 1..4**: they are the four dials on the screen.
4. Turn **PRESETS** for another engine. What already sounds goes on in its own engine; the keys now play the new one.
5. Turn **SELECT** for more SPACE. Tap **FX** to freeze the tail.
6. Hold **ARP** to end everything.

## The controls

| Control | What it does |
|---|---|
| Keys | With HOLD on, a key switches its note on, and off again. With HOLD off they play as long as they are held. Four notes at once; a fifth shows FULL |
| **ARP** | Tap: HOLD on / off (off lets the drone go). Hold: every note ends, HOLD stays |
| **KNOB 1..4** | The engine's four settings, as the dials on the screen show them |
| **PRESETS** | The engine: SWARM, LAYERS, RESⓄN, CHⓄIR, LŸR, NTRⓄN, ⓄBJECT, FLUCTUS, GRANUM |
| **SELECT** | SPACE, the reverb: off, a tail of 1.5 s up to 60 minutes, or for ever |
| **ALGORITHM** | DOOM: the sound folded and frayed. (LŸR and NTRⓄN: their own DRIVE) |
| **FX** | Tap: FREEZE, the tail stays as it is and what you play gets a tail of its own. Hold and turn ALGORITHM: CHORALE |
| **EDIT** | The MORE page: KNOB 1 one more setting of the engine, KNOB 2 DRIFT, KNOB 3 ABYSS, KNOB 4 SIZE; SELECT is ATTACK and ALGORITHM is RELEASE there |
| **ENV** | The engine's second page (CHⓄIR, LŸR, NTRⓄN, FLUCTUS, GRANUM) |
| **LFO** | LŸR: the TUNE page. NTRⓄN: SYNC, PWM, SPEED |
| **OCT- OCT+** | The octave, -3 .. +3. It always wakes at -1 |
| **SAVE** | Hold half a second: everything is saved (see below) |
| **GLO** | The GLOBAL page: MIDI channel, clock sync, tempo, click; PRESETS is LIGHTS there, the backlight of all keys and buttons, off .. 8. LOAD shows how much of the FM-1's processor the sound takes just now, and the worst moment (PEAK). GLO or HOME: back |
| **HOME** | Back to the engine's first page |
| **PLAY** | Starts and stops the clock (it drives the click and goes out as MIDI clock) |
| MASTER | The volume |

The red stripe by the engine's name breathes while that engine sounds. A dial turns red while you turn its knob.

### Lights

All the keys and buttons can be lit faintly, so you can read the panel in the dark. Press **GLO** and turn **PRESETS**:
LIGHTS goes from OFF to 8 (it wakes at 4). Notes that sound and buttons that are on stay fully lit, so they stand out
from the backlight. Hold SAVE to keep the setting.

### Saving

Nothing is saved by itself. **Hold SAVE for half a second**: the engine, every knob, the space and the octave are
written to memory, and the screen says SAVED. The button is lit while something is not saved. Writing to memory stops
the FM-1's sound for a moment, so if something sounds, the output is closed softly for an instant and opened again;
in silence nothing is heard. What you do not save is gone when you switch off.

## What every engine plays into

| Setting | Where | What it does |
|---|---|---|
| **SPACE** | SELECT | The reverb's tail: off, 1.5 s .. 60 minutes, for ever. The longer it is, the more slowly it fills. At "for ever" nothing new goes in |
| **FREEZE** | FX | Holds the tail as it is. Notes played over it get a second space of their own |
| **SIZE** | MORE, KNOB 4 | How large the reverb's room is, 1 .. 8 |
| **DOOM** | ALGORITHM | Folds the sound through a sine, then lets left and right push each other: from brighter and fuller to noise with the note in it. As loud whatever it does |
| **CHORALE** | FX held + ALGORITHM | Eight sympathetic strings tuned to a Hijaz scale over the lowest note held: whatever plays, they ring in that key |
| **ABYSS** | MORE, KNOB 3 | What makes a low drone dark and not only low: grit between 100 and 500 Hz from what is played, and a rumble under it |
| **DRIFT** | MORE, KNOB 2 | How far everything wanders by itself, in pitch and level |
| **ATTACK, RELEASE** | MORE, SELECT and ALGORITHM | How a note comes and goes, 10 ms .. 25 s |

## The nine engines

### A · SWARM
Four oscillators a note.

| Knob | |
|---|---|
| SPREAD | Unison; detuned by 0.03 .. 4 Hz (a beat that stays the same on every note); then chords and clusters |
| WARP | Each oscillator pushes its neighbour's phase: from a shimmer to metal |
| COLOR | The sine folded: more and more overtones |
| HORN | Towards low brass: brighter as it swells, an octave below joins in |
| MASS (MORE) | Layers under and over the note: an octave below, an octave above, a twelfth above. Broader, not louder |

### B · LAYERS
Every note is four things with their own levels.

| Knob | |
|---|---|
| BOW | The bed from a sine towards a bowed double bass; from 11 celli join an octave up, from 21 violins two octaves up. The line under the name says who plays |
| BED | How loud the bed is |
| AIR | Noise in a narrow band two octaves over the note: wind with a pitch |
| METAL | Now and then the partials of a struck bar swell in and ring out |
| SUB (MORE) | The sine an octave below, from none to all of it |

### C · RESⓄN
Eight modes of something that rings, set off by noise or by strikes.

| Knob | |
|---|---|
| MODEL | What rings: HARMONIC, STRING, TUBE, BAR, PLATE, BELL, GONG, HIJAZ |
| RING | How long: from a thud to minutes |
| DUST | From steady noise (a bow, wind) to single strikes |
| BRIGHT | How much of the high modes |
| SUB (MORE) | A sine an octave below, for what metal has not got |

### D · CHⓄIR
On every harmonic of the note a narrow band of noise, as many singers a little apart make it; the vowel says how loud
each one is.

| Knob | |
|---|---|
| VOWEL | U, O, A, E, I and everything between |
| CHOIR | How many sing: a few voices in tune .. a hall full |
| SWELL | Each section fades and comes back in its own time |
| MOVE | The vowels wander by themselves |
| THROAT (MORE) | Giants .. children |
| HARMONY (ENV) | Three more sections on degrees of the Hijaz scale over the note; now and then one glides to another |
| GHOST (ENV) | One more an octave up, falsetto, soft |

On the FM-1 all the choir's notes share what one note may cost: a chord is darker than a single note, and a note that
fades gives its brightness to the one that comes. (The plugin gives every note everything.)

### E · LŸR
Eight voices after the plan of the SOMA LYRA-8, no scale: each white key is a sensor for one voice, tuned where you
like. The voices push each other's pitch in pairs, then run through two delays that feed each other.

| Knob | |
|---|---|
| SHARP | The wave, from a triangle to nearly a square |
| FM | How far the voices push each other |
| TIME | The delay, 20 ms .. 0.73 s; turning it bends what rings |
| FEEDBK | Each delay into the other; at the top it sustains itself |
| SOURCE (MORE) | What pushes a pair: its neighbour .. everything that comes out |
| DRIVE (ALGORITHM) | The delay's output into a clipper |
| MIX, RATE, DEPTH, DIST (ENV) | The delay's level; how fast and how far two slow oscillators swing its time; how much of the clipped sound |

**TUNE (LFO):** KNOB 4 picks a voice, 1 .. 8 (pressing its white key picks it too), then KNOB 1 tunes it in semitones
and KNOB 2 finely. Eight tunings are kept:
tap **SAVE** for the next one; **SAVE and a white key** puts the tuning into that memory. The octave buttons move all eight.

### F · NTRⓄN
Two oscillators a note into one resonant filter and an overdrive, after the plan of the Behringer Neutron.

| Knob | |
|---|---|
| SHAPE | Both oscillators' wave: sine, triangle, saw, square, narrow pulse and between |
| DETUNE | The second against the first, to 4 Hz |
| CUTOFF | 30 Hz .. 10 kHz |
| RESO | The filter's peak; at the top it nearly sings by itself |
| OSC 2 (MORE) | The second oscillator's interval: an octave down .. two octaves up |
| DRIVE (ALGORITHM) | The overdrive after the filter |
| MODE, PULSE, DEPTH, NOISE (ENV) | Low-pass, band-pass or high-pass; how fast and how far a slow oscillator moves the cutoff; noise into the filter |
| SYNC, PWM, SPEED (LFO) | The second oscillator restarts with the first and sweeps upward; the pulse's width swings, and how fast |

### G · ⓄBJECT
Bodies that are rubbed, bowed and scraped. Nothing is struck.

| Knob | |
|---|---|
| BODY | GONG, CYMBAL, BOWL (it beats), WATER (a waterphone: its pitches swim), WIRE |
| EXCITE | RUB (a rubber ball dragged over it), BOW (one of its modes starts to sing), SCRAPE (grit), and between |
| PRESS | How hard: light wakes the high modes, hard the low ones, rougher |
| DAMP | How long the body rings |
| SCALE (MORE) | Its size, two octaves either way |

ATTACK is how fast the hand comes, RELEASE how fast it damps the body.

### H · FLUCTUS
Three layers on one pitch, none of them standing still.

| Knob | |
|---|---|
| CHOIR | Three detuned saws through a low-pass that follows the note |
| PARTIAL | Eight harmonics, each wandering in level and a little in tune |
| BREATH | Noise through three resonators on the note, its octave and its twelfth |
| MOTION | How far everything wanders: pitches, the filter, the harmonics, where the note sits |
| TIMBRE (MORE) | The brightness of all three |
| DETUNE, STRETCH, GLASS, TIDE (ENV) | The saws apart; the harmonics pulled apart, towards bells; the resonators from air to glass; the brightness rising and falling once a minute |

### I · GRANUM
Grains cut live from what the other engines play. It keeps the last second and a half of the other engines; a key plays short pieces of that, many at once, at the key's pitch (C3: as it was played).

| Knob | |
|---|---|
| GRAIN | A piece's length, 10 ms .. 1 s |
| DENSITY | 1.5 .. 96 pieces a second |
| SPRAY | How far from the place and the beat each one falls |
| SCALE | More and more of them an octave, a fifth, a Hijaz degree away |
| SOURCE (MORE) | ENGINES, or TONE: a tone of its own, so it plays with nothing else sounding |
| SCAN, REVERSE, SHAPE, LOCK (ENV) | How fast it moves through what is kept; how many play backwards; the window, soft .. struck; LOCK keeps what is there |

It listens only while another engine sounds: let that go and the grains go on from what was last there. Sparse grains
are sent into the reverb a little harder, so they have a space too.

## MIDI and USB

From the platform underneath, not yet checked with DRⓄNE on the hardware: notes in over USB and the TRS jack
with velocity, pitch bend, the sustain pedal, MIDI clock in and out; USB audio into a computer or phone; the notes you
play go out over USB-MIDI. The MIDI channel, SYNC, the tempo and the click are on the GLOBAL page.

## Good to know

- Four notes at once, over all engines together.
- CHⓄIR is the heaviest engine: on the FM-1 its chords are darker than its single notes (see above).
- The FM-1's processor is small for this much sound, so a guard watches it. When several engines play at once they
  are thinned a little (CHⓄIR darker, LAYERS without its doubled strings), and if that is not enough the note you
  played last is taken out again and the screen says FULL. LOAD on the GLOBAL page shows where you are; ECO beside it
  shows that the guard is at work.
- At SPACE "for ever" the reverb takes nothing new: what you play then is dry. One step lower it goes in again.
- DRⓄNE also runs as a VST3 plugin on the Mac (`./dev.sh plugin`), the same code with a window.

## Building it, changing it

[docs/DEVELOPING.md](docs/DEVELOPING.md): how to build the package and the plugin, how to run the firmware on a
computer, and the rules of the chip. What changed when: [CHANGELOG.md](CHANGELOG.md).

## Credits and licence

GPL-3.0-only: you may change and share it, and whoever gets your firmware gets its source. Details and third-party
parts in [LICENSING.md](LICENSING.md).

DRⓄNE (the engines, the effects, the screen) by PHRAGMENTS. It is a fork of [Dinghy](https://github.com/zvenson/dinghy)
by zvenson, which stands on Felucca by Leo Kuroshita (Hügelton Instruments) and SLOOP by isod89; the update loader's
screen after Skiff (illuminus5). LŸR and NTRⓄN follow the plans of the SOMA LYRA-8 and the Behringer Neutron, none of their circuits. The screen's font is
Barlow Condensed (SIL OFL 1.1).
