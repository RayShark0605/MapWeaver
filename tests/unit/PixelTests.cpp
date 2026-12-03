#include "../support/ImageFixture.h"
#include "image/LinearImage.h"
#include "image/Compositor.h"
#include <cmath>
#include <limits>
#include "../support/FailingAllocation.h"

using namespace mapweaver;
using namespace mapweaver::detail;
using namespace mapweaver_test;

namespace
{
std::shared_ptr<RgbaImage> Pixel(const std::vector<std::uint8_t>& pixels, const std::uint32_t width = 1, const std::uint32_t height = 1)
{
    const auto image = std::make_shared<RgbaImage>();
    image->width = width;
    image->height = height;
    image->pixels = pixels;
    return image;
}
} // namespace

TEST_CASE("ByteSrgbDecodeMatchesAllStandardSamples")
{
    for (unsigned index = 0; index < 256; index++)
    {
        const double encoded = index / 255.0;
        const double expected = encoded <= 0.04045 ? encoded / 12.92 : std::pow((encoded + 0.055) / 1.055, 2.4);
        CAPTURE(index);
        CHECK(DecodeSrgb(static_cast<std::uint8_t>(index)) == expected);
    }
}

TEST_CASE("LinearNotEncodedBlend")
{
    ImageFixture fixture;
    const auto created = MakeLinearImage(1, 1, fixture.ledger, fixture.limits);
    REQUIRE(created.IsSuccess());
    const auto working = *created.GetValue();
    DirectGridPlan plan;
    plan.requestGrid.numColumns = 1;
    plan.requestGrid.numRows = 1;
    REQUIRE(CompositeImage(*working, *Pixel({0, 0, 0, 255}), plan, fixture.context).IsSuccess());
    REQUIRE(CompositeImage(*working, *Pixel({255, 0, 0, 128}), plan, fixture.context).IsSuccess());
    PixelOutputs outputs;
    outputs.rgbaFloat32 = true;
    outputs.whiteBackground = true;
    const auto result = BuildPixelPlanes(working, outputs, nullptr, fixture.ledger, fixture.context);
    REQUIRE(result.IsSuccess());
    const auto& planes = **result.GetValue();
    REQUIRE(planes.linear != nullptr);
    CHECK(std::abs(planes.linear->pixels[0] - 128.0 / 255.0) < 1e-6);
    CHECK(planes.linear->pixels[1] == 0.0f);
    CHECK(planes.linear->pixels[3] == 1.0f);
    CHECK(planes.rgba8 == std::vector<std::uint8_t>{188, 0, 0, 255});
    CHECK(planes.white == std::vector<std::uint8_t>{188, 0, 0, 255});
}

TEST_CASE("ProfiledLinearSamplesAreNotQuantizedOrPremultipliedAgain")
{
    ImageFixture fixture;
    const auto converted = MakeLinearImage(2, 1, fixture.ledger, fixture.limits);
    const auto composite = MakeLinearImage(2, 1, fixture.ledger, fixture.limits);
    REQUIRE(converted.IsSuccess());
    REQUIRE(composite.IsSuccess());
    const auto& input = *converted.GetValue();
    input->pixels = {0.60f, -0.02f, 0.05f, 0.50f, 0.10f, 0.25f, 0.40f, 1.0f};
    RgbaImage layer;
    layer.width = 2;
    layer.height = 1;
    layer.linear = input;
    // 同时提供故意不同的编码字节，检验已校色源绝不走原字节捷径。
    layer.pixels.assign(8, 30);
    DirectGridPlan grid;
    grid.requestGrid.numColumns = 2;
    grid.requestGrid.numRows = 1;
    grid.reverseColumns = true;
    REQUIRE(HasSourcePixelPlane(layer));
    const auto& target = *composite.GetValue();
    REQUIRE(CompositeImage(*target, layer, grid, fixture.context).IsSuccess());
    CHECK(target->pixels == std::vector<float>{0.10f, 0.25f, 0.40f, 1.0f, 0.60f, -0.02f, 0.05f, 0.50f});
    PixelOutputs outputs;
    outputs.rgbaFloat32 = true;
    const auto result = BuildPixelPlanes(target, outputs, nullptr, fixture.ledger, fixture.context);
    REQUIRE(result.IsSuccess());
    CHECK((*result.GetValue())->colorClipped);
    CHECK((*result.GetValue())->rgba8[4] == 255);
    CHECK((*result.GetValue())->rgba8[5] == 0);
    CHECK((*result.GetValue())->rgba8[7] == 128);
    CHECK((*result.GetValue())->linear->pixels[4] > (*result.GetValue())->linear->pixels[7]);
    CHECK((*result.GetValue())->linear->pixels[5] < 0.0f);
    CHECK_FALSE(ReorderImage(layer, 2, 1, grid, fixture.ledger, fixture.context).IsSuccess());
    CHECK_FALSE(BuildPixelPlanes(target, outputs, std::make_shared<RgbaImage>(layer), fixture.ledger, fixture.context).IsSuccess());
    layer.width = 3;
    CHECK_FALSE(HasSourcePixelPlane(layer));
}

