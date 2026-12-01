#include "../support/ImageFixture.h"
#include "image/PngDecoder.h"
#include "image/LinearImage.h"
#include "http/NativeMemory.h"
#include <csetjmp>
#include "image/PngRead.h"
#include "../support/FailingAllocation.h"
#include <cstdlib>
#include <array>
#include <cmath>

using namespace mapweaver;
using namespace mapweaver::detail;
using namespace mapweaver_test;

TEST_CASE("PngNativeAllocationMeetsJumpBufferAlignment")
{
    ImageFixture fixture;
    const auto domain = std::make_shared<NativeMemoryDomain>(fixture.ledger);
    const NativeMemoryScope scope(domain);
    for (const auto numBytes : {1U, 33U, 512U, 2048U})
    {
        void* const memory = AllocateNativeBytes(numBytes);
        REQUIRE(memory != nullptr);
        CHECK(reinterpret_cast<std::uintptr_t>(memory) % alignof(jmp_buf) == 0);
        FreeNativeBytes(memory);
    }
    CHECK(fixture.ledger.GetUsedBytes() == 0);
}

TEST_CASE("PngStaticRgbRgbaAndColorPriority")
{
    ImageFixture fixture;
    const std::vector<std::uint8_t> expected{255, 0, 0, 128, 0, 255, 0, 255, 10, 20, 30, 0, 0, 0, 255, 255, 255, 255, 255, 255, 0, 0, 0, 255};
    for (const auto& name : {"rgba", "adam7", "srgb", "cicp", "unknown_ancillary"})
    {
        const auto bytes = ReadPng(name);
        const auto decoded = DecodePng(bytes.data(), bytes.size(), 3, 2, fixture.ledger, fixture.context, fixture.limits);
        INFO(name);
        REQUIRE(decoded.IsSuccess());
        CHECK((*decoded.GetValue())->pixels == expected);
        CHECK((*decoded.GetValue())->width == 3);
        CHECK((*decoded.GetValue())->height == 2);
        CHECK((*decoded.GetValue())->assumedSrgb == (std::string(name) == "rgba" || std::string(name) == "adam7" || std::string(name) == "unknown_ancillary"));
    }
    for (const auto& name : {"rgb", "trns"})
    {
        const auto bytes = ReadPng(name);
        const auto decoded = DecodePng(bytes.data(), bytes.size(), 3, 2, fixture.ledger, fixture.context, fixture.limits);
        REQUIRE(decoded.IsSuccess());
        const auto& pixels = (*decoded.GetValue())->pixels;
        CHECK(pixels[0] == 1);
        CHECK(pixels[3] == 255);
        CHECK(pixels[4] == 4);
        CHECK(pixels[7] == (std::string(name) == "trns" ? 0 : 255));
        CHECK(pixels[23] == 255);
    }
    for (const auto& name : {"gray", "palette"})
    {
        INFO(name);
        const auto bytes = ReadPng(name);
        const auto decoded = DecodePng(bytes.data(), bytes.size(), 3, 2, fixture.ledger, fixture.context, fixture.limits);
        REQUIRE(decoded.IsSuccess());
        const auto& pixels = (*decoded.GetValue())->pixels;
        for (std::size_t index = 0; index < 6; index++)
        {
            CHECK(pixels[index * 4] == (std::string(name) == "palette" ? 255 : 0));
            CHECK(pixels[index * 4 + 1] == 0);
            CHECK(pixels[index * 4 + 2] == 0);
            CHECK(pixels[index * 4 + 3] == 255);
        }
    }
    const std::vector<std::uint8_t> indexedPixels{255, 0, 0, 128, 10, 20, 30, 0, 255, 0, 0, 128, 10, 20, 30, 0, 10, 20, 30, 0, 255, 0, 0, 128};
    for (const auto& name : {"palette1", "palette2", "palette4", "palette_adam7"})
    {
        INFO(name);
        const auto bytes = ReadPng(name);
        const auto decoded = DecodePng(bytes.data(), bytes.size(), 3, 2, fixture.ledger, fixture.context, fixture.limits);
        REQUIRE(decoded.IsSuccess());
        CHECK((*decoded.GetValue())->pixels == indexedPixels);
    }
    for (const auto depth : {1, 2, 4})
    {
        const auto bytes = ReadPng("gray" + std::to_string(depth));
        const auto decoded = DecodePng(bytes.data(), bytes.size(), 3, 2, fixture.ledger, fixture.context, fixture.limits);
        REQUIRE(decoded.IsSuccess());
        const auto& pixels = (*decoded.GetValue())->pixels;
        const std::array<int, 6> gray{{0, 255 / ((1 << depth) - 1), 255, 255 / ((1 << depth) - 1), 0, 255}};
        for (std::size_t index = 0; index < gray.size(); index++)
        {
            CHECK(pixels[index * 4] == gray[index]);
            CHECK(pixels[index * 4 + 1] == gray[index]);
            CHECK(pixels[index * 4 + 2] == gray[index]);
            CHECK(pixels[index * 4 + 3] == 255);
        }
    }
    const auto grayAlpha = ReadPng("gray_alpha");
    const auto expanded = DecodePng(grayAlpha.data(), grayAlpha.size(), 3, 2, fixture.ledger, fixture.context, fixture.limits);
    REQUIRE(expanded.IsSuccess());
    const std::vector<std::uint8_t> expectedGrayAlpha{10, 10, 10, 0, 20, 20, 20, 128, 30, 30, 30, 255, 40, 40, 40, 0, 50, 50, 50, 64, 60, 60, 60, 255};
    CHECK((*expanded.GetValue())->pixels == expectedGrayAlpha);
}

