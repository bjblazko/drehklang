#include <unity.h>

#include "WifiCredentials.h"

using namespace drehklang::podcast;

void setUp() {}
void tearDown() {}

void test_password_with_equals_and_spaces_survives() {
  auto creds = parseWifiTxt("ssid=Home Net\npassword= a=b c \n");
  TEST_ASSERT_TRUE(creds.has_value());
  TEST_ASSERT_EQUAL_STRING("Home Net", creds->ssid.c_str());
  TEST_ASSERT_EQUAL_STRING(" a=b c ", creds->password.c_str());
}

void test_keys_are_case_insensitive_and_crlf_is_stripped() {
  auto creds = parseWifiTxt("SSID=net\r\nPassword=secret\r\n");
  TEST_ASSERT_TRUE(creds.has_value());
  TEST_ASSERT_EQUAL_STRING("net", creds->ssid.c_str());
  TEST_ASSERT_EQUAL_STRING("secret", creds->password.c_str());
}

void test_missing_ssid_is_nothing() {
  TEST_ASSERT_FALSE(parseWifiTxt("password=x\n").has_value());
  TEST_ASSERT_FALSE(parseWifiTxt("ssid=\npassword=x\n").has_value());
}

void test_codec_round_trip() {
  WifiCredentials in{"Netz äöü", "p=ss word"};
  auto out = decodeWifi(encode(in));
  TEST_ASSERT_TRUE(out.has_value());
  TEST_ASSERT_EQUAL_STRING(in.ssid.c_str(), out->ssid.c_str());
  TEST_ASSERT_EQUAL_STRING(in.password.c_str(), out->password.c_str());
}

void test_truncated_blob_is_rejected() {
  auto bytes = encode(WifiCredentials{"net", "secret"});
  bytes.pop_back();
  TEST_ASSERT_FALSE(decodeWifi(bytes).has_value());
  TEST_ASSERT_FALSE(decodeWifi({}).has_value());
}

int main(int, char **) {
  UNITY_BEGIN();
  RUN_TEST(test_password_with_equals_and_spaces_survives);
  RUN_TEST(test_keys_are_case_insensitive_and_crlf_is_stripped);
  RUN_TEST(test_missing_ssid_is_nothing);
  RUN_TEST(test_codec_round_trip);
  RUN_TEST(test_truncated_blob_is_rejected);
  return UNITY_END();
}
