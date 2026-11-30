// ScreenManager's podcast session screens (podcasts design,
// docs/superpowers/specs/2026-11-30-podcasts-design.md): the question asked
// before a session stops the music, and the progress view while it runs.
// The session itself is PodcastSessionRunner's; it ends in a restart.

#include <lvgl.h>

#include <cstdio>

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
constexpr lv_coord_t kPodStatusY = 96;
constexpr lv_coord_t kPodDetailY = 136;
constexpr lv_coord_t kPodPercentY = 214;
constexpr lv_coord_t kPodStopY = 262;
constexpr uint32_t kPodRefreshMs = 500;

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
// Load, Load the one primary action.
void ScreenManager::askPodcastSync(std::function<void(bool)> done) {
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

  lv_obj_t *question = centredLabel(podcastAsk_, &drehklang_text_font_20, theme::ink(), kPodQuestionY);
  lv_label_set_text(question, "Load new podcast episodes?");
  lv_obj_t *note = centredLabel(podcastAsk_, &drehklang_text_font_16, theme::structure(), kPodQuestionY + 56);
  lv_label_set_text(note, "Music stops meanwhile.");

  const lv_coord_t left = (drivers::kLcdHorRes - 2 * kPodButtonWidth - kPodButtonGap) / 2;
  lv_obj_t *no = podButton(podcastAsk_, "Not now", left, kPodButtonY, onPodcastAskAnswered, this);
  theme::styleSecondaryButton(no);
  lv_obj_set_user_data(no, nullptr);
  lv_obj_t *yes = podButton(podcastAsk_, "Load", left + kPodButtonWidth + kPodButtonGap, kPodButtonY,
                            onPodcastAskAnswered, this);
  theme::stylePrimaryButton(yes);
  lv_obj_set_user_data(yes, yes);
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
  lv_label_set_text(podcastStatus_, phaseText(p.phase));
  const std::string detail = p.episode.empty() ? p.podcast : p.podcast + "\n" + p.episode;
  setClampedText(podcastDetail_, detail.c_str(), 3);
  if (p.phase != Phase::Downloading || p.episode.empty()) {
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
