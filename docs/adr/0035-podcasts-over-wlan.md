# 0035: Podcasts over WLAN, in sessions that end in a restart

## Status

Accepted — 2026-11-30. Brings the device online for the first time.
Design: [`docs/superpowers/specs/2026-11-30-podcasts-design.md`](../superpowers/specs/2026-11-30-podcasts-design.md);
plan: [`docs/superpowers/plans/2026-11-30-podcasts.md`](../superpowers/plans/2026-11-30-podcasts.md).
Adds a tenth main-menu entry (ADR 0018's mask) and a new kind of owner
of the device's memory: a session that may stop the music.

## Context

The user wants open RSS podcasts on the device, with new episodes
arriving by themselves when it is at home in the WLAN. Subscriptions come
from a file on the card (a URL list or an OPML export); the WLAN from a
file that leaves the card once it worked.

What the board decides, measured on the device with a throwaway spike
(branch `spike/wlan-measure`, not merged), internal RAM free:

| step | free | cost |
|---|---|---|
| before WLAN | 55.9 KB | 16.6 KB already gone: linking WLAN at all |
| `Network.begin()` | 39.1 KB | 16.8 KB, never returned |
| WLAN driver started | 14.7 KB | 24.4 KB, returned on `WIFI_OFF` |
| HTTPS download, mbedTLS in PSRAM | 13.5 KB (min 8.3 KB) | ~0.4 KB |
| same, mbedTLS internal (as the core ships) | fails | |

The player needs ~41 KB internal (AGENTS.md). Playing and WLAN do not fit
together, and after one WLAN session not even playing alone fits until a
restart. Rebuilding the core with WLAN and TLS in PSRAM
(`custom_sdkconfig`) is not an option: pioarduino's hybrid build lacks
`arduino_tinyusb`, which carries Serial and the USB drive.

## Decision

1. **WLAN on the S3, exclusively, and every session ends in
   `esp_restart()`.** Music stops for a session. The restart is how the
   network stack's memory comes back; the resume record (ADR 0012) brings
   the user back, paused, and a dark display stays dark.
   Rejected: WLAN beside playback (does not fit); the U4WDH fetching over
   the inter-chip link (would allow web radio over the jack only, which
   the user did not want; much more work).
2. **mbedTLS allocates from PSRAM**, set at run time with
   `mbedtls_platform_set_calloc_free()` before any handshake.
   Certificates are verified with the core's built-in bundle.
3. **When:** only when the user asks -- Podcasts > Update now, or "Now"
   on an episode that is not on the card (`podcast::decide()`); the first
   time with a word on why it takes the device. Not during the USB drive,
   a game, a film, the dictaphone, the tone generator, Self care, or on a
   low battery without the charger. Until 2026-12-09 sessions also started
   by themselves (30 s after boot, then every 6 h) and asked while music
   played; the user turned that down -- the question came back every
   minute after "no" (a session-since-boot check never let it count), and
   a device that is switched on to listen should not be taken away.
4. **What:** a new feed brings its newest episode; later, up to 3 newer
   ones per feed and session, plus anything the user queued from the
   feed's list. "Newer" is measured against the newest date the feed had
   before, so no clock is needed. Played episodes are deleted 5 days
   later (time from the feed servers' `Date` header only: no NTP, so
   nothing leaves the device the user did not subscribe to; without a
   Date nothing is deleted that session); unplayed ones never.
   At least 1 GB stays free on the card.
5. **Power cuts:** an episode downloads into `<name>.part` and continues
   with `Range` next time; state files go `.tmp` → remove old → rename,
   and a reader takes the `.tmp` when the file is gone.
6. **Where things live:** episodes in `/Podcasts/<podcast>/<date>
   <title>.<ext>`, each feed's state in `/drehklang/podcasts/<hash>.pod`
   (`podcast::PodcastState`, versioned codec), credentials in NVS key
   `podwifi`. NVS is not encrypted on this board: someone who dumps the
   flash can read the WLAN password.
7. **Podcasts are their own feature**, like Video and Dictaphone, not a
   fourth collection: titles, dates and states come from the feed, so the
   tag index would only be in the way. Lists show each episode's date and
   state under its title; a long press marks it played or new; a
   podcast's list pages at 100 episodes. When an episode ends, the next
   unplayed, loaded one plays (Settings > Continue podcasts, on by
   default): within its podcast when started from that podcast's list,
   across podcasts by date when started from New; Settings > Next episode
   chooses Newer (default, catching up) or Older (`PodcastContinue.h`).

## Consequences

- Every user pays 16.6 KB of internal RAM, also without podcasts: boot
  free drops from ~72 to ~56 KB; while a track plays ~15 KB stay free.
- The session runs on a task with its stack in PSRAM, which **must not
  write NVS** (a flash write disables the cache PSRAM hangs off; it
  asserted on the device). The main loop persists the session's results
  before the restart (`PodcastSessionRunner::persistResults()`).
- Web radio stays out: it needs WLAN while playing.
- Downloads run at ~130-270 KB/s whatever the WLAN does: the prebuilt
  core's TCP window is 5760 bytes (`CONFIG_LWIP_TCP_WND_DEFAULT`, window
  scaling off, compiled into liblwip), so a connection carries at most
  5.7 KB per round trip (28-57 ms to the feed servers, 2026-12-04).
  Considered: two or three connections at once (Range pieces; ~2-3x, if
  the ~12 KB of internal RAM left during a session allows), or a core
  built with esp32-arduino-lib-builder with a large window (~1-2 MB/s,
  but our own core to maintain). The user chose to leave it as it is.
