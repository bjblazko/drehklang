# Podcasts over WLAN — design

*2026-11-30. Worked out with the user in a planning session, plus a
throwaway measurement on the device (branch `spike/wlan-measure`, not
merged). Marked "my call" where the user did not decide something
themselves; the user asked to proceed without further questions.*

## Why

The user listens to open RSS podcasts -- daily news shows, long
talk shows, tech podcasts -- and wants to hear them on Drehklang, with new episodes arriving by themselves when the device is at
home in the WLAN. Not Spotify or any closed catalogue: plain RSS feeds.

## Goals

- **Subscriptions from a file on the card**, edited over the USB drive:
  a plain URL list **and/or** an OPML export from another podcast app.
- **WLAN credentials from a file on the card**; once a connection
  succeeded they move into NVS and the file is deleted.
- **Automatic download** of new episodes whenever the device can reach
  the WLAN. If music is playing, it **asks first** and stops the music
  for the download; otherwise it downloads without asking.
- A newly added feed brings **only its newest episode**. The feed's
  **full episode list** is kept on the card, and the user can request
  older episodes from it; they download in the next session.
- **Played / unplayed** per episode, togglable by the user.
- An episode heard to the end (or marked played) is **deleted 5 days
  later**. Unplayed episodes are never deleted automatically.
- A **"New" view**: every unplayed downloaded episode across all
  podcasts, newest first. And a per-podcast view of its episodes.
- Each episode **remembers its position**.
- **Survives a hard power-off at any moment**: no half file ever shows up
  as an episode, interrupted downloads continue, state files are never
  left half-written.

## Non-goals

- Web radio. It needs WLAN and playback at the same time,
  which does not fit the S3's internal RAM (measured below). Over the
  Bluetooth chip it would only work through the jack, and the user said
  that is not worth it. FM radio: the board has no tuner.
- Searching a podcast directory, typing URLs or passwords on the device,
  a web page served by the device.
- Streaming episodes instead of downloading them.
- Bluetooth-chip (U4WDH) networking.

## Anti-goals (failure even if it "works")

- Music silently failing to play (the 2.6.x "plays in silence" failure,
  AGENTS.md) — for any user, including one without podcasts.
- A partial download appearing as a playable episode.
- WLAN credentials left in plain text on the card after they worked.
- Downloads deleting something the user has not heard.
- A restart that loses the user's place.

## What the measurement showed (2026-11-30)

Spike firmware `2.7.0-wlan-spike`, no music playing, internal RAM free:

| step | free | cost |
|---|---|---|
| before WLAN | 55.9 KB | (16.6 KB already gone: just linking WLAN, static) |
| `Network.begin()` | 39.1 KB | 16.8 KB, **never returned** |
| `WiFi.mode(WIFI_STA)` | 14.7 KB | 24.4 KB, returned on `WIFI_OFF` |
| HTTPS download, mbedTLS → PSRAM | 13.5 KB (min 8.3) | ~0.4 KB |
| same, mbedTLS internal | fails (`GET -1`) | |
| WLAN off | 37.2 KB | |

- `mbedtls_platform_set_calloc_free()` with a PSRAM calloc moves TLS out of
  internal RAM at run time; the prebuilt core keeps
  `CONFIG_MBEDTLS_INTERNAL_MEM_ALLOC=y`, so this call is required.
- A rebuilt core (`custom_sdkconfig`) fails: pioarduino's hybrid build has
  no `arduino_tinyusb`, and TinyUSB carries Serial and the USB drive.
- The player needs ~41 KB internal (AGENTS.md). Playback and WLAN cannot
  run together, and after one WLAN session there is not enough left for
  playback until a restart.
- Throughput 170–180 KB/s (a 138 MB talk-show episode ≈ 13 min). Slowest
  SD write 13 ms. That show's feed itself is 5.4 MB.

## Approaches

