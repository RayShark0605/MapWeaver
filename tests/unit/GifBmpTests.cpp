#include "../support/ImageFixture.h"
#include "image/GifBmpDecoder.h"
#include <algorithm>

using namespace mapweaver;
using namespace mapweaver::detail;
using namespace mapweaver_test;

namespace
{
using Bytes = std::vector<std::uint8_t>;

Bytes ReadSample(const char* name)
{
    std::ifstream stream(std::string(MAPWEAVER_TEST_GIF_BMP_FIXTURES) + "/" + name, std::ios::binary);
    REQUIRE(stream.good());
    return {std::istreambuf_iterator<char>(stream), std::istreambuf_iterator<char>()};
}

void WriteWord(Bytes& bytes, const std::size_t offset, const std::uint32_t value)
{
    for (std::size_t index = 0; index < 4; index++)
    {
        bytes[offset + index] = static_cast<std::uint8_t>(value >> (index * 8));
    }
}
}

TEST_CASE("BmpTableAndPaddingAreNotAlpha")
{
    ImageFixture fixture;
    const auto decode = [&](const Bytes& image)
    {
        return DecodeBmp(image.data(), image.size(), 17, 9, fixture.ledger, fixture.context, fixture.limits);
    };
    SECTION("Bottom-up RGB565 with table or interstitial bytes keeps all original pixels")
    {
        const auto original = ReadSample("masks16.bmp");
        const auto reference = decode(original);
        REQUIRE(reference.IsSuccess());
        for (const std::uint32_t colors : {0u, 1u})
        {
            // 非黑 RGBQUAD，同时也是无表时的普通间隔；它不是该 16 位网格的第四个掩码。
            Bytes bytes = original;
            bytes.insert(bytes.begin() + 66, {142, 75, 30, 0});
            WriteWord(bytes, 2, static_cast<std::uint32_t>(bytes.size()));
            WriteWord(bytes, 10, 70);
            WriteWord(bytes, 46, colors);
            const auto unchanged = bytes;
            const auto result = decode(bytes);
            CAPTURE(colors);
            INFO(result.GetStatus().GetDiagnostic());
            CHECK(result.IsSuccess());
            if (result.IsSuccess())
            {
                CHECK((*result.GetValue())->pixels == (*reference.GetValue())->pixels);
            }
            CHECK(bytes == unchanged);
        }
    }
    SECTION("A green optimization color that looks exactly like an alpha mask stays a color")
    {
        // 已知的从上到下 R,A,B,G 影像：三个 RGB 掩码后，有色表时绝不读 alpha；
        // 没有色表时保留旧式的第四个合法 alpha 掩码。两者图像正文完全相同。
        const auto original = ReadSample("alpha32.bmp");
        const auto reference = decode(original);
        REQUIRE(reference.IsSuccess());
        Bytes bytes = original;
        bytes.erase(bytes.begin() + 70, bytes.begin() + 122);
        WriteWord(bytes, 2, static_cast<std::uint32_t>(bytes.size()));
        WriteWord(bytes, 10, 70);
        WriteWord(bytes, 14, 40);
        for (const bool hasColorTable : {false, true})
        {
            WriteWord(bytes, 30, 3);
            WriteWord(bytes, 46, hasColorTable ? 1 : 0);
            const auto result = decode(bytes);
            REQUIRE(result.IsSuccess());
            auto expected = (*reference.GetValue())->pixels;
            if (hasColorTable)
            {
                for (std::size_t index = 3; index < expected.size(); index += 4)
                {
                    expected[index] = 255;
                }
            }
            CHECK((*result.GetValue())->pixels == expected);
        }
        WriteWord(bytes, 30, 6);
        WriteWord(bytes, 46, 0);
        const auto explicitAlpha = decode(bytes);
        REQUIRE(explicitAlpha.IsSuccess());
        CHECK((*explicitAlpha.GetValue())->pixels == (*reference.GetValue())->pixels);
    }
    SECTION("A declared table must fit and the compatibility view cannot bypass the byte budget")
    {
        const auto table = ReadSample("table32.bmp");
        Bytes incomplete = table;
        WriteWord(incomplete, 46, 2); // 实际只有一个 RGBQUAD，不借用第一行像素凑第二个。
        const auto invalid = decode(incomplete);
        CHECK(invalid.GetStatus().GetCode() == StatusCode::InvalidImage);
        CHECK(invalid.GetValue() == nullptr);

        const auto atBudget = [&](const Bytes& image, const std::uint64_t limit)
        {
            BudgetLedger ledger(limit);
            StatusCode code;
            {
                const auto result = DecodeBmp(image.data(), image.size(), 17, 9, ledger, fixture.context, fixture.limits);
                code = result.GetStatus().GetCode();
                if (!result.IsSuccess())
                {
                    CHECK(result.GetValue() == nullptr);
                }
            }
            CHECK(ledger.GetUsedBytes() == 0);
            return code;
        };
        const auto ordinary = ReadSample("alpha32.bmp");
        std::uint64_t insufficient = 0, sufficient = fixture.limits.numTotalBytes;
        REQUIRE(atBudget(ordinary, sufficient) == StatusCode::Ok);
        REQUIRE(atBudget(table, sufficient) == StatusCode::Ok);
        // 按当前固定解码器测出同尺寸无需适配时的最小预算，不把后端结构体大小硬编码进测试。
        while (sufficient - insufficient > 1)
        {
            const auto limit = insufficient + (sufficient - insufficient) / 2;
            if (atBudget(ordinary, limit) == StatusCode::Ok)
            {
                sufficient = limit;
            }
            else
            {
                insufficient = limit;
            }
        }
        CHECK(atBudget(table, sufficient) == StatusCode::ResourceExhausted);
    }
}

TEST_CASE("GifStructuralTraversalHonorsBudget")
{
    const auto bytes = ReadSample("animated.gif");
    ImageFixture fixture;
    // 正常两帧：应用扩展及两个子块，图形控制扩展，两个图块及 5+17 个数据子块，文件尾。
    // 终止子块只是分隔符。后续帧虽不播放，仍须限额检查其物理结构。
    for (const std::uint32_t limit : {29u, 28u, 10u})
    {
        fixture.limits.numTraversalNodes = limit;
        const auto result = DecodeGif(bytes.data(), bytes.size(), 17, 9, fixture.ledger, fixture.context, fixture.limits);
        CAPTURE(limit);
        if (limit == 29)
        {
            REQUIRE(result.IsSuccess());
            CHECK((*result.GetValue())->isStaticPreview);
        }
        else
        {
            CHECK(result.GetStatus().GetCode() == StatusCode::ResourceExhausted);
        }
    }
    CHECK(fixture.ledger.GetUsedBytes() == 0);
}
