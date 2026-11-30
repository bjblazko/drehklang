#pragma once

#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>

#include <atomic>
#include <optional>
#include <string>
#include <vector>

#include "BlobStore.h"
#include "HttpFetch.h"
#include "KeyValueStore.h"
#include "PodcastSync.h"
#include "SdPodcastFiles.h"
#include "SessionPolicy.h"
#include "SessionRecord.h"
#include "WifiCredentials.h"
#include "WlanLink.h"

namespace drehklang::podcast_device {

// Runs one podcast session on its own task (core 1, stack in PSRAM):
// WLAN up, PodcastSync, WLAN off, a SessionRecord for the next boot. The
// caller restarts the device once finished() -- the WLAN stack's memory
// only comes back that way (docs/adr/0035). Also owns what the session
// needs between sessions: the credentials (from /wifi.txt or NVS), the
// subscribed feeds and when the last session was.
class PodcastSessionRunner {
 public:
  PodcastSessionRunner(resume::BlobStore &blobs, playback::KeyValueStore &settings)
      : blobs_(blobs), settings_(settings) {}

  // After the SD card is up. Returns what the session before this boot
  // left behind (and forgets it), if this boot is that session's restart.
  std::optional<podcast::SessionRecord> begin(uint32_t nowMs);
  // Reads /Podcasts/feeds.txt and /Podcasts/*.opml again (after the card
  // was a USB drive, for instance).
  void reloadFeeds();

  // What podcast::decide() needs from here.
  void fillInputs(podcast::SessionInputs &in, uint32_t nowMs) const;
  // The user said no: wait for the next slot.
  void skipUntilNextSlot(uint32_t nowMs) { lastSessionMs_ = nowMs; }
  // Settings > WLAN: the network's name ("" when none is known), and
  // forgetting it.
  std::string wifiName() const {
    const auto creds = credentials();
    return creds ? creds->ssid : std::string();
  }
  void forgetWifi();
  // "Update now": the next decision skips the timers.
  void requestNow() { manualRequest_.store(true); }
  bool takeManualRequest() { return manualRequest_.exchange(false); }

  void start(bool displayWasDark);
  bool running() const { return state_.load() == State::Running; }
  bool finished() const { return state_.load() == State::Finished; }
  // On the main task once finished(), before the restart: writes what the
  // session leaves behind to NVS. The session's own task cannot -- its
  // stack is in PSRAM, and a flash write disables the cache PSRAM hangs
  // off ("esp_task_stack_is_sane_cache_disabled" assert, 2026-11-30).
  void persistResults();
  void cancel() { cancel_.store(true); }
  podcast::SyncProgress progress() const;

 private:
  enum class State : uint8_t { Idle, Running, Finished };

  static void taskEntry(void *self);
  void runSession();
  std::optional<podcast::WifiCredentials> credentials() const;
  void report(const podcast::SyncProgress &progress);

  resume::BlobStore &blobs_;
  playback::KeyValueStore &settings_;
  drivers::SdPodcastFiles files_;
  drivers::WlanLink wlan_;
  drivers::HttpFetch fetch_;
  std::vector<std::string> feeds_;
  std::optional<podcast::WifiCredentials> fileCredentials_;
  std::optional<podcast::WifiCredentials> storedCredentials_;
  uint32_t lastSessionMs_ = 0;
  bool sessionSinceBoot_ = false;
  bool lastFoundNoNetwork_ = false;
  bool displayWasDark_ = false;
  // Filled by the session task, written by persistResults().
  podcast::SessionRecord record_;
  bool saveFileCredentials_ = false;
  std::atomic<State> state_{State::Idle};
  std::atomic<bool> cancel_{false};
  std::atomic<bool> manualRequest_{false};
  mutable SemaphoreHandle_t lock_ = nullptr;
  podcast::SyncProgress progress_;
};

}  // namespace drehklang::podcast_device
