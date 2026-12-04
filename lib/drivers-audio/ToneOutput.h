#pragma once

#include <driver/i2s_std.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>

#include "BlipPlayer.h"
#include "ChipVoices.h"
#include "DacArbiter.h"
#include "GeneratorControl.h"
#include "Oscillator.h"
#include "SampleSource.h"
#include "Session.h"
#include "ToneGenerator.h"

namespace drehklang::drivers {

// A game's blips (ADR 0022) and the tone generator (ADR 0024). Neither
// plays over music: the first sound claims the DAC from the player
// (ADR 0026), which parks its track, and this class opens its own I2S
// channel until the player claims the DAC back.
//
// Its own FreeRTOS task on core 0 does the writing, rather than loop():
// a channel write blocks until the DMA buffers take the frames, and
// blocking loop() is what makes LVGL stutter and trips the loop watchdog
// (AGENTS.md).
class ToneOutput : public games::BlipPlayer,
                   public signal::GeneratorOutput,
                   public signal::SampleSource,
                   public playback::DacOwner {
 public:
  explicit ToneOutput(playback::DacArbiter &dac) : dac_(dac) {}

  // Starts the task. Call once.
  void begin();

  // games::BlipPlayer -- main loop only (they may claim the DAC).
  void blip(uint16_t frequencyHz, uint16_t durationMs) override;
  void noise(uint16_t clockHz, uint16_t durationMs, int16_t level) override;
  void chipEngine(uint16_t hz, int16_t level) override;
  void chipNoise(uint16_t clockHz, int16_t level) override;
  void chipEffect(const playback::ChipEffect &effect) override;
  // Drops anything pending and stops a sounding blip or chip voice, for
  // leaving a game.
  void silence() override {
    tone_.silence();
    chip_.silence();
  }

  // signal::GeneratorOutput -- main loop only. The task picks each
  // change up at its next chunk.
  void apply(const signal::OscillatorParams &params) override {
    control_.publish(params);
  }
  void start() override;
  void stop() override { control_.setRunning(false); }

  // signal::SampleSource -- what this task last wrote to the DAC, for the
  // tone generator's scope. Main loop only.
  size_t readRecent(int16_t *dst, size_t maxSamples) override;

  // Self care (docs/superpowers/specs/2026-12-04-self-care-design.md):
  // the session renders on this task at selfcare::kSampleRate. Main loop
  // only; each call claims the DAC (music must be paused first).
  void startSelfCareSounds(const selfcare::SoundsChoice &choice);
  void startSelfCareMeditation(std::unique_ptr<selfcare::MeditationPlayer> player,
                               std::optional<selfcare::SoundsChoice> after);
  void setSelfCareLevels(float noise, float scape);
  void stopSelfCare();
  // Ends it at once, no fade: before a new meditation's clips replace the
  // old ones (the task must be done reading them), or when something else
  // takes the output.
  void endSelfCareNow();
  // From the headphones' Play/Pause: the sound fades within a chunk and
  // holds where it is, timer included; Bluetooth gets silence meanwhile.
  void pauseSelfCare(bool paused);
  bool selfCarePaused() const { return selfCarePaused_.load(); }
  // Something of Self care is audible, or fading.
  bool selfCareSounding() const { return selfCareActive_.load(); }
  selfcare::Session::Phase selfCarePhase();
  float selfCareRemainingSeconds();
#ifdef DREHKLANG_SELFCARE_DEBUG
  uint32_t selfCareAvgUs() const { return scChunks_ ? scTotalUs_ / scChunks_ : 0; }
  uint32_t selfCareWorstUs() const { return scWorstUs_; }
  void resetSelfCareStats() { scTotalUs_ = scChunks_ = scWorstUs_ = 0; }
  uint32_t selfCareWritten() const { return scWritten_; }
  uint32_t selfCareRefused() const { return scRefused_; }
  int16_t selfCarePeak() const { return scPeak_; }
#endif

  // playback::DacOwner -- the player wants the DAC back.
  void releaseDac() override;

 private:
  static constexpr uint32_t kBlipSampleRate = 22050;
  static constexpr size_t kChunkFrames = 128;
  // How often the task looks for something to play. A blip is a response
  // to something the player did, so this is latency, not idling: measured
  // trigger-to-write was under 2.5ms with this (2026-09-18).
  static constexpr uint32_t kPollMs = 2;

  void claimDac(uint32_t rate);
  bool openChannel(uint32_t rate);
  void closeChannel();
  bool writeChunk(uint32_t rate);
  int16_t nextBlipSample(uint32_t rate);
  bool feedBluetoothSilence();
  bool writeSelfCareChunk();
  [[noreturn]] void taskLoop();
  static void taskTrampoline(void *self);

  playback::DacArbiter &dac_;
  // Guards channel_ and channelRate_ between the main loop (claim,
  // release) and the task (writes).
  SemaphoreHandle_t mutex_ = nullptr;
  i2s_chan_handle_t channel_ = nullptr;
  uint32_t channelRate_ = 0;

  playback::ToneGenerator tone_;
  // Circuit's voices (ADR 0030), summed with tone_ at the blip rate.
  playback::ChipVoices chip_;
  // The generator's side of the handover and its voice. The oscillator is
  // touched only by the task.
  signal::GeneratorControl control_;
  signal::Oscillator oscillator_;
  // Self care: the session (in PSRAM, made on first use) and the lock
  // between its main-loop commands and this task's render.
  std::unique_ptr<selfcare::Session> session_;
  SemaphoreHandle_t selfCareMutex_ = nullptr;
  std::atomic<bool> selfCareActive_{false};
  std::atomic<bool> selfCarePaused_{false};
  // The chunk after a pause or a resume ramps, so neither clicks.
  float selfCareGain_ = 1;
#ifdef DREHKLANG_SELFCARE_DEBUG
  volatile uint32_t scTotalUs_ = 0, scChunks_ = 0, scWorstUs_ = 0, scWritten_ = 0, scRefused_ = 0;
  volatile int16_t scPeak_ = 0;
#endif
  int16_t mono_[kChunkFrames] = {};
  int16_t chunk_[kChunkFrames * 2] = {};
#ifdef DREHKLANG_GENERATOR_DEBUG
  void logGenerator(uint32_t rate);
  uint32_t debugSamples_ = 0;
  uint32_t debugCrossings_ = 0;
  int16_t debugPeak_ = 0;
  int16_t debugLast_ = 0;
#endif
};

}  // namespace drehklang::drivers
