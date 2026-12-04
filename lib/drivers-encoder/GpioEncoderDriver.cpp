#include "GpioEncoderDriver.h"

namespace drehklang::drivers {

GpioEncoderDriver *GpioEncoderDriver::instance_ = nullptr;

void GpioEncoderDriver::begin() {
  pinMode(pinA_, INPUT_PULLUP);
  pinMode(pinB_, INPUT_PULLUP);
  instance_ = this;
  attachInterrupt(digitalPinToInterrupt(pinA_), &GpioEncoderDriver::isr,
                   CHANGE);
  attachInterrupt(digitalPinToInterrupt(pinB_), &GpioEncoderDriver::isr,
                   CHANGE);
}

uint8_t IRAM_ATTR GpioEncoderDriver::readState() const {
  return static_cast<uint8_t>((digitalRead(pinA_) << 1) | digitalRead(pinB_));
}

void IRAM_ATTR GpioEncoderDriver::handleInterrupt() {
  const uint8_t s = readState();
  position_ = static_cast<int16_t>(position_ + decoder_.edge(s, micros()));
#ifdef DREHKLANG_ENCODER_DEBUG
  if (rawCount_ < kRawLogSize) {
    rawLog_[rawCount_] = RawEdge{micros(), s, position_};
    rawCount_ = rawCount_ + 1;
  }
#endif
}

#ifdef DREHKLANG_ENCODER_DEBUG
size_t GpioEncoderDriver::drainRawLog(RawEdge *out, size_t max) {
  noInterrupts();
  const size_t n = rawCount_ < max ? rawCount_ : max;
  for (size_t i = 0; i < n; ++i) out[i] = rawLog_[i];
  rawCount_ = 0;
  interrupts();
  return n;
}
#endif

void IRAM_ATTR GpioEncoderDriver::isr() {
  if (instance_) instance_->handleInterrupt();
}

}  // namespace drehklang::drivers