TEST_CASE("PngIccSourcePrecisionPriorityAndBudget")
{
    ImageFixture fixture;
    for (const auto& name : {"png-red", "png-primary-icc-srgb", "png-preview", "png-gray-16", "png-rgb-16", "png-index-icc", "sixteen", "png-priority"})
    {
        const auto bytes = ReadPng(name);
        INFO(name);
        REQUIRE(!bytes.empty());
        {
            const auto result = DecodePng(bytes.data(), bytes.size(), 3, 2, fixture.ledger, fixture.context, fixture.limits);
            REQUIRE(result.IsSuccess());
            const auto& image = **result.GetValue();
            const std::string kind = name;
            CHECK(image.isStaticPreview == (kind == "png-preview"));
            CHECK(image.usedIccProfile == (kind != "sixteen" && kind != "png-priority"));
            CHECK(image.assumedSrgb == (kind == "sixteen"));
            if (kind == "png-priority")
            {
                CHECK_FALSE(image.linear);
                CHECK(image.pixels[0] == 255);
                CHECK(image.pixels[3] == 128);
            }
            else
            {
                REQUIRE(image.linear);
                const auto& samples = image.linear->pixels;
                REQUIRE(samples.size() == 24);
                if (kind == "sixteen")
                {
                    const auto reference = [](const unsigned value) { return std::pow((value / 65535.0 + 0.055) / 1.055, 2.4) * (32768.0 / 65535); };
                    CHECK(std::abs(samples[0] - reference(32768)) < 0.0000002);
                    CHECK(std::abs(samples[4] - reference(32769)) < 0.0000002);
                    CHECK(samples[4] > samples[0]);
                    CHECK(std::abs(samples[3] - 32768.0 / 65535) < 0.000001);
                }
                else if (kind == "png-gray-16")
                {
                    CHECK(std::abs(samples[0] - 32768.0 / 65535) < 0.0003);
                    CHECK(std::abs(samples[4] - samples[0] - 1.0 / 65535) < 0.0000002);
                    CHECK(samples[3] == 1.0f);
                }
                else
                {
                    const auto alpha = kind == "png-rgb-16" ? 1.0 : 128.0 / 255;
                    CHECK(std::abs(samples[0] - 1.22494 * alpha) < 0.0005);
                    CHECK(samples[0] > samples[3]);
                    CHECK(samples[1] < 0.0f);
                    CHECK(samples[2] < 0.0f);
                    CHECK(std::abs(samples[3] - alpha) < 0.000001);
                    if (kind == "png-index-icc")
                    {
                        CHECK(samples[4] < 0.0f);
                        CHECK(samples[5] > samples[7]);
                    }
                }
            }
        }
        CHECK(fixture.ledger.GetUsedBytes() == 0);
    }
    const auto input = ReadPng("png-gray-16");
    auto limits = fixture.limits;
    limits.numIccBytes = 132;
    CHECK(DecodePng(input.data(), input.size(), 3, 2, fixture.ledger, fixture.context, limits).GetStatus().GetCode() == StatusCode::ResourceExhausted);
    CHECK(fixture.ledger.GetUsedBytes() == 0);
}

