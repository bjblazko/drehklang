#pragma once

#include <Arduino.h>

#include "EncoderDriver.h"
#include "KnobDecoder.h"

namespace drehklang::drivers {

// GPIO7/GPIO8 quadrature decoder for the primary MCU's rotation-only
// encoder (no push button -- see device.md, ADR 0004). Interrupt-driven
// on both pins' edges so ticks aren't missed while loop() is busy with
// LVGL rendering.
//
// Decoding strategy, settled on 2026-09-12 after capturing this
// specific encoder's actual raw pin states on real hardware: this is
// NOT a full 4-state quadrature encoder. A raw log of real turns never
// showed pinState 00 (both contacts closed) even once -- only 11 (both
// open, the true rest state), 01, and 10. Each detent briefly closes
// exactly one contact (-> 01 or -> 10) before returning to rest (11);
// it never closes both. Two earlier decoders assumed a textbook 4-state
// Gray-code cycle (00->01->11->10->00) and, because this hardware never
// produces the 00 state their "click completed" logic keyed off of,
// never fired at all. This decoder instead tracks which single contact
// closed since the last rest state and counts one click when it
// releases back to rest, matching what this hardware actually does.
//
// The ISR and everything it calls are defined out-of-line in the .cpp,
// not inline here -- an ESP32/Xtensa linker quirk ("dangerous
// relocation: l32r: literal placed after use") shows up when IRAM_ATTR
// functions are defined inline in a header instead.
//
// Only one instance of this class may exist (the ISR needs a plain
// function pointer and reaches back into the instance via a static
// pointer) -- acceptable since there's exactly one encoder.
class GpioEncoderDriver : public input::EncoderDriver {
 public:
  GpioEncoderDriver(uint8_t pinA, uint8_t pinB) : pinA_(pinA), pinB_(pinB) {}

  void begin();

#ifdef DREHKLANG_ENCODER_DEBUG
  // Raw pin states with their times, for "ENC" over serial: what the
  // contacts really do while the knob rests or wobbles on a detent.
  struct RawEdge {
    uint32_t micros;
    uint8_t state;
    int16_t position;
  };
  static constexpr size_t kRawLogSize = 256;
  // Copies and clears the log; returns how many edges were copied.
  size_t drainRawLog(RawEdge *out, size_t max);
#endif

  void setSteady(bool steady) override { decoder_.setSteady(steady); }

  int16_t readDelta() override {
    noInterrupts();
    int16_t delta = position_;
    position_ = 0;
    interrupts();
    return delta;
  }

 private:
  // Defined IRAM_ATTR in the .cpp: reachable from the ISR, so must not be
  // evicted to flash (which can be temporarily inaccessible, e.g. during an
  // SD/NVS write) while an edge could fire. Only on the definition:
  // ESP-IDF 5 gives each IRAM_ATTR its own section, so marking both
  // declaration and definition conflicts.
  uint8_t readState() const;
  void handleInterrupt(input::KnobDecoder::Pin pin);
  static void isrA();
  static void isrB();

  uint8_t pinA_;
  uint8_t pinB_;
  // The counting itself (host-tested): which contact led, overshoot,
  // and the steady mode against a wobbling detent.
  input::KnobDecoder decoder_;
  volatile int16_t position_ = 0;
#ifdef DREHKLANG_ENCODER_DEBUG
  RawEdge rawLog_[kRawLogSize];
  volatile size_t rawCount_ = 0;
#endif
  static GpioEncoderDriver *instance_;
};

}  // namespace drehklang::drivers
