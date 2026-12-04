#include <unity.h>

#include <cmath>
#include <vector>

#include "Dsp.h"
#include "Noise.h"

using namespace drehklang::selfcare;

void setUp() {}
void tearDown() {}

namespace {

struct Stereo {
  std::vector<float> left, right;
};

template <typename Source>
Stereo render(Source &source, float seconds) {
  Stereo s;
  s.left.resize(size_t(seconds * kSampleRate));
  s.right.resize(s.left.size());
  for (size_t at = 0; at < s.left.size(); at += 128) {
    const size_t n = std::min<size_t>(128, s.left.size() - at);
    source.render(&s.left[at], &s.right[at], n);
  }
  return s;
}

float rms(const std::vector<float> &x, size_t from = 0, size_t to = SIZE_MAX) {
  to = std::min(to, x.size());
  double sum = 0;
  for (size_t i = from; i < to; ++i) sum += double(x[i]) * x[i];
  return to > from ? float(std::sqrt(sum / (to - from))) : 0.f;
}

float filtered(const std::vector<float> &x, Biquad::Type type, float hz) {
  Biquad f;
  f.set(type, hz);
  std::vector<float> y(x.size());
  for (size_t i = 0; i < x.size(); ++i) y[i] = f.process(x[i]);
  return rms(y, y.size() / 10);
}

// Energy at 100 Hz against 6.4 kHz in equally wide (constant-Q) bands:
// pink is flat per octave, white rises 3 dB per octave, brown falls 3.
float tiltDb(NoiseKind kind) {
  NoiseLayer noise(kind, 3);
  auto s = render(noise, 10);
  return 20 * std::log10(filtered(s.left, Biquad::Type::Bandpass, 100) /
                         filtered(s.left, Biquad::Type::Bandpass, 6400));
}

}  // namespace

void test_pink_has_more_low_than_high() {
  // Six octaves apart: white tilts ~-18 dB, pink stays within a few dB.
  TEST_ASSERT_TRUE(tiltDb(NoiseKind::White) < -12);
  TEST_ASSERT_TRUE(std::fabs(tiltDb(NoiseKind::Pink)) < 4);
}

// kanso's brown is leaky (/1.02) and flattens below ~100 Hz, so it ends up
// ~12 dB above pink over these six octaves rather than 18.
void test_brown_is_darker_than_pink() { TEST_ASSERT_TRUE(tiltDb(NoiseKind::Brown) > tiltDb(NoiseKind::Pink) + 9); }

void test_waves_swell_every_twelve_seconds() {
  NoiseLayer waves(NoiseKind::Waves, 5);
  auto s = render(waves, 36);
  std::vector<float> perSecond;
  for (size_t sec = 0; sec < 36; ++sec) perSecond.push_back(rms(s.left, sec * kSampleRate, (sec + 1) * kSampleRate));
  float lo = 1e9f, hi = 0;
  for (float v : perSecond) {
    lo = std::min(lo, v);
    hi = std::max(hi, v);
  }
  TEST_ASSERT_TRUE(hi / lo > 4);
  // Peaks: the loudest second in each 12 s period sits 12 s ± 1 from the last.
  size_t peak[3];
  for (int p = 0; p < 3; ++p) {
    peak[p] = p * 12;
    for (size_t sec = p * 12; sec < size_t(p + 1) * 12; ++sec)
      if (perSecond[sec] > perSecond[peak[p]]) peak[p] = sec;
  }
  TEST_ASSERT_INT_WITHIN(1, 12, int(peak[1] - peak[0]));
  TEST_ASSERT_INT_WITHIN(1, 12, int(peak[2] - peak[1]));
}

void test_noise_channels_are_independent() {
  NoiseLayer noise(NoiseKind::White, 9);
  auto s = render(noise, 2);
  double lr = 0, ll = 0, rr = 0;
  for (size_t i = 0; i < s.left.size(); ++i) {
    lr += s.left[i] * s.right[i];
    ll += s.left[i] * s.left[i];
    rr += s.right[i] * s.right[i];
  }
  TEST_ASSERT_TRUE(std::fabs(lr / std::sqrt(ll * rr)) < 0.1);
}

void test_noise_levels_match_kanso() {
  // kanso's formulas, measured over 10 s: white 0.173, pink 0.188, brown 0.202.
  const struct { NoiseKind kind; float rms, tolerance; } expected[] = {
      {NoiseKind::White, 0.173f, 0.10f}, {NoiseKind::Pink, 0.188f, 0.15f}, {NoiseKind::Brown, 0.202f, 0.25f}};
  for (const auto &e : expected) {
    NoiseLayer noise(e.kind, 11);
    auto s = render(noise, 10);
    TEST_ASSERT_FLOAT_WITHIN(e.rms * e.tolerance, e.rms, rms(s.left));
  }
}

int main(int, char **) {
  UNITY_BEGIN();
  RUN_TEST(test_pink_has_more_low_than_high);
  RUN_TEST(test_brown_is_darker_than_pink);
  RUN_TEST(test_waves_swell_every_twelve_seconds);
  RUN_TEST(test_noise_channels_are_independent);
  RUN_TEST(test_noise_levels_match_kanso);
  return UNITY_END();
}
