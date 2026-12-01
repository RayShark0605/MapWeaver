#include "../support/WmsFixture.h"
#include <locale>
#include <iostream>
#include "crs/CrsResolver.h"

using namespace mapweaver;
using namespace mapweaver::detail;
using namespace mapweaver_test;

TEST_CASE("VersionAxisAndQuery")
{
    WmsFixture fixture;
    for (const auto version : {WmsVersion::V130, WmsVersion::V111})
    {
        const auto source = fixture.Source(XmlText(version == WmsVersion::V130 ? "capabilities-130.xml" : "capabilities-111.xml"));
        for (const auto& crs : std::vector<std::string>{"EPSG:4326", "CRS:84"})
        {
            const auto layer = fixture.Layer(source, crs);
            REQUIRE(layer.IsSuccess());
            ViewSpec view;
            view.crs = (*layer.GetValue())->GetCrs();
            view.displayMapping = *view.crs->GetDefaultDisplayMapping().GetValue();
            view.grid.numColumns = 3;
            view.grid.numRows = 2;
            view.grid.transform = {{10, 20, 0, 50, 0, -15}};
            const auto plan = PlanDirectGrid(*view.crs, view);
            REQUIRE(plan.IsSuccess());
            const auto request = BuildGetMapRequest(**layer.GetValue(), *plan.GetValue());
            REQUIRE(request.IsSuccess());
            const auto& url = request.GetValue()->url;
            CHECK(url.find("https://maps.invalid/actual/map?deployment=fixture%2Bbase&") == 0);
            CHECK(url.find("WIDTH=3&HEIGHT=2") != std::string::npos);
            CHECK(url.find("STYLES=&") != std::string::npos);
            CHECK(url.find(version == WmsVersion::V130 ? "CRS=" : "SRS=") != std::string::npos);
            CHECK(url.find(version == WmsVersion::V130 && crs == "EPSG:4326" ? "BBOX=20,10,50,70" : "BBOX=10,20,70,50") != std::string::npos);
            CHECK(url.find("LAYERS=parent&") != std::string::npos);
            CHECK(url.find("TRANSPARENT=TRUE") != std::string::npos);
        }
    }
}

TEST_CASE("RequestSelectionDimensionsAndEndpointConflicts")
{
    WmsFixture fixture;
    for (const auto& format : {"image/png; mode=24bit", "IMAGE/PNG; mode=8bit"})
    {
        auto parameterized = XmlText();
        ReplaceText(parameterized, "<Format>image/png</Format>", std::string("<Format>") + format + "</Format>");
        const auto prepared = fixture.Source(parameterized);
        const auto layer = fixture.Layer(prepared, "CRS:84", format);
        INFO(format);
        REQUIRE(layer.IsSuccess());
        CHECK((*layer.GetValue())->GetWmsSelection()->format == format);
        DirectGridPlan grid;
        grid.sourceBounds = {{10, 20, 70, 50}};
        grid.requestGrid.numColumns = 3;
        grid.requestGrid.numRows = 2;
        grid.requestGrid.transform = {{10, 20, 0, 50, 0, -15}};
        const auto request = BuildGetMapRequest(**layer.GetValue(), grid);
        REQUIRE(request.IsSuccess());
        CHECK(request.GetValue()->url.find("mode%3D") != std::string::npos);
        CHECK_FALSE(fixture.Layer(prepared, "CRS:84", "image/png").IsSuccess()); // 未声明的格式不凭兼容处理擅自替换。
    }
    const auto source = fixture.Source();
    const auto styled = fixture.Layer(source, "CRS:84", "image/png", "paint & blue+green");
    REQUIRE(styled.IsSuccess());
    DirectGridPlan plan;
    plan.sourceBounds = {{10, 20, 70, 50}};
    plan.requestGrid.numColumns = 3;
    plan.requestGrid.numRows = 2;
    plan.requestGrid.transform = {{10, 20, 0, 50, 0, -15}};
    const auto request = BuildGetMapRequest(**styled.GetValue(), plan);
    REQUIRE(request.IsSuccess());
    CHECK(request.GetValue()->url.find("STYLES=paint%20%26%20blue%2Bgreen&") != std::string::npos);
    CHECK_FALSE(fixture.Layer(source, "CRS:84", "image/png", "Not a request name").IsSuccess());
    auto missingDimension = XmlText();
    ReplaceText(missingDimension, "<Name>parent</Name>", "<Name>parent</Name><Dimension name='time' units='ISO8601'>2026-01-01</Dimension>");
    CHECK_FALSE(fixture.Layer(fixture.Source(missingDimension)).IsSuccess());
    auto conflict = XmlText();
    ReplaceText(conflict, "map?deployment=fixture%2Bbase", "map?LAYERS=wrong");
    const auto parsed = fixture.Parse(conflict);
    REQUIRE(parsed.IsSuccess());
    WmsConnectionSpec connection;
    connection.url = "https://maps.invalid/initial";
    const auto result = WmsSourceFactory::Build(connection, *parsed.GetValue(), connection.url, 12, fixture.locations, {}, fixture.ledger, fixture.identity, fixture.context, fixture.limits);
    CHECK_FALSE(result.IsSuccess());
}

