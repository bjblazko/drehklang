// SPDX-License-Identifier: GPL-3.0-or-later
// Entry point and wiring only, per docs/coding-guidelines.md: construct
// concrete drivers and inject them into the logic layer.
#include <Arduino.h>
#include <SD_MMC.h>
#include <esp_heap_caps.h>
#include <esp_system.h>

#include <cstring>
#include <ctime>
#include <optional>

#include "AudioHooks.h"
#include "AudioTap.h"
#include "BatteryAdcDriver.h"
#include "BatteryIndicator.h"
#include "BatteryMonitor.h"
#include "BrightnessSetting.h"
#include "RotationSetting.h"
#include "EqualizerSetting.h"
#include "BtController.h"
#include "BtLink.h"
#include "CoverArtCache.h"
#include "DeepSleep.h"
#include "Cst816Driver.h"
#include "EncoderPins.h"
#include "Esp32AudioI2SDriver.h"
#include "TaskLoad.h"
#include "ToneOutput.h"
#include "SelfCareClips.h"
#include "AudioOutputStage.h"
#include "Catalogue.h"
#include "ToneSession.h"
#include "GestureRecognizer.h"
#include "GpioEncoderDriver.h"
#include "IdleTimer.h"
#include "IndexCache.h"
#include "InputRouter.h"
#include "JpegDecAdapter.h"
#include "CollectionProfile.h"
#include "CollectionSet.h"
#include "LibraryScanner.h"
#include "LockController.h"
#include "LockOverlay.h"
#include "CircuitPresenter.h"
#include "VideoPresenter.h"
#include "BtLogFile.h"
#include "Drv2605Driver.h"
#include "HapticFeedback.h"
#include "LvglGlue.h"
#include "MicRecorder.h"
#include "BookmarkKeeper.h"
#include "Bookmarks.h"
#include "PlaybackResumeSource.h"
#include "EpisodePositionKeeper.h"
#include "PodcastContinue.h"
#include "PodcastLibrary.h"
#include "PodcastSessionRunner.h"
#include "SessionPolicy.h"
#include "NavigationResumeSource.h"
#include "NvsKeyValueStore.h"
#include "NvsNamespaceMigration.h"
#include "PcmRing.h"
#include "PlaybackStateMachine.h"
#include "ResumeScheduler.h"
#include "ScreenManager.h"
#include "SdCoverReader.h"
#include "SdCoverWriter.h"
#include "SdDirectoryMigration.h"
#include "SdDirectoryReader.h"
#include "SdFileLister.h"
#include "SdFileOpener.h"
#include "SdInit.h"
#include "SdPodcastFiles.h"
#include "Shuttle.h"
#include "SleepTimer.h"
#include "St77916Driver.h"
#include "TabController.h"
#include "TextFont.h"
#include "TouchCalibrator.h"
#include "Theme.h"
#include "UsbDriveSession.h"
#include "UsbMscStorage.h"
#include "Version.h"
#include "VolumePersistence.h"
#include "WavPlayer.h"

namespace {

// Where each collection lives on the SD card, and where its derived index
// cache is persisted, both come from its profile now
// (lib/collection/CollectionProfile.h) rather than from one pair of
// constants here -- see decision 2, ADR 0004 and ADR 0018.
constexpr const char *kCacheDir = "/drehklang";

std::vector<uint8_t> readIndexCacheFile(const char *cachePath) {
  std::vector<uint8_t> bytes;
  fs::File file = SD_MMC.open(cachePath, FILE_READ);
  if (!file) return bytes;
  bytes.resize(file.size());
  file.read(bytes.data(), bytes.size());
  file.close();
  return bytes;
}

void writeIndexCacheFile(const char *cachePath,
                        const std::vector<uint8_t> &bytes) {
  // The SD_MMC/FATFS layer refuses to create a file inside a directory
  // that doesn't exist yet -- every cache path's parent ("/drehklang") is
  // never created anywhere else, so without this every single boot
  // silently failed to persist the cache and re-did the full scan from
  // scratch forever. mkdir() on an already-existing dir is a harmless
  // no-op. Found via live serial capture 2026-09-13 while investigating
  // slow boot -- see AGENTS.md.
  SD_MMC.mkdir(kCacheDir);
  fs::File file = SD_MMC.open(cachePath, FILE_WRITE);
  if (!file) {
    Serial.println("writeIndexCacheFile: could not open cache file for write");
    return;
  }
  file.write(bytes.data(), bytes.size());
  file.close();
}

// Forwards the usual scan-progress notifications to whatever listener the
// UI supplied, and additionally caches cover art the first time each
// album is scanned -- see LibraryScanner.h's onNewAlbum() and
// lib/library/CoverArtCache.h. Kept as a wrapper (rather than having
// ScreenManager's own listener do this) so cover-art caching stays a
// scan-level concern independent of whatever's showing progress on
// screen.
class CoverArtScanListener : public drehklang::library::ScanProgressListener {
 public:
  CoverArtScanListener(drehklang::library::ScanProgressListener *inner,
                        drehklang::library::DirectoryReader &dirReader,
                        drehklang::library::FileOpener &opener,
                        drehklang::library::JpegDecoder &decoder,
                        drehklang::library::CoverWriter &writer)
      : inner_(inner),
        dirReader_(dirReader),
        opener_(opener),
        decoder_(decoder),
        writer_(writer) {}

  void onFileScanned(size_t filesScannedSoFar) override {
    if (inner_) inner_->onFileScanned(filesScannedSoFar);
  }

  void onFileResult(const std::string &path, bool opened,
                     const drehklang::library::TagResult &tags) override {
    if (inner_) inner_->onFileResult(path, opened, tags);
  }

  void onNewAlbum(const std::string &albumFolderPath,
                   drehklang::library::RawFile &file,
                   const drehklang::library::TagResult &tags) override {
    Serial.printf("[cover] onNewAlbum folder=%s picture.present=%d\n",
                  albumFolderPath.c_str(), tags.picture.present);
    drehklang::library::CoverArtCache::ensureCoverCached(
        albumFolderPath, file, tags, dirReader_, opener_, decoder_, writer_);
    if (inner_) inner_->onNewAlbum(albumFolderPath, file, tags);
  }

 private:
  drehklang::library::ScanProgressListener *inner_;
  drehklang::library::DirectoryReader &dirReader_;
  drehklang::library::FileOpener &opener_;
  drehklang::library::JpegDecoder &decoder_;
  drehklang::library::CoverWriter &writer_;
};

drehklang::library::LibraryIndex loadOrBuildLibraryIndex(
    const char *cachePath, drehklang::drivers::SdFileLister &lister,
    drehklang::library::FileOpener &opener,
    drehklang::library::DirectoryReader &coverDirReader,
    drehklang::library::JpegDecoder &coverDecoder,
    drehklang::library::CoverWriter &coverWriter,
    drehklang::library::ScanProgressListener *progress) {
  using drehklang::library::IndexCache;
  using drehklang::library::LibraryIndex;
  using drehklang::library::LibrarySignature;
  using drehklang::library::LibraryScanner;
  using drehklang::library::computeSignature;

  LibrarySignature currentSignature = computeSignature(lister);

  LibraryIndex cachedIndex;
  LibrarySignature cachedSignature;
  std::vector<uint8_t> cacheBytes = readIndexCacheFile(cachePath);
  if (!cacheBytes.empty() &&
      IndexCache::decode(cacheBytes, cachedIndex, cachedSignature) &&
      cachedSignature == currentSignature) {
    Serial.println("Library index cache is up to date; skipping rescan.");
    return cachedIndex;
  }

  Serial.println("Scanning SD card for library (cache missing/stale)...");
  // computeSignature() above already walked `lister` to the end -- rewind
  // (not reset!) to replay those same entries instead of paying for a
  // second full SD directory walk.
  lister.rewind();
  CoverArtScanListener coverListener(progress, coverDirReader, opener,
                                      coverDecoder, coverWriter);
  LibraryIndex freshIndex = LibraryScanner::scan(lister, opener, &coverListener);
  writeIndexCacheFile(cachePath, IndexCache::encode(freshIndex, currentSignature));
  return freshIndex;
}

// One collection's SD-side state: where it is, and what was scanned from
// there. Bundled so adding a collection is one table row in
// CollectionProfile.h plus one element here, not another set of globals.
struct CollectionState {
  explicit CollectionState(const drehklang::collection::CollectionProfile &p)
      : profile(p), lister(p.rootPath) {}

