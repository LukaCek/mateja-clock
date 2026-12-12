#include <unity.h>

#include <cstddef>
#include <cstdint>

#include "JpegValidation.h"

void setUp() {}

void tearDown() {}

namespace {

const std::uint8_t kBaseline420[] = {
    0xFF, 0xD8,
    0xFF, 0xE0, 0x00, 0x04, 0x12, 0x34,
    0xFF, 0xC0, 0x00, 0x11, 0x08, 0x01, 0xE0, 0x02, 0x80, 0x03,
    0x01, 0x22, 0x00, 0x02, 0x11, 0x01, 0x03, 0x11, 0x01,
    0xFF, 0xDA,
};

jpegvalidation::Result validate(const std::uint8_t* bytes, std::size_t size,
                                jpegvalidation::JpegInfo* output = nullptr) {
  jpegvalidation::JpegInfo info;
  const jpegvalidation::Result result =
      jpegvalidation::validate(bytes, size, info);
  if (output != nullptr) {
    *output = info;
  }
  return result;
}

void testSof0ReturnsDimensionsComponentsAndSubsampling() {
  jpegvalidation::JpegInfo info;
  TEST_ASSERT_EQUAL(jpegvalidation::Result::kValid,
                    validate(kBaseline420, sizeof(kBaseline420), &info));
  TEST_ASSERT_EQUAL_UINT16(640, info.width);
  TEST_ASSERT_EQUAL_UINT16(480, info.height);
  TEST_ASSERT_EQUAL_UINT8(8, info.precision);
  TEST_ASSERT_EQUAL_UINT8(3, info.componentCount);
  TEST_ASSERT_EQUAL_UINT8(2, info.components[0].horizontalSampling);
  TEST_ASSERT_EQUAL_UINT8(2, info.components[0].verticalSampling);
  TEST_ASSERT_EQUAL(jpegvalidation::Subsampling::k420, info.subsampling);
}

void testArbitraryChunksAreSafeAndProduceTheSameInfo() {
  jpegvalidation::Validator validator;
  for (std::size_t index = 0; index < sizeof(kBaseline420); ++index) {
    const jpegvalidation::Result result =
        validator.consume(kBaseline420 + index, 1);
    if (index + 1 < 27) {
      TEST_ASSERT_EQUAL(jpegvalidation::Result::kNeedMoreData, result);
    }
  }
  TEST_ASSERT_EQUAL(jpegvalidation::Result::kValid, validator.finish());
  TEST_ASSERT_EQUAL_UINT16(640, validator.info().width);
  TEST_ASSERT_EQUAL(jpegvalidation::Subsampling::k420,
                    validator.info().subsampling);
}

void testSof1AndSof2AreNotBaseline() {
  std::uint8_t jpeg[sizeof(kBaseline420)];
  for (std::size_t index = 0; index < sizeof(jpeg); ++index) {
    jpeg[index] = kBaseline420[index];
  }
  jpeg[9] = 0xC1;
  TEST_ASSERT_EQUAL(jpegvalidation::Result::kNotBaselineJpeg,
                    validate(jpeg, sizeof(jpeg)));
  jpeg[9] = 0xC2;
  TEST_ASSERT_EQUAL(jpegvalidation::Result::kNotBaselineJpeg,
                    validate(jpeg, sizeof(jpeg)));
  TEST_ASSERT_EQUAL_STRING(
      "not_baseline_jpeg",
      jpegvalidation::resultName(jpegvalidation::Result::kNotBaselineJpeg));
}

void testOtherSofModesAreNotBaseline() {
  const std::uint8_t jpeg[] = {0xFF, 0xD8, 0xFF, 0xC9};
  TEST_ASSERT_EQUAL(jpegvalidation::Result::kNotBaselineJpeg,
                    validate(jpeg, sizeof(jpeg)));
}

void testMalformedLengthsAndSofFieldsAreRejected() {
  const std::uint8_t shortLength[] = {0xFF, 0xD8, 0xFF, 0xE0, 0x00, 0x01};
  TEST_ASSERT_EQUAL(jpegvalidation::Result::kMalformed,
                    validate(shortLength, sizeof(shortLength)));
  const std::uint8_t shortSof[] = {
      0xFF, 0xD8, 0xFF, 0xC0, 0x00, 0x03, 0x08,
  };
  TEST_ASSERT_EQUAL(jpegvalidation::Result::kMalformed,
                    validate(shortSof, sizeof(shortSof)));

  std::uint8_t badSof[sizeof(kBaseline420)];
  for (std::size_t index = 0; index < sizeof(badSof); ++index) {
    badSof[index] = kBaseline420[index];
  }
  badSof[12] = 0x10;
  TEST_ASSERT_EQUAL(jpegvalidation::Result::kMalformed,
                    validate(badSof, sizeof(badSof)));
}

void testTruncatedSegmentsAndMarkersAreRejected() {
  const std::uint8_t segment[] = {0xFF, 0xD8, 0xFF, 0xE0, 0x00, 0x05, 0x12};
  TEST_ASSERT_EQUAL(jpegvalidation::Result::kTruncated,
                    validate(segment, sizeof(segment)));
  const std::uint8_t marker[] = {0xFF, 0xD8, 0xFF};
  TEST_ASSERT_EQUAL(jpegvalidation::Result::kTruncated,
                    validate(marker, sizeof(marker)));
}

void testMissingSoiAndSofAreDistinct() {
  const std::uint8_t noSoi[] = {0x00, 0x11, 0x22};
  TEST_ASSERT_EQUAL(jpegvalidation::Result::kMissingSoi,
                    validate(noSoi, sizeof(noSoi)));
  const std::uint8_t noSof[] = {0xFF, 0xD8, 0xFF, 0xD9};
  TEST_ASSERT_EQUAL(jpegvalidation::Result::kMissingSof,
                    validate(noSof, sizeof(noSof)));
  const std::uint8_t sosFirst[] = {0xFF, 0xD8, 0xFF, 0xDA};
  TEST_ASSERT_EQUAL(jpegvalidation::Result::kMissingSof,
                    validate(sosFirst, sizeof(sosFirst)));
}

void testNullNonemptyChunkIsInvalid() {
  jpegvalidation::Validator validator;
  TEST_ASSERT_EQUAL(jpegvalidation::Result::kInvalidArgument,
                    validator.consume(nullptr, 1));
}

}  // namespace

int main(int argc, char** argv) {
  (void)argc;
  (void)argv;
  UNITY_BEGIN();
  RUN_TEST(testSof0ReturnsDimensionsComponentsAndSubsampling);
  RUN_TEST(testArbitraryChunksAreSafeAndProduceTheSameInfo);
  RUN_TEST(testSof1AndSof2AreNotBaseline);
  RUN_TEST(testOtherSofModesAreNotBaseline);
  RUN_TEST(testMalformedLengthsAndSofFieldsAreRejected);
  RUN_TEST(testTruncatedSegmentsAndMarkersAreRejected);
  RUN_TEST(testMissingSoiAndSofAreDistinct);
  RUN_TEST(testNullNonemptyChunkIsInvalid);
  return UNITY_END();
}
