#include "ToneOutput.h"

#include <Arduino.h>
#include <esp_random.h>
#include <freertos/task.h>

#include <algorithm>
#include <iterator>

#include "AudioGain.h"
#include "AudioHooks.h"
#include "AudioOutputStage.h"
#include "AudioTap.h"
#include "Esp32AudioI2SDriver.h"

namespace drehklang::drivers {

namespace {
constexpr uint32_t kTaskStackBytes = 4096;
constexpr UBaseType_t kTaskPriority = 2;
constexpr BaseType_t kAudioCore = 0;
constexpr TickType_t kWriteTimeout = pdMS_TO_TICKS(50);

// RAII take/give of mutex_.
struct Lock {
  explicit Lock(SemaphoreHandle_t m) : m_(m) { xSemaphoreTake(m_, portMAX_DELAY); }
  ~Lock() { xSemaphoreGive(m_); }
  SemaphoreHandle_t m_;
};
}  // namespace

void ToneOutput::begin() {
  mutex_ = xSemaphoreCreateMutex();
  selfCareMutex_ = xSemaphoreCreateMutex();
  xTaskCreatePinnedToCore(&ToneOutput::taskTrampoline, "tones", kTaskStackBytes,
                          this, kTaskPriority, nullptr, kAudioCore);
}

void ToneOutput::blip(uint16_t frequencyHz, uint16_t durationMs) {
  claimDac(kBlipSampleRate);
  tone_.trigger(frequencyHz, durationMs);
}

void ToneOutput::noise(uint16_t clockHz, uint16_t durationMs, int16_t level) {
  claimDac(kBlipSampleRate);
  tone_.triggerNoise(clockHz, durationMs, level);
}

// A held voice set to 0 needs no DAC; anything audible claims it, the
// same as a blip does.
void ToneOutput::chipEngine(uint16_t hz, int16_t level) {
  if (level > 0) claimDac(kBlipSampleRate);
  chip_.setEngine(hz, level);
}

void ToneOutput::chipNoise(uint16_t clockHz, int16_t level) {
  if (level > 0) claimDac(kBlipSampleRate);
  chip_.setNoise(clockHz, level);
}

void ToneOutput::chipEffect(const playback::ChipEffect &effect) {
  claimDac(kBlipSampleRate);
  chip_.play(effect);
}

void ToneOutput::start() {
  claimDac(signal::kGeneratorSampleRate);
  control_.setRunning(true);
}

size_t ToneOutput::readRecent(int16_t *dst, size_t maxSamples) {
  return audioOutputStage()
      .readRecentSamples(dst, maxSamples, signal::kGeneratorSampleRate)
      .count;
}

void ToneOutput::claimDac(uint32_t rate) {
  // A blip or the tone generator at its own rate: Self care cannot sound
  // beside it (its writes would be refused for ever), so it ends.
  if (rate != selfcare::kSampleRate && selfCareActive_) endSelfCareNow();
  dac_.claim(*this);
  Lock lock(mutex_);
  if (channel_ != nullptr && channelRate_ == rate) return;
  closeChannel();
  openChannel(rate);
}

void ToneOutput::releaseDac() {
  {
    // The player took the DAC (music started): Self care ends at once --
    // to Idle, not a fade nobody renders (the player would show Stopping).
    Lock lock(selfCareMutex_);
    session_.reset();
    selfCareActive_ = false;
  }
  Lock lock(mutex_);
  closeChannel();
}

// --- Self care ---

void ToneOutput::startSelfCareSounds(const selfcare::SoundsChoice &choice) {
  claimDac(selfcare::kSampleRate);
  // Made outside the lock: it allocates and levels its rooms (~tens of ms).
  auto fresh = std::make_unique<selfcare::Session>(static_cast<uint32_t>(esp_random()));
  fresh->startSounds(choice);
  Lock lock(selfCareMutex_);
  session_ = std::move(fresh);
  selfCarePaused_ = false;
  selfCareGain_ = 1;
  selfCareActive_ = true;
}

void ToneOutput::startSelfCareMeditation(std::unique_ptr<selfcare::MeditationPlayer> player,
                                         std::optional<selfcare::SoundsChoice> after) {
  claimDac(selfcare::kSampleRate);
  auto fresh = std::make_unique<selfcare::Session>(static_cast<uint32_t>(esp_random()));
  fresh->startMeditation(std::move(player), after);
  Lock lock(selfCareMutex_);
  session_ = std::move(fresh);
  selfCarePaused_ = false;
  selfCareGain_ = 1;
  selfCareActive_ = true;
}

void ToneOutput::endSelfCareNow() {
  Lock lock(selfCareMutex_);
  session_.reset();
  selfCareActive_ = false;
  selfCarePaused_ = false;
}

void ToneOutput::pauseSelfCare(bool paused) {
  if (!selfCareActive_) return;
  selfCarePaused_ = paused;
}

void ToneOutput::setSelfCareLevels(float noise, float scape) {
  Lock lock(selfCareMutex_);
  if (session_) session_->setLevels(noise, scape);
}

void ToneOutput::stopSelfCare() {
  // Paused, it is silent already, and a fade would never be rendered.
  if (selfCarePaused_) {
    endSelfCareNow();
    return;
  }
  Lock lock(selfCareMutex_);
  if (session_) session_->stop();
}

selfcare::Session::Phase ToneOutput::selfCarePhase() {
  Lock lock(selfCareMutex_);
  return session_ ? session_->phase() : selfcare::Session::Phase::Idle;
}

float ToneOutput::selfCareRemainingSeconds() {
  Lock lock(selfCareMutex_);
  return session_ ? session_->remainingSeconds() : 0;
}

// One chunk of the session; ends Self care when the session is over.
bool ToneOutput::writeSelfCareChunk() {
  {
    Lock lock(selfCareMutex_);
    // Ended between the loop's look and this lock: nothing to render, and
    // its clips may be on their way out.
    if (!selfCareActive_ || !session_) return false;
#ifdef DREHKLANG_SELFCARE_DEBUG
    const uint32_t t0 = micros();
#endif
    session_->render(chunk_, kChunkFrames);
#ifdef DREHKLANG_SELFCARE_DEBUG
    const uint32_t took = micros() - t0;
    scTotalUs_ = scTotalUs_ + took;
    scChunks_ = scChunks_ + 1;
    if (took > scWorstUs_) scWorstUs_ = took;
#endif
    if (session_->phase() == selfcare::Session::Phase::Idle) selfCareActive_ = false;
  }
  // A pause or a resume ramps over this chunk (4 ms): no click.
  const float target = selfCarePaused_ ? 0.0f : 1.0f;
  if (selfCareGain_ != target || target == 0) {
    for (size_t i = 0; i < kChunkFrames; ++i) {
      const float g = selfCareGain_ + (target - selfCareGain_) * static_cast<float>(i + 1) / kChunkFrames;
      chunk_[i * 2] = static_cast<int16_t>(chunk_[i * 2] * g);
      chunk_[i * 2 + 1] = static_cast<int16_t>(chunk_[i * 2 + 1] * g);
    }
    selfCareGain_ = target;
  }
  auto &stage = audioOutputStage();
  for (size_t i = 0; i < kChunkFrames * 2; ++i) {
    chunk_[i] = playback::AudioGain::applyVolume(chunk_[i], stage.volumeStep(), stage.outputGain());
  }
  for (size_t i = 0; i < kChunkFrames; ++i) stage.noteMonoSample(chunk_[i * 2]);
  constexpr uint32_t rate = selfcare::kSampleRate;
#ifdef DREHKLANG_SELFCARE_DEBUG
  int16_t peak = 0;
  for (size_t i = 0; i < kChunkFrames * 2; ++i) peak = std::max<int16_t>(peak, static_cast<int16_t>(std::abs(chunk_[i])));
  scPeak_ = peak;
#endif
  Lock lock(mutex_);
  if (channel_ == nullptr || channelRate_ != rate) {
#ifdef DREHKLANG_SELFCARE_DEBUG
    scRefused_ = scRefused_ + 1;
#endif
    return false;
  }
  size_t written = 0;
  if (i2s_channel_write(channel_, chunk_, sizeof(chunk_), &written, kWriteTimeout) != ESP_OK) return false;
#ifdef DREHKLANG_SELFCARE_DEBUG
  scWritten_ = scWritten_ + 1;
#endif
  // Bluetooth gets what the jack gets (ADR 0027).
  if (auto *tap = bluetoothTap()) tap->pushStereo16(chunk_, kChunkFrames * 2, rate);
  return true;
}

// 16-bit stereo, the PCM5100A's I2S pins from Esp32AudioI2SDriver.h. The
// DAC derives its clocks from BCLK, so it follows a rate change by itself.
bool ToneOutput::openChannel(uint32_t rate) {
  i2s_chan_config_t chan = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_0, I2S_ROLE_MASTER);
  chan.auto_clear = true;  // Silence, not the last buffer, when we stop writing.
  if (i2s_new_channel(&chan, &channel_, nullptr) != ESP_OK) {
    channel_ = nullptr;
    return false;
  }
  i2s_std_config_t std = {};
  std.clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(rate);
  std.slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT,
                                                      I2S_SLOT_MODE_STEREO);
  std.gpio_cfg.mclk = I2S_GPIO_UNUSED;
  std.gpio_cfg.bclk = static_cast<gpio_num_t>(kAudioBclkPin);
  std.gpio_cfg.ws = static_cast<gpio_num_t>(kAudioLrcPin);
  std.gpio_cfg.dout = static_cast<gpio_num_t>(kAudioDoutPin);
  std.gpio_cfg.din = I2S_GPIO_UNUSED;
  if (i2s_channel_init_std_mode(channel_, &std) != ESP_OK ||
      i2s_channel_enable(channel_) != ESP_OK) {
    i2s_del_channel(channel_);
    channel_ = nullptr;
    return false;
  }
  channelRate_ = rate;
  return true;
}

