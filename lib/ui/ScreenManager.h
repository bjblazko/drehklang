#pragma once

#include <lvgl.h>

#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "BrightnessSetting.h"
#include "EqualizerSetting.h"
#include "RotationSetting.h"
#include "BtController.h"
#include "CoverArtCache.h"
#include "CoverSlotPages.h"
#include "DotMatrixSpectrum.h"
#include "EdgeArc.h"
#include "FolderBrowser.h"
#include "InputRouter.h"
#include "Bookmarks.h"
#include "CollectionSet.h"
#include "DictaphonePorts.h"
#include "RecordingShelf.h"
#include "HapticFeedback.h"
#include "MenuVisibility.h"
#include "VideoResume.h"
#include "LetterJump.h"
#include "LibraryScanner.h"
#include "KeyValueStore.h"
#include "LockController.h"
#include "MessageArea.h"
#include "PlaybackStateMachine.h"
#include "BlipPlayer.h"
#include "CircuitGame.h"
#include "CircuitRecords.h"
#include "CircuitSounds.h"
#include "GravityGame.h"
#include "TableTennisGame.h"
#include "SampleSource.h"
#include "ScopeScale.h"
#include "PageDots.h"
#include "ScopeTrace.h"
#include "SignalBand.h"
#include "SegmentDigits.h"
#include "Shuttle.h"
#include "SleepTimer.h"
#include "Spectrum.h"
#include "SpectrumAnalyzer.h"
#include "St77916Driver.h"
#include "TabController.h"
#include "ToneSession.h"
#include "TouchCalibrator.h"
#include "UsbDriveSession.h"
#include "AutoLevel.h"
#include "BarMeter.h"
#include "StereoLevels.h"
#include "VisualizationSettings.h"
#include "VuNeedle.h"
#include "KnobSteadying.h"
#include "ListPlaceMemory.h"
#include "Catalogue.h"
#include "SelfCareSettings.h"
#include "PodcastContinue.h"
#include "PodcastLibrary.h"

#include <functional>

namespace drehklang::podcast_device {
class PodcastSessionRunner;
}
namespace drehklang::drivers {
class ToneOutput;
class SelfCareClips;
}

namespace drehklang::ui {

class CircuitPresenter;
class VideoPresenter;

// Renders whatever screen TabController's active stack currently shows,
// and forwards taps into navigation/playback. Also implements
// KnobSink so InputRouter can move the highlighted list item on
// browse screens (see lib/input/InputRouter.h).
//
// Deliberately one file covering all screen kinds for this first cut,
// rather than splitting into ArtistsScreen/AlbumsScreen/etc. -- this UI
// hasn't been seen on real hardware yet, and splitting further before
// that happens would be premature. Revisit the split once the layout is
// validated on the device (round-display safe areas, touch target
// sizes, etc. per docs/adr/0004).
class ScreenManager : public input::KnobSink {
 public:
  ScreenManager(navigation::TabController &tabs,
                collection::CollectionSet &collections,
                library::DirectoryReader &directoryReader,
                playback::PlaybackStateMachine &playback,
                playback::Shuttle &shuttle,
                power::LockController &lockController,
                library::CoverArtReader &coverReader,
                library::FileOpener &fileOpener,
                library::JpegDecoder &jpegDecoder,
                library::CoverWriter &coverWriter,
                playback::KeyValueStore &settings,
                power::BrightnessSetting &brightness,
                power::SleepTimer &sleepTimer,
                input::TouchCalibrationFlow &touchCalibration,
                usbdrive::UsbDriveSession &usbDrive,
                ui_widgets::MessageArea &messages,
                resume::Bookmarks &bookmarks)
      : tabs_(tabs),
        collections_(collections),
        directoryReader_(directoryReader),
        playback_(playback),
        shuttle_(shuttle),
        lockController_(lockController),
        coverReader_(coverReader),
        fileOpener_(fileOpener),
        jpegDecoder_(jpegDecoder),
        coverWriter_(coverWriter),
        settings_(settings),
        brightness_(brightness),
        sleepTimer_(sleepTimer),
        touchCalibration_(touchCalibration),
        usbDrive_(usbDrive),
        messages_(messages),
        bookmarks_(bookmarks),
        menuVisibility_(makeMenuVisibility()),
        slotPages_(settings),
        vizSettings_(settings) {}

  void begin();

  // Re-roots Music's Library tab on the browse axis last chosen (ADR
  // 0021). Call before restoring a resume record: that restore only
  // accepts a saved stack whose root matches the tab's current one, so
  // the axis has to be in place first.
  void restoreBrowseAxis();

  // Back to Home with its first entry selected and the active collection's
  // browse tabs at their roots, from anywhere -- the known
  // starting point of a scripted tour (the HOME serial command,
  // scripts/readme-screenshots.py). The carousel wraps, so knob steps only
  // lead somewhere predictable from a known selection.
  void goHome();

  // Call after anything that might change what should be on screen:
  // a tap, a swipe, playback starting/stopping.
  void render();

  void onListMove(int16_t delta) override;
  void onGameKnob(int16_t delta) override;

  // Whether a swipe that began at this point belongs to a control rather
  // than to the screen behind it. The caption chip is up to 220px wide,
  // so a sloppy tap on it can drift far enough to be recognized as a
  // left-to-right swipe -- which at a stack root means "switch to the
  // Files tab". Tapping a control must never navigate somewhere else
  // (found on the device 2026-09-17). Same idea as the shuttle-held
  // guard in loop(): a finger on a control is not a swipe.
  bool swipeStartsOnControl(int16_t x, int16_t y) const;

  // Cheap live update of the volume HUD (ring + number) on the Now
  // Playing screen (if that's what's currently shown) -- call after any
  // encoder tick that adjusted volume. Deliberately not a full render():
  // that would delete/recreate every widget on screen for what's often a
  // rapid sequence of small ticks. Shows the HUD and (re)starts its
  // auto-hide timer; call tickVolumeHud() every loop() to actually hide
  // it once the timeout elapses.
  void updateVolumeDisplay(uint32_t nowMs);

  // Hides the volume HUD once kVolumeHudTimeoutMs has passed since the
  // last updateVolumeDisplay() call. A no-op if the HUD isn't currently
  // showing. Call every loop() iteration, like updateElapsedTimeDisplay().
  void tickVolumeHud(uint32_t nowMs);
  void createVolumeHud(lv_coord_t pillY);

  // Cheap live update of the elapsed-time readout and song-progress ring
  // on the Now Playing screen -- call every loop() iteration. A no-op if
  // that screen isn't currently shown or nothing is playing.
  void updateElapsedTimeDisplay();

  // Advances the Now Playing spectrum (ADR 0009) at ~30 fps. A no-op
  // unless the spectrum is actually visible: another screen, the cover
  // shown instead, or `visible == false` (display off, locked) all skip
  // the FFT and every redraw. Call every loop() iteration.
  void tickSpectrum(uint32_t nowMs, bool visible);