TEST_CASE("WhitePlaneAndLosslessHiddenColorAreIndependent")
{
    ImageFixture fixture;
    const auto working = *MakeLinearImage(1, 1, fixture.ledger, fixture.limits).GetValue();
    DirectGridPlan plan;
    plan.requestGrid.numColumns = 1;
    plan.requestGrid.numRows = 1;
    REQUIRE(CompositeImage(*working, *Pixel({255, 0, 0, 128}), plan, fixture.context).IsSuccess());
    PixelOutputs outputs;
    outputs.rgbaFloat32 = true;
    outputs.whiteBackground = true;
    const auto result = BuildPixelPlanes(working, outputs, nullptr, fixture.ledger, fixture.context);
    REQUIRE(result.IsSuccess());
    CHECK((*result.GetValue())->rgba8 == std::vector<std::uint8_t>{255, 0, 0, 128});
    CHECK((*result.GetValue())->white == std::vector<std::uint8_t>{255, 187, 187, 255});
    CHECK(std::abs((*result.GetValue())->linear->pixels[0] - 128.0 / 255.0) < 1e-6);
    const auto empty = *MakeLinearImage(1, 1, fixture.ledger, fixture.limits).GetValue();
    const auto hidden = Pixel({10, 20, 30, 0});
    const auto exact = BuildPixelPlanes(empty, outputs, hidden, fixture.ledger, fixture.context);
    REQUIRE(exact.IsSuccess());
    CHECK((*exact.GetValue())->rgba8 == hidden->pixels);
    const auto computed = BuildPixelPlanes(empty, outputs, nullptr, fixture.ledger, fixture.context);
    REQUIRE(computed.IsSuccess());
    CHECK((*computed.GetValue())->rgba8 == std::vector<std::uint8_t>{0, 0, 0, 0});
    CHECK((*computed.GetValue())->white == std::vector<std::uint8_t>{255, 255, 255, 255});
}

TEST_CASE("DirectReorderChangesPixelsWithoutResampling")
{
    ImageFixture fixture;
    const auto source = Pixel({10, 0, 0, 255, 20, 0, 0, 255, 30, 0, 0, 255, 40, 0, 0, 255, 50, 0, 0, 255, 60, 0, 0, 255}, 3, 2);
    DirectGridPlan plan;
    plan.requestGrid.numColumns = 3;
    plan.requestGrid.numRows = 2;
    plan.swapDimensions = true;
    plan.reverseColumns = true;
    const auto reordered = ReorderImage(*source, 2, 3, plan, fixture.ledger, fixture.context);
    REQUIRE(reordered.IsSuccess());
    CHECK((*reordered.GetValue())->pixels == std::vector<std::uint8_t>{30, 0, 0, 255, 60, 0, 0, 255, 20, 0, 0, 255, 50, 0, 0, 255, 10, 0, 0, 255, 40, 0, 0, 255});
    CHECK(source->pixels[0] == 10);
}

