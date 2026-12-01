#include "crs/CrsResolver.h"
#include "wmts/WmtsProvider.h"
#include <catch2/catch_amalgamated.hpp>
#include <chrono>

namespace
{
using namespace mapweaver;
using namespace mapweaver::detail;

const char historicMercator[] = "urn:ogc:def:crs:EPSG:6.18:3:3857";
const char correctedMercator[] = "urn:ogc:def:crs:EPSG:6.18.3:3857";
const char googleScaleSet[] = "urn:ogc:def:wkss:OGC:1.0:GoogleMapsCompatible";
const char googleScaleUri[] = "http://www.opengis.net/def/wkss/OGC/1.0/GoogleMapsCompatible";

std::string MatrixSet(const std::string& name, const std::string& crs, const std::string& scaleSet)
{
    const std::string scaleElement = scaleSet.empty() ? "" : "<WellKnownScaleSet>" + scaleSet + "</WellKnownScaleSet>";
    return "<TileMatrixSet><ows:Identifier>" + name + "</ows:Identifier><ows:SupportedCRS>" + crs + "</ows:SupportedCRS>" + scaleElement +
           "<TileMatrix><ows:Identifier>2</ows:Identifier><ScaleDenominator>139770566.0071794</ScaleDenominator><TopLeftCorner>-20037508.34278925 20037508.34278925</TopLeftCorner>"
           "<TileWidth>256</TileWidth><TileHeight>256</TileHeight><MatrixWidth>4</MatrixWidth><MatrixHeight>4</MatrixHeight></TileMatrix></TileMatrixSet>";
}

std::string LayerWithBounds(const std::string& name, const std::string& crs)
{
    return "<Layer><ows:Identifier>" + name + "</ows:Identifier><ows:BoundingBox crs=\"" + crs + "\"><ows:LowerCorner>100 200</ows:LowerCorner><ows:UpperCorner>400 800</ows:UpperCorner>"
           "</ows:BoundingBox><Style isDefault=\"true\"><ows:Identifier>default</ows:Identifier></Style><Format>image/jpeg</Format><TileMatrixSetLink><TileMatrixSet>" +
           name + "</TileMatrixSet></TileMatrixSetLink></Layer>";
}
}

TEST_CASE("WmtsHistoricMercatorRequiresItsDeclaredScaleSet")
{
    const BudgetLimits limits;
    BudgetLedger ledger(limits.numTotalBytes);
    const WorkContext work{std::make_shared<StopRecord>(), std::chrono::steady_clock::now() + std::chrono::seconds(15)};
    const auto owner = std::make_shared<const int>(1);
    ResourceLocations locations;
    locations.resourceDirectory = MAPWEAVER_TEST_RESOURCES;

    const auto document = std::string("<Capabilities xmlns=\"http://www.opengis.net/wmts/1.0\" xmlns:ows=\"http://www.opengis.net/ows/1.1\" version=\"1.0.0\"><Contents>") +
                          LayerWithBounds("historic", historicMercator) + LayerWithBounds("plain", historicMercator) +
                          MatrixSet("historic", historicMercator, googleScaleSet) + MatrixSet("corrected", correctedMercator, googleScaleUri) +
                          MatrixSet("plain", "EPSG:3857", "") + MatrixSet("GoogleMapsCompatible", historicMercator, "") +
                          MatrixSet("wrongScope", historicMercator, "urn:ogc:def:wkss:OGC:1.0:WorldMercatorWGS84") +
                          MatrixSet("otherVersion", "urn:ogc:def:crs:EPSG:6.18:4:3857", googleScaleSet) +
                          MatrixSet("otherCode", "urn:ogc:def:crs:EPSG:6.18:3:3395", googleScaleSet) + MatrixSet("worldMercator", "EPSG:3395", googleScaleSet) +
                          MatrixSet("unconfirmedVersion", "urn:ogc:def:crs:EPSG:7.3:3857", googleScaleSet) + "</Contents></Capabilities>";
    const auto reserved = ledger.TryReserve(sizeof(HttpBody));
    REQUIRE(reserved.IsSuccess());
    const auto body = std::make_shared<HttpBody>(ledger, *reserved.GetValue());
    REQUIRE(body->Append(reinterpret_cast<const unsigned char*>(document.data()), document.size(), limits.numMetadataBytes).IsSuccess());
    HttpResponse response;
    response.statusCode = 200;
    response.contentType = "text/xml";
    response.body = body;
    const WmtsConnectionSpec connection;
    const auto parsed = WmtsProvider::Parse(connection, response, locations, ledger, work, limits, owner, nullptr, 1, CoordinateOperationPolicy::Strict);
    REQUIRE(parsed.IsSuccess());
    const auto& matrixSets = (*parsed.GetValue())->GetMatrixSets();
    REQUIRE(matrixSets.size() == 9);
    for (const unsigned index : {0u, 1u, 2u, 7u})
    {
        REQUIRE(matrixSets[index].status.IsSuccess());
        REQUIRE(matrixSets[index].crs);
    }
    CHECK(matrixSets[0].supportedCrs == historicMercator);
    CHECK(matrixSets[1].supportedCrs == correctedMercator);
    CHECK(matrixSets[0].crs->GetCanonicalWkt() == matrixSets[2].crs->GetCanonicalWkt());
    CHECK(matrixSets[1].crs->GetCanonicalWkt() == matrixSets[2].crs->GetCanonicalWkt());
    CHECK(matrixSets[7].crs->GetCanonicalWkt() != matrixSets[2].crs->GetCanonicalWkt());
    for (const unsigned index : {3u, 4u, 5u, 6u, 8u})
    {
        INFO(matrixSets[index].identifier);
        CHECK(matrixSets[index].status.GetCode() == StatusCode::InvalidCrs);
        CHECK_FALSE(matrixSets[index].crs);
    }
    const auto& layers = (*parsed.GetValue())->GetLayers();
    REQUIRE(layers.size() == 2);
    REQUIRE(layers[0].links.size() == 1);
    REQUIRE(layers[1].links.size() == 1);
    CHECK(layers[0].links[0].hasLayerBounds);
    CHECK_FALSE(layers[1].links[0].hasLayerBounds);
    const auto resources = ResourceBundle::Open(locations, ledger, &work);
    REQUIRE(resources.IsSuccess());
    for (const std::string& spelling : {std::string(historicMercator), std::string(correctedMercator)})
    {
        const auto independent = CrsResolver::ResolvePrepared({CrsDialect::Authority, spelling}, *resources.GetValue(), ledger, owner, work, limits);
        CHECK_FALSE(independent.IsSuccess());
    }
}
