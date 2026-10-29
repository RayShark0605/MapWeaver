#pragma once

#include "CrsFixture.h"
#include "wms/CapabilitiesParser.h"
#include "wms/WmsSource.h"
#include "wms/GetMapRequest.h"
#include <fstream>
#include <iterator>
#include <proj/internal/vendor/nlohmann/json.hpp>

namespace mapweaver_test
{
inline std::vector<std::uint8_t> ReadCapabilities(const std::string& name)
{
    std::ifstream input(std::string(MAPWEAVER_TEST_WMS_FIXTURES) + "/" + name, std::ios::binary);
    REQUIRE(input.good());
    return {std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
}
inline std::string XmlText(const std::string& name = "capabilities-130.xml")
{
    const auto bytes = ReadCapabilities(name);
    // 仅供文本改写的夹具统一CRLF；ReadCapabilities仍保留原字节，不放松产品XML解析。
    std::string text;
    text.reserve(bytes.size());
    for (std::size_t index = 0; index < bytes.size(); index++)
    {
        if (bytes[index] == '\r' && index + 1 < bytes.size() && bytes[index + 1] == '\n')
        {
            continue;
        }
        text.push_back(static_cast<char>(bytes[index]));
    }
    return text;
}
inline void ReplaceText(std::string& text, const std::string& before, const std::string& after)
{
    const auto offset = text.find(before);
    REQUIRE(offset != std::string::npos);
    text.replace(offset, before.size(), after);
}
inline mapweaver::WmsConnectionSpec ReadProvidedConnection(const std::size_t sampleIndex)
{
    std::ifstream input(std::string(MAPWEAVER_TEST_WMS_FIXTURES) + "/real-world/manifest.json", std::ios::binary);
    REQUIRE(input.good());
    const auto samples = nlohmann::json::parse(input).at("samples");
    const auto& sample = samples.at(sampleIndex - 1);
    mapweaver::WmsConnectionSpec connection;
    connection.url = sample.at("capabilitiesUrl").get<std::string>();
    connection.preferredVersion = sample.at("version").get<std::string>() == "1.3.0" ? mapweaver::WmsVersion::V130 : mapweaver::WmsVersion::V111;
    connection.allowHttp = true; // 仅离线来源准备，允许清单中的HTTP入口，不发送公网请求。
    return connection;
}
class WmsFixture
{
public:
    WmsFixture()
        : ledger(limits.numTotalBytes), identity(std::make_shared<const int>(0))
    {
        context.stop = std::make_shared<mapweaver::detail::StopRecord>();
        context.deadline = std::chrono::steady_clock::now() + std::chrono::seconds(20);
        locations.resourceDirectory = MAPWEAVER_TEST_RESOURCES;
    }
    mapweaver::Result<std::shared_ptr<const mapweaver::detail::WmsDocument>> Parse(const std::string& xml)
    {
        return mapweaver::detail::ParseCapabilities(reinterpret_cast<const std::uint8_t*>(xml.data()), xml.size(), ledger, context, limits);
    }
    std::shared_ptr<const mapweaver::WmsSourceSnapshot> Source(const std::string& xml = XmlText())
    {
        const auto parsed = Parse(xml);
        REQUIRE(parsed.IsSuccess());
        mapweaver::WmsConnectionSpec connection;
        connection.url = "https://maps.invalid/initial";
        connection.crsAliases.push_back({"LOCAL:fixture", EngineeringDefinition("metre", "1")});
        const auto trust = mapweaver::detail::HttpTrustStore::Open(locations, ledger);
        REQUIRE(trust.IsSuccess());
        const auto result = mapweaver::detail::WmsSourceFactory::Build(connection, *parsed.GetValue(), "https://maps.invalid/actual/capabilities", 11, locations, *trust.GetValue(), ledger, identity, context, limits);
        INFO(result.GetStatus().GetDiagnostic());
        REQUIRE(result.IsSuccess());
        return *result.GetValue();
    }
    mapweaver::Result<std::shared_ptr<const mapweaver::LayerSource>> Layer(const std::shared_ptr<const mapweaver::WmsSourceSnapshot>& source, const std::string& crs = "EPSG:4326", const std::string& format = "image/png", const std::string& style = "")
    {
        mapweaver::WmsLayerSelection selection;
        selection.source = source;
        selection.layerId = 2;
        selection.crsIdentifier = crs;
        selection.format = format;
        selection.styleKind = style.empty() ? mapweaver::WmsStyleKind::ServiceDefault : mapweaver::WmsStyleKind::Named;
        selection.styleName = style;
        return mapweaver::detail::WmsSourceFactory::CreateLayer(selection, identity, 17, ledger);
    }
    mapweaver::BudgetLimits limits;
    mapweaver::detail::BudgetLedger ledger;
    std::shared_ptr<const void> identity;
    mapweaver::detail::WorkContext context;
    mapweaver::ResourceLocations locations;
};
} // namespace mapweaver_test