  const drehklang::collection::CollectionProfile &profile;
  drehklang::drivers::SdFileLister lister;
  drehklang::library::LibraryIndex index;
};

CollectionState g_collectionState[drehklang::collection::kCollectionCount] = {
    CollectionState(drehklang::collection::kCollections[0]),
    CollectionState(drehklang::collection::kCollections[1]),
    CollectionState(drehklang::collection::kCollections[2]),
};

// Concrete CollectionSet: wraps the SD-backed listers/opener (file-scope
// here, so ScreenManager can't reference them directly) and calls the
// existing signature-check-then-scan logic on demand, from Settings'
// Rescan rows rather than at boot -- see AGENTS.md. Defined out-of-line
// below, once g_fileOpener and friends exist.
class SdCollectionSet : public drehklang::collection::CollectionSet {
 public:
  drehklang::library::LibraryIndex &index(
      drehklang::collection::CollectionId id) override {
    return g_collectionState[drehklang::collection::indexOf(id)].index;
  }

  void rescan(drehklang::collection::CollectionId id,
              drehklang::library::ScanProgressListener *progress) override;
};

drehklang::drivers::SdFileOpener g_fileOpener;
SdCollectionSet g_collections;
drehklang::drivers::SdDirectoryReader g_directoryReader;
drehklang::drivers::SdCoverWriter g_coverWriter;
drehklang::drivers::SdCoverReader g_coverReader;
drehklang::drivers::JpegDecAdapter g_jpegDecoder;
drehklang::drivers::GpioEncoderDriver g_encoder(drehklang::drivers::kEncoderPinA,
                                               drehklang::drivers::kEncoderPinB);
drehklang::drivers::NvsKeyValueStore g_nvsStore;
drehklang::playback::VolumePersistence g_volume(g_nvsStore);
// The DAC has one owner at a time: the player or the tone output
// (ADR 0026).
drehklang::playback::DacArbiter g_dac;
drehklang::drivers::Esp32AudioI2SDriver g_audioDriver(g_dac);
// A game's blips (ADR 0022) and the tone generator's voice (ADR 0024).
drehklang::drivers::ToneOutput g_toneOutput(g_dac);
// A meditation's spoken lines, loaded ahead on the main loop (Self care).
drehklang::drivers::SelfCareClips g_selfCareClips;
drehklang::selfcare::SelfCareSettings g_selfCareSettings(g_nvsStore);
// The dictaphone (ADR 0032): two more owners of I2S0.
drehklang::drivers::SdWavWriter g_wavWriter;
drehklang::drivers::MicRecorder g_micRecorder(g_dac, g_wavWriter);
drehklang::drivers::WavPlayer g_wavPlayer(g_dac);
// Bluetooth headphones (ADR 0027). The ring's storage comes from PSRAM in
// setup() -- PSRAM is not up yet while globals are constructed.
constexpr uint32_t kBtRingSamples = 8192;  // 16 KB, ~85 ms at 48 kHz.
drehklang::btaudio::PcmRing g_btRing;
drehklang::bluetooth::AudioTap g_btTap(g_btRing);
drehklang::drivers::BtLink g_btLink(g_btRing, g_btTap);
drehklang::bluetooth::BtController g_btController(g_btLink, g_nvsStore);
// The tone generator (ADR 0024): its settings and whether it sounds. The
// sound itself goes through g_toneOutput's task.
drehklang::signal::ToneSession g_toneSession(g_toneOutput, g_nvsStore);
drehklang::playback::PlaybackStateMachine g_playback(g_audioDriver, g_volume);
drehklang::playback::Shuttle g_shuttle(g_playback);
drehklang::navigation::TabController g_tabs;
drehklang::power::BrightnessSetting g_brightness(g_nvsStore);
drehklang::display::RotationSetting g_rotation(g_nvsStore);
drehklang::signal::EqualizerSetting g_equalizer(g_nvsStore,
                                                drehklang::drivers::musicEqualizer());
// What the panel was last told, so a turn of the knob on Settings >
// Rotation is applied once, not every loop().
uint8_t g_appliedRotation = 0;
drehklang::power::SleepTimer g_sleepTimer;
drehklang::input::TouchCalibrationFlow g_touchCalibration(g_nvsStore);
drehklang::drivers::UsbMscStorage g_usbStorage;
drehklang::usbdrive::UsbDriveSession g_usbDrive(g_usbStorage);

drehklang::drivers::St77916Driver g_display;
drehklang::drivers::Cst816Driver g_touch;
drehklang::ui::LvglGlue g_lvglGlue;
// Circuit draws the panel itself (ADR 0030); it allocates only while open.
drehklang::ui::CircuitPresenter g_circuitPresenter(g_lvglGlue);
drehklang::ui::VideoPresenter g_videoPresenter(g_lvglGlue, g_audioDriver);
drehklang::drivers::Drv2605Driver g_hapticMotor;
drehklang::haptics::HapticFeedback g_haptics(g_nvsStore);
drehklang::drivers::BtLogFile g_btLog;
drehklang::power::IdleTimer g_idleTimer;
drehklang::power::LockController g_lockController;
drehklang::ui_widgets::MessageArea g_messageArea;
// Per-title positions for spoken word (ADR 0018). Separate from the
// session resume: that restores the one thing that was playing when the
// power went, this remembers where several titles were left.
drehklang::resume::Bookmarks g_bookmarks;
drehklang::ui::ScreenManager g_screenManager(
    g_tabs, g_collections, g_directoryReader, g_playback, g_shuttle,
    g_lockController, g_coverReader, g_fileOpener, g_jpegDecoder,
    g_coverWriter, g_nvsStore, g_brightness, g_sleepTimer, g_touchCalibration,
    g_usbDrive, g_messageArea, g_bookmarks);
drehklang::ui::LockOverlay g_lockOverlay(g_lockController);
drehklang::drivers::BatteryAdcDriver g_batteryAdc;
drehklang::power::BatteryMonitor g_batteryMonitor;
// Podcast sessions (podcasts design): WLAN, downloads, then a restart.
drehklang::podcast_device::PodcastSessionRunner g_podcastRunner(g_nvsStore, g_nvsStore);
std::optional<drehklang::podcast::SessionRecord> g_podcastRecord;
drehklang::drivers::SdPodcastFiles g_podcastFiles;
drehklang::podcast::PodcastLibrary g_podcastLibrary(g_podcastFiles);
drehklang::podcast::EpisodePositionKeeper g_episodeKeeper(g_podcastLibrary);
drehklang::podcast::ContinueSetting g_podcastContinue(g_nvsStore);
drehklang::input::KnobSteadying g_knobSteadying(g_nvsStore, g_encoder);
uint32_t g_podcastFinishedMs = 0;
uint32_t g_lastInputMs = 0;
drehklang::ui::BatteryIndicator g_batteryIndicator(g_batteryMonitor);
drehklang::input::InputRouter g_inputRouter(g_tabs, g_playback, g_shuttle,
                                          g_brightness, g_sleepTimer,
                                          g_touchCalibration, g_screenManager);
drehklang::input::GestureRecognizer g_gestureRecognizer;

bool sdFileExists(const std::string &path) { return SD_MMC.exists(path.c_str()); }

// Where the device was before power went away (ADR 0012). Music restores
// before navigation, which drops Now Playing if no queue came back.
drehklang::resume::PlaybackResumeSource g_playbackResume(g_playback, g_collections,
                                                       &sdFileExists);
drehklang::resume::NavigationResumeSource g_navigationResume(g_tabs, g_collections,
                                                           g_playback);
drehklang::resume::BookmarkKeeper g_bookmarkKeeper(g_bookmarks, g_nvsStore,
                                                g_collections, g_playback);
drehklang::resume::ResumeScheduler g_resumeScheduler(
    g_nvsStore, {&g_playbackResume, &g_navigationResume});

bool g_wasPlaying = false;
// Last duty written to the backlight PWM; LvglGlue::begin() leaves it at
// full (St77916Driver::initBacklight()).
uint8_t g_backlightDuty = 255;
bool g_touchPressedPrev = false;
bool g_swallowingWakeTouch = false;
// Whether the sleep timer's fade has started (its message shows once).
bool g_sleepFading = false;
uint32_t g_lastBatteryUpdateMs = 0;
// Battery voltage moves slowly -- no need to re-read/re-render every
// loop() iteration like touch/encoder input does.
constexpr uint32_t kBatteryUpdateIntervalMs = 5000;

void SdCollectionSet::rescan(drehklang::collection::CollectionId id,
                             drehklang::library::ScanProgressListener *progress) {
  CollectionState &state = g_collectionState[drehklang::collection::indexOf(id)];
  state.index = loadOrBuildLibraryIndex(state.profile.cachePath, state.lister,
                                        g_fileOpener, g_directoryReader,
                                        g_jpegDecoder, g_coverWriter, progress);
}

// The sleep timer ran out (ADR 0015): keep what's worth keeping, then deep
// sleep until a touch. The fade has already brought the output to 0.
[[noreturn]] void enterSleepTimerDeepSleep(uint32_t now) {
  Serial.println("[sleep] timer expired -- entering deep sleep");
  if (g_playback.state() == drehklang::playback::PlaybackState::Playing) {
    g_playback.togglePlayPause(now);
  }
  g_toneSession.stop();
  g_resumeScheduler.saveNow(now);
  g_bookmarkKeeper.saveNow(now);
  // Volume and brightness changes still inside their save debounce.
  g_playback.tick(now + drehklang::playback::PlaybackStateMachine::kVolumeSaveDebounceMs);
  g_brightness.tick(now + drehklang::power::BrightnessSetting::kSaveDebounceMs);
  g_rotation.tick(now + drehklang::display::RotationSetting::kSaveDebounceMs);
  g_equalizer.tick(now + drehklang::signal::EqualizerSetting::kSaveDebounceMs);
  g_display.setBacklight(0);
  if (g_display.gfx()) g_display.gfx()->displayOff();
  g_touch.armWakeOnTouch();
  Serial.flush();
  drehklang::drivers::enterDeepSleepUntilTouch();
}

}  // namespace

