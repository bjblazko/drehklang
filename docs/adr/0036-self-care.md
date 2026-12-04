# 0036: Self care — kanso's meditations and sleep sounds, made on the device

## Status

Accepted — 2026-12-04. Design:
[`docs/superpowers/specs/2026-12-04-self-care-design.md`](../superpowers/specs/2026-12-04-self-care-design.md);
plan: [`docs/superpowers/plans/2026-12-04-self-care.md`](../superpowers/plans/2026-12-04-self-care.md).
Adds an eleventh main-menu entry (ADR 0018's mask).

## Context

The user falls asleep to kanso's Selfcare (the sibling project): guided
meditations and sounds made in the browser. On the phone the sound
crackles and the phone runs short of power. Drehklang should do it in bed,
over Bluetooth headphones.

## Decision

1. **The sounds are synthesised on the device** from kanso's recipes
   (`lib/selfcare/`, host-tested): a noise layer (white, pink, brown,
   waves) and a soundscape (chord with chimes, deep, spheres, music box,
   lofi), each at its own level, kanso's 1.6 x for the soundscape.
   Endless: the main menu's sleep timer ends them (its fade reaches the
   tone output through `outputGain`, then the device sleeps). kanso's own
   timer was built first and dropped the same day (user, 2026-12-04): two
   timers for one job, and only the sleep timer turns the device off. Rejected: pre-rendered files — the
   levels would be fixed per file, and every combination a file (~5 GB
   with English).
2. **kanso's room is a convolution with seconds of noise; here it is
   Freeverb's network** (8 combs, 4 allpasses a side) **without damping
   and with true allpasses**, levelled by measuring its own impulse
   energy against WebAudio's normalisation (0.066 x seconds). With
   damping, low tones came out 7.6 dB louder than noise; Freeverb's own
   allpasses took 5-8 dB off high tones.
3. **Loudness is checked against kanso itself**: pads.js played in
   headless Chromium (Playwright from kanso's e2e), mono RMS, mean of
   several runs (kanso rolls its room and notes anew each start). Each
   soundscape here is within 2 dB (`test_every_soundscape_is_as_loud_as_kanso`).
4. **Meditations play in a player of their own**, not Now Playing: kanso's
   clips (copied to the card as 24 kHz mono WAV by
   `scripts/selfcare/import-from-kanso.sh`), placed by kanso's plan
   (pauses stretched to fill the minutes), the singing bowl made here and
   ringing under the first words, no closing bowl for falling asleep.
   Rejected: decoding kanso's MP3s on the device (a second decoder path);
   rendering each meditation to one file (loses the mixer).
5. **Everything goes through one mixer on the tone output's task**
   (`ToneOutput`, ADR 0024) at 32 kHz, which owns the DAC and hands every
   chunk to Bluetooth (ADR 0027). A meditation's next line is read into
   PSRAM on the main loop ahead of time; the audio task never reads the
   card.
6. **Self care holds the night**: no podcast session while it sounds (one
   would stop it and restart the device), the USB drive is refused while
   it sounds, and it does not start while the drive is on.

## Consequences

- Render time per 4 ms chunk, measured 2026-12-04 (average): chord 1.44
  ms, deep 0.76, spheres 1.31, music box 1.02, lofi 1.66, a meditation
  0.2-1.1. That took the `selfcare` files at -O2 (the firmware is -Os), a
  list of the sounding notes, lofi's keys as one voice, and the bowl's
  strike without a `pow()` per sample (7 ms of a 4 ms chunk at first).
- A computed room colours pure tones more than kanso's: a chime may land
  in a valley and sound faint. Judged by ear on the device.
- A meditation needs ~115 MB on the card for both voices and languages.

## Implementation status

Device checks 2026-12-04 (2.9.0-dev): every soundscape rendered within
budget; meditation "Kurze Pause" from the card to its end; screens,
levels by knob (remembered), Stop; PODNOW while sounding starts nothing;
USB drive refused.

Bugs found on the device, in order:

1. **The bowl's strike took 7 ms of a 4 ms chunk**: `std::pow` per sample
   for eight tones and the hum. Now a factor per sample.
2. **A meditation started (debug command) while the USB drive was
   exported** read the card under the Mac's mount. Self care now refuses
   to start while the drive is on.
3. **A level row ignored taps**: the handler read the user data of the
   clicked child, not the button (`lv_event_get_current_target`).
4. **The edit mode ended at once**: the player's tick compared the loop's
   start time with a tap handled later in the same pass, unsigned.
5. **Bluetooth was silent though connected and streaming** after many
   restarts that day; a power cycle cured it (AGENTS.md, stuck
   peripherals), not Self care.
