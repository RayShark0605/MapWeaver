#include "runtime/RuntimeState.h"
#include "wmts/WmtsProvider.h"
#include <catch2/catch_amalgamated.hpp>
#include <chrono>

namespace
{
using namespace mapweaver;
using namespace mapweaver::detail;

std::string DimensionLayer(const std::string& name, const std::string& dimension, const std::string& declaration)
{
    return "<Layer><ows:Identifier>" + name + "</ows:Identifier><Style isDefault=\"true\"><ows:Identifier>default</ows:Identifier></Style><Format>image/png</Format><InfoFormat>application/json</InfoFormat>"
           "<Dimension><ows:Identifier>" + dimension + "</ows:Identifier>" + declaration + "</Dimension><TileMatrixSetLink><TileMatrixSet>grid</TileMatrixSet></TileMatrixSetLink>"
           "<ResourceURL format=\"image/png\" resourceType=\"tile\" template=\"/tile/{" + dimension + "}/{TileMatrix}/{TileRow}/{TileCol}\"/>"
           "<ResourceURL format=\"application/json\" resourceType=\"FeatureInfo\" template=\"/info/{" + dimension + "}/{TileMatrix}/{TileRow}/{TileCol}/{I}/{J}\"/></Layer>";
}

struct DimensionFixture
{
    const BudgetLimits limits;
    BudgetLedger ledger{limits.numTotalBytes};
    const WorkContext work{std::make_shared<StopRecord>(), std::chrono::steady_clock::now() + std::chrono::seconds(15)};
    const std::shared_ptr<const void> owner = std::make_shared<const int>(1);
    std::shared_ptr<const WmtsSourceSnapshot> catalog;
    DimensionFixture()
    {
        ResourceLocations locations;
        locations.resourceDirectory = MAPWEAVER_TEST_RESOURCES;
        const auto document = std::string("<Capabilities xmlns=\"http://www.opengis.net/wmts/1.0\" xmlns:ows=\"http://www.opengis.net/ows/1.1\" xmlns:xlink=\"http://www.w3.org/1999/xlink\" version=\"1.0.0\"><ows:OperationsMetadata>") +
                "<ows:Operation name=\"GetTile\"><ows:DCP><ows:HTTP><ows:Get xlink:href=\"/kvp/map\"/></ows:HTTP></ows:DCP></ows:Operation>"
                "<ows:Operation name=\"GetFeatureInfo\"><ows:DCP><ows:HTTP><ows:Get xlink:href=\"/kvp/info\"/></ows:HTTP></ows:DCP></ows:Operation></ows:OperationsMetadata><Contents>" +
                DimensionLayer("runs", "Run", "<Default>run/b</Default><Value>run/a</Value><Value>run/b</Value><Value>deep/a/green</Value><Value>1/2/3</Value><Value>one,two</Value>") +
                DimensionLayer("missing", "Scenario", "<Value>first</Value><Value>second</Value>") +
                DimensionLayer("empty", "Band", "<Default>red</Default>") +
                DimensionLayer("time", "Time", "<ows:UOM>ISO8601</ows:UOM><Default>2024-01-01</Default><Current>true</Current><Value>2024-01-01/2024-01-09/P2D</Value><Value>2024-02-01T00:00:00Z/2024-02-01T04:00:00Z/PT2H</Value>") +
                DimensionLayer("months", "Time", "<ows:UOM>ISO8601</ows:UOM><Current>false</Current><Value>2023-11-01/2024-11-01/P3M</Value>") +
                DimensionLayer("years", "Time", "<ows:UOM>ISO8601</ows:UOM><Value>2020-05-12/2026-05-12/P2Y</Value>") +
                DimensionLayer("unproven", "Time", "<Value>2024-01-31/2024-05-31/P1M</Value><Value>2024-07-01</Value>") +
                DimensionLayer("vertical", "Elevation", "<ows:UOM>m</ows:UOM><Value>-1.1/1.3/0.2</Value>") +
                "<Layer><ows:Identifier>encoded</ows:Identifier><Style><ows:Identifier>day+ one</ows:Identifier></Style><Style><ows:Identifier>other</ows:Identifier></Style><Format>image/png</Format>"
                "<Dimension><ows:Identifier>Run</ows:Identifier><Default>control</Default><Value>control</Value><Value>run/a+b c</Value></Dimension><TileMatrixSetLink><TileMatrixSet>grid</TileMatrixSet></TileMatrixSetLink>"
                "<ResourceURL format=\"image/png\" resourceType=\"tile\" template=\"/tiles/day+%20one/{TileMatrix}/{TileRow}/{TileCol}?R%75n=run%2Fa%2Bb+c\"/></Layer>"
                "<TileMatrixSet><ows:Identifier>grid</ows:Identifier><ows:SupportedCRS>EPSG:3857</ows:SupportedCRS><TileMatrix><ows:Identifier>2</ows:Identifier><ScaleDenominator>139770566.0071794</ScaleDenominator>"
                "<TopLeftCorner>-20037508.34278925 20037508.34278925</TopLeftCorner><TileWidth>256</TileWidth><TileHeight>256</TileHeight><MatrixWidth>4</MatrixWidth><MatrixHeight>4</MatrixHeight></TileMatrix></TileMatrixSet></Contents></Capabilities>";
        const auto reserved = ledger.TryReserve(sizeof(HttpBody));
        REQUIRE(reserved.IsSuccess());
        const auto body = std::make_shared<HttpBody>(ledger, *reserved.GetValue());
        REQUIRE(body->Append(reinterpret_cast<const unsigned char*>(document.data()), document.size(), limits.numMetadataBytes).IsSuccess());
        HttpResponse response;
        response.statusCode = 200;
        response.body = body;
        response.effectiveUrl = "https://maps.example.org/catalog";
        const auto parsed = WmtsProvider::Parse({}, response, locations, ledger, work, limits, owner, nullptr, 1, CoordinateOperationPolicy::Strict);
        REQUIRE(parsed.IsSuccess());
        catalog = *parsed.GetValue();
    }