- Playing a podcast MP3 left ~1 KB of the loop task's stack. The cause
  was not podcasts: `Mp3Duration::readSeconds()` kept its 4 KB sync
  buffer on the stack, and it runs on the loop whenever any MP3 opens.
  On the heap now; with an episode playing 4048 bytes stay free
  (2026-12-04).

## Implementation status

Device checks 2026-11-30: wifi.txt imported and deleted, automatic
session 30 s after boot, a daily news podcast's newest episode (20.4 MB) at
~270 KB/s with internal RAM never below 9 KB, clean restart and no second
session; a queued older episode (26.8 MB) loaded in the next session;
lists, queueing, long press, playback with the embedded cover, and
positions across restarts.

Bugs found on the device, in order:

1. **Crash loop on the first session.** The session task wrote the
   credentials to NVS from its PSRAM stack:
   `assert failed: spi_flash_disable_interrupts_caches_and_other_cpu ...
   (esp_task_stack_is_sane_cache_disabled())` (core dump,
   `scripts/read-coredump.sh`). With no session record written, every
   boot started the next session 30 s later. Fix: persistResults() on
   the main loop (Consequences).
2. **A session started by hand left the display dark** (the progress was
   drawn to nobody). Fix: a session the user asked for wakes it.
3. **A long-pressed row's value turned almost invisible**: the row is
   checkable, and its release flipped the checked state the selection
   colours depend on. Fix: re-apply the highlight after the release.
4. **A round with twelve podcasts crashed at its very end** (2026-12-05,
   core dump: `std::bad_alloc` in `PodcastSync::cleanUp`). To see whether
   clean-up changed a podcast it encoded the whole state before and after;
   c't uplink lists 676 episodes with long tracker URLs, and the encoding
   grew to 322 KB at once, doubling. Fix: `expire()` says what changed,
   `encodeState()` reserves its exact size, the screens' copy of the states
   is freed before a round, and a `bad_alloc` ends the round ("ran out of
   memory"), not the firmware. PSRAM free before a round: ~3.3 MB.
5. **Tapping a queued episode took it off the queue** -- the user tapped
   to play it, and the next round skipped it. A tap now queues and asks
   "Load it now?"; a long press takes it off.