void setup() {
  // Small allocations (under ESP-IDF's default 4096 bytes) otherwise all go
  // to internal RAM, although ~8 MB of PSRAM is free: the library index's
  // and play queue's path strings filled it until the SD driver's DMA
  // buffers failed (ESP_ERR_NO_MEM, "sdmmc_read_blocks failed (257)") and
  // a library shuffle couldn't open its first track -- measured on the
  // device 2026-09-15: 38.9 KB internal free before, 1.7 KB after. Anything
  // needing internal/DMA memory asks for it explicitly via heap_caps.
  // 16, not 32: a title of 16-31 characters is a 17-32 byte block, so at
  // 32 a library of 3174 tracks still put 54 KB of titles in internal RAM,
  // and the player's I2S DMA buffers then no longer fitted -- setPinout()
  // failed and every track played silently (2026-10-13). Shorter strings
  // live inside std::string itself.
  heap_caps_malloc_extmem_enable(16);
  // Before USB traffic can reach the drive (ADR 0016); asks for its DMA
  // buffer explicitly, so it isn't affected by the line above.
  g_usbStorage.begin();
  Serial.begin(115200);
  Serial.printf("Drehklang %s starting\n", drehklang::kVersion);
  if (esp_sleep_get_wakeup_cause() == ESP_SLEEP_WAKEUP_EXT0) {
    Serial.println("[sleep] woke from deep sleep by touch");
  }
  // Before anything below loads volume, settings or the resume record.
  drehklang::drivers::migrateLegacyNvsNamespaces(
      drehklang::drivers::NvsKeyValueStore::kNamespace);

  g_encoder.begin();
  g_knobSteadying.begin();
  g_batteryAdc.begin();
  g_audioDriver.begin();
  g_toneOutput.begin();
  g_wavWriter.begin();
  g_micRecorder.begin();
  g_wavPlayer.begin();
  g_btRing.attach(static_cast<int16_t *>(heap_caps_calloc(
                      kBtRingSamples, sizeof(int16_t), MALLOC_CAP_SPIRAM)),
                  kBtRingSamples);
  drehklang::drivers::setBluetoothTap(&g_btTap);
  // A boot number for the Bluetooth log's lines: there is no clock.
  uint32_t boot = 0;
  g_nvsStore.getU32("bootNo", boot);
  g_nvsStore.setU32("bootNo", ++boot);
  g_btLog.setBoot(boot);
  g_btLink.begin();
  g_btController.begin(millis());
  // Must run after g_audioDriver.begin() (needs a real driver to push the
  // loaded volume into) -- see PlaybackStateMachine's constructor comment
  // for why this isn't done eagerly in the constructor itself.
  g_playback.begin();
  // Otherwise every boot shuffles the same way (esp_random() is hardware
  // RNG, seeded from RF/bootloader entropy).
  g_playback.setRandomSeed(esp_random());
  g_brightness.begin();
  g_rotation.begin();
  g_equalizer.begin();
  g_inputRouter.setEqualizer(g_equalizer);
  g_screenManager.setEqualizer(g_equalizer);
  g_toneSession.begin();
  g_inputRouter.setToneSession(g_toneSession);
  g_inputRouter.setRotation(g_rotation);
  g_screenManager.setRotation(g_rotation);
  g_touchCalibration.begin();

  if (!g_touch.begin()) {
    Serial.println("Touch init FAILED -- check wiring/pinout in device.md");
  }
  // On the touch controller's I2C bus, so after it.
  g_haptics.begin();
  if (g_hapticMotor.begin()) g_haptics.attach(g_hapticMotor);
  g_lvglGlue.setHaptics(g_haptics);

  // Display comes up FIRST, before the SD card is even touched, and
  // shows a boot/progress screen immediately -- this board has no LEDs,
  // so with the old ordering (display initialized only after the whole
  // library scan completed) a slow or SD-error-prone scan looked
  // indistinguishable from a dead board. Found from real hardware
  // feedback 2026-09-12; see AGENTS.md.
  lv_obj_t *bootScreen = nullptr;
  lv_obj_t *bootLabel = nullptr;
  bool displayOk = g_lvglGlue.begin(g_display);
  if (displayOk) {
    g_appliedRotation = g_rotation.quarterTurns();
    g_display.setRotation(g_appliedRotation);
    g_backlightDuty = g_brightness.duty();
    g_display.setBacklight(g_backlightDuty);
  }
  if (!displayOk) {
    Serial.println("Display init FAILED -- check wiring/pinout in device.md");
  } else {
    bootScreen = lv_obj_create(nullptr);
    lv_scr_load(bootScreen);
    lv_obj_t *title = lv_label_create(bootScreen);
    lv_label_set_text(title, "Drehklang");
    lv_obj_set_style_text_font(title, &drehklang_text_font_20, 0);
    lv_obj_align(title, LV_ALIGN_CENTER, 0, -30);
    bootLabel = lv_label_create(bootScreen);
    lv_label_set_text(bootLabel, "Starting...");
    lv_obj_set_style_text_align(bootLabel, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(bootLabel, LV_ALIGN_CENTER, 0, 20);
    lv_timer_handler();  // Flush immediately so something appears right away.
  }

  if (!drehklang::drivers::initSdCard()) {
    Serial.println("SD card init FAILED -- check wiring/pinout in device.md");
    if (bootLabel) {
      lv_label_set_text(bootLabel, "SD card init FAILED");
      lv_timer_handler();
    }
  } else {
    drehklang::drivers::migrateLegacyCacheDir(kCacheDir);
    // Boot no longer scans the SD card at all -- just loads whatever index
    // each collection last cached (a small file read each, no directory
    // walk), so the device is usable immediately. Change detection/full
    // rescan only happens on demand, from Settings > Rescan
    // (SdCollectionSet::rescan()). A collection with no cache yet (e.g.
    // first boot after flashing, or a card with no /Audiobooks folder)
    // just starts empty -- see AGENTS.md.
    for (CollectionState &state : g_collectionState) {
      std::vector<uint8_t> cacheBytes = readIndexCacheFile(state.profile.cachePath);
      drehklang::library::LibrarySignature ignoredSignature;
      if (!cacheBytes.empty() && drehklang::library::IndexCache::decode(
                                     cacheBytes, state.index, ignoredSignature)) {
        Serial.printf("%s: %u artists, %u albums, %u tracks (from cache)\n",
                       state.profile.label,
                       static_cast<unsigned>(state.index.artists.size()),
                       static_cast<unsigned>(state.index.albums.size()),
                       static_cast<unsigned>(state.index.tracks.size()));
      } else {
        Serial.printf("%s: no cache yet -- use Settings > Rescan SD card to build one.\n",
                       state.profile.label);
      }
    }
  }

  // After the card, before anything is shown: a session's restart leaves
  // its result here (podcasts design).
  g_podcastRecord = g_podcastRunner.begin(millis());

  // Before the screens: a Tracks list asks whether it has a bookmark the
  // moment it renders. Unlike the session record below, bookmarks survive
  // a crash -- a position in an audiobook can't be what caused one.
  g_bookmarkKeeper.begin();

  // Before the resume record: which shelf Music is rooted on decides
  // whether a saved Library stack still matches its root (ADR 0021).
  g_screenManager.restoreBrowseAxis();

  // After a crash the saved state may be what caused it: start on Home once,
  // so a bad record can't trap the device in a reboot loop.
  esp_reset_reason_t resetReason = esp_reset_reason();
  if (resetReason == ESP_RST_PANIC || resetReason == ESP_RST_INT_WDT ||
      resetReason == ESP_RST_TASK_WDT || resetReason == ESP_RST_WDT) {
    Serial.printf("[resume] discarded: reset reason %d\n", resetReason);
    g_resumeScheduler.discard(millis());
  } else if (g_resumeScheduler.restore(millis())) {
    Serial.println("[resume] restored");
  } else {
    Serial.println("[resume] nothing valid saved -- starting on Home");
  }

  if (displayOk) {
    g_screenManager.setBlipPlayer(g_toneOutput);
    g_screenManager.setCircuitPresenter(g_circuitPresenter);
    g_screenManager.setVideoPresenter(g_videoPresenter);
    g_screenManager.setHaptics(g_haptics);
    g_screenManager.setToneSession(g_toneSession);
    g_screenManager.setBluetooth(g_btController);
    g_screenManager.setScopeSource(g_toneOutput);
    g_screenManager.setDictaphone(g_micRecorder, g_wavPlayer);
    g_screenManager.begin();
    // Created after the first screen so it's above it on LVGL's top
    // layer from the start -- see LockOverlay.h.
    g_lockOverlay.begin();
    // Created after LockOverlay so it z-orders on top of it too -- the
    // lock screen is where battery status is always shown. See
    // BatteryIndicator.h.
    g_batteryIndicator.begin();
    g_batteryIndicator.update(g_batteryAdc.readMilliVolts());
    // Last on the top layer: messages show above everything (MessageArea.h).
    g_messageArea.begin(drehklang::ui::theme::ink(), drehklang::ui::theme::surface(),
                        drehklang::drivers::kLcdHorRes);
    if (bootScreen) lv_obj_del(bootScreen);
    g_screenManager.setPodcastRunner(g_podcastRunner);
    g_screenManager.setPodcastLibrary(g_podcastLibrary);
    g_podcastContinue.begin();
    g_screenManager.setPodcastContinue(g_podcastContinue);
    g_screenManager.setKnobSteadying(g_knobSteadying);
    g_selfCareSettings.begin();
    g_screenManager.setSelfCare(g_toneOutput, g_selfCareClips, g_selfCareSettings);
    if (g_podcastRecord) {
      constexpr drehklang::ui_widgets::MessageAnchor kCenter{
          drehklang::drivers::kLcdHorRes / 2, drehklang::drivers::kLcdVerRes / 2};
      g_messageArea.show(drehklang::podcast::sessionMessage(*g_podcastRecord).c_str(), kCenter,
                         millis());
    }
  }
  // A session that began on a dark screen restarts into a dark one.
  if (g_podcastRecord && g_podcastRecord->displayWasDark) g_idleTimer.sleepNow();
}

// A tap injected over Serial ("TAP x y", screen coordinates): held for
// kInjectedTapMs of loop() iterations in place of the real touch sample.
// "SWIPE x1 y1 x2 y2" is the same finger moving from one point to the
// other over kInjectedSwipeMs; a tap is a swipe that goes nowhere.
constexpr uint32_t kInjectedTapMs = 120;
constexpr uint32_t kInjectedSwipeMs = 250;
uint32_t g_injectedTapUntilMs = 0;
uint32_t g_injectedTapStartMs = 0;
int16_t g_injectedTapX = 0;
int16_t g_injectedTapY = 0;
int16_t g_injectedTapToX = 0;
int16_t g_injectedTapToY = 0;
// Knob detents injected over Serial ("KNOB n"), added to the next read.
int g_injectedDetents = 0;

// Diagnostic-only: a "SCREENSHOT\n" line over Serial dumps the current
// display contents (see LvglGlue::writeScreenshotToSerial(), decoded by
// scripts/screenshot.py into a BMP) -- lets a UI bug be diagnosed from an
// actual capture instead of a description or a phone photo. "TAP x y"
// taps the screen, "HOLD x y ms" holds a finger there, "SWIPE x1 y1 x2 y2"
// drags across it, and "KNOB n" turns the knob n detents, so a flow can be
// driven without a hand on the device. "INFO" prints the reset reason:
// after a crash the TinyUSB serial port comes back too late to show the
// panic itself.
#ifdef DREHKLANG_PODCAST_DEBUG
bool podcastDebugCommand(const char *line);
#endif
void pollSerialCommands() {
  static char buf[24];
  static size_t len = 0;
  while (Serial.available()) {
    char c = static_cast<char>(Serial.read());
    if (c == '\n' || c == '\r') {
      if (len > 0) {
        buf[len] = '\0';
        int x = 0;
        int y = 0;
        int toX = 0;
        int toY = 0;
        // Screenshots and INFO write a lot; not while the USB drive is
        // busy (UsbMscStorage::exporting()), where that would hang.
#ifdef DREHKLANG_PODCAST_DEBUG
        if (podcastDebugCommand(buf)) {
        } else
#endif
        if (strcmp(buf, "SCREENSHOT") == 0) {
          if (!drehklang::drivers::UsbMscStorage::exporting()) {
            g_lvglGlue.writeScreenshotToSerial();
          }
        } else if (sscanf(buf, "SWIPE %d %d %d %d", &x, &y, &toX, &toY) == 4) {
          g_injectedTapX = static_cast<int16_t>(x);
          g_injectedTapY = static_cast<int16_t>(y);
          g_injectedTapToX = static_cast<int16_t>(toX);
          g_injectedTapToY = static_cast<int16_t>(toY);
          g_injectedTapStartMs = millis();
          g_injectedTapUntilMs = g_injectedTapStartMs + kInjectedSwipeMs;
        } else if (sscanf(buf, "HOLD %d %d %d", &x, &y, &toX) == 3) {
          // A finger held still for toX ms: with KNOB sent meanwhile, the
          // hold-and-turn gestures (unlock, shuttle) can be driven too.
          g_injectedTapX = static_cast<int16_t>(x);
          g_injectedTapY = static_cast<int16_t>(y);
          g_injectedTapToX = g_injectedTapX;
          g_injectedTapToY = g_injectedTapY;
          g_injectedTapStartMs = millis();
          g_injectedTapUntilMs = g_injectedTapStartMs + static_cast<uint32_t>(toX);
        } else if (sscanf(buf, "TAP %d %d", &x, &y) == 2) {
          g_injectedTapX = static_cast<int16_t>(x);
          g_injectedTapY = static_cast<int16_t>(y);
          g_injectedTapToX = g_injectedTapX;
          g_injectedTapToY = g_injectedTapY;
          g_injectedTapStartMs = millis();
          g_injectedTapUntilMs = g_injectedTapStartMs + kInjectedTapMs;
        } else if (strcmp(buf, "INFO") == 0 &&
                   !drehklang::drivers::UsbMscStorage::exporting()) {
          // A reset reason of 4 is a panic: read the core dump (AGENTS.md).
          Serial.printf("[info] up %lus, reset reason %d, cpu %lu MHz, internal free %u, "
                        "loop stack left %u\n",
                        millis() / 1000, static_cast<int>(esp_reset_reason()),
                        static_cast<unsigned long>(getCpuFrequencyMhz()),
                        heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
                        uxTaskGetStackHighWaterMark(nullptr));
#ifdef DREHKLANG_ENCODER_DEBUG
        } else if (strcmp(buf, "ENC") == 0) {
          static drehklang::drivers::GpioEncoderDriver::RawEdge edges[
              drehklang::drivers::GpioEncoderDriver::kRawLogSize];
          const size_t n = g_encoder.drainRawLog(edges, drehklang::drivers::GpioEncoderDriver::kRawLogSize);
          for (size_t i = 0; i < n; ++i) {
            Serial.printf("[enc] %lu %u%u pos %d pin %c\n", static_cast<unsigned long>(edges[i].micros),
                          (edges[i].state >> 1) & 1, edges[i].state & 1, edges[i].position,
                          (edges[i].state & 0x80) ? 'B' : 'A');
          }
          Serial.printf("[enc] %u edges\n", static_cast<unsigned>(n));
#endif
#ifdef DREHKLANG_SELFCARE_DEBUG
        } else if (strncmp(buf, "SELFCARE ", 9) == 0) {
          // SELFCARE <noise 0-3> <scape 0-4> <noise %> <scape %>; levels 0 0 stop.
          int n = 0, sc = 0, nl = 0, sl = 0;
          if (sscanf(buf + 9, "%d %d %d %d", &n, &sc, &nl, &sl) == 4) {
            if (nl == 0 && sl == 0) {
              g_toneOutput.stopSelfCare();
            } else {
              if (g_playback.state() == drehklang::playback::PlaybackState::Playing) {
                g_playback.togglePlayPause(millis());
              }
              drehklang::selfcare::SoundsChoice c;
              c.noise = static_cast<drehklang::selfcare::NoiseKind>(n);
              c.scape = static_cast<drehklang::selfcare::SoundscapeKind>(sc);
              c.noiseLevel = nl / 100.0f;
              c.scapeLevel = sl / 100.0f;
              c.timerMinutes = 0;
              g_toneOutput.startSelfCareSounds(c);
              g_toneOutput.resetSelfCareStats();
            }
          }
        } else if (sscanf(buf, "SELFCAREMED %d", &x) == 1) {
          // A meditation from the card, Lyra, German; its index in meditations.txt.
          fs::File f = SD_MMC.open("/SelfCare/meditations.txt");
          std::string text;
          while (f && f.available()) text += static_cast<char>(f.read());
          drehklang::selfcare::Catalogue cat;
          g_toneOutput.endSelfCareNow();  // its clips are about to be replaced
          if (drehklang::selfcare::parseCatalogue(text, cat) && x >= 0 &&
              x < static_cast<int>(cat.meditations.size()) &&
              g_selfCareClips.prepare(cat.meditations[x], "lyra", 0)) {
            if (g_playback.state() == drehklang::playback::PlaybackState::Playing) {
              g_playback.togglePlayPause(millis());
            }
            g_toneOutput.startSelfCareMeditation(std::make_unique<drehklang::selfcare::MeditationPlayer>(
                                                     cat.meditations[x], g_selfCareClips.seconds(), g_selfCareClips),
                                                 std::nullopt);
            Serial.printf("[selfcare] meditation %s, %u lines\n", cat.meditations[x].id.c_str(),
                          static_cast<unsigned>(cat.meditations[x].pauses.size()));
          } else {
            Serial.println("[selfcare] no such meditation on the card");
          }
        } else if (strcmp(buf, "SELFCARESTAT") == 0) {
          Serial.printf("[selfcare] phase %d, left %.0f s, render avg %u us, worst %u us (chunk %u us), internal %u\n",
                        static_cast<int>(g_toneOutput.selfCarePhase()), g_toneOutput.selfCareRemainingSeconds(),
                        g_toneOutput.selfCareAvgUs(), g_toneOutput.selfCareWorstUs(),
                        static_cast<unsigned>(128u * 1000000u / drehklang::selfcare::kSampleRate),
                        heap_caps_get_free_size(MALLOC_CAP_INTERNAL));
          Serial.printf("[selfcare] volume step %u, output gain %u, last peak %d, written %u, refused %u\n",
                        drehklang::drivers::audioOutputStage().volumeStep(),
                        drehklang::drivers::audioOutputStage().outputGain(), g_toneOutput.selfCarePeak(),
                        g_toneOutput.selfCareWritten(), g_toneOutput.selfCareRefused());
#endif
        } else if (sscanf(buf, "KNOB %d", &x) == 1) {
          g_injectedDetents += x;
        } else if (sscanf(buf, "BLIP %d", &x) == 1) {
          // Sounds one of the game's blips without navigating to it
          // (ADR 0022) -- the pitches are assigned by ear, so tuning them
          // means hearing them back to back.
          g_toneOutput.blip(static_cast<uint16_t>(x), 240);
        } else if (char voice = 0; sscanf(buf, "CHIP %c %d", &voice, &x) == 2) {
          // Circuit's chip voices one at a time (ADR 0030), for tuning by
          // ear: "CHIP e 120" engine, "CHIP n 3000" noise, "CHIP x 880" a
          // falling effect, "CHIP s 0" silence.
          if (voice == 'e') g_toneOutput.chipEngine(static_cast<uint16_t>(x), 6000);
          if (voice == 'n') g_toneOutput.chipNoise(static_cast<uint16_t>(x), 4000);
          if (voice == 'x') {
            g_toneOutput.chipEffect(drehklang::playback::ChipEffect{
                static_cast<uint16_t>(x), static_cast<uint16_t>(x / 4), 600, 8000, false});
          }
          if (voice == 's') g_toneOutput.silence();
        } else if (strcmp(buf, "HOME") == 0) {
          // Back to Home from anywhere, for scripted tours of the UI
          // (scripts/readme-screenshots.py): a known place to start from.
          // Wakes the display too: a tap on a dark screen only wakes it, so
          // a tour's first tap would otherwise be swallowed.
          g_idleTimer.noteActivity(millis());
          g_screenManager.goHome();
          Serial.println("[where] 0");
        } else if (strcmp(buf, "BTLOG") == 0 &&
                   !drehklang::drivers::UsbMscStorage::exporting()) {
          // The newest part of the Bluetooth log on the SD card.
          g_btLog.printTail(8192);
        } else if (strcmp(buf, "TASKS") == 0 &&
                   !drehklang::drivers::UsbMscStorage::exporting()) {
          // Each task's share of its core over 2 s.
          printTaskLoad(2000);
        } else if (strcmp(buf, "PODNOW") == 0) {
          // A podcast session now, as "Update now" would start one.
          g_podcastRunner.requestNow();
        } else if (strcmp(buf, "POD") == 0 &&
                   !drehklang::drivers::UsbMscStorage::exporting()) {
          // The podcast session at a glance (podcasts design).
          const auto p = g_podcastRunner.progress();
          Serial.printf("[pod] running %d finished %d phase %d '%s' '%s' %llu/%llu new %u failed %u "
                        "full %d internal %u psram %u largest %u\n",
                        g_podcastRunner.running(), g_podcastRunner.finished(),
                        static_cast<int>(p.phase), p.podcast.c_str(), p.episode.c_str(),
                        static_cast<unsigned long long>(p.bytes),
                        static_cast<unsigned long long>(p.total), p.newEpisodes, p.failedFeeds,
                        p.cardFull, heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
                        heap_caps_get_free_size(MALLOC_CAP_SPIRAM),
                        heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM));
        } else if (strncmp(buf, "PODSHOW ", 8) == 0 && !g_podcastRunner.running() &&
                   !drehklang::drivers::UsbMscStorage::exporting()) {
          // A podcast's newest episodes as stored: why one is not playable.
          const std::string want = buf + 8;
          for (const auto &st : g_podcastLibrary.states()) {
            if (st.title.find(want) == std::string::npos) continue;
            Serial.printf("[podshow] %s: %u episodes, newest seen %lld\n", st.title.c_str(),
                          static_cast<unsigned>(st.episodes.size()), static_cast<long long>(st.newestSeenUnix));
            for (size_t i = 0; i < st.episodes.size() && i < 6; ++i) {
              const auto &e = st.episodes[i];
              Serial.printf("[podshow] %lld state %d file '%s' len %llu '%s'\n",
                            static_cast<long long>(e.publishedUnix), static_cast<int>(e.state),
                            e.filePath.c_str(), static_cast<unsigned long long>(e.lengthBytes),
                            e.title.substr(0, 60).c_str());
            }
            break;
          }
        } else if (strcmp(buf, "WHERE") == 0) {
          // The screen on top, as navigation::ScreenKind's value -- what a
          // scripted tour checks after each step.
          Serial.printf("[where] %d\n",
                        static_cast<int>(g_tabs.activeStack().current().kind));
        } else if (strcmp(buf, "BT") == 0) {
          // The Bluetooth link at a glance (ADR 0027), for checking on the
          // device without the UI.
          const auto &stats = g_btController.stats();
          std::string peers;
          for (const auto &peer : g_btController.peers()) {
            peers += (peers.empty() ? "'" : ", '") + peer.name + "'";
          }
          Serial.printf("[bt] state %d enabled %d scanning %d peers %s active %d results %u "
                        "tap rate %lu dropped %lu | U4WDH underruns %lu crc %lu lost %lu\n",
                        static_cast<int>(g_btController.state()), g_btController.enabled(),
                        g_btController.scanning(), peers.c_str(), g_btController.activePeer(),
                        static_cast<unsigned>(g_btController.scanResults().size()),
                        static_cast<unsigned long>(g_btTap.rate()),
                        static_cast<unsigned long>(g_btTap.dropped()),
                        static_cast<unsigned long>(stats.underruns),
                        static_cast<unsigned long>(stats.crcErrors),
                        static_cast<unsigned long>(stats.lostPackets));
        }
        len = 0;
      }
    } else if (len < sizeof(buf) - 1) {
      buf[len++] = c;
    }
  }
}