TEST_CASE("WmsAliasesAndSourceOwnershipAreExplicit")
{
    WmsFixture fixture;
    const auto document = fixture.Parse(XmlText());
    REQUIRE(document.IsSuccess());
    WmsConnectionSpec connection;
    connection.url = "https://maps.invalid/capabilities";
    const auto withoutAlias = WmsSourceFactory::Build(connection, *document.GetValue(), connection.url, 42, fixture.locations, {}, fixture.ledger, fixture.identity, fixture.context, fixture.limits);
    REQUIRE(withoutAlias.IsSuccess());
    CHECK_FALSE(fixture.Layer(*withoutAlias.GetValue(), "LOCAL:fixture").IsSuccess());
    CHECK(fixture.Layer(*withoutAlias.GetValue(), "EPSG:32650").IsSuccess());
    connection.crsAliases.push_back({"EPSG:4326", {CrsDialect::Authority, "EPSG:3857"}});
    const auto redefined = WmsSourceFactory::Build(connection, *document.GetValue(), connection.url, 43, fixture.locations, {}, fixture.ledger, fixture.identity, fixture.context, fixture.limits);
    CHECK(redefined.GetStatus().GetCode() == StatusCode::InvalidCrs);
    connection.crsAliases[0].definition = {CrsDialect::Authority, "EPSG:4326"};
    CHECK(WmsSourceFactory::Build(connection, *document.GetValue(), connection.url, 44, fixture.locations, {}, fixture.ledger, fixture.identity, fixture.context, fixture.limits).IsSuccess());
    const auto source = fixture.Source();
    const auto layer = fixture.Layer(source, "LOCAL:fixture");
    REQUIRE(layer.IsSuccess());
    const auto& crs = (*layer.GetValue())->GetCrs();
    ViewSpec view;
    view.crs = crs;
    view.displayMapping = *crs->GetDefaultDisplayMapping().GetValue();
    view.grid = {3, 2, {{10, 20, 0, 50, 0, -15}}};
    const auto plan = PlanDirectGrid(*crs, view);
    REQUIRE(plan.IsSuccess());
    const auto request = BuildGetMapRequest(**layer.GetValue(), *plan.GetValue());
    REQUIRE(request.IsSuccess());
    CHECK(request.GetValue()->url.find("CRS=LOCAL%3Afixture") != std::string::npos);
}

TEST_CASE("WmsQueryMergingRejectsAmbiguityAndPreservesEncoding")
{
    WmsConnectionSpec connection;
    connection.url = "https://maps.invalid/wms?context=a%2Bb&SERVICE=WMS&REQUEST=GetCapabilities";
    const auto built = BuildCapabilitiesUrl(connection);
    REQUIRE(built.IsSuccess());
    CHECK(*built.GetValue() == "https://maps.invalid/wms?context=a%2Bb&SERVICE=WMS&REQUEST=GetCapabilities&VERSION=1.3.0");
    for (const auto& suffix : {"?VERSION=1.1.1", "?REQUEST=GetMap", "?LAYERS=other", "?TIME=now", "?SERVICE=WMS&%73ervice=WMS", "?token=secret-sentinel"})
    {
        connection.url = "https://maps.invalid/wms" + std::string(suffix);
        const auto failure = MergeWmsQuery(connection.url, false, {{"SERVICE", "WMS"}, {"REQUEST", "GetCapabilities"}, {"VERSION", "1.3.0"}});
        CHECK_FALSE(failure.IsSuccess());
        CHECK(failure.GetStatus().GetDiagnostic().find("secret-sentinel") == std::string::npos);
    }
    WmsFixture fixture;
    auto xml = XmlText();
    ReplaceText(xml, "<GetMap><Format>", "<GetMap><DCPType><HTTP><Get><OnlineResource link:href='other'/></Get></HTTP></DCPType><Format>");
    const auto document = fixture.Parse(xml);
    REQUIRE(document.IsSuccess());
    connection.url = "https://maps.invalid/wms";
    CHECK_FALSE(WmsSourceFactory::Build(connection, *document.GetValue(), connection.url, 22, fixture.locations, {}, fixture.ledger, fixture.identity, fixture.context, fixture.limits).IsSuccess());
}