    Result<std::shared_ptr<const LayerSource>> Bind(const std::string& layer, const std::string& dimension, const std::string& value, const WmtsTileBinding binding = WmtsTileBinding::Kvp, const bool supply = true, const std::string& style = "default")
    {
        WmtsLayerSelection selection;
        selection.source = catalog;
        selection.layer = layer;
        selection.style = style;
        selection.format = "image/png";
        selection.matrixSet = "grid";
        selection.binding = binding;
        if (supply)
        {
            selection.dimensions.emplace_back(dimension, value);
        }
        return WmtsProvider::Bind(selection, owner, 1, ledger);
    }
};
}

TEST_CASE("WmtsLiteralAndCurrentMustBeDeclaredBeforeRequests")
{
    DimensionFixture fixture;
    const std::string info = "application/json";
    RasterRequestTile tile;
    tile.row = 1;
    tile.column = 2;
    for (const auto binding : {WmtsTileBinding::Kvp, WmtsTileBinding::Rest})
    {
        for (const auto& spelling : {std::make_pair(std::string("run/a"), std::string("run%2Fa")), {"one,two", "one%2Ctwo"}, {"deep/a/green", "deep%2Fa%2Fgreen"}, {"1/2/3", "1%2F2%2F3"}})
        {
            const auto layer = fixture.Bind("runs", "Run", spelling.first, binding);
            REQUIRE(layer.IsSuccess());
            const auto source = *layer.GetValue();
            REQUIRE(source->GetWmtsSelection()->dimensions.size() == 1);
            CHECK(source->GetWmtsSelection()->dimensions.front().second == spelling.first);
            const auto map = WmtsProvider::Request(*source, tile);
            const auto point = WmtsProvider::Request(*source, tile, &info, 3, 7);
            REQUIRE(map.IsSuccess());
            REQUIRE(point.IsSuccess());
            const std::string token = binding == WmtsTileBinding::Kvp ? "Run=" + spelling.second : "/" + spelling.second + "/";
            CHECK(map.GetValue()->url.find(token) != std::string::npos);
            CHECK(point.GetValue()->url.find(token) != std::string::npos);
        }
    }
    const auto absent = fixture.Bind("missing", "Scenario", "", WmtsTileBinding::Kvp, false);
    CHECK_FALSE(absent.IsSuccess());
    CHECK(fixture.Bind("missing", "Scenario", "first").IsSuccess());
    CHECK_FALSE(fixture.Bind("missing", "Scenario", "arbitrary").IsSuccess());
    CHECK_FALSE(fixture.Bind("runs", "Run", "run/c").IsSuccess());
    CHECK_FALSE(fixture.Bind("runs", "Run", "one").IsSuccess());
    CHECK_FALSE(fixture.Bind("runs", "Run", "run/a,run/b").IsSuccess());
    CHECK_FALSE(fixture.Bind("months", "Time", "current").IsSuccess());
    CHECK(fixture.Bind("time", "Time", "current").IsSuccess());
    CHECK(fixture.Bind("time", "Time", "default").IsSuccess());
    CHECK_FALSE(fixture.Bind("missing", "Scenario", "default").IsSuccess());
    CHECK(fixture.Bind("empty", "Band", "red").IsSuccess());
    CHECK(fixture.Bind("empty", "Band", "blue").GetStatus().GetCode() == StatusCode::UnsupportedInput);
    const auto encoded = fixture.Bind("encoded", "Run", "run/a+b c", WmtsTileBinding::Rest, true, "day+ one");
    REQUIRE(encoded.IsSuccess());
    const auto encodedRequest = WmtsProvider::Request(**encoded.GetValue(), tile);
    REQUIRE(encodedRequest.IsSuccess());
    CHECK(encodedRequest.GetValue()->url == "https://maps.example.org/tiles/day+%20one/2/1/2?R%75n=run%2Fa%2Bb+c");
    CHECK_FALSE(fixture.Bind("encoded", "Run", "control", WmtsTileBinding::Rest, true, "day+ one").IsSuccess());
    CHECK_FALSE(fixture.Bind("encoded", "Run", "run/a+b c", WmtsTileBinding::Rest, true, "other").IsSuccess());
}