#ifdef DREHKLANG_LOOP_WDT
// Diagnostic build only (PLATFORMIO_BUILD_FLAGS=-DDREHKLANG_LOOP_WDT): turns
// a hung loop() into a panic, so the crash's core dump names the call it
// hung in (scripts/read-coredump.sh). That is how the USB CDC write spin
// was found twice (AGENTS.md).
//
// The timeout must clear the longest legitimate blocking call in loop(),
// which is a full library rescan: at 15 s it killed the scan itself
// (2026-09-16, ~1000 tracks). 90 s is comfortably past that and still
// catches a hang within a minute and a half.
#include <esp_task_wdt.h>
namespace {
constexpr int kLoopWatchdogSeconds = 90;

void armLoopWatchdog() {
  static bool armed = false;
  if (armed) return;
  armed = true;
  esp_task_wdt_init(kLoopWatchdogSeconds, true);
  esp_task_wdt_add(nullptr);
}
}  // namespace
#endif

// Turns the panel to Settings > Screen rotation's value once it changed, and
// redraws everything: LVGL's picture is the same, the panel's frame is not.
void applyRotation() {
  if (g_rotation.quarterTurns() == g_appliedRotation) return;
  g_appliedRotation = g_rotation.quarterTurns();
  g_display.setRotation(g_appliedRotation);
  lv_obj_invalidate(lv_scr_act());
  lv_obj_invalidate(lv_layer_top());
}