TEST_CASE("WmsCapabilitiesUrlAdaptsExplicitVersionAndOperationParameters")
{
    WmsConnectionSpec connection;
    connection.url = "https://maps.invalid/wms?dataset=a%2Bb&SERVICE=WMS&VERSION=1.1.1&REQUEST=GetCapabilities";
    const auto explicitVersion = BuildCapabilitiesUrl(connection);
    REQUIRE(explicitVersion.IsSuccess());
    CHECK(*explicitVersion.GetValue() == "https://maps.invalid/wms?dataset=a%2Bb&SERVICE=WMS&REQUEST=GetCapabilities&VERSION=1.1.1");
    connection.url = "https://maps.invalid/wms?dataset=a%2Bb&service=wms&%73ervice=WMS&request=GetMap&format=image/jpeg&bbox=1,2,3,4";
    const auto normalized = BuildCapabilitiesUrl(connection);
    REQUIRE(normalized.IsSuccess());
    CHECK(*normalized.GetValue() == "https://maps.invalid/wms?dataset=a%2Bb&SERVICE=WMS&REQUEST=GetCapabilities&VERSION=1.3.0");
    connection.url = "https://maps.invalid/wms?dataset=a%2Bb";
    CHECK(*BuildCapabilitiesUrl(connection).GetValue() == "https://maps.invalid/wms?dataset=a%2Bb&SERVICE=WMS&REQUEST=GetCapabilities&VERSION=1.3.0");
    connection.url = "https://maps.invalid/wms?token=private-sentinel";
    CHECK_FALSE(BuildCapabilitiesUrl(connection).IsSuccess());
}

TEST_CASE("WmsUnregisteredEpsgCanUseRegisteredEsriWithoutChangingRequest")
{
    WmsFixture fixture;
    const auto connection = ReadProvidedConnection(27);
    const auto bytes = ReadCapabilities("real-world/sample-27.xml");
    const auto document = fixture.Parse(std::string(bytes.begin(), bytes.end()));
    REQUIRE(document.IsSuccess());
    const auto source = WmsSourceFactory::Build(connection, *document.GetValue(), connection.url, 12, fixture.locations, {}, fixture.ledger, fixture.identity, fixture.context, fixture.limits);
    REQUIRE(source.IsSuccess());
    const auto& candidates = (*source.GetValue())->GetCrsCandidates();
    const auto candidate = std::find_if(candidates.begin(), candidates.end(), [](const WmsCrsCandidate& value)
    {
        return value.identifier == "EPSG:102726";
    });
    REQUIRE(candidate != candidates.end());
    REQUIRE(candidate->status.IsSuccess());
    REQUIRE(candidate->crs);
    CHECK(candidate->crs->GetDefinition().text == "ESRI:102726");
    CHECK(std::any_of((*source.GetValue())->GetDiagnostics().begin(), (*source.GetValue())->GetDiagnostics().end(), [](const WmsDiagnostic& diagnostic)
    {
        return diagnostic.field == WmsDiagnosticField::Crs && diagnostic.action == WmsDiagnosticAction::PreservedWithWarning;
    }));
    WmsLayerSelection selection;
    selection.source = *source.GetValue();
    selection.layerId = 3;
    selection.format = "image/png";
    selection.crsIdentifier = "EPSG:102726";
    const auto layer = WmsSourceFactory::CreateLayer(selection, fixture.identity, 17, fixture.ledger);
    REQUIRE(layer.IsSuccess());
    ViewSpec view;
    view.crs = (*layer.GetValue())->GetCrs();
    view.displayMapping = *view.crs->GetDefaultDisplayMapping().GetValue();
    view.grid = {400, 350, {{7580000, 125.0, 0.0, 690000, 0.0, -125.0}}};
    const auto plan = PlanDirectGrid(*view.crs, view);
    REQUIRE(plan.IsSuccess());
    const auto request = BuildGetMapRequest(**layer.GetValue(), *plan.GetValue());
    REQUIRE(request.IsSuccess());
    CHECK(request.GetValue()->url.find("CRS=EPSG%3A102726") != std::string::npos);
    CHECK_FALSE(CrsResolver::Resolve({CrsDialect::Authority, "EPSG:102726"}, fixture.locations, fixture.ledger, fixture.identity, fixture.context, fixture.limits).IsSuccess());
}

TEST_CASE("WmsGetMapHonorsServiceAndLayerGridLimits")
{
    WmsFixture fixture;
    auto xml = XmlText();
    ReplaceText(xml, "<Name>parent</Name>", "<Name>parent</Name>");
    ReplaceText(xml, "<Layer>\n        <Name>parent</Name>", "<Layer noSubsets='1' fixedWidth='3' fixedHeight='2'>\n        <Name>parent</Name>");
    const auto layer = fixture.Layer(fixture.Source(xml));
    REQUIRE(layer.IsSuccess());
    DirectGridPlan plan;
    plan.sourceBounds = {{10, 20, 70, 50}};
    plan.requestGrid = {3, 2, {{10, 20, 0, 50, 0, -15}}};
    CHECK(BuildGetMapRequest(**layer.GetValue(), plan).IsSuccess());
    plan.requestGrid.numColumns = 4;
    CHECK_FALSE(BuildGetMapRequest(**layer.GetValue(), plan).IsSuccess());
    plan.requestGrid.numColumns = 3;
    plan.sourceBounds[0] = 11;
    plan.sourceBounds[2] = 71;
    plan.requestGrid.transform[0] = 11;
    CHECK_FALSE(BuildGetMapRequest(**layer.GetValue(), plan).IsSuccess());
    const auto large = fixture.Layer(fixture.Source());
    REQUIRE(large.IsSuccess());
    plan.requestGrid = {4097, 2, {{10, 1, 0, 50, 0, -15}}};
    plan.sourceBounds = {{10, 20, 4107, 50}};
    CHECK_FALSE(BuildGetMapRequest(**large.GetValue(), plan).IsSuccess());
}