void ToneOutput::closeChannel() {
  if (channel_ == nullptr) return;
  i2s_channel_disable(channel_);
  i2s_del_channel(channel_);
  channel_ = nullptr;
  channelRate_ = 0;
}

void ToneOutput::taskTrampoline(void *self) {
  static_cast<ToneOutput *>(self)->taskLoop();
}

void ToneOutput::taskLoop() {
  for (;;) {
    // Paused and faded out: the loop below feeds Bluetooth silence.
    if (selfCareActive_ && !(selfCarePaused_ && selfCareGain_ == 0)) {
      if (!writeSelfCareChunk()) vTaskDelay(pdMS_TO_TICKS(kPollMs));
      continue;
    }
    // The generator keeps writing through its fade-out after stop(), so
    // the last thing the DAC hears is silence rather than a cut.
    const bool generating = control_.running() || !oscillator_.idle();
    if (!generating && !tone_.active() && !chip_.active()) {
      if (!feedBluetoothSilence()) vTaskDelay(pdMS_TO_TICKS(kPollMs));
      continue;
    }
    const uint32_t rate = generating ? signal::kGeneratorSampleRate : kBlipSampleRate;
    if (!writeChunk(rate)) vTaskDelay(pdMS_TO_TICKS(kPollMs));
  }
}