// What the player is doing, for the episode position keeper.
drehklang::podcast::PlaybackView podcastPlaybackView(uint32_t now) {
  return drehklang::podcast::PlaybackView{
      g_playback.currentPath(), g_playback.filePosition(), g_playback.elapsedMs(now) / 1000,
      g_playback.state() == drehklang::playback::PlaybackState::Playing};
}

// The clock, once a podcast session has set it since power-up; else 0.
int64_t podcastNowUnix() {
  const time_t now = time(nullptr);
  return now > 1700000000 ? static_cast<int64_t>(now) : 0;
}

// Starts a podcast session: the music pauses (its place saved now -- the
// session ends in a restart), the player gives its internal RAM back for
// the WLAN, and the progress view comes up.
void beginPodcastSession(uint32_t now, bool displayWasDark) {
  if (g_playback.state() == drehklang::playback::PlaybackState::Playing) {
    g_playback.togglePlayPause(now);
  }
  g_resumeScheduler.saveNow(now);
  g_bookmarkKeeper.saveNow(now);
  if (g_playback.hasQueue()) g_episodeKeeper.tick(now, podcastPlaybackView(now));
  // The screens' copy of every podcast's state goes: the session needs the
  // PSRAM, and the restart after it reads the card afresh.
  g_podcastLibrary.release();
  g_audioDriver.releaseDac();
  // Started by hand or answered: the progress is wanted on screen.
  if (!displayWasDark) g_idleTimer.noteActivity(now);
  g_screenManager.openPodcastSync();
  g_podcastRunner.start(displayWasDark);
}

