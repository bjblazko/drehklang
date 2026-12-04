# Self care: meditations and sleep sounds

Date: 2026-12-04. Status: draft for approval.

## Why

The user falls asleep to kanso's Selfcare (the sibling project `../kanso`):
its guided meditations and its sounds (noise and soundscapes). On the phone
the sound crackles and the phone runs short of power. Drehklang should do the
same in bed, over Bluetooth headphones, with nothing but the knob.

## Goals

- A main-menu entry **Self care** with two things in it:
  - **Meditations**: kanso's ten guided meditations, grouped as in kanso
    (for in between, for certain moments, for falling asleep), in German or
    English, voice Lyra or Orion.
  - **Sounds**: a noise layer (white, pink, brown, waves) and a soundscape
    layer (chord with chimes, deep drone, spheres, music box, lofi), each
    with its own level, endless or with a sleep timer that fades out over
    the last minute -- as in kanso.
- Optionally a meditation first, alone, then the sounds fade in and the
  timer starts.
- Sounds like kanso: the same recipes (pitches, filters, slow movements,
  levels, the singing bowl).
- Bluetooth headphones and the jack.

## Non-goals

- kanso's interactive parts (exercises, reminders, anything that asks for
  input).
- A meditation spoken *over* the sounds (kanso's Klänge page does this,
  ducking the sounds). Possible later -- everything goes through one mixer --
  but not now.
- Resuming after a restart. A restart ends a session.
- Now Playing. Self care has its own small player.

## Anti-goals (a failure even if it works)

- Crackles, clicks, dropouts -- the reason to leave the phone.
- A podcast session that starts at night, stops the sound and restarts the
  device (ADR 0035 sessions). Self care blocks them while it plays.
- A bright screen in a dark bedroom: the display sleeps as everywhere.

## Approaches considered

1. **Everything pre-rendered to files** (meditations with bowl and pauses,
   soundscapes as long loops, combinations as their own files), played by
   the normal player. Little firmware. Rejected by the user: the levels of
   noise and soundscape are fixed per file, and every combination is a file
   (~5 GB with English).
2. **Live synthesis on the device** (chosen). The sounds are made on the
   device from kanso's recipes, with adjustable levels, endless. A spike
   (branch `spike/soundscape`, not merged) played pink noise plus the chord
   with chimes and a computed reverb: clean over Bluetooth, the user liked
   it; 1.7 ms average, 2.3 ms worst to render 4 ms at 32 kHz (44 % of core
   0), unoptimised.
3. **Hybrid**: meditation as a file through the player, sounds synthesised.
   Rejected: one DAC owner at a time (ADR 0026), so the bowl could not ring
   under the first words, and two owners hand over between meditation and
   sounds.

For the meditations, the user preferred an own player over rendered files.
Two ways to feed it the spoken lines:

- **kanso's MP3 clips decoded on the device** (ESP32-audioI2S's
  `MP3Decoder` is usable on its own). Rejected: a second decoder path for
  little gain.
- **The clips converted to WAV when copied to the card** (chosen): ~150-200
  MB instead of 15, read as plain PCM, no decoder.

## Design

### Content on the card

`scripts/selfcare/import-from-kanso.sh <kanso dir> <card root>` (ffmpeg, a
build-time tool) copies what the device needs:

- `/SelfCare/meditations.txt` -- `internal/selfcare/meditations.json`
  turned into a line format the firmware parses without a JSON library:
  each meditation's id, group, minutes, quiet end, titles (de, en) and its
  lines' pauses; the voices.
