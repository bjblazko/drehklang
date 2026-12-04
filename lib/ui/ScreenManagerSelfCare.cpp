// Self care's screens (docs/superpowers/specs/2026-12-04-self-care-design.md):
// the root (meditations, sounds, voice, language), the meditations from
// the card, the sounds' choices with Start, and a small player of its own.
// The sound itself is made on the tone output's task (selfcare::Session).

#include <lvgl.h>

#include <algorithm>
#include <cstdio>

#include "ScreenHelpers.h"
#include "ScreenManager.h"
#include "SelfCareChoices.h"
#include "SelfCareClips.h"
#include "St77916Driver.h"
#include "TextFont.h"
#include "Theme.h"
#include "ToneOutput.h"

namespace drehklang::ui {

using navigation::Screen;
using navigation::ScreenKind;
using selfcare::Session;

namespace {

constexpr const char *kCataloguePath = "/SelfCare/meditations.txt";
// A Sounds row or a player level being set lets go of the knob after this.
constexpr uint32_t kSelfCareEditMs = 5000;
constexpr uint32_t kSelfCareRefreshMs = 500;
constexpr ui_widgets::MessageAnchor kScAnchor{drivers::kLcdHorRes / 2, drivers::kLcdVerRes / 2};

// The root's rows.
enum RootRow { kRootPlaying = -1, kRootMeditations = 0, kRootSounds = 1, kRootVoice = 2, kRootLanguage = 3 };
// The Sounds rows; Start first, as the one thing to do here.
// No timer of its own: the main menu's sleep timer fades it and puts the
// device to sleep (user, 2026-12-04); the row opens that one.
enum SoundsRow { kStart = 0, kNoise, kNoiseLevel, kScape, kScapeLevel, kSleep, kFirst };

// The player's layout (y = top edge in the 360 px frame).
constexpr lv_coord_t kScStatusY = 88;
constexpr lv_coord_t kScTimeY = 118;
constexpr lv_coord_t kScBarY = 172;
constexpr lv_coord_t kScLevelY = 160;
constexpr lv_coord_t kScLevelGap = 52;
constexpr lv_coord_t kScStopY = 280;
constexpr lv_coord_t kScWidth = 240;
constexpr lv_coord_t kScRowHeight = 44;

lv_obj_t *scLabel(lv_obj_t *parent, const lv_font_t *font, lv_color_t color, lv_coord_t y) {
  lv_obj_t *label = lv_label_create(parent);
  lv_obj_set_width(label, kScWidth);
  lv_obj_set_style_text_font(label, font, 0);
  lv_obj_set_style_text_color(label, color, 0);
  lv_obj_set_style_text_align(label, LV_TEXT_ALIGN_CENTER, 0);
  lv_obj_align(label, LV_ALIGN_TOP_MID, 0, y);
  return label;
}

lv_obj_t *scButton(lv_obj_t *parent, lv_coord_t width, lv_coord_t y, lv_event_cb_t cb, void *user, intptr_t id) {
  lv_obj_t *btn = lv_btn_create(parent);
  lv_obj_set_size(btn, width, kScRowHeight);
  lv_obj_align(btn, LV_ALIGN_TOP_MID, 0, y);
  lv_obj_set_style_radius(btn, kScRowHeight / 2, 0);
  lv_obj_t *label = lv_label_create(btn);
  lv_obj_set_style_text_font(label, &drehklang_text_font_16, 0);
  lv_obj_center(label);
  lv_obj_set_user_data(btn, reinterpret_cast<void *>(id));
  lv_obj_add_event_cb(btn, cb, LV_EVENT_CLICKED, user);
  return btn;
}

// A value being set by the knob reads in brackets, not only in a colour.
// (« », Latin-1: the text fonts have no single guillemets.)
std::string editing(const std::string &value, bool on) { return on ? "\xC2\xAB " + value + " \xC2\xBB" : value; }

}  // namespace

bool ScreenManager::isSelfCareList(ScreenKind kind) {
  return kind == ScreenKind::SelfCare || kind == ScreenKind::SelfCareMeditations || kind == ScreenKind::SelfCareSounds;
}

bool ScreenManager::selfCareSounding() const { return selfCareOutput_ && selfCareOutput_->selfCareSounding(); }

// Read on every visit: the card may have changed (the import script).
bool ScreenManager::loadSelfCareCatalogue() {
  selfCareCatalogue_ = selfcare::Catalogue{};
  auto file = fileOpener_.open(kCataloguePath);
  if (!file) return false;
  std::string text(file->size(), '\0');
  const size_t got = file->read(reinterpret_cast<uint8_t *>(text.data()), text.size());
  text.resize(got);
  return selfcare::parseCatalogue(text, selfCareCatalogue_);
}

// --- Lists ---

void ScreenManager::selfCareListItems(const Screen &screen, std::vector<std::pair<std::string, int>> &items) {
  if (!selfCareSettings_) return;
  const int lang = selfCareSettings_->language();
  switch (screen.kind) {
    case ScreenKind::SelfCare:
      loadSelfCareCatalogue();
      // While it plays, the way back to its player comes first.
      if (selfCareSounding()) items.emplace_back(LV_SYMBOL_PLAY "  Playing", kRootPlaying);
      items.emplace_back("Meditations", kRootMeditations);
      items.emplace_back("Sounds", kRootSounds);
      items.emplace_back("Voice", kRootVoice);
      items.emplace_back("Language", kRootLanguage);
      break;
    case ScreenKind::SelfCareMeditations:
      for (size_t i = 0; i < selfCareCatalogue_.meditations.size(); ++i) {
        items.emplace_back(selfCareCatalogue_.meditations[i].title[lang], static_cast<int>(i));
      }
      break;
    case ScreenKind::SelfCareSounds:
      items.emplace_back(LV_SYMBOL_PLAY "  Start", kStart);
      items.emplace_back("Noise", kNoise);
      items.emplace_back("Noise level", kNoiseLevel);
      items.emplace_back("Soundscape", kScape);
      items.emplace_back("Soundscape level", kScapeLevel);
      items.emplace_back("Sleep timer", kSleep);
      items.emplace_back("First", kFirst);
      break;
    default:
      break;
  }
}

std::string ScreenManager::selfCareRowValue(const Screen &screen, int itemId) const {
  if (!selfCareSettings_) return "";
  const auto &s = *selfCareSettings_;
  if (screen.kind == ScreenKind::SelfCare) {
    switch (itemId) {
      case kRootPlaying:
        return selfCareOutput_ ? selfcare::remainingLabel(selfCareOutput_->selfCareRemainingSeconds()) : "";
      case kRootVoice:
        // kanso's two narrators, in its order.
        return s.voice() == 1 ? "Orion" : "Lyra";
      case kRootLanguage:
        return s.language() == 1 ? "English" : "Deutsch";
      default:
        return "";
    }
  }
  if (screen.kind == ScreenKind::SelfCareMeditations) {
    if (itemId < 0 || itemId >= static_cast<int>(selfCareCatalogue_.meditations.size())) return "";
    const auto &m = selfCareCatalogue_.meditations[itemId];
    return std::string(selfcare::groupLabel(m.group)) + " \xC2\xB7 " + std::to_string(m.minutes) + " min";
  }
  const auto &c = s.sounds();
  const bool on = selfCareEditRow_ == itemId;
  switch (itemId) {
    case kNoise: return editing(selfcare::noiseLabel(c.noise), on);
    case kNoiseLevel: return editing(selfcare::levelLabel(c.noiseLevel), on);
    case kScape: return editing(selfcare::soundscapeLabel(c.scape), on);
    case kScapeLevel: return editing(selfcare::levelLabel(c.scapeLevel), on);
    case kSleep:
      return sleepTimer_.isActive() ? std::to_string(sleepTimer_.remainingMinutesCeil(millis())) + " min" : "Off";
    case kFirst: {
      const int m = s.firstMeditation();
      const int lang = s.language();
      const bool known = m >= 0 && m < static_cast<int>(selfCareCatalogue_.meditations.size());
      return editing(known ? selfCareCatalogue_.meditations[m].title[lang] : "Off", on);
    }
    default:
      return "";
  }
}

std::string ScreenManager::selfCareCaption(const Screen &screen) const {
  switch (screen.kind) {
    case ScreenKind::SelfCareMeditations: return "Meditations";
    case ScreenKind::SelfCareSounds: return "Sounds";
    case ScreenKind::SelfCarePlayer: {
      const int lang = selfCareSettings_ ? selfCareSettings_->language() : 0;
      const bool meditation = selfCareMeditation_ >= 0 &&
                              selfCareMeditation_ < static_cast<int>(selfCareCatalogue_.meditations.size()) &&
                              selfCareShownPhase_ == Session::Phase::Meditation;
      return meditation ? selfCareCatalogue_.meditations[selfCareMeditation_].title[lang] : "Sounds";
    }
    default: return "Self care";
  }
}

void ScreenManager::onSelfCareRow(const Screen &screen, int itemId) {
  if (!selfCareSettings_) return;
  auto &s = *selfCareSettings_;
  if (screen.kind == ScreenKind::SelfCare) {
    switch (itemId) {
      case kRootPlaying:
        tabs_.activeStack().push(Screen{ScreenKind::SelfCarePlayer, {}});
        break;
      case kRootMeditations:
        tabs_.activeStack().push(Screen{ScreenKind::SelfCareMeditations, {}});
        break;
      case kRootSounds:
        tabs_.activeStack().push(Screen{ScreenKind::SelfCareSounds, {}});
        break;
      case kRootVoice:
        s.setVoice(s.voice() == 0 ? 1 : 0);
        break;
      case kRootLanguage:
        s.setLanguage(s.language() == 0 ? 1 : 0);
        break;
    }
    render();
    return;
  }
  if (screen.kind == ScreenKind::SelfCareMeditations) {
    startSelfCareMeditation(itemId, false);
    return;
  }
  // Sounds: Start, or a row whose value the knob then sets.
  if (itemId == kStart) {
    selfCareEditRow_ = -1;
    if (s.firstMeditation() >= 0 && s.firstMeditation() < static_cast<int>(selfCareCatalogue_.meditations.size())) {
      startSelfCareMeditation(s.firstMeditation(), true);
    } else {
      startSelfCareSounds();
    }
    return;
  }
  if (itemId == kSleep) {
    selfCareEditRow_ = -1;
    tabs_.activeStack().push(Screen{ScreenKind::SleepTimer, {}});
    render();
    return;
  }
  selfCareEditRow_ = selfCareEditRow_ == itemId ? -1 : itemId;
  selfCareEditMs_ = millis();
  render();
}

// The knob on the Sounds list: sets the row being edited.
bool ScreenManager::selfCareListKnob(int16_t delta) {
  if (selfCareEditRow_ < 0 || !selfCareSettings_) return false;
  if (tabs_.activeStack().current().kind != ScreenKind::SelfCareSounds) {
    selfCareEditRow_ = -1;
    return false;
  }
  if (millis() - selfCareEditMs_ > kSelfCareEditMs) {
    selfCareEditRow_ = -1;
    render();
    return false;
  }
  selfCareEditMs_ = millis();
  auto &s = *selfCareSettings_;
  selfcare::SoundsChoice c = s.sounds();
  switch (selfCareEditRow_) {
    case kNoise:
      c.noise = static_cast<selfcare::NoiseKind>(std::clamp(static_cast<int>(c.noise) + delta, 0, 3));
      break;
    case kNoiseLevel: c.noiseLevel = selfcare::stepLevel(c.noiseLevel, delta); break;
    case kScape:
      c.scape = static_cast<selfcare::SoundscapeKind>(std::clamp(static_cast<int>(c.scape) + delta, 0, 4));
      break;
    case kScapeLevel: c.scapeLevel = selfcare::stepLevel(c.scapeLevel, delta); break;
    case kFirst: {
      const int count = static_cast<int>(selfCareCatalogue_.meditations.size());
      s.setFirstMeditation(std::clamp(s.firstMeditation() + delta, -1, count - 1));
      render();
      return true;
    }
    default: return false;
  }
  s.setSounds(c);
  render();
  return true;
}

// --- Starting ---

bool ScreenManager::selfCareCanStart() {
  if (!selfCareOutput_ || !selfCareClips_ || !selfCareSettings_) return false;
  // The card is the computer's while it is a drive.
  if (usbDrive_.active()) {
    refuse("USB drive is on", kScAnchor);
    return false;
  }
  // Music pauses (its place kept), as for the tone generator (AGENTS.md).
  if (playback_.state() == playback::PlaybackState::Playing) playback_.togglePlayPause(millis());
  return true;
}

void ScreenManager::startSelfCareMeditation(int index, bool withSounds) {
  if (index < 0 || index >= static_cast<int>(selfCareCatalogue_.meditations.size())) return;
  if (!selfCareCanStart()) return;
  const auto &s = *selfCareSettings_;
  const auto &m = selfCareCatalogue_.meditations[index];
  const auto &voices = selfCareCatalogue_.voices;
  const std::string voice = s.voice() < static_cast<int>(voices.size()) ? voices[s.voice()].id : "lyra";
  // A meditation still playing reads the clips prepare() replaces: it ends
  // first, under the output's lock.
  selfCareOutput_->endSelfCareNow();
  if (!selfCareClips_->prepare(m, voice, s.language())) {
    refuse("This meditation is not\non the card", kScAnchor);
    return;
  }
  auto player = std::make_unique<selfcare::MeditationPlayer>(m, selfCareClips_->seconds(), *selfCareClips_);
  std::optional<selfcare::SoundsChoice> after;
  if (withSounds) {
    after = s.sounds();
    after->timerMinutes = 0;  // endless: the sleep timer ends it
  }
  selfCareOutput_->startSelfCareMeditation(std::move(player), after);
  selfCareMeditation_ = index;
  selfCareShownPhase_ = Session::Phase::Meditation;
  tabs_.activeStack().push(Screen{ScreenKind::SelfCarePlayer, {}});
  render();
}

void ScreenManager::startSelfCareSounds() {
  if (!selfCareCanStart()) return;
  selfcare::SoundsChoice choice = selfCareSettings_->sounds();
  choice.timerMinutes = 0;  // endless: the sleep timer ends it
  selfCareOutput_->startSelfCareSounds(choice);
  selfCareMeditation_ = -1;
  selfCareShownPhase_ = Session::Phase::Sounds;
  tabs_.activeStack().push(Screen{ScreenKind::SelfCarePlayer, {}});
  render();
}

// --- The player ---

void ScreenManager::renderSelfCarePlayer() {
  selfCareLevels_[0] = selfCareLevels_[1] = nullptr;
  selfCareBar_ = nullptr;
  if (!selfCareOutput_) return;
  const Session::Phase phase = selfCareOutput_->selfCarePhase();
  selfCareShownPhase_ = phase;
  selfCareStatus_ = scLabel(screen_, &drehklang_text_font_16, theme::structure(), kScStatusY);
  selfCareTime_ = scLabel(screen_, &drehklang_text_font_28, theme::ink(), kScTimeY);
  if (phase == Session::Phase::Meditation) {
    selfCareBar_ = lv_bar_create(screen_);
    lv_obj_set_size(selfCareBar_, kScWidth - 40, 6);
    lv_obj_align(selfCareBar_, LV_ALIGN_TOP_MID, 0, kScBarY);
    lv_bar_set_range(selfCareBar_, 0, 1000);
    // Time passing: Braun yellow, as the song's ring (Theme.h, ADR 0008).
    lv_obj_set_style_bg_color(selfCareBar_, theme::surfaceAlt(), LV_PART_MAIN);
    lv_obj_set_style_bg_color(selfCareBar_, theme::time(), LV_PART_INDICATOR);
  } else {
    // Each layer's level: tap, then turn.
    for (int layer = 0; layer < 2; ++layer) {
      selfCareLevels_[layer] = scButton(screen_, kScWidth, kScLevelY + layer * kScLevelGap,
                                        &ScreenManager::onSelfCareLevelClicked, this, layer + 1);
      theme::styleSecondaryButton(selfCareLevels_[layer]);
    }
  }
  lv_obj_t *stop = scButton(screen_, 108, kScStopY, &ScreenManager::onSelfCareStopClicked, this, 0);
  lv_label_set_text(lv_obj_get_child(stop, 0), "Stop");
  theme::styleSecondaryButton(stop);
  // The volume, as on Now Playing: the ring at the bezel and its number
  // over the time while the knob turns (created last, so on top).
  createVolumeHud(kScTimeY - 6);
  updateSelfCarePlayer();
}

void ScreenManager::updateSelfCarePlayer() {
  if (!selfCareOutput_ || !selfCareTime_) return;
  const Session::Phase phase = selfCareOutput_->selfCarePhase();
  const float left = selfCareOutput_->selfCareRemainingSeconds();
  // The sounds are endless; what ends them is the sleep timer, if set.
  const bool sleeping = phase != Session::Phase::Meditation && sleepTimer_.isActive();
  const float shown = sleeping ? sleepTimer_.remainingMs(millis()) / 1000.0f : left;
  lv_label_set_text(selfCareTime_, selfcare::remainingLabel(shown).c_str());
  const char *status = selfCareOutput_->selfCarePaused()    ? "Paused"
                       : phase == Session::Phase::Meditation ? "Meditation"
                       : phase == Session::Phase::Ending   ? "Stopping"
                       : sleeping                          ? "Sounds, until the sleep timer"
                                                           : "Sounds";
  lv_label_set_text(selfCareStatus_, status);
  if (selfCareBar_ && selfCareMeditation_ >= 0 &&
      selfCareMeditation_ < static_cast<int>(selfCareCatalogue_.meditations.size())) {
    // Elapsed share, from what is left of the meditation's planned length.
    const float total = std::max(left, selfCareCatalogue_.meditations[selfCareMeditation_].minutes * 60.0f);
    lv_bar_set_value(selfCareBar_, static_cast<int32_t>(1000 * (1 - left / std::max(1.0f, total))), LV_ANIM_OFF);
  }
  if (selfCareSettings_) {
    const auto &c = selfCareSettings_->sounds();
    const std::string noise = std::string("Noise  ") + selfcare::levelLabel(c.noiseLevel);
    const std::string scape = std::string(selfcare::soundscapeLabel(c.scape)) + "  " + selfcare::levelLabel(c.scapeLevel);
    const std::string text[2] = {noise, scape};
    for (int layer = 0; layer < 2; ++layer) {
      if (!selfCareLevels_[layer]) continue;
      lv_label_set_text(lv_obj_get_child(selfCareLevels_[layer], 0),
                        editing(text[layer], selfCareEditRow_ == layer + 1).c_str());
    }
  }
}

void ScreenManager::tickSelfCare(uint32_t nowMs, bool visible) {
  // Signed: a tap handled later in this same loop pass is newer than nowMs.
  if (selfCareEditRow_ >= 0 && static_cast<int32_t>(nowMs - selfCareEditMs_) > static_cast<int32_t>(kSelfCareEditMs)) {
    selfCareEditRow_ = -1;
    if (visible) render();
  }
  if (!visible || tabs_.activeStack().current().kind != ScreenKind::SelfCarePlayer || !selfCareOutput_) return;
  if (nowMs - selfCareShownMs_ < kSelfCareRefreshMs) return;
  selfCareShownMs_ = nowMs;
  const Session::Phase phase = selfCareOutput_->selfCarePhase();
  if (phase == Session::Phase::Idle) {
    // Over: back to where it was started.
    tabs_.activeStack().pop();
    render();
    return;
  }
  // The meditation gave way to the sounds: a different screen.
  if (phase != selfCareShownPhase_ && phase != Session::Phase::Ending) {
    render();
    return;
  }
  updateSelfCarePlayer();
}

void ScreenManager::onSelfCareKnob(int16_t delta) {
  if (selfCareEditRow_ == 1 || selfCareEditRow_ == 2) {
    if (millis() - selfCareEditMs_ <= kSelfCareEditMs && selfCareSettings_ && selfCareOutput_) {
      selfCareEditMs_ = millis();
      selfcare::SoundsChoice c = selfCareSettings_->sounds();
      if (selfCareEditRow_ == 1) {
        c.noiseLevel = selfcare::stepLevel(c.noiseLevel, delta);
      } else {
        c.scapeLevel = selfcare::stepLevel(c.scapeLevel, delta);
      }
      // Remembered for next time (spec: "the mix is remembered").
      selfCareSettings_->setSounds(c);
      selfCareOutput_->setSelfCareLevels(c.noiseLevel, c.scapeLevel);
      updateSelfCarePlayer();
      return;
    }
    selfCareEditRow_ = -1;
    updateSelfCarePlayer();
  }
  playback_.adjustVolume(delta, millis());
}

void ScreenManager::onSelfCareLevelClicked(lv_event_t *e) {
  auto *self = static_cast<ScreenManager *>(lv_event_get_user_data(e));
  const int layer =
      static_cast<int>(reinterpret_cast<intptr_t>(lv_obj_get_user_data(lv_event_get_current_target(e))));
  self->selfCareEditRow_ = self->selfCareEditRow_ == layer ? -1 : layer;
  self->selfCareEditMs_ = millis();
  self->updateSelfCarePlayer();
}

void ScreenManager::onSelfCareStopClicked(lv_event_t *e) {
  auto *self = static_cast<ScreenManager *>(lv_event_get_user_data(e));
  if (!self->selfCareOutput_) return;
  self->selfCareOutput_->stopSelfCare();
  self->selfCareEditRow_ = -1;
  lv_obj_t *button = lv_event_get_target(e);
  lv_obj_add_state(button, LV_STATE_DISABLED);
  lv_label_set_text(lv_obj_get_child(button, 0), "Stopping");
}

}  // namespace drehklang::ui
