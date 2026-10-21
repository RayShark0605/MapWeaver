#pragma once

#include <catch2/catch_amalgamated.hpp>
#include <mapweaver/CrsSnapshot.h>
#include <mapweaver/Runtime.h>
#include "ControlledClock.h"

namespace mapweaver_test
{
class CrsFixture
{
public:
    explicit CrsFixture(mapweaver::RuntimeOptions options = mapweaver::RuntimeOptions())
    {
        options.resourceLocations.resourceDirectory = MAPWEAVER_TEST_RESOURCES;
        const auto created = mapweaver::Runtime::Create(options);
        REQUIRE(created.IsSuccess());
        runtime = *created.GetValue();
        const auto createdSession = runtime->CreateMapSession();
        REQUIRE(createdSession.IsSuccess());
        session = *createdSession.GetValue();
    }
    ~CrsFixture()
    {
        const auto close = runtime->Close();
        WaitFor([&]
                {
                    return close->GetState().IsQuiescent();
                });
    }
    mapweaver::TaskOutcome ResolveOutcome(const mapweaver::CrsDefinition& definition)
    {
        const auto submitted = session->ResolveCrs(definition);
        REQUIRE(submitted.IsSuccess());
        const auto task = *submitted.GetValue();
        REQUIRE(WaitFor([&]
                        {
                            return task->GetOutcome().IsSuccess();
                        }));
        return *task->GetOutcome().GetValue();
    }
    std::shared_ptr<const mapweaver::CrsSnapshot> Resolve(const mapweaver::CrsDefinition& definition)
    {
        const auto outcome = ResolveOutcome(definition);
        INFO("completion=" << static_cast<int>(outcome.GetCompletionStatus().GetCode()) << " " << outcome.GetCompletionStatus().GetDiagnostic());
        REQUIRE(outcome.GetCompletionStatus().IsSuccess());
        const auto value = outcome.GetCrs();
        REQUIRE(value.IsSuccess());
        return *value.GetValue();
    }
    std::shared_ptr<mapweaver::Runtime> runtime;
    std::shared_ptr<mapweaver::MapSession> session;
};

inline mapweaver::CrsDefinition EngineeringDefinition(const std::string& unit, const std::string& factor, const std::string& firstDirection = "east", const std::string& secondDirection = "north")
{
    return {mapweaver::CrsDialect::Wkt, "ENGCRS[\"Fixture local plane\",EDATUM[\"Fixture local frame\"],CS[Cartesian,2],AXIS[\"first\"," + firstDirection + ",ORDER[1]],AXIS[\"second\"," + secondDirection + ",ORDER[2]],LENGTHUNIT[\"" + unit + "\"," + factor + "]]"};
}
} // namespace mapweaver_test
