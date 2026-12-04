#pragma once

#include <cstdint>

// Called from the encoder's interrupt: forced inline there, so it runs from
// IRAM with the ISR (a function in flash can be unreachable during an SD or
// NVS write).
#if defined(ARDUINO)
#define DREHKLANG_KNOB_INLINE inline __attribute__((always_inline))
#else
#define DREHKLANG_KNOB_INLINE inline
#endif

namespace drehklang::input {

// Turns this board's knob contacts into steps (GpioEncoderDriver's class
// comment has the 3-state model: 11 at rest, 01 or 10 while one contact
// is closed, never 00).
//
// A real click closes the leading contact (A clockwise, B counter-
// clockwise) and, the moment it opens again, the other contact touches
// briefly. Some knobs rest right on a contact's edge: wobbled there, one
// contact closes and opens on its own -- counted as a step each time, the
// selection flickers between two rows (captured 2026-12-04, test
// test_encoder_decoder). Steady mode counts a step only when that
// trailing touch follows within kTrailMicros, so a wobble counts nothing.
class KnobDecoder {
 public:
  // After a counted step, a newly closing contact is overshoot of the same
  // click, not the next one.
  static constexpr uint32_t kRefractoryMicros = 3000;
  // How soon after the leading contact opens the other must touch.
  static constexpr uint32_t kTrailMicros = 5000;

  void setSteady(bool steady) { steady_ = steady; }
  bool steady() const { return steady_; }

  // Which pin's interrupt fired. A trailing touch can be over before the
  // pins are read (the state reads rest again), so the pin is what tells
  // it from the leading contact bouncing.
  enum class Pin : uint8_t { A, B };

  // One pin change; returns the step it completes: +1 clockwise, -1, or 0.
  DREHKLANG_KNOB_INLINE int edge(Pin pin, uint8_t state, uint32_t micros) {
    if (steady_ && released_ != Contact::None) {
      const bool otherPin = (released_ == Contact::A) == (pin == Pin::B);
      if (micros - releasedAt_ > kTrailMicros) {
        released_ = Contact::None;
      } else if (otherPin) {
        const Contact led = released_;
        released_ = Contact::None;
        pending_ = Contact::None;
        return count(led, micros);
      }
      // The leading contact bouncing as it opens: keep waiting.
    }
    if (state == kRest) {
      const Contact led = pending_;
      pending_ = Contact::None;
      if (led == Contact::None) return 0;
      if (!steady_) return count(led, micros);
      released_ = led;
      releasedAt_ = micros;
      return 0;
    }
    const Contact closing = state == kAClosed ? Contact::A : state == kBClosed ? Contact::B : Contact::None;
    if (closing == Contact::None) return 0;  // 00: never seen; ambiguous.
    // The leading contact opened in the same instant the other closed.
    if (steady_ && pending_ != Contact::None && closing != pending_) {
      const Contact led = pending_;
      pending_ = Contact::None;
      return count(led, micros);
    }
    const bool settled = !counted_ || micros - lastCountMicros_ >= kRefractoryMicros;
    if (pending_ == Contact::None && settled) pending_ = closing;
    return 0;
  }

 private:
  enum class Contact : uint8_t { None, A, B };
  static constexpr uint8_t kRest = 0b11;
  static constexpr uint8_t kAClosed = 0b01;
  static constexpr uint8_t kBClosed = 0b10;

  DREHKLANG_KNOB_INLINE int count(Contact led, uint32_t micros) {
    lastCountMicros_ = micros;
    counted_ = true;
    // Contact A leading is clockwise (2026-09-12): louder, further down.
    return led == Contact::A ? 1 : -1;
  }

  bool steady_ = false;
  Contact pending_ = Contact::None;
  Contact released_ = Contact::None;
  uint32_t releasedAt_ = 0;
  uint32_t lastCountMicros_ = 0;
  bool counted_ = false;
};

}  // namespace drehklang::input