TEST_CASE("PngRejectsDamageDimensionsAndUnsupportedPrimaryWithoutFallback")
{
    ImageFixture fixture;
    for (const auto& name : {"unsupported_cicp", "gamma", "png-hdr-priority"})
    {
        const auto bytes = ReadPng(name);
        const auto decoded = DecodePng(bytes.data(), bytes.size(), 3, 2, fixture.ledger, fixture.context, fixture.limits);
        INFO(name);
        REQUIRE_FALSE(decoded.IsSuccess());
        CHECK(decoded.GetStatus().GetCode() == StatusCode::UnsupportedInput);
    }
    for (const auto& name : {"truncated", "bad_crc", "late_color", "duplicate_color", "apng", "icc", "png-bad-primary", "png-wrong-model", "png-trailing-profile", "png-two-profiles"})
    {
        const auto bytes = ReadPng(name);
        const auto decoded = DecodePng(bytes.data(), bytes.size(), 3, 2, fixture.ledger, fixture.context, fixture.limits);
        INFO(name);
        REQUIRE_FALSE(decoded.IsSuccess());
        CHECK(decoded.GetStatus().GetCode() == StatusCode::InvalidImage);
    }
    const auto bytes = ReadPng("rgba");
    CHECK_FALSE(DecodePng(bytes.data(), bytes.size(), 2, 3, fixture.ledger, fixture.context, fixture.limits).IsSuccess());
}

