#include <unity.h>

#include "DownloadResume.h"
#include "SessionPolicy.h"
#include "SessionRecord.h"

using namespace drehklang::podcast;

void setUp() {}
void tearDown() {}

namespace {

SessionInputs idleAtHome() {
  SessionInputs in;
  in.msSinceBoot = 60000;
  in.msSinceLastInput = 30000;
  in.msSinceLastSession = kNoSessionYet;
  in.haveCredentials = true;
  in.haveFeeds = true;
  in.batteryPercent = 80;
  return in;
}

}  // namespace

void test_206_appends() {
  TEST_ASSERT_EQUAL(static_cast<int>(ResponseAction::AppendFromRange),
                    static_cast<int>(classify(206, 1000, 9000, 10000)));
}

void test_200_restarts_from_zero() {
  TEST_ASSERT_EQUAL(static_cast<int>(ResponseAction::RestartFromZero),
                    static_cast<int>(classify(200, 1000, 10000, 10000)));
  TEST_ASSERT_EQUAL(static_cast<int>(ResponseAction::RestartFromZero),
                    static_cast<int>(classify(200, 0, -1, 0)));
}

void test_416_on_a_complete_part_is_complete() {
  TEST_ASSERT_EQUAL(static_cast<int>(ResponseAction::AlreadyComplete),
                    static_cast<int>(classify(416, 10000, -1, 10000)));
  TEST_ASSERT_EQUAL(static_cast<int>(ResponseAction::AlreadyComplete),
                    static_cast<int>(classify(416, 500, -1, 0)));
  TEST_ASSERT_EQUAL(static_cast<int>(ResponseAction::Fail),
                    static_cast<int>(classify(416, 500, -1, 10000)));
}

void test_other_statuses_fail() {
  TEST_ASSERT_EQUAL(static_cast<int>(ResponseAction::Fail), static_cast<int>(classify(404, 0, -1, 0)));
  TEST_ASSERT_EQUAL(static_cast<int>(ResponseAction::Fail), static_cast<int>(classify(-1, 0, -1, 0)));
}

void test_resume_asks_from_the_part_size() {
  TEST_ASSERT_EQUAL_UINT64(0, planResume(0).fromByte);
  TEST_ASSERT_EQUAL_UINT64(4096, planResume(4096).fromByte);
}

void test_completion() {
  TEST_ASSERT_TRUE(isComplete(10000, 10000, false));
  TEST_ASSERT_FALSE(isComplete(9999, 10000, true));
  TEST_ASSERT_TRUE(isComplete(1234, -1, true));
  TEST_ASSERT_FALSE(isComplete(1234, -1, false));
  TEST_ASSERT_FALSE(isComplete(0, -1, true));
}

void test_idle_thirty_seconds_starts() {
  SessionInputs in = idleAtHome();
  in.msSinceLastInput = 29999;
  TEST_ASSERT_EQUAL(static_cast<int>(SessionDecision::No), static_cast<int>(decide(in)));
  in.msSinceLastInput = 30000;
  TEST_ASSERT_EQUAL(static_cast<int>(SessionDecision::Start), static_cast<int>(decide(in)));
}

void test_six_hours_between_sessions() {
  SessionInputs in = idleAtHome();
  in.msSinceLastSession = kIntervalMs - 1;
  TEST_ASSERT_EQUAL(static_cast<int>(SessionDecision::No), static_cast<int>(decide(in)));
  in.msSinceLastSession = kIntervalMs;
  TEST_ASSERT_EQUAL(static_cast<int>(SessionDecision::Start), static_cast<int>(decide(in)));
}

void test_playing_asks() {
  SessionInputs in = idleAtHome();
  in.playing = true;
  TEST_ASSERT_EQUAL(static_cast<int>(SessionDecision::Ask), static_cast<int>(decide(in)));
}

void test_playing_away_from_home_does_not_ask() {
  SessionInputs in = idleAtHome();
  in.playing = true;
  in.lastSessionFoundNoNetwork = true;
  TEST_ASSERT_EQUAL(static_cast<int>(SessionDecision::No), static_cast<int>(decide(in)));
  in.playing = false;
  TEST_ASSERT_EQUAL(static_cast<int>(SessionDecision::Start), static_cast<int>(decide(in)));
}

void test_blockers() {
  SessionInputs in = idleAtHome();
  in.usbExported = true;
  TEST_ASSERT_EQUAL(static_cast<int>(SessionDecision::No), static_cast<int>(decide(in)));
  in = idleAtHome();
  in.exclusiveScreenOpen = true;
  TEST_ASSERT_EQUAL(static_cast<int>(SessionDecision::No), static_cast<int>(decide(in)));
  in = idleAtHome();
  in.haveCredentials = false;
  TEST_ASSERT_EQUAL(static_cast<int>(SessionDecision::No), static_cast<int>(decide(in)));
  in = idleAtHome();
  in.haveFeeds = false;
  TEST_ASSERT_EQUAL(static_cast<int>(SessionDecision::No), static_cast<int>(decide(in)));
}

