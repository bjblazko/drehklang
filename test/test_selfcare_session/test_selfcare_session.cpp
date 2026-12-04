#include <unity.h>

#include <cmath>
#include <map>
#include <vector>

#include "SelfCareSettings.h"
#include "Session.h"

using namespace drehklang::selfcare;

void setUp() {}
void tearDown() {}

namespace {

class Silent : public ClipSource {
 public:
  bool clip(size_t, const int16_t *&, size_t &) override { return false; }
};

class MemoryStore : public drehklang::playback::KeyValueStore {
 public:
  bool getU8(const std::string &key, uint8_t &out) override {
    auto it = values.find(key);
    if (it == values.end()) return false;
    out = it->second;
    return true;
  }
  void setU8(const std::string &key, uint8_t value) override { values[key] = value; }
  std::map<std::string, uint8_t> values;
};

SoundsChoice choice(int timer, NoiseKind noise = NoiseKind::Pink, SoundscapeKind scape = SoundscapeKind::Deep) {
  SoundsChoice c;
  c.noise = noise;
  c.noiseLevel = 0.6f;
  c.scape = scape;
  c.scapeLevel = 0.5f;
  c.timerMinutes = timer;
  return c;
}

// Renders `seconds` and returns the left channel as floats.
std::vector<float> run(Session &session, float seconds) {
  std::vector<float> out(size_t(seconds * kSampleRate));
  int16_t chunk[256];
  for (size_t at = 0; at < out.size(); at += 128) {
    const size_t n = std::min<size_t>(128, out.size() - at);
    session.render(chunk, n);
    for (size_t i = 0; i < n; ++i) out[at + i] = chunk[i * 2] / 32767.0f;
  }
  return out;
}

float rms(const std::vector<float> &x, float from, float to) {
  double sum = 0;
  const size_t a = size_t(from * kSampleRate), b = std::min(x.size(), size_t(to * kSampleRate));
  for (size_t i = a; i < b; ++i) sum += double(x[i]) * x[i];
  return b > a ? float(std::sqrt(sum / (b - a))) : 0;
}

MeditationInfo shortMeditation() {
  MeditationInfo m;
  m.id = "kurz";
  m.group = "sleep";
  m.minutes = 0;
  m.quietEnd = true;
  m.pauses = {1};
  return m;
}

}  // namespace

void test_meditation_then_sounds_fade_in() {
  Silent clips;
  Session session(3);
  auto player = std::make_unique<MeditationPlayer>(shortMeditation(), std::vector<float>{1}, clips);
  const float total = player->total();  // 8 + 1 + 1 + 8 = 18 s
  session.startMeditation(std::move(player), choice(30));
  TEST_ASSERT_TRUE(session.phase() == Session::Phase::Meditation);
  run(session, total + 0.01f);
  TEST_ASSERT_TRUE(session.phase() == Session::Phase::Sounds);
  TEST_ASSERT_FLOAT_WITHIN(0.1f, 30 * 60, session.remainingSeconds());
  const auto x = run(session, 8);
  TEST_ASSERT_TRUE(rms(x, 0.0f, 0.5f) * 3 < rms(x, 6, 7));
}

void test_timer_fades_over_last_minute() {
  Session session(3);
  session.startSounds(choice(2));
  const auto x = run(session, 120.5f);
  const float full = rms(x, 55, 58);
  TEST_ASSERT_TRUE(rms(x, 60.5f, 61.5f) > full * 0.9f);
  TEST_ASSERT_TRUE(rms(x, 119.4f, 119.6f) < full * 0.0316f);  // -30 dB
  TEST_ASSERT_TRUE(session.phase() == Session::Phase::Idle);
  TEST_ASSERT_EQUAL_FLOAT(0, rms(x, 120.1f, 120.5f));
}

void test_endless_never_ends() {
  Session session(3);
  session.startSounds(choice(0, NoiseKind::White, SoundscapeKind::Deep));
  TEST_ASSERT_EQUAL_FLOAT(-1, session.remainingSeconds());
  int16_t chunk[8192 * 2];
  // Two hours: longer than the longest timer (90 min).
  for (size_t done = 0; done < size_t(2 * 3600) * kSampleRate; done += 8192) session.render(chunk, 8192);
  const auto x = run(session, 1);
  TEST_ASSERT_TRUE(session.phase() == Session::Phase::Sounds);
  TEST_ASSERT_TRUE(rms(x, 0, 1) > 0.01f);
}