  // Cheap live update of the Brightness screen's ring and percentage --
  // call after any encoder tick. A no-op on every other screen.
  void updateBrightnessDisplay();
  // The same for the Rotation screen's angle.
  void updateRotationDisplay();
  // And for the equalizer's handles and the selected band's value.
  void updateEqualizerDisplay();

  // Keeps the sleep timer's time left current (ADR 0015): the Sleep
  // screen's value and ring, and the Home tile's label. Redraws only when
  // the shown value changes. Call every loop().
  void tickSleepTimer(uint32_t nowMs);

  // Drives the Touch calibration screen: re-renders as targets are taken
  // or the phase changes, runs the Keep countdown, and leaves the screen
  // (with a message) once the flow ends -- however it ended. Also cancels
  // a flow whose screen was left some other way. Call every loop().
  void tickTouchCalibration(uint32_t nowMs);

  // Closes the header's letter-jump mode once it has been left alone
  // (ADR 0021). A no-op when it isn't open. Call every loop().
  void tickLetterJump(uint32_t nowMs);

  // Drives the USB drive screen (ADR 0016): follows the session's phase,
  // ends a session whose screen was left, and once a session ended -- by
  // eject, unplug or Done -- leaves the screen and rescans the library.
  // Call every loop().
  void tickUsbDrive(uint32_t nowMs);

  // Where a game's sounds go (ADR 0022). Optional: without one the games
  // are silent, which is all a host-side or audio-less build needs.
  void setBlipPlayer(games::BlipPlayer &blips) { blips_ = &blips; }

  // Advances Table Tennis by one frame (ADR 0022). Returns true while a rally is
  // actually running, which the caller turns into idle-timer activity:
  // nothing touches the knob or the screen during a long point, and a
  // dimmed display stops LVGL being pumped at all. Call every loop().
  bool tickTableTennis(uint32_t nowMs, bool visible);

  // The same for Gravity (ADR 0023): physics and sound every loop, the
  // picture on its own slower gate, and true while a flight is in
  // progress so loop() can hold the display awake through a long descent.
  bool tickGravity(uint32_t nowMs, bool visible);

  // Circuit (ADR 0030): the presenter that puts it on the panel, and the
  // per-loop tick. Without a presenter the game cannot be drawn and its
  // screen stays dark. True while a race (or its countdown) runs, to hold
  // the display awake.
  void setCircuitPresenter(CircuitPresenter &presenter) { circuitPresenter_ = &presenter; }
  bool tickCircuit(uint32_t nowMs, bool visible);
  // Video (ADR 0031): the presenter that plays a film. tickVideo() is true
  // while one plays, which keeps the display awake like a race.
  void setVideoPresenter(VideoPresenter &presenter) { videoPresenter_ = &presenter; }
  // Optional: Settings > Haptic feedback, and refusals are felt.
  void setHaptics(haptics::HapticFeedback &haptics) { haptics_ = &haptics; }
  bool tickVideo(uint32_t nowMs, bool visible);

  // The tone generator (ADR 0024). Optional like the blips: without a
  // session the screen shows nothing to play.
  void setToneSession(signal::ToneSession &session) { toneSession_ = &session; }
  // What the scope draws: the samples that actually reached the DAC.
  void setScopeSource(signal::SampleSource &source) { scopeSource_ = &source; }

  // The dictaphone (ADR 0032). Optional like the tone session: without it
  // the recorder shows nothing to record with.
  void setDictaphone(dictaphone::Recorder &recorder, dictaphone::RecordingPlayer &player) {
    recorder_ = &recorder;
    recordingPlayer_ = &player;
  }
  // Recording time, position, the play button and the band at ~30 fps
  // while seen. Call every loop().
  void tickDictaphone(uint32_t nowMs, bool visible);

  // Bluetooth headphones (ADR 0027). Optional: without a controller
  // Settings shows no Bluetooth row content and the button does nothing.
  void setBluetooth(bluetooth::BtController &bt) { bluetooth_ = &bt; }

  // Settings > Screen rotation. Optional like Bluetooth: without it the row shows
  // no value and its screen nothing to turn.
  void setRotation(display::RotationSetting &rotation) { rotation_ = &rotation; }

  // Settings > Equalizer (ADR 0029). Optional: without it the row shows no
  // value and its screen nothing.
  void setEqualizer(signal::EqualizerSetting &equalizer) { equalizer_ = &equalizer; }
  // Podcast sessions (ScreenManagerPodcasts.cpp).
  void setPodcastRunner(podcast_device::PodcastSessionRunner &runner) { podcastRunner_ = &runner; }
  void setPodcastLibrary(podcast::PodcastLibrary &library) { podcastLibrary_ = &library; }
  void setPodcastContinue(podcast::ContinueSetting &setting) { podcastContinue_ = &setting; }
  void setKnobSteadying(input::KnobSteadying &steadying) { knobSteadying_ = &steadying; }
  // Self care (ScreenManagerSelfCare.cpp).
  void setSelfCare(drivers::ToneOutput &output, drivers::SelfCareClips &clips, selfcare::SelfCareSettings &settings) {
    selfCareOutput_ = &output;
    selfCareClips_ = &clips;
    selfCareSettings_ = &settings;
  }
  bool selfCareSounding() const;
  void tickSelfCare(uint32_t nowMs, bool visible);
  // `finishedPath` was just heard to the end: if it was an episode and the
  // user wants it, plays the next one (PodcastContinue.h). True if one
  // started.
  bool continuePodcast(const std::string &finishedPath);
  // A modal question; `done` gets the answer, `yes` is the primary action.
  // Nothing happens while one is already open. `longNote` makes room for a
  // note of several lines.
  void askQuestion(const char *question, const char *note, const char *yes, std::function<void(bool)> done,
                   bool longNote = false);
  // A podcast update, as the user asked for one -- the first time with a
  // word on why it takes the device for a while.
  void requestPodcastUpdate();
  bool podcastQuestionOpen() const { return podcastAsk_ != nullptr; }
  // Shows the running session's progress, with Stop.
  void openPodcastSync();
  void tickPodcastSync(uint32_t nowMs, bool visible);
  // A game, film, recorder, tone, calibration, USB drive or session: a
  // podcast session must not start over it.
  bool exclusiveScreenOpen() const;

  // Messages for connect/disconnect, the headphone button, the search's
  // lifetime, and redraws when what the Bluetooth screens show changed.
  // Call every loop().
  void tickBluetooth(uint32_t nowMs);

  // Cheap redraw of the value and chips after a knob turn -- a no-op on
  // every other screen. Call after any encoder tick.
  void updateToneGeneratorDisplay();

  // Closes Now Playing's full-screen cover (ADR 0033), as the back swipe
  // does there. False when it was not open.
  bool closeCoverView();

