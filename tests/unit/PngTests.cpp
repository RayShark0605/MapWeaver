#include "../support/ImageFixture.h"
#include "image/PngDecoder.h"
#include "http/NativeMemory.h"
#include <csetjmp>
#include "image/PngRead.h"
#include "../support/FailingAllocation.h"
#include <cstdlib>
#include <array>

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

TEST_CASE("PngRejectsDamageDimensionsAndUnsupportedPrimaryWithoutFallback")
{
    ImageFixture fixture;
    for (const auto& name : {"unsupported_cicp", "icc", "gamma", "sixteen", "apng"})
    {
        const auto bytes = ReadPng(name);
        const auto decoded = DecodePng(bytes.data(), bytes.size(), 3, 2, fixture.ledger, fixture.context, fixture.limits);
        INFO(name);
        REQUIRE_FALSE(decoded.IsSuccess());
        CHECK(decoded.GetStatus().GetCode() == StatusCode::UnsupportedInput);
    }
    for (const auto& name : {"truncated", "bad_crc", "late_color", "duplicate_color"})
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