// One chunk of whichever voice is sounding. False when there is no channel
// at this rate to write to (the player owns the DAC, or the rate is about
// to change) -- the sound is then dropped, not queued.
bool ToneOutput::writeChunk(uint32_t rate) {
  auto &stage = audioOutputStage();
  if (rate == signal::kGeneratorSampleRate) {
    oscillator_.setParams(control_.snapshot());
    if (control_.running()) {
      oscillator_.start();
    } else {
      oscillator_.stop();
    }
    // Unscaled: the generator's level is stated in dBFS (ADR 0024).
    oscillator_.render(mono_, kChunkFrames, rate);
#ifdef DREHKLANG_GENERATOR_DEBUG
    logGenerator(rate);
#endif
  } else {
    for (size_t i = 0; i < kChunkFrames; ++i) {
      mono_[i] = playback::AudioGain::applyVolume(nextBlipSample(rate),
                                                  stage.volumeStep(), stage.outputGain());
    }
  }
  for (size_t i = 0; i < kChunkFrames; ++i) {
    chunk_[i * 2] = mono_[i];
    chunk_[i * 2 + 1] = mono_[i];
    stage.noteMonoSample(mono_[i]);
  }
  Lock lock(mutex_);
  if (channel_ == nullptr || channelRate_ != rate) return false;
  size_t written = 0;
  if (i2s_channel_write(channel_, chunk_, sizeof(chunk_), &written, kWriteTimeout) != ESP_OK) {
    return false;
  }
  // Bluetooth gets what the jack gets (ADR 0027).
  if (auto *tap = bluetoothTap()) tap->pushStereo16(chunk_, kChunkFrames * 2, rate);
  return true;
}

