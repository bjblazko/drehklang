#include <unity.h>

#include <cmath>
#include <vector>

#include "Dsp.h"
#include "Reverb.h"

using namespace drehklang::selfcare;

void setUp() {}
void tearDown() {}

namespace {


float rms(const std::vector<float> &x, size_t from = 0, size_t to = SIZE_MAX) {
  to = std::min(to, x.size());
  double sum = 0;
  for (size_t i = from; i < to; ++i) sum += double(x[i]) * x[i];
  return to > from ? float(std::sqrt(sum / (to - from))) : 0.f;
}

std::vector<float> tone(float hz, float seconds) {
  std::vector<float> x(size_t(seconds * kSampleRate));
  for (size_t i = 0; i < x.size(); ++i) x[i] = std::sin(kTwoPi * hz * i / kSampleRate);
  return x;
}

float throughFilter(Biquad::Type type, float cutoff, float hz) {
  Biquad f;
  f.set(type, cutoff);
  auto x = tone(hz, 1.0f);
  for (auto &s : x) s = f.process(s);
  return rms(x, x.size() / 2) / (1 / std::sqrt(2.f));  // steady state vs input RMS
}

}  // namespace

void test_random_is_repeatable_and_in_range() {
  Random a(42), b(42);
  for (int i = 0; i < 1000; ++i) {
    const float x = a.uniform();
    TEST_ASSERT_EQUAL_FLOAT(x, b.uniform());
    TEST_ASSERT_TRUE(x >= 0.f && x < 1.f);
    const float y = a.bipolar();
    b.bipolar();
    TEST_ASSERT_TRUE(y >= -1.f && y < 1.f);
  }
}

void test_sine_table_error_below_1e3() {
  for (int i = 0; i < 1000; ++i) {
    const float p = i / 1000.f;
    TEST_ASSERT_FLOAT_WITHIN(1e-3f, std::sin(kTwoPi * p), sine(p));
  }
}

void test_lowpass_passes_low_and_cuts_high() {
  TEST_ASSERT_TRUE(throughFilter(Biquad::Type::Lowpass, 900, 100) > 0.95f);
  TEST_ASSERT_TRUE(throughFilter(Biquad::Type::Lowpass, 900, 8000) < 0.05f);
}

void test_bandpass_peaks_at_its_frequency() {
  const float at = throughFilter(Biquad::Type::Bandpass, 1800, 1800);
  TEST_ASSERT_TRUE(at > 3 * throughFilter(Biquad::Type::Bandpass, 1800, 200));
  TEST_ASSERT_TRUE(at > 3 * throughFilter(Biquad::Type::Bandpass, 1800, 8000));
}

void test_reverb_decays_in_its_time() {
  Reverb room(4.0f);
  std::vector<float> left(size_t(4.5f * kSampleRate)), right(left.size());
  for (size_t i = 0; i < left.size(); ++i) room.process(i == 0 ? 1.f : 0.f, left[i], right[i]);
  const float early = rms(left, 0, kSampleRate / 10);
  const float late = rms(left, size_t(3.6f * kSampleRate), size_t(4.4f * kSampleRate));
  const float db = 20 * std::log10(late / early);
  TEST_ASSERT_TRUE_MESSAGE(db < -50 && db > -70, "tail not ~60 dB down at its time");
}

void test_reverb_is_stereo() {
  Reverb room(4.0f);
  Random noise(7);
  std::vector<float> left(kSampleRate), right(kSampleRate);
  for (size_t i = 0; i < left.size(); ++i) room.process(noise.bipolar(), left[i], right[i]);
  double lr = 0, ll = 0, rr = 0;
  for (size_t i = kSampleRate / 2; i < left.size(); ++i) {
    lr += left[i] * right[i];
    ll += left[i] * left[i];
    rr += right[i] * right[i];
  }
  TEST_ASSERT_TRUE(lr / std::sqrt(ll * rr) < 0.9);
}

int main(int, char **) {
  UNITY_BEGIN();
  RUN_TEST(test_random_is_repeatable_and_in_range);
  RUN_TEST(test_sine_table_error_below_1e3);
  RUN_TEST(test_lowpass_passes_low_and_cuts_high);
  RUN_TEST(test_bandpass_peaks_at_its_frequency);
  RUN_TEST(test_reverb_decays_in_its_time);
  RUN_TEST(test_reverb_is_stereo);
  return UNITY_END();
}