TEST_CASE("WmtsIntervalsValidateInstantsWithoutBorrowingWmsLists")
{
    DimensionFixture fixture;
    for (const auto& value : {"2024-01-01", "2024-01-07", "2024-01-09", "2024-02-01T02:00:00Z"})
    {
        INFO(value);
        CHECK(fixture.Bind("time", "Time", value).IsSuccess());
    }
    for (const auto& value : {"2024-01-04", "2024-01-11", "2024-01-01/2024-01-09/P2D", "2024-02-01T01:00:00Z"})
    {
        INFO(value);
        CHECK(fixture.Bind("time", "Time", value).GetStatus().GetCode() == StatusCode::InvalidArgument);
    }
    CHECK(fixture.Bind("months", "Time", "2024-02-01").IsSuccess());
    CHECK_FALSE(fixture.Bind("months", "Time", "2024-03-01").IsSuccess());
    CHECK_FALSE(fixture.Bind("months", "Time", "2024-02-02").IsSuccess());
    CHECK(fixture.Bind("years", "Time", "2024-05-12").IsSuccess());
    CHECK_FALSE(fixture.Bind("years", "Time", "2025-05-12").IsSuccess());
    CHECK(fixture.Bind("unproven", "Time", "2024-01-31").IsSuccess());
    CHECK(fixture.Bind("unproven", "Time", "2024-07-01").IsSuccess());
    CHECK(fixture.Bind("unproven", "Time", "2024-02-29").GetStatus().GetCode() == StatusCode::UnsupportedInput);
    CHECK(fixture.Bind("vertical", "Elevation", "0.3").IsSuccess());
    CHECK_FALSE(fixture.Bind("vertical", "Elevation", "0.25").IsSuccess());
    CHECK_FALSE(fixture.Bind("vertical", "Elevation", "-1.1/1.3/0.2").IsSuccess());
}
