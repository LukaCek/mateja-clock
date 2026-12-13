#include <unity.h>

#include <cstdio>
#include <cstring>

#include "ImmichConfig.h"

namespace {

immichconfig::Config parse(const char* text) {
  return immichconfig::Parse(text, std::strlen(text));
}

void testValidUploaderConfig() {
  const immichconfig::Config config = parse(
      "{\"version\":1,\"base_url\":\"https://photos.example.com:8443\","
      "\"api_key\":\"secret-value\",\"album\":\"Mateja CLK\"}");
  TEST_ASSERT_TRUE(config.valid);
  TEST_ASSERT_EQUAL_UINT(1, config.version);
  TEST_ASSERT_EQUAL_STRING("https://photos.example.com:8443", config.baseUrl);
  TEST_ASSERT_EQUAL_STRING("secret-value", config.apiKey);
  TEST_ASSERT_EQUAL_STRING("Mateja CLK", config.album);
}

void testOrderWhitespaceAndUnknownValuesAllowed() {
  const immichconfig::Config config = parse(
      " { \"unknown\" : [true, null, {\"n\":-1.5e2}], "
      "\"album\":\"Mateja CLK\", \"api_key\":\"key\", "
      "\"base_url\":\"https://host\", \"version\":1 } \n");
  TEST_ASSERT_TRUE(config.valid);
}

void testRequiredFieldsAndExactConstantsEnforced() {
  TEST_ASSERT_FALSE(parse(
      "{\"version\":1,\"base_url\":\"https://host\","
      "\"api_key\":\"key\"}").valid);
  TEST_ASSERT_FALSE(parse(
      "{\"version\":2,\"base_url\":\"https://host\","
      "\"api_key\":\"key\",\"album\":\"Mateja CLK\"}").valid);
  TEST_ASSERT_FALSE(parse(
      "{\"version\":1,\"base_url\":\"https://host\","
      "\"api_key\":\"key\",\"album\":\"Other\"}").valid);
}

void testHttpsAuthorityOnlyEnforced() {
  const char* invalidUrls[] = {
      "http://host", "https://", "https://host/", "https://host/path",
      "https://host?q=1", "https://host#fragment", "https://user@host",
      "https://host:", "https://host:0", "https://host:65536",
      "https://host:bad", "https://[::1]"};
  char json[256];
  for (std::size_t index = 0;
       index < sizeof(invalidUrls) / sizeof(invalidUrls[0]); ++index) {
    std::snprintf(json, sizeof(json),
                  "{\"version\":1,\"base_url\":\"%s\","
                  "\"api_key\":\"key\",\"album\":\"Mateja CLK\"}",
                  invalidUrls[index]);
    TEST_ASSERT_FALSE_MESSAGE(parse(json).valid, invalidUrls[index]);
  }
}

void testApiKeyMustBeNonemptyAndContainNoWhitespaceOrControls() {
  TEST_ASSERT_FALSE(parse(
      "{\"version\":1,\"base_url\":\"https://host\",\"api_key\":\"\","
      "\"album\":\"Mateja CLK\"}").valid);
  TEST_ASSERT_FALSE(parse(
      "{\"version\":1,\"base_url\":\"https://host\","
      "\"api_key\":\"two words\",\"album\":\"Mateja CLK\"}").valid);
  TEST_ASSERT_FALSE(parse(
      "{\"version\":1,\"base_url\":\"https://host\","
      "\"api_key\":\"key\\nvalue\",\"album\":\"Mateja CLK\"}").valid);
}

void testDuplicateFieldsRejected() {
  TEST_ASSERT_FALSE(parse(
      "{\"version\":1,\"version\":1,\"base_url\":\"https://host\","
      "\"api_key\":\"key\",\"album\":\"Mateja CLK\"}").valid);
  TEST_ASSERT_FALSE(parse(
      "{\"version\":1,\"base_url\":\"https://host\","
      "\"api_key\":\"key\",\"album\":\"Mateja CLK\","
      "\"extra\":1,\"extra\":2}").valid);
  TEST_ASSERT_FALSE(parse(
      "{\"version\":1,\"base_url\":\"https://host\","
      "\"api_key\":\"key\",\"album\":\"Mateja CLK\","
      "\"extra\":1,\"ex\\u0074ra\":2}").valid);
}

void testMalformedAndTrailingInputRejected() {
  TEST_ASSERT_FALSE(parse("[]").valid);
  TEST_ASSERT_FALSE(parse(
      "{\"version\":1,\"base_url\":\"https://host\","
      "\"api_key\":null,\"album\":\"Mateja CLK\"}").valid);
  TEST_ASSERT_FALSE(parse(
      "{\"version\":1,\"base_url\":\"https://host\","
      "\"api_key\":\"key\",\"album\":\"Mateja CLK\"}x").valid);
  TEST_ASSERT_FALSE(parse(
      "{\"version\":1,\"base_url\":\"https://host\","
      "\"api_key\":\"key\",\"album\":\"Mateja CLK\","
      "\"unknown\":[1,]}").valid);
}

void testFieldAndDocumentBoundsEnforced() {
  char key[immichconfig::kMaxApiKeyBytes + 1];
  std::memset(key, 'a', sizeof(key));
  key[sizeof(key) - 1] = '\0';
  char json[512];
  std::snprintf(json, sizeof(json),
                "{\"version\":1,\"base_url\":\"https://host\","
                "\"api_key\":\"%s\",\"album\":\"Mateja CLK\"}", key);
  TEST_ASSERT_FALSE(parse(json).valid);
  TEST_ASSERT_FALSE(immichconfig::Parse(nullptr, 1).valid);
  TEST_ASSERT_FALSE(immichconfig::Parse("", 0).valid);
  TEST_ASSERT_FALSE(
      immichconfig::Parse("{}", immichconfig::kMaxConfigBytes + 1).valid);
}

void testPortalPinsAlbumIdentity() {
  auto c = parse(R"({"version":1,"base_url":"https://host","api_key":"test","album":"Izlet","album_id":"12345678-1234-1234-abcd-123456789012"})");
  TEST_ASSERT_TRUE(c.valid);
  TEST_ASSERT_EQUAL_STRING("Izlet", c.album);
  TEST_ASSERT_FALSE(c.publicRoots);
  auto other = parse(R"({"version":1,"base_url":"https://host","api_key":"test","album":"Izlet","album_id":"12345678-1234-1234-abcd-123456789012","trust":"bundle"})");
  TEST_ASSERT_TRUE(other.valid && other.publicRoots);
  TEST_ASSERT_FALSE(immichconfig::validAlbumId("../assets"));
  TEST_ASSERT_FALSE(parse(R"({"version":1,"base_url":"https://host","api_key":"test","album":"Mateja CLK","album_id":"bad"})").valid);
}
}  // namespace

int main(int argc, char** argv) {
  (void)argc;
  (void)argv;
  UNITY_BEGIN();
  RUN_TEST(testValidUploaderConfig);
  RUN_TEST(testPortalPinsAlbumIdentity);
  RUN_TEST(testOrderWhitespaceAndUnknownValuesAllowed);
  RUN_TEST(testRequiredFieldsAndExactConstantsEnforced);
  RUN_TEST(testHttpsAuthorityOnlyEnforced);
  RUN_TEST(testApiKeyMustBeNonemptyAndContainNoWhitespaceOrControls);
  RUN_TEST(testDuplicateFieldsRejected);
  RUN_TEST(testMalformedAndTrailingInputRejected);
  RUN_TEST(testFieldAndDocumentBoundsEnforced);
  return UNITY_END();
}
