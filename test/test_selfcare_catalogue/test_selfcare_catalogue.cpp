#include <unity.h>

#include <string>

#include "Catalogue.h"
#include "WavInfo.h"

using namespace drehklang::selfcare;

void setUp() {}
void tearDown() {}

namespace {
// Invented: not kanso's text.
const char *kText =
    "voice\tnova\tNova (Testsprecherin)\tNova (test speaker)\n"
    "med\tteich\tday\t5\t0\tAm Teich\tBy the pond\n"
    "line\t4\n"
    "line\t12.5\n"
    "med\tnacht\tsleep\t15\t1\tGute Nacht\tGood night\n"
    "line\t6\n"
    "future\twhatever\n";
}  // namespace

void test_parses_voices_meditations_and_lines() {
  Catalogue c;
  TEST_ASSERT_TRUE(parseCatalogue(kText, c));
  TEST_ASSERT_EQUAL(1, c.voices.size());
  TEST_ASSERT_EQUAL_STRING("nova", c.voices[0].id.c_str());
  TEST_ASSERT_EQUAL_STRING("Nova (test speaker)", c.voices[0].name[1].c_str());
  TEST_ASSERT_EQUAL(2, c.meditations.size());
  const auto &m = c.meditations[0];
  TEST_ASSERT_EQUAL_STRING("teich", m.id.c_str());
  TEST_ASSERT_EQUAL(5, m.minutes);
  TEST_ASSERT_EQUAL_STRING("Am Teich", m.title[0].c_str());
  TEST_ASSERT_EQUAL_STRING("By the pond", m.title[1].c_str());
  TEST_ASSERT_EQUAL(2, m.pauses.size());
  TEST_ASSERT_EQUAL_FLOAT(12.5f, m.pauses[1]);
}

void test_quiet_end_and_groups_survive() {
  Catalogue c;
  TEST_ASSERT_TRUE(parseCatalogue(kText, c));
  TEST_ASSERT_FALSE(c.meditations[0].quietEnd);
  TEST_ASSERT_TRUE(c.meditations[1].quietEnd);
  TEST_ASSERT_EQUAL_STRING("day", c.meditations[0].group.c_str());
  TEST_ASSERT_EQUAL_STRING("sleep", c.meditations[1].group.c_str());
}

void test_line_before_med_fails() {
  Catalogue c;
  TEST_ASSERT_FALSE(parseCatalogue("line\t4\n", c));
  TEST_ASSERT_FALSE(parseCatalogue("med\tx\tday\tfive\t0\tA\tB\n", c));
}

void test_clip_path() {
  TEST_ASSERT_EQUAL_STRING("/SelfCare/orion/en/sleep-12.wav", clipPath("orion", 1, "sleep", 11).c_str());
  TEST_ASSERT_EQUAL_STRING("/SelfCare/lyra/de/pause-01.wav", clipPath("lyra", 0, "pause", 0).c_str());
}

namespace {
void put32(std::string &s, uint32_t v) { for (int i = 0; i < 4; ++i) s += char((v >> (8 * i)) & 0xFF); }
void put16(std::string &s, uint16_t v) { for (int i = 0; i < 2; ++i) s += char((v >> (8 * i)) & 0xFF); }
// A WAV header as ffmpeg writes it: fmt, then a LIST chunk, then data.
std::string wavHeader(uint32_t rate, uint16_t channels, uint32_t dataBytes, bool list) {
  std::string s = "RIFF";
  put32(s, 0);
  s += "WAVEfmt ";
  put32(s, 16);
  put16(s, 1);
  put16(s, channels);
  put32(s, rate);
  put32(s, rate * 2 * channels);
  put16(s, 2 * channels);
  put16(s, 16);
  if (list) {
    s += "LIST";
    put32(s, 26);
    s += std::string(26, 'x');
  }
  s += "data";
  put32(s, dataBytes);
  return s;
}
}  // namespace

void test_wav_data_found_after_list_chunk() {
  const std::string h = wavHeader(24000, 1, 48000, true);
  WavInfo info;
  TEST_ASSERT_TRUE(parseWavHeader(reinterpret_cast<const uint8_t *>(h.data()), h.size(), info));
  TEST_ASSERT_EQUAL(h.size(), info.dataOffset);
  TEST_ASSERT_EQUAL(48000, info.dataBytes);
  TEST_ASSERT_EQUAL(24000, info.rate);
  TEST_ASSERT_FLOAT_WITHIN(1e-6f, 1.0f, info.seconds());
}

void test_wav_refuses_what_it_cannot_play() {
  WavInfo info;
  const std::string stereo = wavHeader(24000, 2, 100, false);
  TEST_ASSERT_FALSE(parseWavHeader(reinterpret_cast<const uint8_t *>(stereo.data()), stereo.size(), info));
  const std::string cut = wavHeader(24000, 1, 100, true).substr(0, 30);
  TEST_ASSERT_FALSE(parseWavHeader(reinterpret_cast<const uint8_t *>(cut.data()), cut.size(), info));
  TEST_ASSERT_FALSE(parseWavHeader(reinterpret_cast<const uint8_t *>("RIFX"), 4, info));
}

void test_wav_with_a_corrupt_chunk_length_ends() {
  // fmt, then a chunk claiming 0xFFFFFFF8 bytes: on a 32-bit size_t the
  // walk used to wrap back to the same chunk for ever.
  std::string h = wavHeader(24000, 1, 0, false).substr(0, 36);
  h += "JUNK";
  put32(h, 0xFFFFFFF8u);
  h += std::string(64, 'x');
  WavInfo info;
  TEST_ASSERT_FALSE(parseWavHeader(reinterpret_cast<const uint8_t *>(h.data()), h.size(), info));
}

int main(int, char **) {
  UNITY_BEGIN();
  RUN_TEST(test_parses_voices_meditations_and_lines);
  RUN_TEST(test_quiet_end_and_groups_survive);
  RUN_TEST(test_line_before_med_fails);
  RUN_TEST(test_clip_path);
  RUN_TEST(test_wav_data_found_after_list_chunk);
  RUN_TEST(test_wav_refuses_what_it_cannot_play);
  RUN_TEST(test_wav_with_a_corrupt_chunk_length_ends);
  return UNITY_END();
}
