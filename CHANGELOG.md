# Changelog

## 1.2

Tested on a real FM-1.

- LŸR, the TUNE page: KNOB 4 picks the voice to tune, 1 .. 8. A white key still picks it too.
- LAYERS plays more notes at once: three of them came late on the FM-1. Its silent strings are no longer worked out,
  from the third note the bed's doubled oscillators go, and from the fourth each note keeps its strings and air on one
  side (the notes by turns left and right).
- Every engine is lighter: a sine is looked up in a table, not worked out.
- LOAD on the GLOBAL page: how much of the processor the sound takes, and the worst moment.
- A guard over the processor: the engines give way for each other's notes (a CHOIR note and a LAYERS note together
  rattled loudly and froze the panel), and where a block still takes over 80 % of its time they are thinned step by
  step (ECO 1 .. 4 beside LOAD). If that is not enough, the note that came last is taken out again and the screen says
  FULL: a note less, never a rattle.
- AIR and METAL at 0 are really off (they were still worked out).
- The GLOBAL page opened from a second page is drawn whole.

## 1.1

- LIGHTS: a backlight for all the keys and buttons, off .. 8, so the panel can be read in the dark. On the GLOBAL
  page (GLO), turn PRESETS. Sounding notes and buttons that are on stay fully lit. Tested on a real FM-1.

## 1.0

The first release.

- Nine engines: SWARM, LAYERS, RESON, CHOIR, LYR, NTRON, OBJECT, FLUCTUS, GRANUM. Four notes at once; keys latch (HOLD).
- The space: a reverb from 1.5 s to 60 minutes or for ever, FREEZE with a second space for what is played over it, SIZE.
- ABYSS, DOOM and CHORALE after every engine; ATTACK and RELEASE from 10 ms to 25 s; DRIFT.
- A start-up screen; the screen in red, white and grey, with a circled O in the names.
- Nothing is saved by itself: SAVE held half a second saves everything.
- A VST3 plugin of the same code (macOS).
- Package identity `FM-1_9460`, with the update loader.

First runs on a real FM-1 (December 2026) changed three things: all of CHOIR's notes share what one note may cost (two
notes rattled), a save no longer comes by itself (it cut a hole into the reverb's tail), and the output is a quarter
quieter.