1. **WLAN on the S3, concurrent with playback** — ruled out by the
   measurement (14 KB free with WLAN up vs. 41 KB needed).
2. **WLAN on the S3, exclusive, restart afterwards** — *picked.* Music
   stops, WLAN session runs, the device restarts to get its RAM back and
   resumes where it was. Simple, on one chip, measured to work. Costs
   16.6 KB internal RAM permanently (boot free 72 → ~56 KB, still above
   the player's 41 KB).
3. **WLAN on the Bluetooth chip, data over the inter-chip link** — would
   allow web radio over the jack and leave the S3's RAM alone, but much
   more work (U4WDH firmware, link protocol, feeding a non-file stream
   into the player), U4WDH memory unmeasured, and the user does not want
   jack-only web radio.

## Design

### Files on the card (my call on names and places)

- `/Podcasts/feeds.txt`: one feed URL per line; blank lines and lines
  starting with `#` ignored.
- `/Podcasts/*.opml`: every OPML file there; each `<outline>` with an
  `xmlUrl` is a feed.
- Both merge; a feed is identified by its URL (normalised: trimmed,
  `http`/`https` treated as the same feed). A feed removed from both
  files is unsubscribed: its episode list is dropped, its downloaded
  files are kept until played-and-5-days like any other (my call: never
  delete unheard audio).
- `/wifi.txt` at the card root (my call: easy to find on the USB drive):
  `ssid=…` and `password=…` lines. Read at boot. After the first
  successful connection with it, the credentials go into NVS (namespace
  of its own) and the file is deleted. A new `wifi.txt` replaces them.
  One network (my call). NVS is not encrypted on this board, so the
  credentials are readable by someone who dumps the flash — "halbwegs
  sicher", as the user put it; say so in the ADR.
- Settings gets a "Forget WLAN" row (my call).
- Episodes: `/Podcasts/<Podcast title>/<YYYY-MM-DD> <episode title>.<ext>`,
  names sanitised for FAT. In progress: same name + `.part`, which the
  library scan ignores.
- Per-feed state: `/drehklang/podcasts/<hash of feed URL>.pod` — feed
  URL, title, ETag/Last-Modified, and every episode (GUID, title, date,
  enclosure URL, length, duration, state, position, played-at). Written
  to `.tmp`, the old file removed, then renamed (FAT cannot rename over
  an existing file); a reader that finds only the `.tmp` uses it.

### Episode states

`listed` (known from the feed, not on the card) → `requested` (user asked
for it) → `downloaded` → `played` → deleted 5 days after played-at, back
to `listed`. Marking unplayed returns `played` to `downloaded`. A
download that is still `.part` stays `requested`.

### When a session runs

A session needs the WLAN up, which means music stopped and a restart
afterwards. It is attempted (my calls on the numbers):

- after boot / wake from deep sleep, once the UI is idle for 30 s,
- then every 6 hours while the device stays awake,
- whenever the user taps "Update now" in the Podcasts root,
- only if WLAN credentials exist and at least one feed is configured,
- not while the USB drive is exported, a game/video/dictaphone/tone
  generator is open, or the battery is below 20 % and not charging.

If anything is playing at that moment, a dialog asks "Load new podcast
episodes? Music stops meanwhile." No → skip until the next 6-hour slot.

During the session a full-screen progress view shows what is happening
(podcast, episode, percent, KB/s). Turning the knob or tapping offers
"Stop", which ends the session (and restarts).

### What a session does

1. Set mbedTLS to PSRAM; `Network.begin()`; connect (15 s timeout). No
   connection → end.
2. Get the time (SNTP; fall back to the HTTP `Date` header). There is no
   RTC; system time survives `esp_restart()` and deep sleep, not power
   loss.
3. For each feed: conditional GET (ETag / If-Modified-Since); on 200,
   parse the RSS **streaming** (feeds reach 5+ MB; never hold one in
   memory) and merge into the state file.
4. Choose downloads: for a feed seen for the first time, its newest
   episode; for a known feed, every episode newer than the previous
   check (cap 3 per feed per session, my call); plus every `requested`.
   Newest first across feeds.
5. Download each to `.part`, resuming an existing `.part` with `Range` /
   `If-Range`; if the server ignores the range, start over. Complete when
   the byte count matches `Content-Length` (or the connection closed
   cleanly without one); then rename and mark `downloaded`. Follow
   redirects (podcast enclosures redirect through trackers, and between
   http and https). Keep at least 1 GB free on the card (my call); stop
   downloading below that.
6. Delete episodes whose played-at is more than 5 days ago.
7. WLAN off, `esp_restart()`. After the restart the previous screen and playback
   position resume as after any power cut (ADR 0012).

TLS certificates are verified with the core's certificate bundle (it is
built in), not `setInsecure()`. Plain `http` enclosures are allowed. The
User-Agent is generic (`Drehklang/<version>`), no personal data.

