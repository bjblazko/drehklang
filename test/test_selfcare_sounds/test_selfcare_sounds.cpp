#include <unity.h>

#include <cmath>
#include <cstdio>
#include <memory>
#include <vector>

#include "Dsp.h"
#include "Noise.h"
#include "Soundscapes.h"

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


namespace {

std::vector<float> mono(const Stereo &s) {
  std::vector<float> m(s.left.size());
  for (size_t i = 0; i < m.size(); ++i) m[i] = 0.5f * (s.left[i] + s.right[i]);
  return m;
}

Stereo scape(SoundscapeKind kind, float seconds, uint32_t seed = 21) {
  auto source = Soundscape::make(kind, seed);
  return render(*source, seconds);
}

[[maybe_unused]] float peak(const std::vector<float> &x) {
  float p = 0;
  for (float v : x) p = std::max(p, std::fabs(v));
  return p;
}

// Envelope in 10 ms frames.
std::vector<float> envelope(const std::vector<float> &x) {
  std::vector<float> e;
  const size_t frame = kSampleRate / 100;
  for (size_t at = 0; at + frame <= x.size(); at += frame) e.push_back(rms(x, at, at + frame));
  return e;
}

}  // namespace

// kanso's own levels: pads.js played in headless Chromium, mono RMS over
// 30 s after the first 10, 2026-12-04 -- the mean of 1-5 runs, since kanso
// rolls its room and its notes anew on every start (the music box ranged
// 0.037-0.046, spheres 0.060-0.084). Ours is likewise the mean of four
// seeds.
void test_every_soundscape_is_as_loud_as_kanso() {
  const struct { SoundscapeKind kind; float rms; } kanso[] = {{SoundscapeKind::Chord, 0.101f},
                                                             {SoundscapeKind::Deep, 0.094f},
                                                             {SoundscapeKind::Spheres, 0.071f},
                                                             {SoundscapeKind::MusicBox, 0.041f},
                                                             {SoundscapeKind::Lofi, 0.075f}};
  for (const auto &k : kanso) {
    double power = 0;
    for (uint32_t seed : {1u, 2u, 3u, 4u}) {
      const float r = rms(mono(scape(k.kind, 40, seed)), kSampleRate * 10);
      power += double(r) * r / 4;
    }
    const float db = 10 * std::log10(power / (double(k.rms) * k.rms));
    char what[48];
    snprintf(what, sizeof(what), "kind %d off by %.1f dB", int(k.kind), db);
    TEST_ASSERT_TRUE_MESSAGE(std::fabs(db) <= 2.0f, what);
  }
}

void test_soundscapes_never_exceed_full_scale() {
  for (auto kind : {SoundscapeKind::Chord, SoundscapeKind::Deep, SoundscapeKind::Spheres, SoundscapeKind::MusicBox,
                    SoundscapeKind::Lofi}) {
    auto s = scape(kind, 60);
    TEST_ASSERT_TRUE(peak(s.left) < 1.0f && peak(s.right) < 1.0f);
  }
}

void test_chimes_come_every_seven_to_sixteen_seconds() {
  // The chimes' five pitches, none of them in the chord: narrow bandpasses
  // on each, summed, and onsets where that energy jumps.
  const auto m = mono(scape(SoundscapeKind::Chord, 60));
  std::vector<float> band(m.size(), 0.f);
  for (float hz : {440.f, 523.25f, 587.33f, 659.25f, 783.99f}) {
    Biquad bp;
    bp.set(Biquad::Type::Bandpass, hz, 30);
    for (size_t i = 0; i < m.size(); ++i) {
      const float v = bp.process(m[i]);
      band[i] += v * v;
    }
  }
  // 100 ms windows; a chime goes into the room only, so it swells in over
  // ~0.2 s and stands about twice above what the chord leaks into the bands.
  std::vector<float> e;
  for (size_t at = 0; at + kSampleRate / 10 <= band.size(); at += kSampleRate / 10) {
    double sum = 0;
    for (size_t i = at; i < at + kSampleRate / 10; ++i) sum += band[i];
    e.push_back(float(std::sqrt(sum / (kSampleRate / 10))));
  }
  std::vector<float> onsets;
  for (size_t i = 10; i < e.size(); ++i) {
    float before = 0;
    for (size_t j = i - 10; j < i; ++j) before += e[j] / 10;
    if (e[i] > 1.6f * before && (onsets.empty() || i * 0.1f - onsets.back() > 5)) onsets.push_back(i * 0.1f);
  }
  // Some pitches land in a valley of the computed room and stay under the
  // detector; the clock itself is tested below.
  TEST_ASSERT_TRUE(onsets.size() >= 3);
  TEST_ASSERT_TRUE(onsets[0] >= 3.95f && onsets[0] <= 4.45f);
}

void test_chime_clock_first_at_four_then_seven_to_sixteen() {
  Random random(5);
  RandomInterval clock(4, 7, 16);
  std::vector<float> at;
  for (uint32_t i = 0; i < 600 * kSampleRate; ++i)
    if (clock.tick(random)) at.push_back(float(i) / kSampleRate);
  TEST_ASSERT_FLOAT_WITHIN(0.001f, 4.0f, at[0]);
  for (size_t i = 1; i < at.size(); ++i) {
    const float gap = at[i] - at[i - 1];
    TEST_ASSERT_TRUE(gap >= 7.0f && gap <= 16.0f);
  }
  TEST_ASSERT_TRUE(at.size() > 40);  // ~11.5 s apart on average over 10 min
}

void test_lofi_is_seventy_two_bpm() {
  // The bar (four beats at 72 bpm: 3.33 s) is the strongest repeat in the
  // envelope between 2 and 5 s.
  const auto e = envelope(mono(scape(SoundscapeKind::Lofi, 30)));
  float mean = 0;
  for (float v : e) mean += v / e.size();
  size_t best = 0;
  double bestScore = -1e9;
  for (size_t lag = 200; lag <= 500; ++lag) {
    double score = 0;
    for (size_t i = 0; i + lag < e.size(); ++i) score += (e[i] - mean) * (e[i + lag] - mean);
    if (score > bestScore) {
      bestScore = score;
      best = lag;
    }
  }
  TEST_ASSERT_FLOAT_WITHIN(0.06f, 4 * 60.0f / 72, best * 0.01f);
}

void test_same_seed_same_sound() {
  auto a = scape(SoundscapeKind::MusicBox, 5, 77), b = scape(SoundscapeKind::MusicBox, 5, 77);
  TEST_ASSERT_TRUE(a.left == b.left && a.right == b.right);
}

int main(int, char **) {
  UNITY_BEGIN();
  RUN_TEST(test_pink_has_more_low_than_high);
  RUN_TEST(test_brown_is_darker_than_pink);
  RUN_TEST(test_waves_swell_every_twelve_seconds);
  RUN_TEST(test_noise_channels_are_independent);
  RUN_TEST(test_noise_levels_match_kanso);
  RUN_TEST(test_every_soundscape_is_as_loud_as_kanso);
  RUN_TEST(test_soundscapes_never_exceed_full_scale);
  RUN_TEST(test_chimes_come_every_seven_to_sixteen_seconds);
  RUN_TEST(test_chime_clock_first_at_four_then_seven_to_sixteen);
  RUN_TEST(test_lofi_is_seventy_two_bpm);
  RUN_TEST(test_same_seed_same_sound);
  return UNITY_END();
}
