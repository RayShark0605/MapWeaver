#include "../support/ImageFixture.h"
#include "image/ExifRead.h"
#include "image/WebpDecoder.h"
#include <algorithm>
#include <array>
#include <cstring>

using namespace mapweaver;
using namespace mapweaver::detail;
using namespace mapweaver_test;

namespace
{
using Bytes = std::vector<std::uint8_t>;
void Number(Bytes& target, const std::uint32_t value, const unsigned int width, const bool little)
{
    for (unsigned int index = 0; index < width; index++)
    {
        const auto shift = 8 * (little ? index : width - 1 - index);
        target.push_back(static_cast<std::uint8_t>((value >> shift) & 255));
    }
}
void Tag(Bytes& target, const std::uint16_t key, const std::uint16_t type, const std::uint32_t count, const std::uint32_t value, const bool little)
{
    Number(target, key, 2, little);
    Number(target, type, 2, little);
    Number(target, count, 4, little);
    if (type == 3 && count == 1)
    {
        Number(target, value, 2, little);
        Number(target, 0, 2, little);
    }
    else
    {
        Number(target, value, 4, little);
    }
}
Bytes Exif(const std::vector<unsigned int>& directions, const bool little = true, const int color = -1, const bool thumbnail = false)
{
    const std::uint8_t endian = little ? 'I' : 'M';
    Bytes bytes{endian, endian};
    Number(bytes, 42, 2, little);
    Number(bytes, 8, 4, little);
    const auto numEntries = static_cast<unsigned int>(directions.size()) + (color < 0 ? 0u : 1u);
    Number(bytes, numEntries, 2, little);
    for (const auto direction : directions)
    {
        Tag(bytes, 274, 3, 1, direction, little);
    }
    const auto extension = 14 + numEntries * 12;
    if (color >= 0)
    {
        Tag(bytes, 34665, 4, 1, extension, little);
    }
    Number(bytes, thumbnail ? extension + (color < 0 ? 0u : 18u) : 0u, 4, little);
    if (color >= 0)
    {
        Number(bytes, 1, 2, little);
        Tag(bytes, 40961, 3, 1, static_cast<std::uint32_t>(color), little);
        Number(bytes, 0, 4, little);
    }
    if (thumbnail)
    {
        Number(bytes, 1, 2, little);
        Tag(bytes, 274, 3, 1, 8, little);
        Number(bytes, 0, 4, little);
    }
    return bytes;
}
Bytes ReadArtwork(const char* name)
{
    std::ifstream file(std::string(MAPWEAVER_TEST_WEBP_FIXTURES) + "/" + name + ".webp", std::ios::binary);
    REQUIRE(file.good());
    return {std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
}
void AddChunk(Bytes& bytes, const char* name, const Bytes& payload)
{
    bytes.insert(bytes.end(), name, name + 4);
    Number(bytes, static_cast<std::uint32_t>(payload.size()), 4, true);
    bytes.insert(bytes.end(), payload.begin(), payload.end());
    if (payload.size() % 2)
    {
        bytes.push_back(0);
    }
}
Bytes WithExif(const Bytes& base, const Bytes& exif, const bool duplicate = false)
{
    REQUIRE(base.size() > 20);
    Bytes chunks(base.begin() + 12, base.end());
    if (std::memcmp(chunks.data(), "VP8X", 4) == 0)
    {
        chunks[8] |= 8;
    }
    else
    {
        REQUIRE(std::memcmp(chunks.data(), "VP8L", 4) == 0);
        Bytes header;
        AddChunk(header, "VP8X", {0x18, 0, 0, 0, 31, 0, 0, 23, 0, 0});
        chunks.insert(chunks.begin(), header.begin(), header.end());
    }
    AddChunk(chunks, "EXIF", exif);
    if (duplicate)
    {
        AddChunk(chunks, "EXIF", exif);
    }
    Bytes output{'R', 'I', 'F', 'F'};
    Number(output, static_cast<std::uint32_t>(chunks.size()) + 4, 4, true);
    output.insert(output.end(), {'W', 'E', 'B', 'P'});
    output.insert(output.end(), chunks.begin(), chunks.end());
    return output;
}
auto Decode(const Bytes& bytes, ImageFixture& fixture) -> Result<std::shared_ptr<const RgbaImage>>
{
    return DecodeWebp(bytes.data(), bytes.size(), 32, 24, fixture.ledger, fixture.context, fixture.limits);
}
bool Pixel(const RgbaImage& image, const std::size_t x, const std::size_t y, const std::array<std::uint8_t, 4>& expected)
{
    return std::equal(expected.begin(), expected.end(), image.pixels.data() + (y * image.width + x) * 4);
}
struct StopAfter
{
    unsigned int visited = 0;
    static int Check(void* input)
    {
        auto* state = static_cast<StopAfter*>(input);
        state->visited++;
        return state->visited >= 3;
    }
};
}
TEST_CASE("WebpExifOrientationRetainsTheEncodedMapGrid")
{
    const auto base = ReadArtwork("lossless");
    ImageFixture fixture;
    for (unsigned int value = 1; value <= 8; value++)
    {
        auto exif = Exif({value}, value % 2 != 0);
        if (value > 4)
        {
            exif.insert(exif.begin(), {'E','x','i','f',0,0});
        }
        const auto decoded = Decode(WithExif(base, exif), fixture);
        REQUIRE(decoded.IsSuccess());
        const auto& image = **decoded.GetValue();
        CHECK(image.exifOrientation == value);
        CHECK(image.width == 32);
        CHECK(image.height == 24);
        CHECK_FALSE(image.isStaticPreview);
        CHECK(image.assumedSrgb);
        CHECK(Pixel(image, 2, 20, {{27, 97, 193, 255}}));
        CHECK(Pixel(image, 22, 4, {{158, 80, 38, 128}}));
        CHECK(Pixel(image, 30, 7, {{0, 0, 0, 0}}));
    }
    for (const auto& item : std::vector<Bytes>{base, WithExif(base, Exif({})), WithExif(base, Exif({}, false, -1, true))})
    {
        const auto decoded = Decode(item, fixture);
        REQUIRE(decoded.IsSuccess());
        CHECK((*decoded.GetValue())->exifOrientation == 0);
    }
    auto archive = Exif({7}, true, -1, true);
    const auto animated = Decode(WithExif(ReadArtwork("animation"), archive), fixture);
    REQUIRE(animated.IsSuccess());
    CHECK((*animated.GetValue())->isStaticPreview);
    CHECK((*animated.GetValue())->exifOrientation == 7);
    CHECK(Pixel(**animated.GetValue(), 2, 2, {{0, 0, 0, 0}}));
    CHECK(Pixel(**animated.GetValue(), 10, 11, {{198, 48, 83, 255}}));
    const auto srgb = Decode(WithExif(base, Exif({2}, false, 1)), fixture);
    REQUIRE(srgb.IsSuccess());
    CHECK_FALSE((*srgb.GetValue())->assumedSrgb);
    const auto profile = Decode(WithExif(ReadArtwork("srgb-icc"), Exif({4}, false, 65535)), fixture);
    REQUIRE(profile.IsSuccess());
    CHECK((*profile.GetValue())->usedIccProfile);
    CHECK((*profile.GetValue())->linear);
    CHECK((*profile.GetValue())->exifOrientation == 4);
}
TEST_CASE("WebpExifBoundsColorsAndCancellation")
{
    const auto base = ReadArtwork("lossless");
    ImageFixture fixture;
    const auto check = [&](const Bytes& file, const StatusCode code)
    {
        CHECK(Decode(file, fixture).GetStatus().GetCode() == code);
        CHECK(fixture.ledger.GetUsedBytes() == 0);
    };
    auto badOffset = Exif({6});
    badOffset[4] = 209;
    auto badType = Exif({6});
    badType[12] = 4;
    auto badCount = Exif({6});
    badCount[14] = 3;
    auto truncated = Exif({6});
    truncated.resize(truncated.size() - 3);
    auto badChild = Exif({}, true, 1);
    badChild[18] = 8;
    auto badData = Exif({6});
    badData[10] = 14; // Private descriptive field: ASCII points beyond the chunk, never read it.
    badData[11] = 1;
    badData[12] = 2;
    badData[14] = 12;
    badData[18] = 251;
    for (const auto& invalid : std::vector<Bytes>{Exif({0}), Exif({9}), Exif({2, 6}), badOffset, badType, badCount, truncated, badChild, badData, {}, {'b','a','d'}})
    {
        check(WithExif(base, invalid), StatusCode::InvalidImage);
    }
    check(WithExif(base, Exif({6}), true), StatusCode::InvalidImage);
    check(WithExif(base, Exif({6}, true, 65535)), StatusCode::UnsupportedInput);
    check(WithExif(base, Exif({6}, true, 2)), StatusCode::UnsupportedInput);
    const auto bytes = WithExif(base, Exif({6}));
    fixture.limits.numMetadataBytes = 12;
    check(bytes, StatusCode::ResourceExhausted);
    fixture.limits = BudgetLimits();
    fixture.limits.numTraversalNodes = 4;
    check(bytes, StatusCode::ResourceExhausted);
    fixture.limits = BudgetLimits();
    fixture.limits.numTraversalDepth = 1;
    check(WithExif(base, Exif({6}, true, 1)), StatusCode::ResourceExhausted);
    fixture.limits = BudgetLimits();
    fixture.context.stop->reason.store(StatusCode::Canceled);
    check(bytes, StatusCode::Canceled);
    fixture.context.stop->reason.store(StatusCode::Ok);
    const auto different = Exif({4, 4, 4});
    MapExifHints output{};
    std::uint32_t used = 0;
    StopAfter stop;
    CHECK(ReadMapWeaverExif(different.data(), different.size(), &output, &used, 50, 2, &stop, StopAfter::Check) == MapExifStopped);
    CHECK(output.orientation == 0);
    CHECK(stop.visited == 3);
}