### Playback and browsing

- Podcasts are a feature of their own, like Video and Dictaphone, **not**
  a fourth `CollectionId` (my call, revised while planning): titles, dates,
  durations and states come from the feed, not from file tags, so the
  collection machinery (index, tag scan, Library/Files tabs) would only be
  in the way. A main-menu entry "Podcasts" is appended to `kMenuEntries`
  (append-only). Playback goes through the ordinary player queue, so the
  session resume (ADR 0012) restores an episode like any file.
- Its root offers two axes, like Music's browse axes (ADR 0021):
  **New** — every `downloaded`, unplayed episode across podcasts, newest
  first, with the podcast's name — and **Podcasts** — one row per feed.
- A podcast's screen lists **all** its episodes from the state file,
  newest first, each marked downloaded / played / partly heard (time
  left) / not on the card / requested. Tapping a downloaded one plays it;
  tapping one not on the card toggles `requested`.
- **Long-press** a row to toggle played/unplayed, with a haptic tick (my
  call).
- Position per episode is kept in the state file (not in `Bookmarks`,
  which is bounded per title). Reaching the end marks `played` and stamps
  played-at with the current time; if the time is unknown, the next
  session stamps it.
- After an episode ends, playback stops (my call: no autoplay of the next
  one).
- An episode's cover is the feed's image if present, downloaded in the
  session (my call).
- The New and podcast screens are driven by the state files (titles,
  dates, durations from the feed), not by tags in the audio files. An
  episode's record keeps the path it was saved under, so a podcast that
  renames itself does not lose its files.

### After the session's restart (my calls)

- Playback comes back **paused** at its position: the user agreed to stop
  the music, so it should not start by itself.
- If the display was dark when the session started, it stays dark after
  the restart; a session never wakes the screen on its own unless the
  user started it or answered the dialog.
- A short message on the next screen says what arrived ("3 new episodes"),
  or that the WLAN was not reachable.

### Memory rules

- WLAN is linked always (16.6 KB static). After this lands, verify with a
  large library that music still plays and internal free after boot is
  logged; if anything already lives close to the edge, it shows here.
- `Network.begin()` and the WLAN driver run only inside a session; a
  session always ends in `esp_restart()`.
- No prints from core 0, none while the USB drive is exported
  (AGENTS.md). Allocations sized by a feed or a file catch `bad_alloc`.

## Left to the builder

- The XML parser (streaming, small; RSS 2.0 + iTunes namespace and
  OPML). Check its license and age (`huepattl-code-quality`) and run
  `huepattl-legal-check` for the network calls before the release.
- The exact state-file format (versioned, host-tested codec, like the
  resume codecs).
- UI layout of the new screens and the progress view, following
  `huepattl-rams-design`, ADR 0008 and `lib/ui/Theme.h`.
- Splitting into ADRs: at least one new ADR for podcasts/WLAN, plus the
  AGENTS.md entries for the measured WLAN memory facts.
- Version: minor bump (feature).