TEST_CASE("PixelBudgetsFiniteValuesAndOutputSelection")
{
    ImageFixture fixture;
    BudgetLedger low(32);
    CHECK(MakeLinearImage(3, 2, low, fixture.limits).GetStatus().GetCode() == StatusCode::ResourceExhausted);
    CHECK(low.GetUsedBytes() == 0);
    CHECK_FALSE(MakeLinearImage(0, 1, fixture.ledger, fixture.limits).IsSuccess());
    CHECK_FALSE(MakeLinearImage(0xffffffffU, 0xffffffffU, fixture.ledger, fixture.limits).IsSuccess());
    const auto working = *MakeLinearImage(1, 1, fixture.ledger, fixture.limits).GetValue();
    PixelOutputs onlyFloat;
    onlyFloat.rgba8 = false;
    onlyFloat.rgbaFloat32 = true;
    working->pixels = {1.5f, -0.1f, 0.0f, 0.5f};
    const auto floating = BuildPixelPlanes(working, onlyFloat, nullptr, fixture.ledger, fixture.context);
    REQUIRE(floating.IsSuccess());
    CHECK((*floating.GetValue())->rgba8.empty());
    CHECK((*floating.GetValue())->linear->pixels[0] == 1.5f);
    CHECK((*floating.GetValue())->linear->pixels[1] == -0.1f);
    working->pixels[0] = std::numeric_limits<float>::quiet_NaN();
    CHECK_FALSE(BuildPixelPlanes(working, onlyFloat, nullptr, fixture.ledger, fixture.context).IsSuccess());
    working->pixels[0] = 0.0f;
    fixture.context.stop->reason.store(StatusCode::Canceled);
    CHECK(BuildPixelPlanes(working, onlyFloat, nullptr, fixture.ledger, fixture.context).GetStatus().GetCode() == StatusCode::Canceled);
}

TEST_CASE("PixelOutputAllocationFaultCannotMutateOrLeakWorkingImage")
{
    ImageFixture fixture;
    const auto working = *MakeLinearImage(1, 1, fixture.ledger, fixture.limits).GetValue();
    working->pixels = {0.5f, 0.0f, 0.0f, 0.5f};
    const auto initial = fixture.ledger.GetUsedBytes();
    PixelOutputs outputs;
    outputs.rgbaFloat32 = true;
    outputs.whiteBackground = true;
    int numRefusals = 0;
    for (int index = 0; index < 8; index++)
    {
        FailAllocationAfter(index);
        try
        {
            const auto result = BuildPixelPlanes(working, outputs, nullptr, fixture.ledger, fixture.context);
            ResetAllocationFailure();
            if (!result.IsSuccess())
            {
                numRefusals++;
            }
        }
        catch (const std::bad_alloc&)
        {
            ResetAllocationFailure();
            numRefusals++;
        }
        CHECK(fixture.ledger.GetUsedBytes() == initial);
        CHECK(working->pixels == std::vector<float>{0.5f, 0.0f, 0.0f, 0.5f});
    }
    CHECK(numRefusals > 0);
}

TEST_CASE("PixelCpuCancellationAndOutputDeadlinePreserveStopReason")
{
    ImageFixture fixture;
    const auto working = *MakeLinearImage(1, 1, fixture.ledger, fixture.limits).GetValue();
    const auto source = Pixel({255, 0, 0, 128});
    DirectGridPlan plan;
    plan.requestGrid.numColumns = 1;
    plan.requestGrid.numRows = 1;
    fixture.context.stop->reason.store(StatusCode::Canceled);
    fixture.context.deadline = std::chrono::steady_clock::now() - std::chrono::seconds(1);
    CHECK(CompositeImage(*working, *source, plan, fixture.context).GetCode() == StatusCode::Canceled);
    CHECK(working->pixels == std::vector<float>{0.0f, 0.0f, 0.0f, 0.0f});
    fixture.context.stop->reason.store(StatusCode::Ok);
    const auto before = fixture.ledger.GetUsedBytes();
    CHECK(BuildPixelPlanes(working, PixelOutputs(), nullptr, fixture.ledger, fixture.context).GetStatus().GetCode() == StatusCode::DeadlineExceeded);
    CHECK(fixture.ledger.GetUsedBytes() == before);
}