TEST_CASE("WmsDefaultDimensionParametersAndNumericLocale")
{
    WmsFixture fixture;
    auto xml = XmlText();
    ReplaceText(xml, "<Name>parent</Name>", "<Name>parent</Name><Dimension name='Time' units='ISO8601' default='2026-01-01'>2026-01-01</Dimension>");
    const auto layer = fixture.Layer(fixture.Source(xml), "CRS:84");
    REQUIRE(layer.IsSuccess());
    DirectGridPlan plan;
    plan.sourceBounds = {{10.5, 20.25, 70.5, 50.25}};
    plan.requestGrid = {3, 2, {{10.5, 20, 0, 50.25, 0, -15}}};
    class CommaPunctuation : public std::numpunct<char>
    {
        char do_decimal_point() const override
        {
            return ',';
        }
    };
    struct LocaleRestore
    {
        std::locale saved;
        ~LocaleRestore()
        {
            std::locale::global(saved);
        }
    };
    const LocaleRestore restore{std::locale()};
    std::locale::global(std::locale(restore.saved, new CommaPunctuation));
    const auto request = BuildGetMapRequest(**layer.GetValue(), plan);
    REQUIRE(request.IsSuccess());
    CHECK(request.GetValue()->url.find("BBOX=10.5,20.25,70.5,50.25") != std::string::npos);
    CHECK(request.GetValue()->url.find("&TIME=2026-01-01") != std::string::npos);
    CHECK(request.GetValue()->url.find("DIM_Time") == std::string::npos);
}

TEST_CASE("WmsRequestNamesAreNotTrimmedOrSplitIntoMultipleLayers")
{
    WmsFixture fixture;
    auto xml = XmlText();
    ReplaceText(xml, "<Name>parent</Name>", "<Name> parent + &amp; 道路 </Name>");
    const auto source = fixture.Source(xml);
    CHECK(source->GetLayers()[1].name == " parent + & 道路 ");
    const auto layer = fixture.Layer(source, "CRS:84");
    REQUIRE(layer.IsSuccess());
    DirectGridPlan plan;
    plan.sourceBounds = {{10, 20, 70, 50}};
    plan.requestGrid = {3, 2, {{10, 20, 0, 50, 0, -15}}};
    const auto request = BuildGetMapRequest(**layer.GetValue(), plan);
    REQUIRE(request.IsSuccess());
    CHECK(request.GetValue()->url.find("LAYERS=%20parent%20%2B%20%26%20%E9%81%93%E8%B7%AF%20&") != std::string::npos);
    ReplaceText(xml, " parent + &amp; 道路 ", "one,two");
    CHECK_FALSE(fixture.Layer(fixture.Source(xml)).IsSuccess());
}

TEST_CASE("WmsUnavailableSelectionCannotBypassCore")
{
    WmsFixture fixture;
    for (const auto& damaged : {"fixedWidth='not-known'", "noSubsets='not-known'"})
    {
        auto xml = XmlText();
        ReplaceText(xml, "<Layer>\n        <Name>parent</Name>", std::string("<Layer ") + damaged + ">\n        <Name>parent</Name>");
        const auto source = fixture.Source(xml);
        CHECK_FALSE(source->GetLayers()[1].metadataStatus.IsSuccess());
        CHECK(fixture.Layer(source).GetStatus().GetCode() == StatusCode::InvalidCapabilities);
    }
    auto styleXml = XmlText();
    ReplaceText(styleXml, "<Name>parent</Name>", "<Name>parent</Name><Style><Name>conflict</Name><Title>First</Title></Style><Style><Name>conflict</Name><Title>Second</Title></Style><Style><Title>Missing identity</Title></Style>");
    const auto styled = fixture.Source(styleXml);
    CHECK(fixture.Layer(styled).IsSuccess());
    CHECK(fixture.Layer(styled, "EPSG:4326", "image/png", "conflict").GetStatus().GetCode() == StatusCode::InvalidCapabilities);
    WmsLayerSelection emptyNamed;
    emptyNamed.source = styled;
    emptyNamed.layerId = 2;
    emptyNamed.format = "image/png";
    emptyNamed.crsIdentifier = "EPSG:4326";
    emptyNamed.styleKind = WmsStyleKind::Named;
    CHECK(WmsSourceFactory::CreateLayer(emptyNamed, fixture.identity, 18, fixture.ledger).GetStatus().GetCode() == StatusCode::InvalidArgument);
    auto noBounds = XmlText();
    ReplaceText(noBounds, "<Layer>\n        <Name>parent</Name>", "<Layer noSubsets='true'>\n        <Name>parent</Name><BoundingBox CRS='EPSG:4326' minx='0' miny='0' maxx='-1' maxy='1'/>");
    const auto bounded = fixture.Source(noBounds);
    CHECK(fixture.Layer(bounded).GetStatus().GetCode() == StatusCode::UnsupportedInput);
    CHECK(fixture.Layer(bounded, "CRS:84").IsSuccess());
    auto dimension = XmlText();
    ReplaceText(dimension, "<Name>parent</Name>", "<Name>parent</Name><Dimension name='time' units='ISO8601' current='unknown'>2026-01-01</Dimension>");
    CHECK(fixture.Layer(fixture.Source(dimension)).GetStatus().GetCode() == StatusCode::InvalidCapabilities);
}