- `/SelfCare/<voice>/<lang>/<id>-<nn>.wav` -- every clip, 24 kHz mono
  16-bit (as spoken: kanso's clips are 24 kHz mono).

Nothing of this goes into the repository: it is content, and kanso holds
it. Drehklang's repository gets the script.

### The engine (pure C++, host-tested, `lib/selfcare/`)

- **Voices**: noise (white, pink by Paul Kellet's filter, brown, waves);
  chord with chimes; deep drone; spheres; music box; lofi; the singing bowl
  -- each ported from kanso's `soundscape.js`, `pads.js`, `lofi.js`,
  `synth.js`, `gong.js`, keeping pitches, envelopes, LFO rates and kanso's
  per-soundscape loudness trims.
- **Reverb**: kanso convolves with 4-7 s of decaying noise; too costly here.
  A computed reverb (Freeverb-style comb/allpass network, as in the spike)
  tuned to the same decay per soundscape.
- **Meditation sequencer**: kanso's `plan()` -- the bowl's 8 s, every line,
  its pause stretched so the whole fills the meditation's minutes -- and the
  bowl at the start (ringing 1.75 x 8 s, under the first words) and at the
  end unless `quiet_end` (the sleep meditations).
- **Mixer**: meditation, noise layer and soundscape layer; per-layer level;
  sleep-timer fade over the last 60 s; fade-in when the sounds begin.
- Deterministic with a seeded random source, so tests can check loudness
  (each soundscape within ~2 dB RMS of the chord, as kanso measured),
  timing (the plan) and the fade.

### On the device

- The engine renders on the tone output's task (`ToneOutput`, ADR 0024),
  which already owns the DAC when it sounds and hands every chunk to
  Bluetooth (ADR 0027). Music pauses when Self care starts (DacArbiter).
- Sample rate 32 kHz (spike), or 24 kHz if a soundscape needs the room.
- CPU budget: the worst soundscape (expected: lofi, then spheres with its
  7 s room) renders a chunk in at most half its play time on core 0.
  Optimisations in order: sine table instead of `sin()`, 16-bit reverb
  lines, 24 kHz; only then the second core.
- Clips: the next clip is read from the card into PSRAM before it is due,
  on the main loop or a small loader task -- never an SD read on the audio
  task.
- Volume: the device's volume, as for everything else.
- While Self care sounds: no podcast session starts (like a game or the
  tone generator), the display sleeps as usual, the knob is volume on the
  player screens.

### Screens (huepattl-rams-design; English UI as the rest)

Self care (list):

```
  ‹  Self care
  Meditations
  Sounds
  Voice            Lyra
  Language         Deutsch
```

Meditations: grouped list (group as a row heading), each row title and
minutes. Tap plays.

Sounds (setup, one primary action):

```
  ‹  Sounds
  Noise            Pink
  Noise level      ●●●○○
  Soundscape       Chord
  Soundscape level ●●○○○
  Timer            30 min
  First            Falling asleep (15 min) / Off
        [ Start ]
```

Player (meditation or sounds): what plays, the remaining time (meditation:
of the meditation; sounds: of the timer, or "Endless"), a progress bar for
a meditation, Stop. On the sounds player, tapping a level row and turning
the knob changes that layer; the mix is remembered for next time (NVS).

### Edges (my calls, from the builder check)

- **No clips on the card**: Meditations shows one quiet line, "Copy the
  meditations from kanso to the card", and Sounds still works (it needs no
  files). A meditation whose clips are incomplete is not listed.
- **A meditation ends** (alone): the player closes back to the list; with
  sounds after it, the sounds fade in over ~5 s and the timer starts then.
- **Knob on the sounds player**: volume by default; after a tap on a level
  row it moves that level until the row is tapped again or 5 s pass.
- **The global Sleep timer** (main menu) also ends Self care, fading as
  for music; Self care's own timer is the one shown on its player.
- **Music was playing**: it pauses (its place kept, ADR 0026) and is not
  resumed afterwards -- at night silence is the point.

### Settings kept

Voice, language, noise kind and level, soundscape kind and level, timer,
"first" meditation -- in NVS, as other settings.

## Constraints

- Main-menu entries and ScreenKind are append-only (AGENTS.md).
- Small allocations in PSRAM; the audio task never reads SD and never
  prints (AGENTS.md).
- A new icon glyph for the menu (Material Symbols, as the others).
- huepattl-legal-check before release: kanso's code is the user's own
  (Apache-2.0, compatible with GPL-3.0) -- credit it; ffmpeg is a build-time
  tool only; the voices are designed with Qwen3-TTS, not clones (kanso ADR
  023).

## Left to the builder

Exact screen layout within the rams rules, the reverb tuning per
soundscape, the clip loader's shape, the line format of meditations.txt,
level steps, timer steps (kanso: 15, 30, 45, 60, 90, endless).
