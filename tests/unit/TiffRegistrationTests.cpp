#include "image/TiffRegistration.h"
#include <catch2/catch_amalgamated.hpp>
#include <cmath>
#include <limits>

namespace
{
using namespace mapweaver;
using namespace mapweaver::detail;

class RegistrationCase
{
  public:
    BudgetLimits limits;
    BudgetLedger ledger{limits.numTotalBytes};
    const std::shared_ptr<const void> owner = std::make_shared<const int>(1);
    WorkContext work{std::make_shared<StopRecord>(), std::chrono::steady_clock::now() + std::chrono::seconds(30)};
    std::shared_ptr<const ResourceBundle> resources;
    RegistrationCase()
    {
        ResourceLocations locations;
        locations.resourceDirectory = MAPWEAVER_TEST_RESOURCES;
        const auto bundle = ResourceBundle::Open(locations, ledger, &work);
        REQUIRE(bundle.IsSuccess());
        resources = *bundle.GetValue();
    }
    std::shared_ptr<const CrsSnapshot> Crs(const std::string& value, const CrsDialect dialect = CrsDialect::Authority)
    {
        const auto crs = CrsResolver::ResolvePrepared({dialect, value}, resources, ledger, owner, work, limits);
        INFO(value.substr(0, 75) << " : " << crs.GetStatus().GetDiagnostic());
        REQUIRE(crs.IsSuccess());
        return *crs.GetValue();
    }
    TiffEmbeddedRegistration Evidence(const CrsSnapshot& crs, const PixelGrid& grid, const std::array<int, 2>& mapping)
    {
        TiffEmbeddedRegistration embedded;
        embedded.hasDeclaration = true;
        embedded.hasTransform = true;
        embedded.wkt = crs.GetCanonicalWkt();
        embedded.grid = grid;
        embedded.dataAxisToCrsAxis = mapping;
        return embedded;
    }
    Result<TiffRegistrationMatch> Check(const TiffEmbeddedRegistration& evidence, const PixelGrid& grid, const CrsSnapshot& crs)
    {
        return CheckTiffRegistration(evidence, grid, crs, resources, ledger, work, limits);
    }
};

void RequireMatch(const Result<TiffRegistrationMatch>& actual, const double expected = 0)
{
    INFO(static_cast<int>(actual.GetStatus().GetCode()) << " " << actual.GetStatus().GetDiagnostic());
    REQUIRE(actual.IsSuccess());
    CHECK(actual.GetValue()->kind == TiffRegistrationKind::Matched);
    CHECK(std::abs(actual.GetValue()->maximumSourcePixelError - expected) < 1e-10);
}
} // namespace

TEST_CASE("TiffRegistrationAxisAliasAndAlreadyNormalizedPoint")
{
    RegistrationCase fixture;
    const auto mercator = fixture.Crs("EPSG:3857");
    const auto legacy = fixture.Crs("ESRI:102100");
    const PixelGrid area{64, 32, {{1000, 10, 0, 2000, 0, -10}}};
    RequireMatch(fixture.Check(fixture.Evidence(*mercator, area, {{1, 2}}), area, *mercator));
    RequireMatch(fixture.Check(fixture.Evidence(*legacy, area, {{1, 2}}), area, *mercator));
    RequireMatch(fixture.Check(fixture.Evidence(*mercator, area, {{1, 2}}), area, *legacy));
    // Point 的样本中心 (1005,1995) 由 GDAL 转为 (1000,2000)；验证层不能再平移半像元。
    auto point = fixture.Evidence(*mercator, area, {{1, 2}});
    RequireMatch(fixture.Check(point, area, *mercator));
    point.grid.transform[0] = 1005;
    point.grid.transform[3] = 1995;
    CHECK(fixture.Check(point, area, *mercator).GetStatus().GetCode() == StatusCode::UnprovenGeometry);
    const auto latLon = fixture.Crs("EPSG:4326");
    const auto lonLat = fixture.Crs("OGC:CRS84");
    const PixelGrid xy{64, 32, {{-77.2, .01, .00025, 41.3, .00007, -.009}}};
    RequireMatch(fixture.Check(fixture.Evidence(*latLon, xy, {{2, 1}}), xy, *latLon));
    RequireMatch(fixture.Check(fixture.Evidence(*lonLat, xy, {{1, 2}}), xy, *latLon));
    PixelGrid asLatLon = xy;
    for (std::size_t k = 0; k < 3; k++)
    {
        asLatLon.transform[k] = xy.transform[3 + k];
        asLatLon.transform[3 + k] = -xy.transform[k];
    }
    RequireMatch(fixture.Check(fixture.Evidence(*latLon, asLatLon, {{1, -2}}), xy, *lonLat));
    CHECK(fixture.Check(fixture.Evidence(*latLon, xy, {{1, 2}}), xy, *latLon).GetStatus().GetCode() == StatusCode::UnprovenGeometry);
}