TEST_CASE("WmsLargeCrsSourcePreparation", "[provided-source]")
{
    const auto sampleIndex = GENERATE(1, 3, 13);
    WmsFixture fixture;
    const auto begin = std::chrono::steady_clock::now();
    const auto parsed = fixture.Parse(XmlText(std::string("real-world/sample-") + (sampleIndex < 10 ? "0" : "") + std::to_string(sampleIndex) + ".xml"));
    REQUIRE(parsed.IsSuccess());
    const auto connection = ReadProvidedConnection(sampleIndex);
    const auto prepared = WmsSourceFactory::Build(connection, *parsed.GetValue(), connection.url, 31, fixture.locations, {}, fixture.ledger, fixture.identity, fixture.context, fixture.limits);
    const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - begin).count();
    std::cout << "Source preparation sample=" << sampleIndex << " status=" << static_cast<int>(prepared.GetStatus().GetCode()) << " elapsedMs=" << elapsed << '\n';
    REQUIRE(prepared.IsSuccess());
    const std::size_t expected = sampleIndex == 1 ? 5854 : sampleIndex == 3 ? 193 : 7963;
    CHECK((*prepared.GetValue())->GetCrsCandidates().size() == expected);
}

TEST_CASE("WmsCrsResourceReadBaseline", "[.source-measurement]")
{
    WmsFixture fixture;
    const auto begin = std::chrono::steady_clock::now();
    for (std::size_t index = 0; index < 10; index++)
    {
        REQUIRE(ResourceBundle::Open(fixture.locations, fixture.ledger, &fixture.context).IsSuccess());
    }
    const auto opened = std::chrono::steady_clock::now();
    for (std::size_t index = 0; index < 10; index++)
    {
        REQUIRE(CrsResolver::Resolve({CrsDialect::Authority, "EPSG:32650"}, fixture.locations, fixture.ledger, fixture.identity, fixture.context, fixture.limits).IsSuccess());
    }
    const auto completed = std::chrono::steady_clock::now();
    std::cout << "Ten resource reads ms=" << std::chrono::duration_cast<std::chrono::milliseconds>(opened - begin).count() << " ten independent resolves ms=" << std::chrono::duration_cast<std::chrono::milliseconds>(completed - opened).count() << '\n';
    CHECK(fixture.ledger.GetUsedBytes() == 0);
}