  // The full-screen visualization (ADR 0034), opened from the options
  // panel. close...() is the back swipe there; false when it was not open.
  void openVisualization();
  bool closeVisualization();
  // Moves the meters at ~30 fps while seen. True while the view should
  // hold the display awake (its toggle on and music playing). Call every
  // loop().
  bool tickVisualization(uint32_t nowMs, bool visible);

  // Keeps the play button in step with the session (a lock can stop it)
  // and redraws the scope at ~30 fps while it is actually seen. Call
  // every loop().
  void tickToneGenerator(uint32_t nowMs, bool visible);


 private:
  void renderList(const std::vector<std::pair<std::string, int>> &items,
                   bool showMiniBar);
  // The sort keys of a list's data rows, folded exactly the way that list
  // is ordered -- what the header's letter buckets are built from.
  std::vector<std::string> letterKeysFor(
      const std::vector<std::pair<std::string, int>> &items,
      int leadingRows) const;
  // Whether this screen's rows are in an order letters can be read from
  // at all: a Tracks list is in track-number order, Music's albums in
  // year order, so neither offers it (ADR 0021).
  bool listIsNameOrdered() const;
  const char *emptyListText(const navigation::Screen &screen) const;
  // The caption chip is a hold button, not a click one: pressing opens
  // the letter mode straight away, so holding it and turning the knob
  // with the other hand works -- the same two-handed gesture the time
  // pill's shuttle uses (ADR 0013). Releasing leaves it open, so a plain
  // tap works too; a second press closes it.
  static void onCaptionPressed(lv_event_t *e);
  static void onCaptionReleased(lv_event_t *e);
  // Text and colours of the existing chip, without deleting it. A press
  // must not destroy the very object the touch is tracking: the finger
  // is still down on it, and its release would never arrive.
  void applyCaptionChip();
  std::string captionTextFor(const navigation::Screen &screen) const;
  // The albums an AlbumsFlat screen shows: every one, or the year's, or
  // the genre's -- whichever its params ask for.
  std::vector<library::AlbumId> shelfAlbums(
      const navigation::Screen &screen) const;
  std::string artistNameForRow(navigation::ScreenKind kind, int itemId) const;
  void renderMiniBar();
  void renderNowPlaying();
  // Main menu and settings -- ScreenManagerMenu.cpp (ADR 0010).
  void renderHome();
  void renderWordmark();
  void renderBrightness();
  void renderRotation();
  void renderEqualizer();
  static void onEqColumnPressed(lv_event_t *e);
  static void onEqColumnPressing(lv_event_t *e);
  static void onEqFlatClicked(lv_event_t *e);
  void renderSleepTimer();
  void renderLicenceDetail();
  void renderAbout();
  void openAbout();
  static void onAboutLicencesClicked(lv_event_t *e);
  static void onWordmarkClicked(lv_event_t *e);
  void renderTouchCalibration();
  // ScreenManagerGames.cpp.
  void renderTableTennis();
  void onTableTennisKnob(int16_t delta);
  // ScreenManagerGravity.cpp.
  void renderGravity();
  void onGravityKnob(int16_t delta);
  void applyGravityScene();
  void rebuildGravityTerrain();
  void drainGravitySounds();
  const char *gravityFailureText() const;
  static void onGravityPressed(lv_event_t *e);
  static void onGravityReleased(lv_event_t *e);
  static void onGravityTapped(lv_event_t *e);
  // ScreenManagerCircuit.cpp.
  void renderCircuit();
  void onCircuitKnob(int16_t delta);
  void drainCircuitSounds(uint32_t nowMs);
  void presentCircuit(uint32_t nowMs);
  void finishCircuitRace();
  void leaveCircuit();
  // ScreenManagerVideo.cpp.
  void renderVideoPlayer();
  void renderFilmControls();
  void renderFilmError();
  void showFilmTime(uint32_t seconds);
  void onVideoKnob(int16_t delta);
  static void onFilmPlayClicked(lv_event_t *e);
  static void onFilmPillPressed(lv_event_t *e);
  static void onFilmPillReleased(lv_event_t *e);
  void openFilm(const std::string &title);
  void leaveVideo();
  void saveFilmPosition(const video::VideoResume &resume);
  video::VideoResume filmPosition(const std::string &title);
  static void onVideoTapped(lv_event_t *e);
  static void onCircuitPressed(lv_event_t *e);
  static void onCircuitReleased(lv_event_t *e);
  static void onCircuitTapped(lv_event_t *e);
  // ScreenManagerCoverView.cpp (ADR 0033).
  void openCoverView();
  void forgetCoverView();
  bool loadCoverView(const std::string &album);
  void renderCoverView();
  void updateCoverViewTime();
  static void onCoverViewPressed(lv_event_t *e);
  static void onCoverViewReleased(lv_event_t *e);
  // ScreenManagerVisualization.cpp (ADR 0034).
  void forgetVisualizationObjects();
  void renderVisualization();
  void renderAnalogMeter();
  void renderBarMeter();
  void styleVizAwakeButton();
  void updateVisualization();
  void updateAnalogMeter();
  void updateBarMeter();
  static void onVizNeedleDraw(lv_event_t *e);
  static void onVizPressed(lv_event_t *e);
  static void onVizReleased(lv_event_t *e);
  static void onVizAwakeClicked(lv_event_t *e);
  static void onVisualsClicked(lv_event_t *e);
  // ScreenManagerPodcasts.cpp.
  void renderPodcastSync();
  void applyPodcastProgress(uint32_t nowMs);
  static void onPodcastAskAnswered(lv_event_t *e);
  static void onPodcastStopClicked(lv_event_t *e);
  static bool isPodcastList(navigation::ScreenKind kind);
  void podcastListItems(const navigation::Screen &screen, std::vector<std::pair<std::string, int>> &items);
  std::string podcastRowValue(const navigation::Screen &screen, int itemId) const;
  std::string podcastCaption(const navigation::Screen &screen) const;
  void onPodcastRow(const navigation::Screen &screen, int itemId);
  void playEpisode(const podcast::EpisodeLocation &at);
  void startEpisode(const podcast::EpisodeLocation &at);
  static void onPodcastRowHeld(lv_event_t *e);
  // ScreenManagerSelfCare.cpp.
  static bool isSelfCareList(navigation::ScreenKind kind);
  void selfCareListItems(const navigation::Screen &screen, std::vector<std::pair<std::string, int>> &items);
  std::string selfCareRowValue(const navigation::Screen &screen, int itemId) const;
  std::string selfCareCaption(const navigation::Screen &screen) const;
  void onSelfCareRow(const navigation::Screen &screen, int itemId);
  bool selfCareListKnob(int16_t delta);
  void onSelfCareKnob(int16_t delta);
  void renderSelfCarePlayer();
  void updateSelfCarePlayer();
  bool loadSelfCareCatalogue();
  bool selfCareCanStart();
  void startSelfCareMeditation(int index, bool withSounds);
  void startSelfCareSounds();
  static void onSelfCareStopClicked(lv_event_t *e);
  static void onSelfCareLevelClicked(lv_event_t *e);
  // ScreenManagerDictaphone.cpp.
  void renderDictaphone();
  void renderRecording();
  void leaveDictaphoneScreens(navigation::ScreenKind next);
  lv_obj_t *makeDictaphoneBand();
  void makeDictaphoneLabels();
  void applyDictaphoneView();
  void applyDictaphoneLabel();
  void applyRecordButton();
  void applyRecordingPlayButton();
  void updateRecorderTime();
  void updateRecordingTime();
  void drawDictaphoneBand(signal::SampleSource &source, uint32_t dtMs);
  void openRecording(size_t index);
  void showDeleteDialog();
  static void onDictaphoneBandPressed(lv_event_t *e);
  static void onDictaphoneBandReleased(lv_event_t *e);
  static void onRecordClicked(lv_event_t *e);
  static void onRecordingsClicked(lv_event_t *e);
  static void onRecorderSideClicked(lv_event_t *e);
  void startReview();
  void endReview(bool listen);
  bool reviewing() const;
  static void onRecordingRewindClicked(lv_event_t *e);
  static void onRecordingPlayClicked(lv_event_t *e);
  static void onRecordingDeleteClicked(lv_event_t *e);
  static void onDeleteCancelled(lv_event_t *e);
  static void onDeleteConfirmed(lv_event_t *e);
  // ScreenManagerToneGenerator.cpp.
  void renderToneGenerator();
  void layoutToneChips();
  void applyTonePlayButton();
  // Scope or spectrum in the band, and everything that says which (ADR
  // 0024): the page dots, the label, the zero line.
  void applyToneView();
  void applyToneLabel();
  void drawToneScope(size_t count);
  void drawToneSpectrum(size_t count, uint32_t dtMs);
  static void onToneBandPressed(lv_event_t *e);
  static void onToneBandReleased(lv_event_t *e);
  static void onToneChipPressed(lv_event_t *e);
  static void onTonePlayClicked(lv_event_t *e);
  void applyTableTennisScene();
  void drainTableTennisSounds();
  static void onTableTennisTapped(lv_event_t *e);
  static void onCalibrationKeepClicked(lv_event_t *e);
  void startUsbDrive();
  void renderUsbDrive();
  static void onUsbDriveDoneClicked(lv_event_t *e);
  // Rebuilds one collection's index, or every one in turn, behind a
  // blocking progress overlay. Both are multi-second and synchronous --
  // see runRescan()'s comment in ScreenManager.cpp.
  void runRescan(collection::CollectionId id);
  void runRescanAll();
  // ScreenManagerBluetooth.cpp (ADR 0027).
  void appendBluetoothRows(std::vector<std::pair<std::string, int>> &items) const;
  void appendBluetoothSearchRows(std::vector<std::pair<std::string, int>> &items) const;
  void appendBluetoothForgetRows(std::vector<std::pair<std::string, int>> &items) const;
  std::string bluetoothRowValue(int itemId) const;
  std::string bluetoothSettingsValue() const;
  const char *bluetoothEmptyText() const;
  std::string bluetoothSearchCaption() const;
  void onBluetoothRow(int itemId);
  void onBluetoothSearchRow(int itemId);
  void onBluetoothForgetRow(int itemId);
  void openBluetoothSearch();
  void showBluetoothEvent(bluetooth::BtEvent event, uint32_t nowMs);
  void onHeadphoneButton(bluetooth::BtEvent event);
  bool touchHeld() const;
  // Bluetooth screen row ids. The rows come and go with the state, so a
  // click is dispatched by id, never by position.
  static constexpr int kBtToggleRow = 0;
  static constexpr int kBtFindRow = 2;
  static constexpr int kBtForgetRow = 3;
  // Remembered headphones: this plus their place in the list.
  static constexpr int kBtPeerRowBase = 10;
  // The search's first row; results use their index.
  static constexpr int kBtSearchAgainItemId = -4;
  // What a Bluetooth-related screen shows, as text: it is redrawn only
  // when this changes. A redraw resets the list's scroll and highlight, so
  // a retry every 10 s must not redraw a Settings value that stays
  // "Not connected".
  std::string bluetoothView(navigation::ScreenKind kind) const;
  bluetooth::BtController *bluetooth_ = nullptr;
  uint32_t shownBtRevision_ = 0;
  std::string shownBtView_;
  // The addresses of the search's rows as last drawn: a tap resolves its
  // row by address, since the list re-sorts as results arrive.
  mutable std::vector<btlink::Address> shownBtResults_;
  // The same for the remembered headphones' rows, whose order changes
  // with every connection.
  mutable std::vector<btlink::Address> shownBtPeers_;
  bool shownBtScanning_ = false;
  bool btSearchOpen_ = false;
  // Settings > Main menu (ADR 0018): which destinations Home shows.
  void appendMenuVisibilityRows(
      std::vector<std::pair<std::string, int>> &items) const;
  void toggleMenuEntryVisible(int entryIndex);
  bool menuEntryVisible(int entryIndex) const;
  const char *menuVisibilityValue(int entryIndex) const;
  // A message for something a tap could not do, felt as a refusal.
  void refuse(const char *text, ui_widgets::MessageAnchor anchor);
  // A game event felt in the hand (Feel::Hit, Feel::Crash).
  void feelGame(haptics::Feel feel) {
    if (haptics_) haptics_->feel(feel, millis());
  }
  void loadMenuVisibility();
  void saveMenuVisibility();
  // Built from the menu table, which lives in ScreenManagerMenu.cpp.
  static navigation::MenuVisibility makeMenuVisibility();
  // Indices into the menu table, filtered by the visibility setting -- the
  // carousel's order (ADR 0018).
  std::vector<int> visibleMenuEntries() const;
  void moveHomeSelection(int delta);