// Once a second: whether a podcast session is due (podcast::decide); while
// one runs, its progress; once it finished, the restart that gives the
// WLAN's memory back.
void tickPodcasts(uint32_t now, bool displayOn) {
  using drehklang::podcast::SessionDecision;
  if (g_podcastRunner.finished()) {
    if (g_podcastFinishedMs == 0) {
      g_podcastFinishedMs = now;
      g_podcastRunner.persistResults();
    }
    // Long enough to read how it ended.
    if (now - g_podcastFinishedMs > 1500) esp_restart();
    g_screenManager.tickPodcastSync(now, displayOn);
    return;
  }
  if (g_podcastRunner.running()) {
    g_screenManager.tickPodcastSync(now, displayOn);
    return;
  }
  static bool wasExporting = false;
  const bool exporting = drehklang::drivers::UsbMscStorage::exporting();
  if (wasExporting && !exporting) {
    // The card may hold new feeds, or changed state files.
    g_podcastRunner.reloadFeeds();
    g_podcastLibrary.invalidate();
  }
  // Every 2 s, like the audiobook bookmarks: where an episode was left.
  static uint32_t lastKeepMs = 0;
  if (now - lastKeepMs >= 2000 && g_playback.hasQueue() && !exporting) {
    lastKeepMs = now;
    g_episodeKeeper.tick(now, podcastPlaybackView(now));
  }
  wasExporting = exporting;

  static uint32_t lastCheckMs = 0;
  if (now - lastCheckMs < 1000 || g_screenManager.podcastQuestionOpen()) return;
  lastCheckMs = now;
  drehklang::podcast::SessionInputs in;
  in.msSinceBoot = now;
  in.msSinceLastInput = now - g_lastInputMs;
  in.usbExported = exporting;
  // Self care sounds through the night: a session would stop it and restart.
  in.exclusiveScreenOpen =
      g_screenManager.exclusiveScreenOpen() || g_toneSession.running() || g_toneOutput.selfCareSounding();
  in.playing = g_playback.state() == drehklang::playback::PlaybackState::Playing;
  in.charging = g_batteryMonitor.isCharging();
  in.batteryPercent = static_cast<uint8_t>(g_batteryMonitor.percent());
  in.manualRequest = g_podcastRunner.takeManualRequest();
  g_podcastRunner.fillInputs(in, now);
  switch (drehklang::podcast::decide(in)) {
    case SessionDecision::Start:
      beginPodcastSession(now, !displayOn && !in.manualRequest);
      break;
    case SessionDecision::Ask:
      // Never behind the lock screen: that is a pocket.
      if (g_lockController.isLocked()) break;
      g_idleTimer.noteActivity(now);
      g_screenManager.askPodcastSync([](bool yes) {
        if (yes) {
          beginPodcastSession(millis(), false);
        } else {
          g_podcastRunner.skipUntilNextSlot(millis());
        }
      });
      break;
    case SessionDecision::No:
      break;
  }
}