TEST_CASE("WmsCrsBatchKeepsOwnerBudgetAndStop")
{
    WmsFixture fixture;
    std::shared_ptr<const CrsSnapshot> retained;
    {
        const auto opened = ResourceBundle::Open(fixture.locations, fixture.ledger, &fixture.context);
        REQUIRE(opened.IsSuccess());
        const auto created = CrsResolver::CreateBatch(*opened.GetValue(), fixture.ledger, fixture.identity, fixture.context, fixture.limits);
        REQUIRE(created.IsSuccess());
        const auto& batch = *created.GetValue();
        const auto baseBytes = fixture.ledger.GetUsedBytes();
        CHECK(baseBytes > 64ULL * 1024 * 1024);
        for (std::size_t index = 0; index < 97; index++)
        {
            const auto resolved = CrsResolver::ResolveInBatch({CrsDialect::Authority, "EPSG:" + std::to_string(32601 + index % 60)}, *batch);
            REQUIRE(resolved.IsSuccess());
            if (index == 0)
            {
                retained = *resolved.GetValue();
            }
        }
        CHECK(retained->GetDefinition().text == "EPSG:32601");
        CHECK(fixture.ledger.GetUsedBytes() < baseBytes + 65536);
        CHECK(CrsResolver::ResolveInBatch({CrsDialect::Authority, "UNKNOWN:invalid"}, *batch).GetStatus().GetCode() == StatusCode::InvalidCrs);
        CHECK(CrsResolver::ResolveInBatch({CrsDialect::Authority, "EPSG:3857"}, *batch).IsSuccess());
        {
            const auto filled = fixture.ledger.TryReserve(fixture.limits.numTotalBytes - fixture.ledger.GetUsedBytes());
            REQUIRE(filled.IsSuccess());
            CHECK(CrsResolver::ResolveInBatch({CrsDialect::Authority, "EPSG:4326"}, *batch).GetStatus().GetCode() == StatusCode::ResourceExhausted);
        }
        fixture.context.stop->reason.store(StatusCode::Canceled);
        CHECK(CrsResolver::ResolveInBatch({CrsDialect::Authority, "EPSG:4326"}, *batch).GetStatus().GetCode() == StatusCode::Canceled);
    }
    CHECK(fixture.ledger.GetUsedBytes() > 0);
    CHECK(fixture.ledger.GetUsedBytes() < 65536);
    CHECK(retained->GetCanonicalWkt().find("32601") != std::string::npos);
    std::thread release([value = std::move(retained)]() mutable
                        {
                            value.reset();
                        });
    release.join();
    CHECK(fixture.ledger.GetUsedBytes() == 0);
    fixture.context.stop->reason.store(StatusCode::Ok);
    {
        const auto opened = ResourceBundle::Open(fixture.locations, fixture.ledger, &fixture.context);
        REQUIRE(opened.IsSuccess());
        fixture.context.deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(5);
        const auto originalDeadline = fixture.context.deadline;
        const auto created = CrsResolver::CreateBatch(*opened.GetValue(), fixture.ledger, fixture.identity, fixture.context, fixture.limits);
        REQUIRE(created.IsSuccess());
        fixture.context.deadline += std::chrono::seconds(20); // 改调用者副本也不能延长已创建批次。
        std::this_thread::sleep_until(originalDeadline);
        CHECK(CrsResolver::ResolveInBatch({CrsDialect::Authority, "EPSG:4326"}, **created.GetValue()).GetStatus().GetCode() == StatusCode::DeadlineExceeded);
    }
    CHECK(fixture.ledger.GetUsedBytes() == 0);
}

TEST_CASE("WmsProvidedSourcePreparationReport", "[.source-report]")
{
    for (std::size_t sampleIndex = 1; sampleIndex <= 34; sampleIndex++)
    {
        WmsFixture fixture;
        const auto begin = std::chrono::steady_clock::now();
        const auto parsed = fixture.Parse(XmlText(std::string("real-world/sample-") + (sampleIndex < 10 ? "0" : "") + std::to_string(sampleIndex) + ".xml"));
        REQUIRE(parsed.IsSuccess());
        const auto connection = ReadProvidedConnection(sampleIndex);
        const auto prepared = WmsSourceFactory::Build(connection, *parsed.GetValue(), connection.url, 31, fixture.locations, {}, fixture.ledger, fixture.identity, fixture.context, fixture.limits);
        std::size_t numUsableCrs = 0;
        if (prepared.IsSuccess())
        {
            for (const auto& candidate : (*prepared.GetValue())->GetCrsCandidates())
            {
                numUsableCrs += candidate.status.IsSuccess() ? 1 : 0;
            }
        }
        const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - begin).count();
        std::cout << "ProvidedSource sample=" << sampleIndex << " status=" << static_cast<int>(prepared.GetStatus().GetCode()) << " candidates=" << (prepared.IsSuccess() ? (*prepared.GetValue())->GetCrsCandidates().size() : 0) << " usableCrs=" << numUsableCrs << " diagnostics=" << (*parsed.GetValue())->diagnostics.size() << " elapsedMs=" << elapsed << '\n';
    }
}

TEST_CASE("WmsDeclaredHttpOperationUsesOriginalEndpoint")
{
    WmsFixture fixture;
    const auto parsed = fixture.Parse(XmlText("real-world/sample-23.xml"));
    REQUIRE(parsed.IsSuccess());
    CHECK((*parsed.GetValue())->layers.size() == 17);
    CHECK((*parsed.GetValue())->diagnostics.size() == 4);
    auto connection = ReadProvidedConnection(23);
    connection.allowHttp = false;
    const auto prepared = WmsSourceFactory::Build(connection, *parsed.GetValue(), connection.url, 61, fixture.locations, {}, fixture.ledger, fixture.identity, fixture.context, fixture.limits);
    REQUIRE(prepared.IsSuccess());
    CHECK((*prepared.GetValue())->GetCrsCandidates().size() == 22);
    const auto layer = fixture.Layer(*prepared.GetValue());
    REQUIRE(layer.IsSuccess());
    const DirectGridPlan plan{{3, 2, {{10, 20, 0, 50, 0, -15}}}, {{10, 20, 70, 50}}};
    const auto request = BuildGetMapRequest(**layer.GetValue(), plan);
    REQUIRE(request.IsSuccess());
    CHECK(request.GetValue()->url.find("http://ows.emodnet-bathymetry.eu/ows?") == 0);
    CHECK(request.GetValue()->url.find("LAYERS=coastlines") != std::string::npos);
    CHECK(request.GetValue()->url.find("BBOX=20,10,50,70") != std::string::npos);
    CHECK(request.GetValue()->allowHttp);
    CHECK_FALSE((*prepared.GetValue())->GetConnectionSpec().allowHttp);
}