  // One Settings row. A table rather than a chain of index comparisons,
  // so adding a row never silently renumbers the ones after it. `value`
  // is the plain text the row ends in, or nullptr for none.
  struct SettingsRow {
    const char *label;
    void (*open)(ScreenManager &self);
    std::string (*value)(const ScreenManager &self) = nullptr;
  };
  static constexpr int kSettingsRowCount = 14;
  static const SettingsRow kSettingsRows[kSettingsRowCount];
  // Music's browse axes (ADR 0021): which shelf the Library tab is
  // rooted on, remembered across reboots.
  struct BrowseAxis {
    const char *label;
    navigation::ScreenKind kind;
  };
  static constexpr int kBrowseAxisCount = 5;
  static const BrowseAxis kBrowseAxes[kBrowseAxisCount];
  // Whether this screen leads with the "Browse by" row: only Music, and
  // only on the shelf's own root -- an artist's albums are not a shelf.
  bool hasBrowseAxisRow(const navigation::Screen &screen) const;
  void openBrowseAxis(int axisIndex);

  void renderBackButtonIfNeeded();
  void renderContextCaption();
  void setProgressRingVisible(bool visible);
  // Shows/hides the top marker and shuttle arc for shownShuttle* (ADR 0013).
  void applyShuttleIndicator();
  static void onTimePillPressed(lv_event_t *e);
  static void onTimePillReleased(lv_event_t *e);
  void applyCoverSlotMode();
  // One frame of the scope or spectrum page over the music.
  void tickSlotBand(uint32_t dtMs);
  // Tag metadata for a playing file, falling back to friendlyName() for
  // the title and empty strings otherwise (e.g. untagged Files-tab files).
  struct TrackInfo {
    std::string title;
    std::string artist;
    std::string album;
  };
  TrackInfo trackInfoFor(const std::string &path) const;
  void applyHighlight();
  void goToNowPlaying();
  static std::string friendlyName(const std::string &path);