// The blips and the chip together, clipped rather than wrapped.
int16_t ToneOutput::nextBlipSample(uint32_t rate) {
  const int32_t sum = static_cast<int32_t>(tone_.nextSample(rate)) + chip_.nextSample(rate);
  if (sum > 32767) return 32767;
  if (sum < -32767) return -32767;
  return static_cast<int16_t>(sum);
}

// With headphones connected, silence between sounds keeps the stream to
// them running while this owns the DAC. The U4WDH only plays from a
// half-full buffer, so a lone 24 ms paddle blip would wait there until
// enough of them had piled up, and then come all at once (ADR 0027,
// found on the device 2026-10-05). The channel write paces this like any
// other chunk. False when there is nothing to keep fed.
bool ToneOutput::feedBluetoothSilence() {
  auto *tap = bluetoothTap();
  if (tap == nullptr || !tap->forwarding()) return false;
  std::fill(std::begin(chunk_), std::end(chunk_), 0);
  Lock lock(mutex_);
  if (channel_ == nullptr) return false;
  size_t written = 0;
  if (i2s_channel_write(channel_, chunk_, sizeof(chunk_), &written, kWriteTimeout) != ESP_OK) {
    return false;
  }
  tap->pushStereo16(chunk_, kChunkFrames * 2, channelRate_);
  return true;
}

#ifdef DREHKLANG_GENERATOR_DEBUG
// Once a second: the pitch and peak of what was actually written, measured
// from the samples rather than taken from the settings -- the check that
// the grid, the rate and the level all agree (ADR 0024).
void ToneOutput::logGenerator(uint32_t rate) {
  for (size_t i = 0; i < kChunkFrames; ++i) {
    const int16_t s = mono_[i];
    if (debugLast_ < 0 && s >= 0) ++debugCrossings_;
    debugLast_ = s;
    const int16_t magnitude = static_cast<int16_t>(s < 0 ? -s : s);
    if (magnitude > debugPeak_) debugPeak_ = magnitude;
  }
  debugSamples_ += kChunkFrames;
  if (debugSamples_ < rate) return;
  const float seconds = static_cast<float>(debugSamples_) / rate;
  const float dbfs = debugPeak_ > 0 ? 20.0f * log10f(debugPeak_ / 32767.0f) : -99.0f;
  // Never Serial.printf() from here: USBCDC::write() waits without a
  // timeout whenever the host is not draining the port (AGENTS.md), and
  // this is the audio task -- it tripped the task watchdog during a
  // SCREENSHOT transfer (2026-09-18). A line that does not fit is dropped.
  char line[80];
  const int length = snprintf(line, sizeof(line),
                              "[generator] %.1f Hz, peak %d (%.1f dBFS) at %lu Hz\n",
                              debugCrossings_ / seconds, debugPeak_, dbfs,
                              static_cast<unsigned long>(rate));
  if (length > 0 && Serial.availableForWrite() >= length) {
    Serial.write(reinterpret_cast<const uint8_t *>(line), length);
  }
  debugSamples_ = 0;
  debugCrossings_ = 0;
  debugPeak_ = 0;
}
#endif

}  // namespace drehklang::drivers