TEST_CASE("WmsProvidedSourcesPrepareWithoutSchemeRejection")
{
    for (std::size_t sampleIndex = 1; sampleIndex <= 34; sampleIndex++)
    {
        WmsFixture fixture;
        const auto parsed = fixture.Parse(XmlText(std::string("real-world/sample-") + (sampleIndex < 10 ? "0" : "") + std::to_string(sampleIndex) + ".xml"));
        REQUIRE(parsed.IsSuccess());
        const auto connection = ReadProvidedConnection(sampleIndex);
        const auto prepared = WmsSourceFactory::Build(connection, *parsed.GetValue(), connection.url, 62, fixture.locations, {}, fixture.ledger, fixture.identity, fixture.context, fixture.limits);
        INFO("Provided source " << sampleIndex);
        REQUIRE(prepared.IsSuccess());
        CHECK_FALSE((*prepared.GetValue())->GetLayers().empty());
        CHECK_FALSE((*prepared.GetValue())->GetCrsCandidates().empty());
    }
}

TEST_CASE("WmsKnownUnsupportedCrsCannotBeReplacedByAlias")
{
    for (const auto identifier : {"EPSG:4979", "EPSG:4978", "EPSG:9000"})
    {
        WmsFixture fixture;
        auto xml = XmlText();
        ReplaceText(xml, "<CRS>EPSG:4326</CRS>", std::string("<CRS>") + identifier + "</CRS>");
        const auto parsed = fixture.Parse(xml);
        REQUIRE(parsed.IsSuccess());
        WmsConnectionSpec connection;
        connection.url = "https://maps.invalid/capabilities";
        const auto standard = WmsSourceFactory::Build(connection, *parsed.GetValue(), connection.url, 51, fixture.locations, {}, fixture.ledger, fixture.identity, fixture.context, fixture.limits);
        REQUIRE(standard.IsSuccess());
        CHECK(fixture.Layer(*standard.GetValue(), identifier).GetStatus().GetCode() == StatusCode::MissingCoordinateComponent);
        connection.crsAliases.push_back({identifier, {CrsDialect::Authority, "EPSG:4326"}});
        const auto redefined = WmsSourceFactory::Build(connection, *parsed.GetValue(), connection.url, 52, fixture.locations, {}, fixture.ledger, fixture.identity, fixture.context, fixture.limits);
        CHECK(redefined.GetStatus().GetCode() == StatusCode::MissingCoordinateComponent);
        if (redefined.IsSuccess())
        {
            const auto wrong = fixture.Layer(*redefined.GetValue(), identifier);
            CHECK_FALSE(wrong.IsSuccess());
            if (wrong.IsSuccess())
            {
                const DirectGridPlan plan{{3, 2, {{10, 20, 0, 50, 0, -15}}}, {{10, 20, 70, 50}}};
                const auto request = BuildGetMapRequest(**wrong.GetValue(), plan);
                INFO("Alias wrongly prepares " << (*wrong.GetValue())->GetCrs()->GetDefinition().text << " for " << identifier);
                CHECK_FALSE(request.IsSuccess());
            }
        }
    }
}