  static void onListItemClicked(lv_event_t *e);
  static void onBackClicked(lv_event_t *e);
  static void onMiniBarClicked(lv_event_t *e);
  static void onPrevClicked(lv_event_t *e);
  static void onPlayPauseClicked(lv_event_t *e);
  static void onNextClicked(lv_event_t *e);
  static void onLockClicked(lv_event_t *e);
  // `slot` is a TileSlot (ScreenManagerMenu.cpp, where the carousel's
  // geometry lives): -1 left, 0 centre, 1 right.
  void makeMenuTile(int entryIndex, int slot);
  static void onHomeTileClicked(lv_event_t *e);
  // Options panel on Now Playing (ADR 0014).
  void renderOptionsPanel(bool animate);
  static void onSlotPressed(lv_event_t *e);
  static void onSlotReleased(lv_event_t *e);
  static void onOptionsHandleClicked(lv_event_t *e);
  static void onOptionsPanelCloseClicked(lv_event_t *e);
  // Feedback in the message area for what a toggle now does (ADR 0011).
  void showShuffleMessage();
  void showRepeatMessage();
  static void onShuffleClicked(lv_event_t *e);
  static void onRepeatClicked(lv_event_t *e);
  // Whether a list screen leads with a Shuffle row. Spoken-word
  // collections never do: shuffling an audiobook's chapters is never what
  // anyone wants (ADR 0018), so this asks the collection's profile as
  // well as the screen kind.
  // Whether a Tracks list leads with a Continue row: a spoken-word title
  // with a saved position somewhere in it (ADR 0018). Fills `out` with
  // that bookmark.
  bool hasContinueRow(const navigation::Screen &screen,
                      resume::Bookmark &out) const;
  // The folder holding an album's tracks -- the bookmark key for a title.
  std::string titleKeyFor(library::AlbumId albumId) const;
  void playFromBookmark(const resume::Bookmark &mark, library::AlbumId albumId);

  bool hasShuffleRow(navigation::ScreenKind kind) const {
    return profile().hasShuffleRow &&
           (kind == navigation::ScreenKind::Artists ||
            kind == navigation::ScreenKind::Albums ||
            kind == navigation::ScreenKind::Tracks ||
            // Music's other shelves shuffle what they show (ADR 0021).
            // Years does not: a list of years is not a shelf of music,
            // it is the way to one.
            kind == navigation::ScreenKind::AlbumsFlat ||
            kind == navigation::ScreenKind::Songs ||
            kind == navigation::ScreenKind::Genres);
  }

  navigation::TabController &tabs_;
  // The collection the active screen belongs to, its profile, and its
  // index. Every browse screen carries its collection in ScreenParams, so
  // these three follow the navigation stack rather than any mode state
  // ScreenManager would have to keep in sync (ADR 0018). On screens with
  // no collection of their own (Home, Settings) they answer for Music,
  // which nothing on those screens reads.
  collection::CollectionId currentCollection() const;
  const collection::CollectionProfile &profile() const;
  const collection::CollectionProfile &playingProfile() const;
  library::LibraryIndex &library();
  const library::LibraryIndex &library() const {
    return const_cast<ScreenManager *>(this)->library();
  }

  collection::CollectionSet &collections_;
  library::DirectoryReader &directoryReader_;
  playback::PlaybackStateMachine &playback_;
  playback::Shuttle &shuttle_;
  power::LockController &lockController_;
  library::CoverArtReader &coverReader_;
  library::FileOpener &fileOpener_;
  library::JpegDecoder &jpegDecoder_;
  library::CoverWriter &coverWriter_;
  playback::KeyValueStore &settings_;
  power::BrightnessSetting &brightness_;
  power::SleepTimer &sleepTimer_;
  input::TouchCalibrationFlow &touchCalibration_;
  usbdrive::UsbDriveSession &usbDrive_;
  ui_widgets::MessageArea &messages_;
  resume::Bookmarks &bookmarks_;

  static constexpr uint32_t kVolumeHudTimeoutMs = 3000;