void test_low_battery_waits_for_the_charger() {
  SessionInputs in = idleAtHome();
  in.batteryPercent = 19;
  TEST_ASSERT_EQUAL(static_cast<int>(SessionDecision::No), static_cast<int>(decide(in)));
  in.charging = true;
  TEST_ASSERT_EQUAL(static_cast<int>(SessionDecision::Start), static_cast<int>(decide(in)));
}

void test_manual_request_skips_the_timers() {
  SessionInputs in = idleAtHome();
  in.msSinceLastInput = 0;
  in.msSinceLastSession = 1000;
  in.manualRequest = true;
  TEST_ASSERT_EQUAL(static_cast<int>(SessionDecision::Start), static_cast<int>(decide(in)));
  in.usbExported = true;
  TEST_ASSERT_EQUAL(static_cast<int>(SessionDecision::No), static_cast<int>(decide(in)));
}

void test_session_record_round_trip() {
  SessionRecord in;
  in.outcome = SessionOutcome::NoNetwork;
  in.displayWasDark = true;
  in.newEpisodes = 3;
  in.failedFeeds = 1;
  in.cardFull = true;
  auto out = decodeSessionRecord(encode(in));
  TEST_ASSERT_TRUE(out.has_value());
  TEST_ASSERT_EQUAL(static_cast<int>(SessionOutcome::NoNetwork), static_cast<int>(out->outcome));
  TEST_ASSERT_TRUE(out->displayWasDark);
  TEST_ASSERT_EQUAL(3, out->newEpisodes);
  TEST_ASSERT_EQUAL(1, out->failedFeeds);
  TEST_ASSERT_TRUE(out->cardFull);
}

void test_session_record_rejects_truncation_and_unknown_outcome() {
  auto bytes = encode(SessionRecord{});
  bytes.pop_back();
  TEST_ASSERT_FALSE(decodeSessionRecord(bytes).has_value());
  auto bad = encode(SessionRecord{});
  bad[1] = 99;
  TEST_ASSERT_FALSE(decodeSessionRecord(bad).has_value());
}

void test_session_record_message() {
  SessionRecord r;
  r.outcome = SessionOutcome::Done;
  r.newEpisodes = 3;
  TEST_ASSERT_EQUAL_STRING("3 new episodes", sessionMessage(r).c_str());
  r.newEpisodes = 1;
  TEST_ASSERT_EQUAL_STRING("1 new episode", sessionMessage(r).c_str());
  r.newEpisodes = 0;
  TEST_ASSERT_EQUAL_STRING("No new episodes", sessionMessage(r).c_str());
  r.cardFull = true;
  TEST_ASSERT_EQUAL_STRING("SD card full", sessionMessage(r).c_str());
  r.outcome = SessionOutcome::NoMemory;
  TEST_ASSERT_EQUAL_STRING("Podcast update ran out of memory", sessionMessage(r).c_str());
  SessionRecord back;
  TEST_ASSERT_TRUE(decodeSessionRecord(encode(r)).has_value());
  TEST_ASSERT_TRUE(decodeSessionRecord(encode(r))->outcome == SessionOutcome::NoMemory);
  r.outcome = SessionOutcome::NoNetwork;
  TEST_ASSERT_EQUAL_STRING("WLAN not reachable", sessionMessage(r).c_str());
  r.outcome = SessionOutcome::Cancelled;
  TEST_ASSERT_EQUAL_STRING("Podcast update stopped", sessionMessage(r).c_str());
}

int main(int, char **) {
  UNITY_BEGIN();
  RUN_TEST(test_206_appends);
  RUN_TEST(test_200_restarts_from_zero);
  RUN_TEST(test_416_on_a_complete_part_is_complete);
  RUN_TEST(test_other_statuses_fail);
  RUN_TEST(test_resume_asks_from_the_part_size);
  RUN_TEST(test_completion);
  RUN_TEST(test_idle_thirty_seconds_starts);
  RUN_TEST(test_six_hours_between_sessions);
  RUN_TEST(test_playing_asks);
  RUN_TEST(test_playing_away_from_home_does_not_ask);
  RUN_TEST(test_blockers);
  RUN_TEST(test_low_battery_waits_for_the_charger);
  RUN_TEST(test_manual_request_skips_the_timers);
  RUN_TEST(test_session_record_round_trip);
  RUN_TEST(test_session_record_rejects_truncation_and_unknown_outcome);
  RUN_TEST(test_session_record_message);
  return UNITY_END();
}
