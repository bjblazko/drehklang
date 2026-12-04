#include <unity.h>

#include <cmath>
#include <vector>

#include "Bowl.h"
#include "Dsp.h"
#include "Meditation.h"

using namespace drehklang::selfcare;

void setUp() {}
void tearDown() {}

namespace {

// Clips of a 1 kHz tone at 24 kHz, as long as asked; `missing` reads as
// not available (a file that is gone).
class ToneClips : public ClipSource {
 public:
  ToneClips(std::vector<float> seconds, int missing = -1) : missing_(missing) {
    for (float s : seconds) {
      std::vector<int16_t> pcm(size_t(s * 24000));
      for (size_t i = 0; i < pcm.size(); ++i) pcm[i] = int16_t(16000 * std::sin(kTwoPi * 1000 * i / 24000.0f));
      clips_.push_back(pcm);
    }
  }
  bool clip(size_t line, const int16_t *&pcm, size_t &frames) override {
    if (int(line) == missing_ || line >= clips_.size()) return false;
    pcm = clips_[line].data();
    frames = clips_[line].size();
    return true;
  }

 private:
  std::vector<std::vector<int16_t>> clips_;
  int missing_;
};

MeditationInfo info(std::vector<float> pauses, int minutes, bool quietEnd) {
  MeditationInfo m;
  m.id = "test";
  m.group = "day";
  m.minutes = minutes;
  m.quietEnd = quietEnd;
  m.title[0] = "Probe";
  m.title[1] = "Probe";
  m.pauses = pauses;
  return m;
}

std::vector<float> renderAll(MeditationPlayer &player, float seconds) {
  std::vector<float> mono(size_t(seconds * kSampleRate));
  std::vector<float> l(128), r(128);
  for (size_t at = 0; at < mono.size(); at += 128) {
    const size_t n = std::min<size_t>(128, mono.size() - at);
    player.render(l.data(), r.data(), n);
    for (size_t i = 0; i < n; ++i) mono[at + i] = 0.5f * (l[i] + r[i]);
  }
  return mono;
}

// RMS in a band, per 10 ms window.
std::vector<float> band(const std::vector<float> &x, float hz, float q) {
  Biquad bp;
  bp.set(Biquad::Type::Bandpass, hz, q);
  std::vector<float> e;
  double sum = 0;
  for (size_t i = 0; i < x.size(); ++i) {
    const float v = bp.process(x[i]);
    sum += v * v;
    if ((i + 1) % 320 == 0) {
      e.push_back(float(std::sqrt(sum / 320)));
      sum = 0;
    }
  }
  return e;
}

float firstAbove(const std::vector<float> &e, float threshold, float fromSeconds = 0) {
  for (size_t i = size_t(fromSeconds * 100); i < e.size(); ++i)
    if (e[i] > threshold) return i * 0.01f;
  return -1;
}

}  // namespace

void test_plan_matches_kanso() {
  const Plan p = plan({3, 4}, {4, 8}, 1, 8);
  const float stretch = 1 + 25.0f / 12;
  TEST_ASSERT_EQUAL(2, p.starts.size());
  TEST_ASSERT_FLOAT_WITHIN(1e-4f, 8, p.starts[0]);
  TEST_ASSERT_FLOAT_WITHIN(1e-4f, 8 + 3 + 4 * stretch, p.starts[1]);
  TEST_ASSERT_FLOAT_WITHIN(1e-4f, 8 + 3 + 4 * stretch + 4 + 8 * stretch, p.endBell);
  TEST_ASSERT_FLOAT_WITHIN(1e-3f, 60, p.total);
}

void test_plan_never_shrinks_pauses() {
  const Plan p = plan({30, 40}, {4, 8}, 1, 8);  // own: 70 + 12 + 16 = 98 s > 60
  TEST_ASSERT_FLOAT_WITHIN(1e-4f, 8 + 30 + 4, p.starts[1]);
  TEST_ASSERT_FLOAT_WITHIN(1e-4f, 8 + 30 + 4 + 40 + 8 + 8, p.total);
}

void test_clip_plays_at_its_start() {
  ToneClips clips({3, 4});
  MeditationPlayer player(info({4, 8}, 1, false), {3, 4}, clips);
  const auto e = band(renderAll(player, 20), 1000, 10);
  TEST_ASSERT_FLOAT_WITHIN(0.011f, 8.0f, firstAbove(e, 0.1f));
}

void test_quiet_end_has_no_closing_bowl() {
  for (bool quiet : {true, false}) {
    ToneClips clips({3, 4});
    MeditationPlayer player(info({4, 8}, 1, quiet), {3, 4}, clips);
    TEST_ASSERT_FLOAT_WITHIN(1e-3f, 60, player.total());
    const auto e = band(renderAll(player, 60), 98, 10);
    float late = 0;
    for (size_t i = 5300; i < 5600; ++i) late = std::max(late, e[i]);  // 53-56 s, after endBell (52 s)
    if (quiet) {
      TEST_ASSERT_TRUE(late < 1e-3f);
    } else {
      TEST_ASSERT_TRUE(late > 1e-2f);
    }
  }
}

void test_missing_clip_is_skipped() {
  ToneClips clips({2, 2, 2}, 1);
  MeditationPlayer player(info({3, 3, 3}, 1, true), {2, 2, 2}, clips);
  const Plan p = plan({2, 2, 2}, {3, 3, 3}, 1, 8);
  const auto e = band(renderAll(player, p.total + 0.5f), 1000, 10);
  // Line 1 is silent, line 2 plays at its time.
  float during1 = 0;
  for (size_t i = size_t(p.starts[1] * 100) + 5; i < size_t((p.starts[1] + 2) * 100); ++i) during1 = std::max(during1, e[i]);
  TEST_ASSERT_TRUE(during1 < 0.01f);
  TEST_ASSERT_FLOAT_WITHIN(0.011f, p.starts[2], firstAbove(e, 0.1f, p.starts[2] - 1));
  TEST_ASSERT_TRUE(player.done());
}

void test_bowl_fades_to_silence() {
  Bowl bowl(8, 1);
  std::vector<float> l(128), r(128);
  float lastPeak = 0;
  const size_t total = size_t((8 + Bowl::kRoomSeconds) * kSampleRate);
  for (size_t at = 0; at < total; at += 128) {
    TEST_ASSERT_FALSE(bowl.done());
    bowl.render(l.data(), r.data(), 128);
    if (at + 128 + kSampleRate / 100 >= total)
      for (int i = 0; i < 128; ++i) lastPeak = std::max(lastPeak, std::fabs(l[i]));
  }
  TEST_ASSERT_TRUE(bowl.done());
  TEST_ASSERT_TRUE(lastPeak < 0.001f);  // -60 dBFS
}

int main(int, char **) {
  UNITY_BEGIN();
  RUN_TEST(test_plan_matches_kanso);
  RUN_TEST(test_plan_never_shrinks_pauses);
  RUN_TEST(test_clip_plays_at_its_start);
  RUN_TEST(test_quiet_end_has_no_closing_bowl);
  RUN_TEST(test_missing_clip_is_skipped);
  RUN_TEST(test_bowl_fades_to_silence);
  return UNITY_END();
}