  // Shared vertical rhythm (px from the top edge of the 360px frame) --
  // see docs/design/ux-guidelines.md §3a/§7. Header controls are >=44px
  // tall touch targets; the battery indicator aligns to their row.
  static constexpr lv_coord_t kHeaderButtonY = 6;
  static constexpr lv_coord_t kHeaderButtonW = 56;
  static constexpr lv_coord_t kHeaderButtonH = 44;
  static constexpr lv_coord_t kCaptionY = kHeaderButtonY + kHeaderButtonH + 2;
  // The caption doubles as the letter-jump chip (ADR 0021). It has to
  // stay inside the 22px band between the header buttons and the list --
  // kListTopY does not move for it.
  static constexpr lv_coord_t kCaptionChipH = 20;
  static constexpr lv_coord_t kCaptionChipPadX = 10;
  static constexpr lv_coord_t kCaptionChipMaxW = 220;
  static constexpr lv_coord_t kListTopY = kCaptionY + 22;
  static constexpr lv_coord_t kMiniBarZoneHeight = 88;
  static constexpr lv_coord_t kCoverY = 44;
  static constexpr lv_coord_t kTransportCenterY = 236;
  // Time pill (ADR 0013), alone on its row since ADR 0014: 14 px below
  // Play/Pause (bottom edge kTransportCenterY + 36). Cover, titles and
  // transport moved up (kCoverY 56 -> 44, kTransportCenterY 246 -> 236) to
  // give the pill and the options handle room -- taps kept landing on the
  // wrong control (user feedback 2026-09-15).
  static constexpr lv_coord_t kTimePillW = 132;
  static constexpr lv_coord_t kTimePillH = 28;
  static constexpr lv_coord_t kTimePillY = kTransportCenterY + 36 + 14;
  // Options handle (ADR 0014): a short target whose chevron sits about as
  // far from the bottom edge as the back chevron from the top.
  static constexpr lv_coord_t kOptionsHandleH = 24;
  static constexpr lv_coord_t kOptionsHandleBottom = 12;
  // Top edge of the options sheet: just below the cover slot and its page
  // dots (ADR 0028), so messages and the volume readout (centered on the
  // slot) stay visible above it.
  static constexpr lv_coord_t kOptionsPanelY = 152;
  static constexpr uint32_t kOptionsPanelAnimMs = 200;
  // How long a shuttle hint/speed message may stay while the pill is held.
  static constexpr uint32_t kShuttleHintMs = 10000;
  static constexpr uint32_t kSpectrumFrameMs = 33;
  // How often the game is *drawn*. Its physics and its sounds run every
  // loop instead -- see tickTableTennis(). This rate is enough for a ball
  // that crosses the court in a second or two, and cheap enough that the
  // audio decoder keeps its share of the loop.
  static constexpr uint32_t kTableTennisFrameMs = 33;
  static constexpr uint32_t kGravityFrameMs = 33;
  static constexpr uint32_t kCircuitFrameMs = 33;
  // Persisted repeat mode (playback::RepeatMode). Shuffle isn't persisted:
  // it's set by how playback started (ADR 0011).
  static constexpr char kRepeatSettingKey[] = "repeat";
  // Now Playing's messages sit where the volume readout does: the center of
  // the cover slot, the calmest wide spot on the screen.
  static constexpr ui_widgets::MessageAnchor kNowPlayingMessageAnchor{
      drivers::kLcdHorRes / 2, kCoverY + 48};
  // Item id of the Shuffle row -- real ids are unsigned indices.
  static constexpr int kShuffleItemId = -1;
  static constexpr int kContinueItemId = -2;
  static constexpr int kBrowseAxisItemId = -3;
  // Persisted Music browse axis (navigation::ScreenKind by value).
  static constexpr char kMusicAxisKey[] = "musicAxis";
  // Bit per main-menu entry, 1 = shown. NVS keys are limited to 15
  // characters. Default: everything visible, which is what a device that
  // has never opened this screen should look like.
  static constexpr char kMenuVisibilityKey[] = "menuVis";
  static constexpr char kMenuVisibilityVersionKey[] = "menuVisV";
  static constexpr char kMenuVisibilityHighKey[] = "menuVisH";
  // Constructed in ScreenManagerMenu.cpp, where the menu table (and so the
  // entry count and which entry is pinned) lives.
  navigation::MenuVisibility menuVisibility_;

  lv_obj_t *screen_ = nullptr;
  lv_obj_t *list_ = nullptr;
  // The context caption, which doubles as the letter-jump target on long
  // name-ordered lists (ADR 0021).
  lv_obj_t *caption_ = nullptr;
  navigation::LetterJump letterJump_;
  // Whether the press currently on the chip is the one that opened the
  // mode: if it is, releasing keeps it open (a hold, or a tap that will
  // be followed by a turn); if not, the press was a second tap and
  // releasing closes it.
  bool captionPressOpened_ = false;
  bool captionPressed_ = false;
  // Home's tile cells (one child per menu entry); the knob moves the
  // selection across them like across list rows.
  lv_obj_t *tiles_ = nullptr;
  // Remembered across renders so returning to Home keeps the tile you
  // left from selected.
  int homeSelection_ = 0;
  lv_obj_t *brightnessArcHost_ = nullptr;
  lv_obj_t *brightnessLabel_ = nullptr;
  ui_widgets::EdgeArc brightnessArc_;
  lv_obj_t *rotationLabel_ = nullptr;
  display::RotationSetting *rotation_ = nullptr;

  // Equalizer screen (ADR 0029). lv_line keeps pointers to its points, so
  // they live here.
  struct EqColumnContext {
    ScreenManager *self = nullptr;
    size_t band = 0;
  };
  signal::EqualizerSetting *equalizer_ = nullptr;
  lv_obj_t *eqValueLabel_ = nullptr;
  lv_obj_t *eqArea_ = nullptr;
  std::array<lv_obj_t *, signal::GraphicEqualizer::kBands> eqHandles_{};
  std::array<EqColumnContext, signal::GraphicEqualizer::kBands> eqColumnContexts_{};
  std::array<std::array<lv_point_t, 2>, signal::GraphicEqualizer::kBands> eqTracks_{};
  std::array<lv_point_t, 2> eqCentreLine_{};
  lv_coord_t eqPressY_ = 0;
  bool eqDragging_ = false;
  // The Sleep screen's value and ring, and the Home tile label that shows
  // the time left; what they show, to redraw only on change.
  lv_obj_t *sleepArcHost_ = nullptr;
  lv_obj_t *sleepValueLabel_ = nullptr;
  ui_widgets::EdgeArc sleepArc_;
  lv_obj_t *sleepTileLabel_ = nullptr;
  uint32_t shownSleepMinutes_ = UINT32_MAX;
  uint32_t shownSleepSeconds_ = UINT32_MAX;
  // What the Touch calibration screen currently shows, to re-render only
  // on change.
  input::CalibrationPhase shownCalibrationPhase_ = input::CalibrationPhase::Idle;
  size_t shownCalibrationTargets_ = 0;
  bool shownCalibrationRejected_ = false;
  // What the USB drive screen shows, to redraw only on change.
  usbdrive::UsbDrivePhase shownUsbDrivePhase_ = usbdrive::UsbDrivePhase::Off;
  lv_obj_t *calibrationArcHost_ = nullptr;
  ui_widgets::EdgeArc calibrationArc_;
  lv_obj_t *miniBar_ = nullptr;
  lv_obj_t *elapsedLabel_ = nullptr;
  lv_obj_t *coverImg_ = nullptr;
  // Own the decoded pixel buffer/descriptor as members (not locals in
  // renderNowPlaying()) since the lv_img object references them for as
  // long as it's on screen, well past that function returning.
  lv_img_dsc_t coverImgDsc_{};
  std::vector<uint16_t> coverPixels_;
  // The cover slot's pages (ADR 0028): the cover, the dot matrix, and the
  // tone generator's scope and spectrum over the music, swiped through on
  // a transparent box over the slot that takes the swipe (so the app-wide
  // back swipe does not start there).
  ui_widgets::DotMatrixSpectrum spectrum_;
  visualizer::SpectrumAnalyzer analyzer_;
  std::array<int16_t, visualizer::SpectrumAnalyzer::kFftSize> spectrumSamples_{};
  visualizer::CoverSlotPages slotPages_;
  SignalBand slotBand_;
  lv_obj_t *slotSwipeBox_ = nullptr;
  lv_coord_t slotSwipeStartX_ = 0;
  ui_widgets::PageDots slotDots_;
  uint32_t lastSpectrumTickMs_ = 0;