void test_levels_change_live() {
  Session session(3);
  session.startSounds(choice(0, NoiseKind::White, SoundscapeKind::Deep));
  run(session, 1);
  session.setLevels(0, 0);
  run(session, 128.0f / kSampleRate);  // one chunk to ramp
  const auto x = run(session, 0.1f);
  TEST_ASSERT_EQUAL_FLOAT(0, rms(x, 0, 0.1f));
}

void test_full_levels_never_wrap() {
  Session session(3);
  SoundsChoice c = choice(0, NoiseKind::Brown, SoundscapeKind::Lofi);
  c.noiseLevel = 1;
  c.scapeLevel = 1;
  session.startSounds(c);
  const auto x = run(session, 20);
  for (size_t i = 1; i < x.size(); ++i) {
    TEST_ASSERT_FALSE(x[i - 1] > 0.9f && x[i] < -0.9f);
    TEST_ASSERT_FALSE(x[i - 1] < -0.9f && x[i] > 0.9f);
  }
}

void test_stop_fades_without_click() {
  Session session(3);
  session.startSounds(choice(0, NoiseKind::White, SoundscapeKind::Deep));
  run(session, 1);
  session.stop();
  TEST_ASSERT_TRUE(session.phase() == Session::Phase::Ending);
  const auto x = run(session, 0.6f);
  float last = 1e9f;
  for (float from = 0; from < 0.45f; from += 0.05f) {
    const float r = rms(x, from, from + 0.05f);
    TEST_ASSERT_TRUE(r <= last * 1.05f);
    last = r;
  }
  TEST_ASSERT_EQUAL_FLOAT(0, rms(x, 0.5f, 0.6f));
  TEST_ASSERT_TRUE(session.phase() == Session::Phase::Idle);
}

void test_settings_round_trip_and_defaults() {
  MemoryStore store;
  SelfCareSettings settings(store);
  settings.begin();
  TEST_ASSERT_EQUAL(0, settings.voice());
  TEST_ASSERT_EQUAL(0, settings.language());
  TEST_ASSERT_TRUE(settings.sounds().noise == NoiseKind::Pink);
  TEST_ASSERT_EQUAL_FLOAT(0.6f, settings.sounds().noiseLevel);
  TEST_ASSERT_TRUE(settings.sounds().scape == SoundscapeKind::Chord);
  TEST_ASSERT_EQUAL_FLOAT(0.5f, settings.sounds().scapeLevel);
  TEST_ASSERT_EQUAL(30, settings.sounds().timerMinutes);
  TEST_ASSERT_EQUAL(-1, settings.firstMeditation());

  SoundsChoice c = choice(90, NoiseKind::Waves, SoundscapeKind::Lofi);
  c.noiseLevel = 0.35f;
  settings.setSounds(c);
  settings.setVoice(1);
  settings.setLanguage(1);
  settings.setFirstMeditation(7);
  SelfCareSettings again(store);
  again.begin();
  TEST_ASSERT_EQUAL(1, again.voice());
  TEST_ASSERT_EQUAL(1, again.language());
  TEST_ASSERT_TRUE(again.sounds().noise == NoiseKind::Waves);
  TEST_ASSERT_FLOAT_WITHIN(1e-6f, 0.35f, again.sounds().noiseLevel);
  TEST_ASSERT_TRUE(again.sounds().scape == SoundscapeKind::Lofi);
  TEST_ASSERT_EQUAL(90, again.sounds().timerMinutes);
  TEST_ASSERT_EQUAL(7, again.firstMeditation());
}

int main(int, char **) {
  UNITY_BEGIN();
  RUN_TEST(test_meditation_then_sounds_fade_in);
  RUN_TEST(test_timer_fades_over_last_minute);
  RUN_TEST(test_endless_never_ends);
  RUN_TEST(test_levels_change_live);
  RUN_TEST(test_full_levels_never_wrap);
  RUN_TEST(test_stop_fades_without_click);
  RUN_TEST(test_settings_round_trip_and_defaults);
  return UNITY_END();
}
