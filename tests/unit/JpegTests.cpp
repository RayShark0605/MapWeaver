#include "../support/ImageFixture.h"
#include "image/JpegDecoder.h"
#include "image/JpegRead.h"
#include "image/LinearImage.h"
#include "http/NativeMemory.h"
#include <algorithm>
#include <array>
#include <cmath>

using namespace mapweaver;
using namespace mapweaver::detail;
using namespace mapweaver_test;

namespace
{
std::vector<std::uint8_t> Sample(const std::string& name)
{
    std::ifstream input(std::string(MAPWEAVER_TEST_JPEG_FIXTURES) + "/" + name + ".jpg", std::ios::binary);
    REQUIRE(input.good());
    return {std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
}
std::vector<std::uint8_t> IccSample(const std::string& name)
{
    std::ifstream input(std::string(MAPWEAVER_TEST_JPEG_ICC_FIXTURES) + "/" + name, std::ios::binary);
    REQUIRE(input.good());
    return {std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
}
void CheckLinear(const RgbaImage& image, const std::size_t x, const std::size_t y, const double red, const double green, const double blue)
{
    REQUIRE(image.linear);
    const auto offset = (y * image.width + x) * 4;
    const auto& values = image.linear->pixels;
    REQUIRE(offset + 3 < values.size());
    for (const auto& sample : {std::make_pair(values[offset], red), std::make_pair(values[offset + 1], green), std::make_pair(values[offset + 2], blue)})
    {
        CHECK(std::abs(sample.first - sample.second) < 0.010);
    }
    CHECK(values[offset + 3] == 1.0f);
}
}
TEST_CASE("JpegBaselineProgressiveGrayscaleAndExifKeepEncodedGrid")
{
    ImageFixture fixture;
    for (const auto name : {"chart-progressive", "orientation-only"})
    {
        const auto bytes = Sample(name);
        const auto decoded = DecodeJpeg(bytes.data(), bytes.size(), 32, 16, fixture.ledger, fixture.context, fixture.limits);
        INFO(decoded.GetStatus().GetDiagnostic());
        REQUIRE(decoded.IsSuccess());
        const auto& image = **decoded.GetValue();
        CHECK(image.width == 32);
        CHECK(image.height == 16);
        CHECK(image.exifOrientation == (std::string(name) == "orientation-only" ? 6 : 0));
        CHECK(image.assumedSrgb);
        const auto* bottomLeft = &image.pixels[(12 * 32 + 8) * 4];
        CHECK(std::abs(bottomLeft[0] - 53) <= 3);
        CHECK(std::abs(bottomLeft[1] - 177) <= 3);
        CHECK(std::abs(bottomLeft[2] - 85) <= 3);
        for (std::size_t alpha = 3; alpha < image.pixels.size(); alpha += 4)
        {
            REQUIRE(image.pixels[alpha] == 255);
        }
    }
    const auto gray = Sample("gray");
    const auto image = DecodeJpeg(gray.data(), gray.size(), 4, 3, fixture.ledger, fixture.context, fixture.limits);
    REQUIRE(image.IsSuccess());
    const auto& pixels = (*image.GetValue())->pixels;
    CHECK(pixels[0] == 119);
    CHECK(pixels[1] == 119);
    CHECK(pixels[2] == 119);
    CHECK(pixels[3] == 255);
}
TEST_CASE("JpegRejectsDamageUnknownColorAndResourceFailuresWithoutLeases")
{
    ImageFixture fixture;
    const auto image = Sample("chart-progressive");
    const auto failure = [&](const std::vector<std::uint8_t>& bytes, const std::uint32_t width = 32, const std::uint32_t height = 16)
    {
        const auto decoded = DecodeJpeg(bytes.data(), bytes.size(), width, height, fixture.ledger, fixture.context, fixture.limits);
        REQUIRE_FALSE(decoded.IsSuccess());
        CHECK(fixture.ledger.GetUsedBytes() == 0);
        return decoded.GetStatus().GetCode();
    };
    CHECK(failure(image, 16, 32) == StatusCode::InvalidImage);
    CHECK(failure({image.begin(), image.end() - 2}) == StatusCode::InvalidImage);
    CHECK(failure(Sample("unsupported-cmyk")) == StatusCode::UnsupportedInput);
    const std::vector<std::uint8_t> icc{0xff, 0xe2, 0, 17, 'I', 'C', 'C', '_', 'P', 'R', 'O', 'F', 'I', 'L', 'E', 0, 1, 1, 0};
    auto declared = image;
    declared.insert(declared.begin() + 2, icc.begin(), icc.end());
    CHECK(failure(declared) == StatusCode::InvalidImage); // 分段标识存在，单字节不构成 ICC 头。
    fixture.limits.numIccBytes = 0;
    CHECK(failure(declared) == StatusCode::ResourceExhausted);
    auto collection = image;
    collection.insert(collection.end(), image.begin(), image.end());
    CHECK(failure(collection) == StatusCode::UnsupportedInput);
    fixture.context.stop->reason.store(StatusCode::Canceled);
    CHECK(failure(image) == StatusCode::Canceled);
    fixture.context.stop->reason.store(StatusCode::Ok);
    BudgetLedger tight(4096 + 32 * 16 * 4 + 48);
    const auto rejected = DecodeJpeg(image.data(), image.size(), 32, 16, tight, fixture.context, fixture.limits);
    CHECK(rejected.GetStatus().GetCode() == StatusCode::ResourceExhausted);
    CHECK(tight.GetUsedBytes() == 0);
}

TEST_CASE("JpegIccOrderingGrayOrientationAndLateSegments")
{
    ImageFixture fixture;
    const auto profile = IccSample("wide.icc");
    fixture.limits.numIccBytes = profile.size();
    for (const std::string name : {"rgb", "one", "late", "progressive", "orientation", "gray", "gray-uncalibrated"})
    {
        INFO(name);
        const bool gray = name == "gray" || name == "gray-uncalibrated";
        const auto bytes = IccSample(name + ".jpg");
        const auto decoded = DecodeJpeg(bytes.data(), bytes.size(), gray ? 4 : 32, gray ? 3 : 16, fixture.ledger, fixture.context, fixture.limits);
        INFO(decoded.GetStatus().GetDiagnostic());
        REQUIRE(decoded.IsSuccess());
        const auto& image = **decoded.GetValue();
        REQUIRE(image.usedIccProfile);
        CHECK_FALSE(image.assumedSrgb);
        CHECK(image.exifOrientation == (name == "orientation" ? 6 : 0));
        if (gray)
        {
            // 灰度文件的 JPEG 样本为119，合成灰度配置为 gamma=1，并非无标记 sRGB 的逆传递函数。
            CheckLinear(image, 2, 1, 119.0 / 255, 119.0 / 255, 119.0 / 255);
            const auto& original = image.pixels;
            REQUIRE(original.size() == 4 * 3 * 4);
            CHECK(original[0] == 119);
            CHECK(original[1] == 119);
            CHECK(original[2] == 119);
            CHECK(original[3] == 255);
        }
        else if (name == "orientation" || name == "progressive")
        {
            // 原 JPEG 的独立采样与 Display-P3 原色矩阵，仍按原始 32×16 网格定位。
            CheckLinear(image, 5, 5, 0.076964, 0.151494, name == "orientation" ? 0.232008 : 0.240622);
            CheckLinear(image, 20, 5, 0.777324, 0.176121, 0.152303);
        }
        else
        {
            // 分量 ID 直接为 R/G/B 的真实 JPEG：红色包含有限域外值，不能中途截成 sRGB8。
            CheckLinear(image, 5, 5, 1.22494, -0.04206, -0.01964);
            CheckLinear(image, 20, 5, 96.0 / 255, 96.0 / 255, 96.0 / 255);
        }
    }
}

TEST_CASE("JpegIccMissingDuplicateWrongChannelsStopsAndBudgets")
{
    ImageFixture fixture;
    for (const std::string name : {"missing", "duplicate", "conflicting-count", "late-duplicate", "zero-index", "bad-index", "empty", "bad-profile", "short-marker", "short-signature", "gray-in-rgb", "rgb-in-gray"})
    {
        INFO(name);
        const auto bytes = IccSample(name + ".jpg");
        const bool gray = name == "rgb-in-gray";
        const auto decoded = DecodeJpeg(bytes.data(), bytes.size(), gray ? 4 : 32, gray ? 3 : 16, fixture.ledger, fixture.context, fixture.limits);
        REQUIRE_FALSE(decoded.IsSuccess());
        CHECK(decoded.GetStatus().GetCode() == StatusCode::InvalidImage);
        CHECK(fixture.ledger.GetUsedBytes() == 0);
    }
    for (const std::string name : {"cmyk", "gray-unlabeled"})
    {
        INFO(name);
        const auto bytes = IccSample(name + ".jpg");
        CHECK(DecodeJpeg(bytes.data(), bytes.size(), name == "cmyk" ? 32 : 4, name == "cmyk" ? 16 : 3, fixture.ledger, fixture.context, fixture.limits).GetStatus().GetCode() == StatusCode::UnsupportedInput);
    }
    const auto unrelated = IccSample("unrelated.jpg");
    BudgetLedger modest(512 * 1024);
    auto limits = fixture.limits;
    limits.numIccBytes = 1;
    {
        const auto noProfile = DecodeJpeg(unrelated.data(), unrelated.size(), 32, 16, modest, fixture.context, limits);
        REQUIRE(noProfile.IsSuccess());
        CHECK_FALSE((*noProfile.GetValue())->usedIccProfile);
    }
    CHECK(modest.GetUsedBytes() == 0);
    const auto bytes = IccSample("rgb.jpg");
    const auto fullSegment = IccSample("max-segment.jpg");
    limits.numIccBytes = IccSample("large.icc").size();
    REQUIRE(limits.numIccBytes > 65519);
    {
        const auto large = DecodeJpeg(fullSegment.data(), fullSegment.size(), 32, 16, fixture.ledger, fixture.context, limits);
        REQUIRE(large.IsSuccess());
        CheckLinear(**large.GetValue(), 5, 5, 1.22494, -0.04206, -0.01964);
    }
    limits.numIccBytes--;
    CHECK(DecodeJpeg(fullSegment.data(), fullSegment.size(), 32, 16, fixture.ledger, fixture.context, limits).GetStatus().GetCode() == StatusCode::ResourceExhausted);
    CHECK(fixture.ledger.GetUsedBytes() == 0);
    limits.numIccBytes = IccSample("wide.icc").size() - 1;
    CHECK(DecodeJpeg(bytes.data(), bytes.size(), 32, 16, modest, fixture.context, limits).GetStatus().GetCode() == StatusCode::ResourceExhausted);
    limits = fixture.limits;
    limits.numTraversalNodes = 2;
    CHECK(DecodeJpeg(bytes.data(), bytes.size(), 32, 16, modest, fixture.context, limits).GetStatus().GetCode() == StatusCode::ResourceExhausted);
    CHECK(modest.GetUsedBytes() == 0);
    const auto domain = std::make_shared<NativeMemoryDomain>(modest);
    const NativeMemoryScope scope(domain);
    std::array<unsigned char, 32 * 16 * 4> pixels{};
    JpegReadState state{};
    state.bytes = bytes.data();
    state.numBytes = static_cast<unsigned long>(bytes.size());
    state.width = 32;
    state.height = 16;
    state.maxIccBytes = 65536;
    state.maxTraversalNodes = 100;
    state.pixels = pixels.data();
    state.context = &state;
    state.IsStopped = [](void* opaque) -> int { return static_cast<JpegReadState*>(opaque)->numIccPresent ? 1 : 0; };
    CHECK(ReadJpegLeaf(&state) == JpegStopped);
    CHECK(state.numIccPresent == 1);
    CHECK(modest.GetUsedBytes() == 0);
    const auto late = IccSample("late.jpg");
    JpegReadState borrowed{};
    borrowed.bytes = late.data();
    borrowed.numBytes = static_cast<unsigned long>(late.size());
    borrowed.width = 32;
    borrowed.height = 16;
    borrowed.maxIccBytes = 65536;
    borrowed.maxTraversalNodes = 100;
    borrowed.pixels = pixels.data();
    borrowed.IsStopped = [](void*) -> int { return 0; };
    REQUIRE(ReadJpegLeaf(&borrowed) == JpegOk);
    CHECK(modest.GetUsedBytes() == 0);
    REQUIRE(borrowed.numIccPresent == 3);
    const auto profile = IccSample("wide.icc");
    std::size_t position = 0;
    for (unsigned int index = 0; index < borrowed.numIccPieces; index++)
    {
        const auto& part = borrowed.icc[index];
        const auto address = reinterpret_cast<std::uintptr_t>(part.bytes);
        const auto start = reinterpret_cast<std::uintptr_t>(late.data());
        REQUIRE(address >= start);
        REQUIRE(address - start <= late.size());
        REQUIRE(part.length <= late.size() - (address - start));
        REQUIRE(part.length <= profile.size() - position);
        CHECK(std::equal(part.bytes, part.bytes + part.length, profile.data() + position));
        position += part.length;
    }
    CHECK(position == profile.size());
}