  // Table Tennis (ADR 0022). The game itself is pure logic; these are the six
  // rectangles and two segment displays it is drawn with.
  games::TableTennisGame tableTennis_;
  lv_obj_t *tableTennisBall_ = nullptr;
  lv_obj_t *tableTennisPlayerPaddle_ = nullptr;
  lv_obj_t *tableTennisAiPaddle_ = nullptr;
  lv_obj_t *tableTennisHint_ = nullptr;
  ui_widgets::SegmentDigits tableTennisPlayerScore_;
  ui_widgets::SegmentDigits tableTennisAiScore_;
  games::BlipPlayer *blips_ = nullptr;
  games::TableTennisGame::Phase shownTableTennisPhase_ = games::TableTennisGame::Phase::Ready;

  // Gravity (ADR 0023). Its widgets are grouped rather than listed one by
  // one: a game drawn in lines needs the point arrays alive alongside the
  // objects that reference them, so the two belong together.
  struct GravityWidgets {
    lv_obj_t *terrain = nullptr;
    // The filled hillside under the ridge line, one narrow column each.
    // LVGL 8 has no polygon fill outside a canvas, and a canvas big
    // enough for this landscape would be 100 KB of PSRAM re-blitted on
    // every overlapping redraw; columns this narrow step by less than the
    // ridge line drawn over them is wide.
    lv_obj_t *fill[90] = {};
    lv_obj_t *craft = nullptr;
    lv_obj_t *flame = nullptr;
    lv_obj_t *hint = nullptr;
    lv_obj_t *legend = nullptr;
    lv_obj_t *padLabels[games::GravityTerrain::kMaxPads] = {};
    lv_obj_t *altitude = nullptr;
    lv_obj_t *vertical = nullptr;
    lv_obj_t *horizontal = nullptr;
    lv_obj_t *fuel = nullptr;
    // lv_line keeps a pointer to the caller's points, so these outlive
    // each frame rather than being rebuilt into temporaries.
    lv_point_t terrainPoints[games::GravityTerrain::kPoints] = {};
    lv_point_t craftPoints[8] = {};
    lv_point_t flamePoints[3] = {};
  };
  games::GravityGame gravity_;
  GravityWidgets gravityWidgets_;
  games::GravityGame::Phase shownGravityPhase_ =
      games::GravityGame::Phase::Ready;
  uint32_t lastGravityDrawMs_ = 0;
  bool gravityThrustSounding_ = false;

  // Circuit (ADR 0030). The picture is the presenter's; the only LVGL
  // object is the invisible brake that covers the screen.
  CircuitPresenter *circuitPresenter_ = nullptr;
  // Video (ADR 0031). Titles as listed, so a row's index names its film.
  VideoPresenter *videoPresenter_ = nullptr;
  haptics::HapticFeedback *haptics_ = nullptr;
  std::vector<std::string> videoTitles_;
  lv_obj_t *videoSurface_ = nullptr;
  lv_obj_t *videoPill_ = nullptr;
  bool videoSeeking_ = false;     // The pill is held: the knob jumps.
  uint32_t videoSeekTarget_ = 0;  // Seconds into the film.
  std::string videoTitle_;
  lv_obj_t *circuitBrake_ = nullptr;
  games::CircuitGame circuit_;
  games::CircuitRecords circuitRecords_;
  int circuitTrack_ = 0;
  uint32_t circuitFrame_ = 0;
  uint32_t lastCircuitDrawMs_ = 0;
  uint32_t circuitBonusAtMs_ = 0;
  bool circuitBonusSeen_ = false;
  bool circuitNewRecord_ = false;
  games::CircuitGame::Phase shownCircuitPhase_ = games::CircuitGame::Phase::Select;
  games::circuit_sound::Held circuitHeld_{};

  // Tone generator (ADR 0024). Chips are created once per render in
  // kToneChipOrder and shown or hidden per waveform, never recreated on a
  // knob turn -- a chip being held while the knob turns must survive.
  struct ToneChipContext {
    ScreenManager *self = nullptr;
    signal::ToneParam param = signal::ToneParam::Frequency;
  };
  signal::ToneSession *toneSession_ = nullptr;
  signal::SampleSource *scopeSource_ = nullptr;
  std::array<lv_obj_t *, signal::kToneParamCount> toneChips_{};
  std::array<ToneChipContext, signal::kToneParamCount> toneChipContexts_{};
  lv_obj_t *toneValueLabel_ = nullptr;
  lv_obj_t *tonePlayButton_ = nullptr;
  // Scope or, swiped, spectrum. Its view is kept across renders, so a chip
  // tap that re-renders finds it as it was; its box takes the swipe, so
  // the app-wide back swipe does not (swipeStartsOnControl()).
  SignalBand toneBand_;
  uint32_t lastToneScopeMs_ = 0;
  bool shownToneRunning_ = false;
  lv_coord_t toneSwipeStartX_ = 0;
  lv_obj_t *toneScaleLabel_ = nullptr;
  ui_widgets::PageDots toneDots_;
  static constexpr uint32_t kToneScopeFrameMs = 33;

  // Now Playing's full-screen cover (ADR 0033): the cover alone, then
  // with time and title. Pixels kept per album, so a re-render does not
  // decode again.
  enum class CoverView : uint8_t { Closed, Cover, Info };
  CoverView coverView_ = CoverView::Closed;
  std::string coverViewAlbum_;
  std::vector<uint16_t> coverViewPixels_;
  std::vector<uint16_t> coverViewBackdrop_;
  lv_img_dsc_t coverViewDsc_{};
  lv_img_dsc_t coverViewBackdropDsc_{};
  lv_obj_t *coverViewTimeLabel_ = nullptr;
  int32_t coverViewShownSecond_ = -1;
  lv_point_t coverViewPressPoint_{};

  // The full-screen visualization (ADR 0034). The models run whichever
  // meter is shown, so switching shows a settled value.
  bool visualizationOpen_ = false;
  visualizer::VisualizationSettings vizSettings_;
  signal::LevelHold vizHold_;
  // The meters' level, set per track (ADR 0034); trackGeneration() says
  // when a new one starts.
  visualizer::AutoLevel vizAutoLevel_;
  uint32_t vizTrackGeneration_ = 0;
  visualizer::vu::NeedleBallistics vizNeedle_;
  visualizer::vu::PeakLamp vizPeakLamp_;
  visualizer::bars::BarMeter vizBars_[2];
  uint32_t lastVizTickMs_ = 0;
  float vizShownNeedle_ = -1.0f;
  int vizShownLamp_ = -1;
  int vizShownLit_[2] = {-1, -1};
  int vizShownHold_[2] = {-2, -2};
  lv_obj_t *vizNeedleLayer_ = nullptr;
  lv_obj_t *vizLampImg_ = nullptr;
  lv_obj_t *vizLevelClip_[2] = {nullptr, nullptr};
  lv_obj_t *vizHoldClip_[2] = {nullptr, nullptr};
  lv_obj_t *vizAwakeButton_ = nullptr;
  lv_point_t vizPressPoint_{};