TEST_CASE("TiffRegistrationCornerEuclideanThresholdAndRotation")
{
    RegistrationCase fixture;
    const auto crs = fixture.Crs("EPSG:3857");
    const PixelGrid reference{64, 32, {{0, 1, 0, 0, 0, 1}}};
    auto evidence = fixture.Evidence(*crs, reference, {{1, 2}});
    evidence.grid.transform[0] = 0.001;
    RequireMatch(fixture.Check(evidence, reference, *crs), 0.001);
    evidence.grid.transform[0] = std::nextafter(0.001, 1.0);
    CHECK(fixture.Check(evidence, reference, *crs).GetStatus().GetCode() == StatusCode::UnprovenGeometry);
    evidence.grid.transform[0] = .0008;
    evidence.grid.transform[3] = .0008;
    CHECK(fixture.Check(evidence, reference, *crs).GetStatus().GetCode() == StatusCode::UnprovenGeometry);
    evidence.grid.transform[0] = .0006;
    evidence.grid.transform[3] = .0006;
    RequireMatch(fixture.Check(evidence, reference, *crs), std::hypot(.0006, .0006));
    evidence.grid = reference;
    evidence.grid.transform[1] += .00055 / 64;
    evidence.grid.transform[2] += .00055 / 32;
    CHECK(fixture.Check(evidence, reference, *crs).GetStatus().GetCode() == StatusCode::UnprovenGeometry);
    const PixelGrid rotated{64, 32, {{1000, 3, -.8, 2000, 1.1, 2.6}}};
    auto shifted = fixture.Evidence(*crs, rotated, {{1, 2}});
    shifted.grid.transform[0] += .0006 * 3 - .00025 * .8;
    shifted.grid.transform[3] += .0006 * 1.1 + .00025 * 2.6;
    RequireMatch(fixture.Check(shifted, rotated, *crs), std::hypot(.0006, .00025));
    shifted.grid.transform[5] *= -1;
    CHECK(fixture.Check(shifted, rotated, *crs).GetStatus().GetCode() == StatusCode::UnprovenGeometry);
}

TEST_CASE("TiffRegistrationDoesNotGuessMissingGeometryDatumOrUnits")
{
    RegistrationCase fixture;
    const auto crs = fixture.Crs("EPSG:4326");
    const PixelGrid reference{64, 32, {{-120, .01, 0, 42, 0, -.01}}};
    TiffEmbeddedRegistration empty;
    const auto absent = fixture.Check(empty, reference, *crs);
    REQUIRE(absent.IsSuccess());
    CHECK(absent.GetValue()->kind == TiffRegistrationKind::NotDeclared);
    empty.hasDeclaration = true;
    CHECK(fixture.Check(empty, reference, *crs).GetStatus().GetCode() == StatusCode::UnprovenGeometry);
    const auto wrongDatum = fixture.Crs("EPSG:4269");
    CHECK(fixture.Check(fixture.Evidence(*wrongDatum, reference, {{2, 1}}), reference, *crs).GetStatus().GetCode() == StatusCode::UnprovenCrsRelation);
    auto bad = fixture.Evidence(*crs, reference, {{2, 1}});
    bad.hasUnknownGeoRegistration = true;
    CHECK(fixture.Check(bad, reference, *crs).GetStatus().GetCode() == StatusCode::UnprovenGeometry);
    bad.hasUnknownGeoRegistration = false;
    bad.grid.numRows++;
    CHECK(fixture.Check(bad, reference, *crs).GetStatus().GetCode() == StatusCode::InvalidImage);
    bad.grid = reference;
    bad.dataAxisToCrsAxis = {{1, 1}};
    CHECK(fixture.Check(bad, reference, *crs).GetStatus().GetCode() == StatusCode::UnprovenGeometry);
    bad.dataAxisToCrsAxis = {{2, 1}};
    bad.wkt = "GEOGCRS[";
    CHECK_FALSE(fixture.Check(bad, reference, *crs).IsSuccess());
    const auto metres = fixture.Crs("EPSG:26943");
    const auto feet = fixture.Crs("EPSG:2227");
    CHECK(fixture.Check(fixture.Evidence(*feet, reference, {{1, 2}}), reference, *metres).GetStatus().GetCode() == StatusCode::UnprovenCrsRelation);
    const auto rotated = fixture.Crs("EPSG:32611");
    CHECK(fixture.Check(fixture.Evidence(*rotated, reference, {{1, 2}}), reference, *metres).GetStatus().GetCode() == StatusCode::UnprovenCrsRelation);
    const auto local = fixture.Crs("ENGCRS[\"Independent local\",EDATUM[\"Unknown local origin\"],CS[Cartesian,2],AXIS[\"x\",east,ORDER[1]],AXIS[\"y\",north,ORDER[2]],LENGTHUNIT[\"metre\",1]]", CrsDialect::Wkt);
    CHECK(fixture.Check(fixture.Evidence(*local, reference, {{1, 2}}), reference, *local).GetStatus().GetCode() == StatusCode::UnprovenCrsRelation);
    auto good = fixture.Evidence(*crs, reference, {{2, 1}});
    auto bounded = fixture.limits;
    bounded.numMetadataBytes = 32;
    CHECK(CheckTiffRegistration(good, reference, *crs, fixture.resources, fixture.ledger, fixture.work, bounded).GetStatus().GetCode() == StatusCode::ResourceExhausted);
    BudgetLedger tooSmall(2048);
    CHECK(CheckTiffRegistration(good, reference, *crs, fixture.resources, tooSmall, fixture.work, fixture.limits).GetStatus().GetCode() == StatusCode::ResourceExhausted);
    CHECK(tooSmall.GetUsedBytes() == 0);
    good.hasDeclaration = false;
    CHECK(fixture.Check(good, reference, *crs).GetStatus().GetCode() == StatusCode::UnprovenGeometry);
    good.hasDeclaration = true;
    good.grid.transform[3] = std::numeric_limits<double>::infinity();
    CHECK(fixture.Check(good, reference, *crs).GetStatus().GetCode() == StatusCode::InvalidImage);
    fixture.work.stop->reason.store(StatusCode::Canceled);
    CHECK(fixture.Check(empty, reference, *crs).GetStatus().GetCode() == StatusCode::Canceled);
    fixture.work.stop->reason.store(StatusCode::Ok);
    fixture.work.deadline = std::chrono::steady_clock::now() - std::chrono::milliseconds(1);
    CHECK(fixture.Check(good, reference, *crs).GetStatus().GetCode() == StatusCode::DeadlineExceeded);
}