TEST_CASE("ApngPreviewUsesTheIdatDefaultEvenWhenExcludedFromAnimation")
{
    ImageFixture fixture;
    for (const std::string name : {"apng_included", "apng_control_after_frame", "apng_poster", "apng_large"})
    {
        const auto bytes = ReadPng(name);
        REQUIRE(!bytes.empty());
        auto limits = fixture.limits;
        limits.numIccBytes = 8;
        BudgetLedger budget(131072);
        {
            const auto decoded = DecodePng(bytes.data(), bytes.size(), 3, 2, budget, fixture.context, limits);
            INFO(name);
            REQUIRE(decoded.IsSuccess());
            const auto& image = **decoded.GetValue();
            REQUIRE(image.isStaticPreview);
            REQUIRE(image.width == 3);
            REQUIRE(image.height == 2);
            const bool included = name == "apng_included" || name == "apng_control_after_frame";
            const std::array<std::uint8_t, 4> expected = included ? std::array<std::uint8_t, 4>{{203, 39, 62, 255}} : std::array<std::uint8_t, 4>{{22, 88, 194, 128}};
            REQUIRE(image.pixels.size() == 24);
            for (std::size_t pixel = 0; pixel < image.pixels.size(); pixel++)
            {
                CHECK(image.pixels[pixel] == expected[pixel % 4]);
            }
        }
        CHECK(budget.GetUsedBytes() == 0);
        CHECK(DecodePng(bytes.data(), bytes.size(), 2, 2, budget, fixture.context, limits).GetStatus().GetCode() == StatusCode::InvalidImage);
    }
    const auto regular = ReadPng("rgba");
    const auto decoded = DecodePng(regular.data(), regular.size(), 3, 2, fixture.ledger, fixture.context, fixture.limits);
    REQUIRE(decoded.IsSuccess());
    CHECK_FALSE((*decoded.GetValue())->isStaticPreview);
}
TEST_CASE("ApngPreviewValidatesCountsRectanglesOrderingAndEveryAnimationCrc")
{
    ImageFixture fixture;
    for (const std::string detail : {"frame_count", "zero_frames", "duplicate_control", "late_control", "missing_control", "invalid_fc_length", "gap", "duplicate_seq", "orphan_data", "default_extra_data", "missing_frame_data", "empty_frame_data", "invalid_zlib_header", "outside_canvas", "huge_offset", "zero_width", "bad_default_extent", "bad_blend", "bad_disposal", "extra_idat", "crc_acTL", "crc_fcTL", "crc_fdAT", "crc_IDAT"})
    {
        const auto bytes = ReadPng("apng_bad_" + detail);
        REQUIRE(!bytes.empty());
        const auto result = DecodePng(bytes.data(), bytes.size(), 3, 2, fixture.ledger, fixture.context, fixture.limits);
        INFO(detail);
        REQUIRE_FALSE(result.IsSuccess());
        CHECK(result.GetStatus().GetCode() == StatusCode::InvalidImage);
        CHECK(fixture.ledger.GetUsedBytes() == 0);
    }
}
TEST_CASE("ApngFrameInspectionIsCancelableAndHonorsInputBudget")
{
    ImageFixture fixture;
    const auto bytes = ReadPng("apng_large");
    REQUIRE(bytes.size() > 140000);
    auto limits = fixture.limits;
    limits.numImageBodyBytes = bytes.size() - 1;
    CHECK(DecodePng(bytes.data(), bytes.size(), 3, 2, fixture.ledger, fixture.context, limits).GetStatus().GetCode() == StatusCode::ResourceExhausted);
    CHECK(fixture.ledger.GetUsedBytes() == 0);
    limits = fixture.limits;
    const auto poster = ReadPng("apng_poster");
    for (const unsigned nodes : {1U, 2U, 7U})
    {
        limits.numTraversalNodes = nodes;
        CHECK(DecodePng(poster.data(), poster.size(), 3, 2, fixture.ledger, fixture.context, limits).GetStatus().GetCode() == StatusCode::ResourceExhausted);
        CHECK(fixture.ledger.GetUsedBytes() == 0);
    }
    limits.numTraversalNodes = 8;
    CHECK(DecodePng(poster.data(), poster.size(), 3, 2, fixture.ledger, fixture.context, limits).IsSuccess());
    limits.numTraversalNodes = 1;
    const auto plain = ReadPng("srgb");
    CHECK(DecodePng(plain.data(), plain.size(), 3, 2, fixture.ledger, fixture.context, limits).IsSuccess());
    unsigned checks = 0;
    PngReadState state{};
    state.bytes = bytes.data();
    state.numBytes = bytes.size();
    state.width = 3;
    state.height = 2;
    state.numTraversalNodes = fixture.limits.numTraversalNodes;
    state.context = &checks;
    state.IsStopped = [](void* counter) -> int
    {
        auto& calls = *static_cast<unsigned*>(counter);
        calls++;
        return calls >= 9;
    };
    state.Allocate = std::malloc;
    state.Free = std::free;
    CHECK(ReadPngLeaf(&state, 8) == 4);
    CHECK(checks == 9);
    CHECK(state.png == nullptr);
    CHECK_FALSE(state.isStaticPreview);
}

