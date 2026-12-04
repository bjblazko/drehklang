#pragma once

#include "EncoderDriver.h"
#include "KeyValueStore.h"

namespace drehklang::input {

// Settings > Steady knob: KnobDecoder's steady mode, kept in NVS. Off
// until switched on -- a knob that does not flicker needs nothing.
class KnobSteadying {
 public:
  static constexpr const char *kKey = "knobsteady";

  KnobSteadying(playback::KeyValueStore &store, EncoderDriver &encoder) : store_(store), encoder_(encoder) {}

  void begin() {
    uint8_t stored = 0;
    if (store_.getU8(kKey, stored)) enabled_ = stored != 0;
    encoder_.setSteady(enabled_);
  }

  bool enabled() const { return enabled_; }
  void setEnabled(bool enabled) {
    enabled_ = enabled;
    store_.setU8(kKey, enabled ? 1 : 0);
    encoder_.setSteady(enabled);
  }

 private:
  playback::KeyValueStore &store_;
  EncoderDriver &encoder_;
  bool enabled_ = false;
};

}  // namespace drehklang::input
