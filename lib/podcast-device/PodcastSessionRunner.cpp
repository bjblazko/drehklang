#include "PodcastSessionRunner.h"

#include <new>

#include <freertos/idf_additions.h>

#include "FeedList.h"

namespace drehklang::podcast_device {

namespace {

// The JSON-free text files a user edits on the USB drive.
constexpr const char *kFeedsTxt = "/Podcasts/feeds.txt";
constexpr const char *kPodcastDir = "/Podcasts";
constexpr const char *kNoNetworkKey = "podnonet";
// Deep enough for an mbedTLS handshake and the RSS parser; in PSRAM, so it
// costs no internal RAM (AGENTS.md: mostly-idle tasks keep stacks there).
constexpr uint32_t kTaskStackBytes = 16384;

std::string text(const std::vector<uint8_t> &bytes) { return std::string(bytes.begin(), bytes.end()); }

bool endsWithOpml(const std::string &name) {
  if (name.size() < 5) return false;
  std::string tail = name.substr(name.size() - 5);
  for (char &c : tail) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return tail == ".opml";
}

}  // namespace

std::optional<podcast::SessionRecord> PodcastSessionRunner::begin(uint32_t nowMs) {
  lock_ = xSemaphoreCreateMutex();
  std::vector<uint8_t> bytes;
  if (blobs_.getBlob(podcast::kWifiKey, bytes)) storedCredentials_ = podcast::decodeWifi(bytes);
  if (files_.read(podcast::kWifiFile, bytes)) fileCredentials_ = podcast::parseWifiTxt(text(bytes));
  uint8_t noNetwork = 0;
  if (settings_.getU8(kNoNetworkKey, noNetwork)) lastFoundNoNetwork_ = noNetwork != 0;
  reloadFeeds();

  std::optional<podcast::SessionRecord> record;
  if (blobs_.getBlob(podcast::kSessionRecordKey, bytes)) {
    record = podcast::decodeSessionRecord(bytes);
    blobs_.removeBlob(podcast::kSessionRecordKey);
  }
  if (record) {
    // This boot is a session's own restart: the next one is a slot away.
    sessionSinceBoot_ = true;
    lastSessionMs_ = nowMs;
  }
  return record;
}

void PodcastSessionRunner::reloadFeeds() {
  std::vector<std::vector<std::string>> sources;
  std::vector<uint8_t> bytes;
  if (files_.read(kFeedsTxt, bytes)) sources.push_back(podcast::parseFeedsTxt(text(bytes)));
  for (const auto &name : files_.list(kPodcastDir)) {
    if (endsWithOpml(name) && files_.read(std::string(kPodcastDir) + "/" + name, bytes)) {
      sources.push_back(podcast::parseOpml(text(bytes)));
    }
  }
  feeds_ = podcast::mergeFeeds(sources);
}

void PodcastSessionRunner::fillInputs(podcast::SessionInputs &in, uint32_t nowMs) const {
  in.haveCredentials = credentials().has_value();
  in.haveFeeds = !feeds_.empty();
  in.msSinceLastSession = sessionSinceBoot_ ? nowMs - lastSessionMs_ : podcast::kNoSessionYet;
  in.lastSessionFoundNoNetwork = lastFoundNoNetwork_;
}

void PodcastSessionRunner::forgetWifi() {
  blobs_.removeBlob(podcast::kWifiKey);
  storedCredentials_.reset();
  if (fileCredentials_) {
    files_.remove(podcast::kWifiFile);
    fileCredentials_.reset();
  }
}

std::optional<podcast::WifiCredentials> PodcastSessionRunner::credentials() const {
  return fileCredentials_ ? fileCredentials_ : storedCredentials_;
}

void PodcastSessionRunner::start(bool displayWasDark) {
  if (state_.load() != State::Idle) return;
  displayWasDark_ = displayWasDark;
  cancel_.store(false);
  progress_ = podcast::SyncProgress{};
  state_.store(State::Running);
  if (xTaskCreatePinnedToCoreWithCaps(&PodcastSessionRunner::taskEntry, "podcast", kTaskStackBytes, this, 1,
                                      nullptr, 1, MALLOC_CAP_SPIRAM) != pdPASS) {
    // No task, no session: end it the way Stop does, or the progress view
    // would wait for ever. The main loop then restarts as after any session.
    podcast::SyncProgress stopped;
    stopped.phase = podcast::SyncProgress::Phase::Cancelled;
    report(stopped);
    record_ = podcast::SessionRecord{};
    record_.displayWasDark = displayWasDark;
    record_.outcome = podcast::SessionOutcome::Cancelled;
    state_.store(State::Finished);
  }
}

void PodcastSessionRunner::taskEntry(void *self) {
  static_cast<PodcastSessionRunner *>(self)->runSession();
  vTaskDeleteWithCaps(nullptr);
}

void PodcastSessionRunner::runSession() {
  podcast::SessionRecord record;
  record.displayWasDark = displayWasDark_;
  const auto creds = credentials();
  podcast::SyncProgress result;
  if (!creds || !wlan_.connect(*creds)) {
    record.outcome = podcast::SessionOutcome::NoNetwork;
    result.phase = podcast::SyncProgress::Phase::NoNetwork;
    report(result);
  } else {
    // It worked: the file's credentials go into NVS (persistResults()),
    // and off the card.
    saveFileCredentials_ = fileCredentials_.has_value();
    reloadFeeds();
    podcast::PodcastSync sync(files_, fetch_);
    // The time comes from the feed servers' Date header, nothing else
    // (ADR 0035): no extra request leaves the device for it.
    // A podcast with a long history is a lot of PSRAM; running short must
    // end the session, not the firmware (crash 2026-12-05, AGENTS.md).
    bool noMemory = false;
    try {
      result = sync.run(feeds_, 0, cancel_, [this](const podcast::SyncProgress &p) { report(p); });
    } catch (const std::bad_alloc &) {
      noMemory = true;
      result.phase = podcast::SyncProgress::Phase::Cancelled;
      report(result);
    }
    drivers::WlanLink::setClock(sync.nowUnix());
    record.outcome = noMemory ? podcast::SessionOutcome::NoMemory
                     : result.phase == podcast::SyncProgress::Phase::Cancelled ? podcast::SessionOutcome::Cancelled
                                                                              : podcast::SessionOutcome::Done;
    record.newEpisodes = result.newEpisodes;
    record.failedFeeds = result.failedFeeds;
    record.cardFull = result.cardFull;
  }
  wlan_.off();
  record_ = record;
  state_.store(State::Finished);
}

void PodcastSessionRunner::persistResults() {
  if (saveFileCredentials_) {
    blobs_.setBlob(podcast::kWifiKey, podcast::encode(*fileCredentials_));
    files_.remove(podcast::kWifiFile);
  }
  settings_.setU8(kNoNetworkKey, record_.outcome == podcast::SessionOutcome::NoNetwork ? 1 : 0);
  blobs_.setBlob(podcast::kSessionRecordKey, podcast::encode(record_));
}

void PodcastSessionRunner::report(const podcast::SyncProgress &progress) {
  xSemaphoreTake(lock_, portMAX_DELAY);
  progress_ = progress;
  xSemaphoreGive(lock_);
}

podcast::SyncProgress PodcastSessionRunner::progress() const {
  xSemaphoreTake(lock_, portMAX_DELAY);
  podcast::SyncProgress copy = progress_;
  xSemaphoreGive(lock_);
  return copy;
}

}  // namespace drehklang::podcast_device