void loop() {
#ifdef DREHKLANG_LOOP_WDT
  armLoopWatchdog();
  esp_task_wdt_reset();
#endif
  // Esp32AudioI2SDriver::loop() is a no-op: audio now services itself
  // continuously on its own FreeRTOS task (started in begin()),
  // decoupled from this loop's LVGL/input timing -- see that class's
  // comment for why. Still called through the interface for consistency
  // with PlaybackDriver's contract.
  g_audioDriver.loop();
  pollSerialCommands();

  uint32_t now = millis();
  int16_t encoderDelta = g_encoder.readDelta();
  encoderDelta += static_cast<int16_t>(g_injectedDetents);
  g_injectedDetents = 0;

  // Touch is polled exactly once here and fanned out from this one
  // sample -- polling twice independently used to feed different
  // consumers slightly different coordinates (real capacitive touch
  // jitters between reads), which could make a single tap also register
  // as a swipe -- see LvglGlue.h.
  drehklang::input::TouchSample touchSample{};
  g_touch.poll(touchSample);
  // Kept raw for Settings > Touch calibration, which fits from raw points.
  const drehklang::input::TouchSample rawTouchSample = touchSample;
  touchSample = g_touchCalibration.active().apply(rawTouchSample);
  // From the panel's frame into the one the picture is drawn in (Settings
  // > Rotation), so LVGL and the swipe detector both see what the user
  // sees. Injected taps below are already in that frame.
  {
    const drehklang::display::Point turned = drehklang::display::RotationSetting::toLogical(
        {touchSample.x, touchSample.y}, g_appliedRotation, drehklang::drivers::kLcdHorRes);
    touchSample.x = turned.x;
    touchSample.y = turned.y;
  }
  if (g_injectedTapUntilMs != 0) {
    const uint32_t nowMs = millis();
    if (nowMs < g_injectedTapUntilMs) {
      const int32_t done = static_cast<int32_t>(nowMs - g_injectedTapStartMs);
      const int32_t total =
          static_cast<int32_t>(g_injectedTapUntilMs - g_injectedTapStartMs);
      touchSample.pressed = true;
      touchSample.x = static_cast<int16_t>(
          g_injectedTapX + (g_injectedTapToX - g_injectedTapX) * done / total);
      touchSample.y = static_cast<int16_t>(
          g_injectedTapY + (g_injectedTapToY - g_injectedTapY) * done / total);
    } else {
      g_injectedTapUntilMs = 0;
      // The "up" where the injected finger left off: the real driver's
      // released sample carries leftover coordinates, and the gesture
      // recognizer measures a swipe to that point -- an injected SWIPE
      // never went back (found 2026-10-14).
      touchSample.pressed = false;
      touchSample.x = g_injectedTapToX;
      touchSample.y = g_injectedTapToY;
    }
  }

#ifdef DREHKLANG_TOUCH_DEBUG
  {
    static uint32_t lastLoopMs = 0, maxLoopMs = 0, windowStartMs = 0;
    static uint32_t downAtMs = 0;
    static bool wasDown = false;
    if (lastLoopMs != 0 && now - lastLoopMs > maxLoopMs) {
      maxLoopMs = now - lastLoopMs;
    }
    lastLoopMs = now;
    if (touchSample.pressed != wasDown) {
      wasDown = touchSample.pressed;
      if (wasDown) downAtMs = now;
      Serial.printf("[touch] t=%lu %s (%d,%d)%s dur=%lums\n", now,
                    wasDown ? "down" : "up", touchSample.x, touchSample.y,
                    wasDown ? "" : "", wasDown ? 0UL : now - downAtMs);
    }
    if (now - windowStartMs >= 1000) {
      if (maxLoopMs > 40) {
        Serial.printf("[loop] maxLoop=%lums\n", maxLoopMs);
      }
      maxLoopMs = 0;
      windowStartMs = now;
    }
  }
#endif

  // Display power and lock are independent states (ADR 0005): any
  // activity resets the idle timer regardless of lock state, and the
  // very first touch after the display was off is swallowed entirely
  // below -- it only wakes the screen, never also acts on whatever it
  // landed on (a button on the table, or the unlock button in a pocket).
  // The knob's wake behaviour depends on lock state: locked (a pocket),
  // a dark display only wakes after a deliberate quarter turn, not from a
  // nudge (IdleTimer::kEncoderWakeDetents); unlocked (a table), the very
  // first detent wakes the screen and is acted on normally below.
  bool displayWasOn = g_idleTimer.isDisplayOn();
  if (touchSample.pressed || encoderDelta != 0) g_lastInputMs = now;
  if (touchSample.pressed) g_idleTimer.noteActivity(now);
  if (encoderDelta != 0) {
    g_idleTimer.noteEncoderDelta(encoderDelta, now,
                                 g_lockController.isLocked());
  }
  bool displayOn = g_idleTimer.tick(now);
  // Also follows the brightness setting live while it's being adjusted.
  uint8_t backlightDuty = displayOn ? g_brightness.duty() : 0;
  if (backlightDuty != g_backlightDuty) {
    g_display.setBacklight(backlightDuty);
    g_backlightDuty = backlightDuty;
  }
  // Nothing to render on a dark panel (this also stops the lock screen's
  // endless pulse animation). LVGL keeps its invalidated areas, so the
  // first pump after waking redraws the current state.
  if (displayOn) g_lvglGlue.pump();

  bool touchDownEdge = touchSample.pressed && !g_touchPressedPrev;
  g_touchPressedPrev = touchSample.pressed;
  if (touchDownEdge && !displayWasOn) {
    g_swallowingWakeTouch = true;
  }

  // Sleep timer (ADR 0015). During its fade a touch or (with the display
  // on) a turn means someone is still awake: cancel, and let that input do
  // nothing else. Not while locked -- that's a pocket.
  drehklang::power::SleepPhase sleepPhase = g_sleepTimer.tick(now);
  if (sleepPhase == drehklang::power::SleepPhase::Fading) {
    constexpr drehklang::ui_widgets::MessageAnchor kCenter{
        drehklang::drivers::kLcdHorRes / 2, drehklang::drivers::kLcdVerRes / 2};
    bool stillAwake = !g_lockController.isLocked() &&
                      (touchDownEdge || (displayOn && encoderDelta != 0));
    if (stillAwake) {
      Serial.println("[sleep] cancelled during fade");
      g_sleepTimer.cancel();
      g_playback.setOutputGain(drehklang::power::SleepTimer::kUnityGain);
      g_sleepFading = false;
      if (touchDownEdge) g_swallowingWakeTouch = true;
      encoderDelta = 0;
      g_messageArea.show("Sleep timer off", kCenter, now);
    } else {
      if (!g_sleepFading) {
        g_sleepFading = true;
        Serial.println("[sleep] fading out");
        g_messageArea.show("Going to sleep", kCenter, now);
        // The generator bypasses the output gain the fade works through
        // (its level is dBFS), so it stops rather than fades.
        g_toneSession.stop();
      }
      g_playback.setOutputGain(g_sleepTimer.fadeGain(now));
    }
  } else if (sleepPhase == drehklang::power::SleepPhase::Expired) {
    enterSleepTimerDeepSleep(now);
  } else if (g_sleepFading) {
    // Turned off or re-set on the Sleep screen mid-fade.
    g_sleepFading = false;
    g_playback.setOutputGain(drehklang::power::SleepTimer::kUnityGain);
  }

  if (g_swallowingWakeTouch) {
    if (!touchSample.pressed) g_swallowingWakeTouch = false;
  } else if (g_touchCalibration.isCapturing()) {
    // Calibration taps go to the calibrator only: LVGL sees no touch (so
    // nothing underneath clicks) and no gesture can pop the screen.
    g_touchCalibration.feedRaw(rawTouchSample, now);
    g_lvglGlue.feedTouch(drehklang::input::TouchSample{});
  } else {
    g_lvglGlue.feedTouch(touchSample);
    // Sideways drift while turning the knob during a shuttle hold
    // (ADR 0013) can register as a swipe and pop Now Playing right when
    // the user is mid-scrub -- skip recognizing/acting on gestures while
    // held, but keep feeding LVGL its touch above so the pill itself
    // still tracks the finger.
    // A running podcast session keeps its screen: only its Stop button
    // (an LVGL click, fed above) does anything.
    if (!g_lockController.isLocked() && !g_shuttle.isHeld() && !g_podcastRunner.running() &&
        !g_podcastRunner.finished()) {
      auto gesture = g_gestureRecognizer.feed(touchSample);
      // A swipe that began on an on-screen control was a tap aimed at
      // that control, however far the finger slid: acting on it too
      // would navigate away from the very thing being tapped (ADR 0021).
      // On the full-screen cover the back swipe closes just that (ADR 0033).
      if (gesture && gesture->type == drehklang::input::GestureType::SwipeLeftToRight &&
          (g_screenManager.closeCoverView() || g_screenManager.closeVisualization())) {
        gesture.reset();
      }
      if (gesture && !g_screenManager.swipeStartsOnControl(gesture->startX,
                                                           gesture->startY)) {
        g_inputRouter.onGesture(*gesture);
        if (gesture->type == drehklang::input::GestureType::SwipeLeftToRight) {
          g_screenManager.render();
        }
      }
    }
  }

  if (g_podcastRunner.running() || g_podcastRunner.finished()) encoderDelta = 0;
  if (encoderDelta != 0) {
    if (g_lockController.isLocked()) {
      // While locked, the encoder only ever feeds the hold-and-turn
      // unlock gesture (LockController ignores deltas unless the
      // on-screen unlock button is currently held) -- no volume/list
      // passthrough while locked, per ADR 0005.
      g_lockController.onHoldEncoderDelta(encoderDelta);
    } else {
      g_inputRouter.onEncoderDelta(encoderDelta, now);
      // Cheap (no full re-render) so it can run on every tick -- see
      // ScreenManager::updateVolumeDisplay(). A no-op on any screen
      // other than Now Playing, and skipped while the knob shuttles.
      if (!g_shuttle.isHeld()) g_screenManager.updateVolumeDisplay(now);
      g_screenManager.updateBrightnessDisplay();
      g_screenManager.updateRotationDisplay();
      g_screenManager.updateEqualizerDisplay();
      applyRotation();
      g_screenManager.updateToneGeneratorDisplay();
    }
  }
  g_screenManager.tickVolumeHud(now);
  if (displayOn) g_screenManager.tickSleepTimer(now);
  // Not gated on the display: a letter-jump mode left open when the screen
  // went dark must not still be open when it comes back (ADR 0021).
  g_screenManager.tickLetterJump(now);

  // A calibration never survives the display going dark or the lock
  // screen: nobody is there to confirm it (TouchCalibrator.h).
  if (!displayOn || g_lockController.isLocked()) g_touchCalibration.cancel();
  g_screenManager.tickTouchCalibration(now);
  g_screenManager.tickUsbDrive(now);
  g_usbStorage.tickWrites();
  g_usbStorage.printEvents();
  // Serial commands are read, not written, so they stay available while a
  // USB drive session runs.

  // A shuttle hold ends with the finger (the pill's RELEASED/PRESS_LOST
  // normally does it; this also covers the pill being deleted by a
  // re-render mid-hold), or when its screen goes away (ADR 0013).
  if (g_shuttle.isHeld() &&
      (!touchSample.pressed || !displayOn || g_lockController.isLocked() ||
       g_tabs.activeStack().current().kind !=
           drehklang::navigation::ScreenKind::NowPlaying)) {
    g_shuttle.release(now);
  }
  g_shuttle.tick(now);

  g_lockOverlay.tick();
  // A toggle's message means nothing on the lock screen.
  if (g_lockController.isLocked()) g_messageArea.dismissScreenMessage();
  g_messageArea.tick(now);
  g_batteryIndicator.setLocked(g_lockController.isLocked());
  // Locking and unlocking are felt, whichever way they happened.
  static bool wasLocked = g_lockController.isLocked();
  if (g_lockController.isLocked() != wasLocked) {
    wasLocked = g_lockController.isLocked();
    g_haptics.feel(drehklang::haptics::Feel::Lock, now);
  }

  if (now - g_lastBatteryUpdateMs >= kBatteryUpdateIntervalMs) {
    g_lastBatteryUpdateMs = now;
    uint32_t batteryMilliVolts = g_batteryAdc.readMilliVolts();
    // Never while the USB drive is busy -- see UsbMscStorage::exporting().
    if (!drehklang::drivers::UsbMscStorage::exporting()) {
      Serial.printf("[battery] %u mV\n", batteryMilliVolts);
    }
    g_batteryIndicator.update(batteryMilliVolts);
  }

  static drehklang::btlink::Packet btPacket;
  while (g_btLink.receive(btPacket)) g_btController.onPacket(btPacket, now);
  g_btController.tick(now);
  // To the SD card's Bluetooth log -- not while the card is the computer's
  // (the lines wait in the controller meanwhile, the newest 64 kept).
  if (!drehklang::drivers::UsbMscStorage::exporting()) g_btLog.append(g_btController.takeLog(), now);
  g_btTap.setForwarding(g_btController.forwardAudio());
  g_screenManager.tickBluetooth(now);
  g_batteryIndicator.setBluetoothConnected(g_btController.forwardAudio());
  g_playback.tick(now);
  g_resumeScheduler.tick(now);
  g_bookmarkKeeper.tick(now);
  g_brightness.tick(now);
  g_rotation.tick(now);
  g_equalizer.tick(now);
#ifdef DREHKLANG_EQ_DEBUG
  {
    // The decode task's worst equalizer chunk, every 5 s (ADR 0029).
    static uint32_t lastEqLogMs = 0;
    if (now - lastEqLogMs >= 5000) {
      lastEqLogMs = now;
      uint32_t words = 0;
      const uint32_t worstUs = drehklang::drivers::takeWorstEqualizerUs(words);
      uint32_t allWords = 0;
      const uint32_t allUs = drehklang::drivers::takeTotalEqualizerUs(allWords);
      // Of one core: the time taken over the time those samples last.
      const uint32_t rate = drehklang::drivers::decoderRate();
      const double audioUs = rate ? allWords / 2.0 * 1e6 / rate : 0.0;
      Serial.printf("[eq] worst %lu us for %lu words, %.1f%% of a core at %lu Hz\n",
                    static_cast<unsigned long>(worstUs), static_cast<unsigned long>(words),
                    audioUs > 0 ? 100.0 * allUs / audioUs : 0.0,
                    static_cast<unsigned long>(rate));
    }
  }
#endif
  tickPodcasts(now, displayOn);
  // A meditation's next line loads ahead; when nothing sounds, its PSRAM
  // goes back.
  if (g_toneOutput.selfCareSounding()) {
    g_selfCareClips.pump();
  } else {
    g_selfCareClips.release();
  }
  g_screenManager.tickSelfCare(now, displayOn);
  g_toneSession.tick(now);
  // Locking silences a tone: the lock screen shows no Stop button, and a
  // pocket is no place for a 1 kHz sine.
  if (g_lockController.isLocked() && g_toneSession.running()) g_toneSession.stop();
  g_screenManager.tickToneGenerator(now, displayOn && !g_lockController.isLocked());
  // Not stopped by the lock, unlike a tone: a recording in a pocket is the
  // point of a dictaphone.
  g_screenManager.tickDictaphone(now, displayOn && !g_lockController.isLocked());
  // Cheap (no full re-render), a no-op on any screen other than Now
  // Playing -- see ScreenManager::updateElapsedTimeDisplay().
  if (displayOn) g_screenManager.updateElapsedTimeDisplay();
  // ~30 fps while the Now Playing spectrum is on screen and actually seen;
  // skipped entirely otherwise (ADR 0009).
  g_screenManager.tickSpectrum(now, displayOn && !g_lockController.isLocked());
  // A rally holds the display awake by itself (ADR 0022): nothing touches
  // the knob or the screen during a long point, and once the idle timeout
  // dims the panel, pump() above stops being called at all -- the game
  // would freeze mid-point rather than merely dim.
  if (g_screenManager.tickTableTennis(
          now, displayOn && !g_lockController.isLocked())) {
    g_idleTimer.noteActivity(now);
  }
  if (g_screenManager.tickGravity(now,
                                  displayOn && !g_lockController.isLocked())) {
    g_idleTimer.noteActivity(now);
  }
  // A race holds the display awake like a rally (ADR 0030).
  if (g_screenManager.tickCircuit(now, displayOn && !g_lockController.isLocked())) {
    g_idleTimer.noteActivity(now);
  }
  // And so does a film while it plays (ADR 0031).
  if (g_screenManager.tickVideo(now, displayOn && !g_lockController.isLocked())) {
    g_idleTimer.noteActivity(now);
  }
  // The visualization's toggle holds it awake while music plays (ADR 0034).
  if (g_screenManager.tickVisualization(now, displayOn && !g_lockController.isLocked())) {
    g_idleTimer.noteActivity(now);
  }

  // Detect track-finished as a Playing->not-running transition. Pausing
  // also makes isRunning() report false, so this only applies while we
  // believe we're actively playing (not paused/stopped) -- verify this
  // against the installed ESP32-audioI2S version's actual pause behavior
  // once on hardware.
  bool isPlayingNow =
      g_playback.state() == drehklang::playback::PlaybackState::Playing;
  if (g_wasPlaying && isPlayingNow && !g_audioDriver.isRunning()) {
    // A podcast episode heard to the end is played (podcasts design).
    const std::string finished = g_playback.currentPath();
    g_episodeKeeper.trackFinished(finished, podcastNowUnix());
    g_playback.onTrackFinished(millis());
    // And the next one, if the user wants that (PodcastContinue.h).
    if (g_playback.state() != drehklang::playback::PlaybackState::Playing) {
      g_screenManager.continuePodcast(finished);
    }
    g_screenManager.render();
  }
  g_wasPlaying = isPlayingNow;

  // Don't busy-spin core 1: lets FreeRTOS idle the CPU between iterations.
  // Safe because the encoder counts in its ISR and short taps are latched
  // (TouchLatch); with the display off, only a wake touch needs catching.
  delay(displayOn ? 5 : 20);
}
