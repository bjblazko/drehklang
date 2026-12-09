// ScreenManager's podcast session screens (podcasts design,
// docs/superpowers/specs/2026-11-30-podcasts-design.md): the question asked
// before a session stops the music, and the progress view while it runs.
// The session itself is PodcastSessionRunner's; it ends in a restart.

#include <lvgl.h>

#include <algorithm>
#include <cstdio>
#include <ctime>

#include "PodcastRules.h"
#include "PodcastSessionRunner.h"
#include "ScreenHelpers.h"
#include "ScreenManager.h"
#include "St77916Driver.h"
#include "TextFont.h"
#include "Theme.h"

namespace drehklang::ui {

using navigation::Screen;
using navigation::ScreenKind;
using Phase = podcast::SyncProgress::Phase;

namespace {

constexpr lv_coord_t kPodQuestionY = 104;
constexpr lv_coord_t kPodTextWidth = 260;
constexpr lv_coord_t kPodButtonY = 200;
constexpr lv_coord_t kPodButtonWidth = 108;
constexpr lv_coord_t kPodButtonHeight = 44;
constexpr lv_coord_t kPodButtonGap = 12;
constexpr lv_coord_t kPodStatusY = 88;
constexpr lv_coord_t kPodDetailY = 120;
constexpr lv_coord_t kPodBarWidth = 200;
constexpr lv_coord_t kPodPercentY = 160;
// Two bars: this feed or episode, right under its share; then the whole
// round, apart, over its own caption -- so "1 of 11" and "60 %" are not
// read as the same thing (user, 2026-12-04).
constexpr lv_coord_t kPodItemBarY = 190;
constexpr lv_coord_t kPodBarY = 214;
constexpr lv_coord_t kPodCountY = 226;
constexpr lv_coord_t kPodStopY = 266;
constexpr uint32_t kPodRefreshMs = 500;
// The podcast root's two action rows, before one row per podcast.
constexpr int kPodNewRow = 0;
constexpr int kPodUpdateRow = 1;
constexpr int kPodFirstShowRow = 2;
// A podcast's list shows this many episodes at a time (a feed can list
// over a thousand); its last row leads to the next, older ones.
constexpr size_t kPodPageSize = 100;
constexpr int kPodOlderRow = -10;
constexpr ui_widgets::MessageAnchor kPodMessageAnchor{drivers::kLcdHorRes / 2, drivers::kLcdVerRes / 2};

// The clock, when a session has set it since power-up; 0 otherwise.
int64_t podNowUnix() {
  const time_t now = time(nullptr);
  return now > 1700000000 ? static_cast<int64_t>(now) : 0;
}



lv_obj_t *podButton(lv_obj_t *parent, const char *text, lv_coord_t x, lv_coord_t y, lv_event_cb_t cb,
                    void *userData) {
  lv_obj_t *btn = lv_btn_create(parent);
  lv_obj_set_size(btn, kPodButtonWidth, kPodButtonHeight);
  lv_obj_set_pos(btn, x, y);
  lv_obj_set_style_radius(btn, kPodButtonHeight / 2, 0);
  lv_obj_t *label = lv_label_create(btn);
  lv_obj_set_style_text_font(label, &drehklang_text_font_16, 0);
  lv_label_set_text(label, text);
  lv_obj_center(label);
  lv_obj_add_event_cb(btn, cb, LV_EVENT_CLICKED, userData);
  return btn;
}

lv_obj_t *centredLabel(lv_obj_t *parent, const lv_font_t *font, lv_color_t color, lv_coord_t y) {
  lv_obj_t *label = lv_label_create(parent);
  lv_obj_set_width(label, kPodTextWidth);
  lv_obj_set_style_text_font(label, font, 0);
  lv_obj_set_style_text_color(label, color, 0);
  lv_obj_set_style_text_align(label, LV_TEXT_ALIGN_CENTER, 0);
  lv_obj_align(label, LV_ALIGN_TOP_MID, 0, y);
  return label;
}

const char *phaseText(Phase phase) {
  switch (phase) {
    case Phase::Connecting: return "Connecting to WLAN";
    case Phase::Feeds: return "Checking feeds";
    case Phase::Downloading: return "Loading episodes";
    case Phase::CleaningUp: return "Tidying up";
    case Phase::Done: return "Done, restarting";
    case Phase::NoNetwork: return "WLAN not reachable, restarting";
    case Phase::Cancelled: return "Stopped, restarting";
  }
  return "";
}

}  // namespace

// Stopping the music is the user's call: asked in words, Not now beside
// the action, which is the one primary button.
void ScreenManager::askQuestion(const char *questionText, const char *noteText, const char *yesText,
                                std::function<void(bool)> done, bool longNote) {
  if (podcastAsk_) return;
  podcastAskDone_ = std::move(done);
  podcastAsk_ = lv_obj_create(lv_layer_top());
  lv_obj_remove_style_all(podcastAsk_);
  lv_obj_set_size(podcastAsk_, drivers::kLcdHorRes, drivers::kLcdVerRes);
  lv_obj_set_style_bg_color(podcastAsk_, theme::surface(), 0);
  lv_obj_set_style_bg_opa(podcastAsk_, LV_OPA_COVER, 0);
  lv_obj_clear_flag(podcastAsk_, LV_OBJ_FLAG_SCROLLABLE);
  // Takes every tap, so nothing underneath reacts while it shows.
  lv_obj_add_flag(podcastAsk_, LV_OBJ_FLAG_CLICKABLE);

  // A longer note (several lines) moves everything up and the buttons down.
  const lv_coord_t questionY = longNote ? 70 : kPodQuestionY;
  const lv_coord_t noteY = longNote ? 106 : kPodQuestionY + 56;
  const lv_coord_t buttonY = longNote ? 238 : kPodButtonY;
  lv_obj_t *question = centredLabel(podcastAsk_, &drehklang_text_font_20, theme::ink(), questionY);
  lv_label_set_text(question, questionText);
  lv_obj_t *note = centredLabel(podcastAsk_, &drehklang_text_font_16, theme::structure(), noteY);
  lv_label_set_text(note, noteText);

  const lv_coord_t left = (drivers::kLcdHorRes - 2 * kPodButtonWidth - kPodButtonGap) / 2;
  lv_obj_t *no = podButton(podcastAsk_, "Not now", left, buttonY, onPodcastAskAnswered, this);
  theme::styleSecondaryButton(no);
  lv_obj_set_user_data(no, nullptr);
  lv_obj_t *yes = podButton(podcastAsk_, yesText, left + kPodButtonWidth + kPodButtonGap, buttonY,
                            onPodcastAskAnswered, this);
  theme::stylePrimaryButton(yes);
  lv_obj_set_user_data(yes, yes);
}

// Updates run only when asked (SessionPolicy.h). The first time, a word on
// why: the device is the update's while it runs.
void ScreenManager::requestPodcastUpdate() {
  if (!podcastRunner_) return;
  constexpr const char *kIntroKey = "podintro";
  uint8_t seen = 0;
  if (settings_.getU8(kIntroKey, seen) && seen) {
    podcastRunner_->requestNow();
    return;
  }
  askQuestion("Update podcasts",
              "WLAN and music do not fit in memory together: music stops while it loads, and "
              "Drehklang restarts when it is done. So it loads only when you start it.",
              "Update",
              [this](bool now) {
                settings_.setU8("podintro", 1);
                if (now && podcastRunner_) podcastRunner_->requestNow();
              },
              /*longNote=*/true);
}

void ScreenManager::onPodcastAskAnswered(lv_event_t *e) {
  auto *self = static_cast<ScreenManager *>(lv_event_get_user_data(e));
  if (!self || !self->podcastAsk_) return;
  lv_obj_t *button = lv_event_get_target(e);
  const bool yes = lv_obj_get_user_data(button) != nullptr;
  // From inside its own button's click: deleted after the event is done.
  lv_obj_del_async(self->podcastAsk_);
  self->podcastAsk_ = nullptr;
  auto done = std::move(self->podcastAskDone_);
  self->podcastAskDone_ = nullptr;
  if (done) done(yes);
}

void ScreenManager::openPodcastSync() {
  if (tabs_.activeStack().current().kind != ScreenKind::PodcastSync) {
    tabs_.activeStack().push(Screen{ScreenKind::PodcastSync, {}});
  }
  podcastShownMs_ = 0;
  podcastLastBytes_ = 0;
  podcastLastBytesMs_ = 0;
  podcastKbPerSecond_ = 0;
  render();
}

void ScreenManager::renderPodcastSync() {
  podcastStatus_ = centredLabel(screen_, &drehklang_text_font_20, theme::ink(), kPodStatusY);
  podcastDetail_ = centredLabel(screen_, &drehklang_text_font_16, theme::structure(), kPodDetailY);
  podcastPercent_ = centredLabel(screen_, &drehklang_text_font_20, theme::ink(), kPodPercentY);
  podcastCount_ = centredLabel(screen_, &drehklang_text_font_14, theme::structure(), kPodCountY);
  // Time passing: Braun yellow, as the song's ring (Theme.h, ADR 0008).
  auto bar = [this](lv_coord_t y) {
    lv_obj_t *b = lv_bar_create(screen_);
    lv_obj_set_size(b, kPodBarWidth, 6);
    lv_obj_align(b, LV_ALIGN_TOP_MID, 0, y);
    lv_bar_set_range(b, 0, 1000);
    lv_obj_set_style_bg_color(b, theme::surfaceAlt(), LV_PART_MAIN);
    lv_obj_set_style_bg_color(b, theme::time(), LV_PART_INDICATOR);
    lv_obj_add_flag(b, LV_OBJ_FLAG_HIDDEN);
    return b;
  };
  podcastItemBar_ = bar(kPodItemBarY);
  podcastBar_ = bar(kPodBarY);
  lv_obj_t *stop = podButton(screen_, "Stop", (drivers::kLcdHorRes - kPodButtonWidth) / 2, kPodStopY,
                             onPodcastStopClicked, this);
  theme::styleSecondaryButton(stop);
  applyPodcastProgress(lv_tick_get());
}

void ScreenManager::onPodcastStopClicked(lv_event_t *e) {
  auto *self = static_cast<ScreenManager *>(lv_event_get_user_data(e));
  if (!self || !self->podcastRunner_) return;
  self->podcastRunner_->cancel();
  lv_obj_t *button = lv_event_get_target(e);
  lv_obj_add_state(button, LV_STATE_DISABLED);
  lv_label_set_text(lv_obj_get_child(button, 0), "Stopping");
}

void ScreenManager::tickPodcastSync(uint32_t nowMs, bool visible) {
  if (!visible || tabs_.activeStack().current().kind != ScreenKind::PodcastSync) return;
  if (nowMs - podcastShownMs_ < kPodRefreshMs) return;
  podcastShownMs_ = nowMs;
  applyPodcastProgress(nowMs);
}

void ScreenManager::applyPodcastProgress(uint32_t nowMs) {
  if (!podcastRunner_ || !podcastStatus_) return;
  const podcast::SyncProgress p = podcastRunner_->progress();
  // "Checking feeds, 3 of 12" -- and the bar over the whole step.
  uint16_t index = 0, count = 0;
  if (p.phase == Phase::Feeds) {
    index = p.feedIndex;
    count = p.feedCount;
  } else if (p.phase == Phase::Downloading) {
    index = p.jobIndex;
    count = p.jobCount;
  }
  lv_label_set_text(podcastStatus_, phaseText(p.phase));
  if (count > 0 && index > 0) {
    // Under the bar, so it reads as the round's, not the podcast's above.
    char counted[48];
    std::snprintf(counted, sizeof(counted), "%s %u of %u in all", p.phase == Phase::Feeds ? "Feed" : "Episode",
                  static_cast<unsigned>(index), static_cast<unsigned>(count));
    lv_label_set_text(podcastCount_, counted);
    const float within = p.total > 0 ? std::min(1.0f, static_cast<float>(p.bytes) / p.total) : 0.0f;
    lv_bar_set_value(podcastBar_, static_cast<int32_t>(1000 * (index - 1 + within) / count), LV_ANIM_OFF);
    lv_obj_clear_flag(podcastBar_, LV_OBJ_FLAG_HIDDEN);
    // This one's own share, only when its size is known.
    if (p.total > 0) {
      lv_bar_set_value(podcastItemBar_, static_cast<int32_t>(1000 * within), LV_ANIM_OFF);
      lv_obj_clear_flag(podcastItemBar_, LV_OBJ_FLAG_HIDDEN);
    } else {
      lv_obj_add_flag(podcastItemBar_, LV_OBJ_FLAG_HIDDEN);
    }
  } else {
    lv_label_set_text(podcastCount_, "");
    lv_obj_add_flag(podcastBar_, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(podcastItemBar_, LV_OBJ_FLAG_HIDDEN);
  }
  const std::string detail = p.episode.empty() ? p.podcast : p.podcast + "\n" + p.episode;
  setClampedText(podcastDetail_, detail.c_str(), 2);
  const bool loadingFeed = p.phase == Phase::Feeds && p.bytes > 0;
  if (!loadingFeed && (p.phase != Phase::Downloading || p.episode.empty())) {
    lv_label_set_text(podcastPercent_, "");
    return;
  }
  // The rate over the last refresh, as measured here: the session has no
  // clock of its own.
  if (podcastLastBytesMs_ != 0 && p.bytes >= podcastLastBytes_ && nowMs > podcastLastBytesMs_) {
    podcastKbPerSecond_ =
        static_cast<uint32_t>((p.bytes - podcastLastBytes_) * 1000 / 1024 / (nowMs - podcastLastBytesMs_));
  }
  podcastLastBytes_ = p.bytes;
  podcastLastBytesMs_ = nowMs;
  char line[48];
  if (p.total > 0) {
    std::snprintf(line, sizeof(line), "%u %%  \xC2\xB7  %u KB/s",
                  static_cast<unsigned>(std::min<uint64_t>(100, p.bytes * 100 / p.total)),
                  static_cast<unsigned>(podcastKbPerSecond_));
  } else {
    std::snprintf(line, sizeof(line), "%.1f MB  \xC2\xB7  %u KB/s", p.bytes / 1048576.0,
                  static_cast<unsigned>(podcastKbPerSecond_));
  }
  lv_label_set_text(podcastPercent_, line);
}

// --- The podcast lists ---

bool ScreenManager::isPodcastList(ScreenKind kind) {
  return kind == ScreenKind::Podcasts || kind == ScreenKind::PodcastsNew || kind == ScreenKind::PodcastShow;
}

void ScreenManager::podcastListItems(const Screen &screen, std::vector<std::pair<std::string, int>> &items) {
  podcastRows_.clear();
  if (!podcastLibrary_) return;
  const auto &states = podcastLibrary_->states();
  if (screen.kind == ScreenKind::Podcasts) {
    items.emplace_back("New", kPodNewRow);
    items.emplace_back("Update now", kPodUpdateRow);
    for (size_t i = 0; i < states.size(); ++i) {
      items.emplace_back(states[i].title.empty() ? states[i].feedUrl : states[i].title,
                         kPodFirstShowRow + static_cast<int>(i));
    }
  } else if (screen.kind == ScreenKind::PodcastsNew) {
    for (const auto &ref : podcast::newEpisodes(states)) {
      const size_t p = static_cast<size_t>(ref.podcast - states.data());
      const size_t e = static_cast<size_t>(ref.episode - ref.podcast->episodes.data());
      items.emplace_back(ref.episode->title, static_cast<int>(podcastRows_.size()));
      podcastRows_.push_back(podcast::EpisodeLocation{p, e});
    }
  } else if (screen.params.row < states.size()) {
    const auto &episodes = states[screen.params.row].episodes;
    const size_t first = screen.params.genreId;
    for (size_t e = first; e < episodes.size() && e < first + kPodPageSize; ++e) {
      items.emplace_back(episodes[e].title, static_cast<int>(podcastRows_.size()));
      podcastRows_.push_back(podcast::EpisodeLocation{screen.params.row, e});
    }
    if (episodes.size() > first + kPodPageSize) items.emplace_back("Older episodes", kPodOlderRow);
  }
}

// A row's value: a count on the root; under an episode's title its date
// and state in words (and in New, whose podcast it is).
std::string ScreenManager::podcastRowValue(const Screen &screen, int itemId) const {
  if (!podcastLibrary_) return "";
  const auto &states = podcastLibrary_->states();
  if (screen.kind == ScreenKind::Podcasts) {
    if (itemId == kPodNewRow) {
      const size_t count = podcast::newEpisodes(states).size();
      return count ? std::to_string(count) : "";
    }
    if (itemId < kPodFirstShowRow) return "";
    size_t count = 0;
    for (const auto &e : states[itemId - kPodFirstShowRow].episodes) {
      if (e.state == podcast::EpisodeState::Downloaded) ++count;
    }
    return count ? std::to_string(count) : "";
  }
  if (itemId < 0 || static_cast<size_t>(itemId) >= podcastRows_.size()) return "";
  const podcast::EpisodeLocation at = podcastRows_[itemId];
  const podcast::Episode &e = states[at.podcast].episodes[at.episode];
  const std::string line = podcast::episodeLine(e);
  if (screen.kind == ScreenKind::PodcastsNew) return states[at.podcast].title + " \xC2\xB7 " + line;
  return line;
}

std::string ScreenManager::podcastCaption(const Screen &screen) const {
  if (!podcastLibrary_) return "Podcasts";
  const auto &states = podcastLibrary_->states();
  return screen.params.row < states.size() ? states[screen.params.row].title : "Podcasts";
}

void ScreenManager::onPodcastRow(const Screen &screen, int itemId) {
  if (!podcastLibrary_) return;
  if (screen.kind == ScreenKind::Podcasts) {
    if (itemId == kPodNewRow) {
      tabs_.activeStack().push(Screen{ScreenKind::PodcastsNew, {}});
      render();
    } else if (itemId == kPodUpdateRow) {
      requestPodcastUpdate();
    } else {
      navigation::ScreenParams params;
      params.row = static_cast<uint16_t>(itemId - kPodFirstShowRow);
      tabs_.activeStack().push(Screen{ScreenKind::PodcastShow, params});
      render();
    }
    return;
  }
  // The click that follows a long press is not a tap on the row.
  if (podcastRowHeld_) {
    podcastRowHeld_ = false;
    // A checkable row flips its own checked state on release; put the
    // selection back the way the knob left it.
    applyHighlight();
    return;
  }
  if (itemId == kPodOlderRow) {
    navigation::ScreenParams params = screen.params;
    params.genreId += kPodPageSize;
    tabs_.activeStack().push(Screen{ScreenKind::PodcastShow, params});
    render();
    return;
  }
  if (itemId < 0 || static_cast<size_t>(itemId) >= podcastRows_.size()) return;
  const podcast::EpisodeLocation at = podcastRows_[itemId];
  podcast::Episode &e = podcastLibrary_->episode(at);
  if (e.state == podcast::EpisodeState::Downloaded || e.state == podcast::EpisodeState::Played) {
    podcastScope_ =
        screen.kind == ScreenKind::PodcastsNew ? podcast::ContinueScope::New : podcast::ContinueScope::Feed;
    playEpisode(at);
    return;
  }
  // Not on the card: it is queued at once, and asked for now. A tap used
  // to toggle the queue -- tapping a queued episode to play it took it off
  // again, and the next update skipped it (user, 2026-12-05). Taking it
  // off is a long press now.
  if (e.state == podcast::EpisodeState::Listed) {
    podcast::toggleRequested(e);
    podcastLibrary_->save(at.podcast);
  }
  render();
  askQuestion("Load it now?", "Music stops while it loads.", "Now",
              [this](bool now) {
                if (!now) {
                  messages_.show("Loads with the next update", kPodMessageAnchor, millis());
                  return;
                }
                requestPodcastUpdate();
              });
}

// Plays from where the episode was left; a played one from its start.
void ScreenManager::playEpisode(const podcast::EpisodeLocation &at) {
  startEpisode(at);
  goToNowPlaying();
}

void ScreenManager::startEpisode(const podcast::EpisodeLocation &at) {
  const podcast::Episode &e = podcastLibrary_->episode(at);
  const uint32_t now = lv_tick_get();
  const bool fromStart = e.state == podcast::EpisodeState::Played;
  playback_.cue({e.filePath}, 0, false, playback::PlayScope::File, fromStart ? 0 : e.filePosition,
                fromStart ? 0 : e.elapsedSeconds, now);
  playback_.togglePlayPause(now);
}

// Stays on whatever screen is showing: the episode ended unattended.
bool ScreenManager::continuePodcast(const std::string &finishedPath) {
  if (!podcastLibrary_ || !podcastContinue_ || !podcastContinue_->enabled()) return false;
  podcast::EpisodeLocation at, next;
  if (!podcastLibrary_->find(finishedPath, at)) return false;
  if (!podcast::nextEpisode(podcastLibrary_->states(), at, podcastScope_, podcastContinue_->order(), next)) {
    return false;
  }
  startEpisode(next);
  return true;
}

void ScreenManager::onPodcastRowHeld(lv_event_t *e) {
  auto *ctx = static_cast<ItemContext *>(lv_event_get_user_data(e));
  ScreenManager *self = ctx->self;
  if (!self->podcastLibrary_ || ctx->itemId < 0 ||
      static_cast<size_t>(ctx->itemId) >= self->podcastRows_.size()) {
    return;
  }
  const podcast::EpisodeLocation at = self->podcastRows_[ctx->itemId];
  podcast::Episode &episode = self->podcastLibrary_->episode(at);
  const char *done = nullptr;
  if (episode.state == podcast::EpisodeState::Downloaded) {
    podcast::markPlayed(episode, podNowUnix());
    done = "Marked as played";
  } else if (episode.state == podcast::EpisodeState::Played) {
    podcast::markUnplayed(episode);
    done = "Marked as new";
  } else {
    // Not on the card: the long press queues it or takes it off.
    podcast::toggleRequested(episode);
    done = episode.state == podcast::EpisodeState::Requested ? "Queued" : "Not queued";
  }
  // Set before the release arrives: LVGL clicks a row after its long press.
  self->podcastRowHeld_ = true;
  self->podcastLibrary_->save(at.podcast);
  if (self->haptics_) self->haptics_->feel(haptics::Feel::Hit, millis());
  self->messages_.show(done, kPodMessageAnchor, millis());
  // The row's value changes in place: rebuilding the list now would
  // delete the very row the finger is still on.
  lv_obj_t *row = lv_event_get_target(e);
  if (lv_obj_get_child_cnt(row) > 1) {
    const std::string value = self->podcastRowValue(self->tabs_.activeStack().current(), ctx->itemId);
    lv_label_set_text(lv_obj_get_child(row, 1), value.c_str());
    // The value label's colour follows the row's selection state.
    self->applyHighlight();
  }
}

bool ScreenManager::exclusiveScreenOpen() const {
  switch (tabs_.activeStack().current().kind) {
    case ScreenKind::TableTennis:
    case ScreenKind::Gravity:
    case ScreenKind::Circuit:
    case ScreenKind::VideoPlayer:
    case ScreenKind::Dictaphone:
    case ScreenKind::Recording:
    case ScreenKind::ToneGenerator:
    case ScreenKind::TouchCalibration:
    case ScreenKind::UsbDrive:
    case ScreenKind::PodcastSync:
      return true;
    default:
      return podcastAsk_ != nullptr;
  }
}

}  // namespace drehklang::ui