TEST_CASE("WmsDimensionDefaultsRequireProvenIntervalMembership")
{
    WmsDimension dated;
    dated.name = "Time";
    dated.units = "ISO8601";
    dated.current = true;
    dated.nearestValue = true;
    dated.domain = "2026-01-01/2026-01-05/P2D";
    CHECK(dated.AcceptsSingleValue("2026-01-02"));
    CHECK_FALSE(dated.AcceptsSingleValue("2026-01-02", false));
    CHECK_FALSE(dated.AcceptsSingleValue("not a date"));
    const auto read = [&](const std::vector<std::string>& warnings) { return ReadWmsReportedDimensions({dated}, warnings, BudgetLedger(131072)); };
    const std::string firstHint = "99 Default value used: TIME=2026-01-01 ISO8601";
    const auto confirmed = read({firstHint, firstHint, "99 Nearest value used: ELEVATION=20 m"});
    REQUIRE(confirmed.IsSuccess());
    REQUIRE(*confirmed.GetValue());
    REQUIRE((*confirmed.GetValue())->size() == 1);
    CHECK_FALSE((*confirmed.GetValue())->front().usedNearest);
    CHECK((*confirmed.GetValue())->front().value == "2026-01-01");
    for (const auto& competing : {"99 Default value used: TIME=2026-01-02 ISO8601", "99 Default value used: TIME=1 m", "99 Nearest value used: TIME=2026-01-01 ISO8601"})
    {
        const auto ambiguous = read({firstHint, competing});
        REQUIRE(ambiguous.IsSuccess());
        CHECK_FALSE(*ambiguous.GetValue());
    }
    struct IntervalCase
    {
        const char* units;
        const char* domain;
        const char* value;
        bool usable;
    };
    const std::vector<IntervalCase> cases{
        {"m", "0/10/2", "4", true}, {"m", "0/10/2", "3", false},
        {"m", "0/10/nan", "4", false}, {"m", "0/10/-2", "4", false},
        {"m", "0/10/2/3", "4", false}, {"m", "0/10/0", "3", true},
        {"m", "0/1/0.1", "0.3", true}, {"m", "-1/1/0.2", "-0.6", true},
        {"m", "9007199254740992/9007199254741000/2", "9007199254740993", false},
        {"m", "0e0/1e1/2e0", "4e0", true},
        {"ISO8601", "2026-01-01/2026-01-05/P2D", "2026-01-03", true},
        {"ISO8601", "2026-01-01/2026-01-05/P2D", "2026-01-02", false},
        {"ISO8601", "2026-01-01/2026-01-05/Pbad", "2026-01-03", false},
        {"ISO8601", "2024-02-28/2024-03-01/P1D", "2024-02-29", true},
        {"ISO8601", "2025-02-28/2025-03-01/P1D", "2025-02-29", false},
        {"ISO8601", "2026-01-01T00:00:00Z/2026-01-01T02:00:00Z/PT1H", "2026-01-01T01:00:00Z", true},
        {"ISO8601", "2026-01-01T00:00:00Z/2026-01-01T02:00:00Z/PT1H", "2026-01-01T01:30:00Z", false},
        {"ISO8601", "2026-01-01/2026-04-01/P1M", "2026-02-01", false},
        {"ISO8601", "1900-02-28/1900-03-01/P1D", "1900-02-29", false},
        {"ISO8601", "2000-02-28/2000-03-01/P1D", "2000-02-29", true},
        {"ISO8601", "2026-01-01T00:00:00Z/2026-01-01T00:00:02Z/PT0.25S", "2026-01-01T00:00:00.750Z", true},
        {"ISO8601", "2026-01-01T00:00:00Z/2026-01-01T00:00:02Z/PT0.25S", "2026-01-01T00:00:00.751Z", false},
        {"ISO8601", "2026-01-01/2026-01-05/P1DT12H", "2026-01-02T12:00:00Z", true},
        {"ISO8601", "2026-01-01/2026-01-05/P1DT", "2026-01-02", false},
        {"ISO8601", "2026-01-01/2026-01-05/PT1S1H", "2026-01-02", false},
        {"ISO8601", "2026-01-01/2026-01-05/P1.5DT1H", "2026-01-02", false},
        {"m", "0/10/1e999999999999999999", "4", false},
        {"m", "0/10/0.000000000000000000001", "4", false},
        {"m", "0/1e18/1", "1000000000000000000", true},
        {"m", "-9000000000000000000/9000000000000000000/2", "9000000000000000000", true}};
    for (const auto& interval : cases)
    {
        WmsDimension dimension;
        dimension.name = "elevation";
        dimension.units = interval.units;
        dimension.domain = interval.domain;
        dimension.defaultValue = interval.value;
        dimension.hasDefault = true;
        INFO("Interval " << interval.domain << " default " << interval.value);
        CHECK(HasUsableDimensionDefault(dimension) == interval.usable);
    }
    for (int lower = -4; lower <= 0; lower++)
    {
        for (int step = 1; step <= 3; step++)
        {
            for (int value = -5; value <= 6; value++)
            {
                WmsDimension dimension;
                dimension.units = "m";
                dimension.hasDefault = true;
                dimension.domain = std::to_string(lower) + "/5/" + std::to_string(step);
                dimension.defaultValue = std::to_string(value);
                CHECK(HasUsableDimensionDefault(dimension) == (value >= lower && value <= 5 && (value - lower) % step == 0));
            }
        }
    }
    WmsFixture fixture;
    auto xml = XmlText();
    ReplaceText(xml, "<Name>parent</Name>", "<Name>parent</Name><Dimension name='elevation' units='m' default='3' nearestValue='false'>0/10/2</Dimension>");
    CHECK(fixture.Layer(fixture.Source(xml)).GetStatus().GetCode() == StatusCode::UnsupportedInput);
    ReplaceText(xml, "default='3'", "default='4'");
    const auto layer = fixture.Layer(fixture.Source(xml));
    REQUIRE(layer.IsSuccess());
    DirectGridPlan plan;
    plan.sourceBounds = {{10, 20, 70, 50}};
    plan.requestGrid = {3, 2, {{10, 20, 0, 50, 0, -15}}};
    const auto request = BuildGetMapRequest(**layer.GetValue(), plan);
    REQUIRE(request.IsSuccess());
    CHECK(request.GetValue()->url.find("ELEVATION=4") != std::string::npos);
}