  // Dictaphone (ADR 0032). The recorder and a recording never show at
  // once, so they share one band, kept across renders like the tone
  // generator's.
  dictaphone::Recorder *recorder_ = nullptr;
  dictaphone::RecordingPlayer *recordingPlayer_ = nullptr;
  // As listed, so a row's index names its file.
  std::vector<dictaphone::Recording> recordings_;
  // The file the player has open, empty when none -- on Recording, or on
  // the recorder while it plays back the last recording.
  std::string openRecordingPath_;
  int nextRecordingNumber_ = 1;
  // The recording made last on the recorder, to play back there; cleared
  // on leaving it.
  std::string lastRecordingPath_;
  int lastRecordingNumber_ = 0;
  SignalBand dictaphoneBand_;
  ui_widgets::PageDots dictaphoneDots_;
  lv_obj_t *dictaphoneScaleLabel_ = nullptr;
  lv_obj_t *dictaphoneTimeLabel_ = nullptr;
  lv_obj_t *dictaphoneNameLabel_ = nullptr;
  lv_obj_t *dictaphoneRunDot_ = nullptr;
  lv_obj_t *dictaphonePrimary_ = nullptr;
  lv_obj_t *dictaphoneSecondary_ = nullptr;
  lv_obj_t *deleteDialog_ = nullptr;
  // ScreenManagerPodcasts.cpp.
  podcast_device::PodcastSessionRunner *podcastRunner_ = nullptr;
  podcast::PodcastLibrary *podcastLibrary_ = nullptr;
  podcast::ContinueSetting *podcastContinue_ = nullptr;
  input::KnobSteadying *knobSteadying_ = nullptr;
  drivers::ToneOutput *selfCareOutput_ = nullptr;
  drivers::SelfCareClips *selfCareClips_ = nullptr;
  selfcare::SelfCareSettings *selfCareSettings_ = nullptr;
  selfcare::Catalogue selfCareCatalogue_;
  // The Sounds row (or player level, 1 noise / 2 soundscape) the knob
  // moves until tapped again or kSelfCareEditMs pass; -1: none.
  int selfCareEditRow_ = -1;
  uint32_t selfCareEditMs_ = 0;
  // What the player shows: the meditation's index (-1: sounds only).
  int selfCareMeditation_ = -1;
  selfcare::Session::Phase selfCareShownPhase_ = selfcare::Session::Phase::Idle;
  uint32_t selfCareShownMs_ = 0;
  lv_obj_t *selfCareTime_ = nullptr;
  lv_obj_t *selfCareStatus_ = nullptr;
  lv_obj_t *selfCareBar_ = nullptr;
  lv_obj_t *selfCareLevels_[2] = {nullptr, nullptr};
  // Where the playing episode was started: its podcast's list or New.
  podcast::ContinueScope podcastScope_ = podcast::ContinueScope::Feed;
  // The episode each row of New or a podcast's list stands for.
  std::vector<podcast::EpisodeLocation> podcastRows_;
  // A long press toggles played; the click LVGL sends after it must not
  // also play the episode.
  bool podcastRowHeld_ = false;
  lv_obj_t *podcastAsk_ = nullptr;
  std::function<void(bool)> podcastAskDone_;
  lv_obj_t *podcastStatus_ = nullptr;
  lv_obj_t *podcastDetail_ = nullptr;
  lv_obj_t *podcastPercent_ = nullptr;
  lv_obj_t *podcastBar_ = nullptr;  // the whole round: feeds, then episodes
  lv_obj_t *podcastCount_ = nullptr;  // "Episode 2 of 11 in all", under it
  lv_obj_t *podcastItemBar_ = nullptr;  // this feed or episode, under its share
  uint32_t podcastShownMs_ = 0;
  uint64_t podcastLastBytes_ = 0;
  uint32_t podcastLastBytesMs_ = 0;
  uint32_t podcastKbPerSecond_ = 0;
  lv_coord_t dictaphoneSwipeStartX_ = 0;
  uint32_t lastDictaphoneFrameMs_ = 0;
  uint32_t shownDictaphoneSecond_ = UINT32_MAX;
  bool shownRecording_ = false;
  bool shownRecordingPaused_ = false;
  bool shownRecordingPlaying_ = false;
  uint32_t lastTableTennisDrawMs_ = 0;
  lv_obj_t *volumeArcHost_ = nullptr;
  lv_obj_t *volumeHudPill_ = nullptr;
  lv_obj_t *volumeHudLabel_ = nullptr;
  ui_widgets::EdgeArc volumeArc_;
  lv_obj_t *progressArcHost_ = nullptr;
  ui_widgets::EdgeArc progressArc_;
  // Null for tracks that can't shuttle -- then elapsedLabel_ is a plain label.
  lv_obj_t *timePill_ = nullptr;
  // Options panel state survives render() (its toggles re-render the
  // screen); closed when the screen changes.
  bool optionsPanelOpen_ = false;
  bool animateOptionsPanel_ = false;
  lv_obj_t *shuttleArcHost_ = nullptr;
  ui_widgets::EdgeArc shuttleArc_;
  lv_obj_t *shuttleMarker_ = nullptr;
  // What the pill text and arc currently show, to redraw only on change.
  bool shownShuttleHeld_ = false;
  int8_t shownShuttleStep_ = 0;
  // Decoder duration is fetched under the audio task's mutex, so it's
  // only re-queried when the displayed second changes, not every loop().
  int32_t lastShownSecond_ = -1;
  uint32_t durationSeconds_ = 0;
  bool volumeHudVisible_ = false;
  uint32_t volumeHudHideAtMs_ = 0;
  int highlightedIndex_ = 0;
  // Where lists were left, for Back (render(), renderList()).
  navigation::ListPlaceMemory listPlaces_;
  navigation::ListPlaceMemory::Key enteringKey_{};
  navigation::ListPlaceMemory::Key shownListKey_{};
  navigation::ListPlace restorePlace_;
  bool placeToRestore_ = false;
  bool listShown_ = false;
  // Last rendered screen: a screen message is dismissed when this changes.
  navigation::ScreenKind renderedKind_ = navigation::ScreenKind::Home;

  // Kind IDs stashed on each clickable object via lv_obj_set_user_data so
  // the static click callbacks know what was tapped without capturing
  // C++ closures (LVGL v8 callbacks are plain C function pointers).
  struct ItemContext {
    ScreenManager *self;
    int index;
    // The row's id as the list was built with it (items[i].second).
    int itemId = 0;
    library::TrackId trackId;
    library::AlbumId albumId;
    bool isFolder;
    bool isShuffle = false;
    bool isContinue = false;
    bool isBrowseAxis = false;
    std::string path;
  };
  // unique_ptr so addresses stay stable across vector growth -- LVGL
  // objects hold raw pointers to these as event user_data.
  std::vector<std::unique_ptr<ItemContext>> itemContexts_;
};

}  // namespace drehklang::ui