TEST_CASE("PngBudgetStopAndNativeFailureReturnAllLeases")
{
    ImageFixture fixture;
    const auto bytes = ReadPng("adam7");
    BudgetLedger low(2048);
    CHECK(DecodePng(bytes.data(), bytes.size(), 3, 2, low, fixture.context, fixture.limits).GetStatus().GetCode() == StatusCode::ResourceExhausted);
    CHECK(low.GetUsedBytes() == 0);
    int numNativeRefusals = 0;
    for (const auto numBytes : {4500U, 6000U, 12000U, 40000U})
    {
        BudgetLedger nativeLimit(numBytes);
        {
            const auto decoded = DecodePng(bytes.data(), bytes.size(), 3, 2, nativeLimit, fixture.context, fixture.limits);
            if (!decoded.IsSuccess())
            {
                CHECK(decoded.GetStatus().GetCode() == StatusCode::ResourceExhausted);
                numNativeRefusals++;
            }
        }
        CHECK(nativeLimit.GetUsedBytes() == 0);
    }
    CHECK(numNativeRefusals >= 2);
    fixture.context.stop->reason.store(StatusCode::Canceled);
    CHECK(DecodePng(bytes.data(), bytes.size(), 3, 2, fixture.ledger, fixture.context, fixture.limits).GetStatus().GetCode() == StatusCode::Canceled);
    CHECK(fixture.ledger.GetUsedBytes() == 0);
    fixture.context.stop->reason.store(StatusCode::Ok);
    {
        const auto decoded = DecodePng(bytes.data(), bytes.size(), 3, 2, fixture.ledger, fixture.context, fixture.limits);
        REQUIRE(decoded.IsSuccess());
        CHECK(fixture.ledger.GetUsedBytes() >= 24);
    }
    CHECK(fixture.ledger.GetUsedBytes() == 0);
}

namespace
{
struct LeafStop
{
    bool stopped = false;
    int numLive = 0;
};
thread_local LeafStop* leafStop = nullptr;
void* LeafAllocate(const std::size_t numBytes)
{
    void* const memory = std::malloc(numBytes);
    if (memory != nullptr)
    {
        leafStop->numLive++;
        if (numBytes >= 4096)
        {
            leafStop->stopped = true;
        }
    }
    return memory;
}
void LeafFree(void* memory)
{
    if (memory != nullptr)
    {
        leafStop->numLive--;
    }
    std::free(memory);
}
int LeafIsStopped(void* context)
{
    return static_cast<LeafStop*>(context)->stopped ? 1 : 0;
}
} // namespace

TEST_CASE("PngActualLeafStopAndAllocationFaultsReleaseOwnership")
{
    ImageFixture fixture;
    const auto bytes = ReadPng("adam7");
    std::vector<std::uint8_t> pixels(24);
    LeafStop stop;
    leafStop = &stop;
    PngReadState state{};
    state.bytes = bytes.data();
    state.numBytes = bytes.size();
    state.pixels = pixels.data();
    state.width = 3;
    state.height = 2;
    state.context = &stop;
    state.IsStopped = LeafIsStopped;
    state.Allocate = LeafAllocate;
    state.Free = LeafFree;
    const auto leafResult = ReadPngLeaf(&state, 16 * 1024 * 1024);
    leafStop = nullptr;
    CHECK(stop.stopped);
    CHECK(leafResult == 4);
    CHECK(stop.numLive == 0);
    int numRefusals = 0;
    for (int index = 0; index < 30; index++)
    {
        FailAllocationAfter(index);
        try
        {
            const auto result = DecodePng(bytes.data(), bytes.size(), 3, 2, fixture.ledger, fixture.context, fixture.limits);
            ResetAllocationFailure();
            if (!result.IsSuccess())
            {
                CHECK(result.GetStatus().GetCode() == StatusCode::ResourceExhausted);
                numRefusals++;
            }
        }
        catch (const std::bad_alloc&)
        {
            ResetAllocationFailure();
            numRefusals++;
        }
        CHECK(fixture.ledger.GetUsedBytes() == 0);
    }
    CHECK(numRefusals > 0);
}
