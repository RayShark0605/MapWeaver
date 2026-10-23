#pragma once

#include "runtime/RuntimeState.h"
#include <catch2/catch_amalgamated.hpp>
#include <fstream>
#include <iterator>

namespace mapweaver_test
{
inline std::vector<std::uint8_t> ReadPng(const std::string& name)
{
    std::ifstream input(std::string(MAPWEAVER_TEST_PNG_FIXTURES) + "/" + name + ".png", std::ios::binary);
    REQUIRE(input.good());
    return {std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
}
struct ImageFixture
{
    ImageFixture() : ledger(limits.numTotalBytes)
    {
        context.stop = std::make_shared<mapweaver::detail::StopRecord>();
        context.deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    }
    mapweaver::BudgetLimits limits;
    mapweaver::detail::BudgetLedger ledger;
    mapweaver::detail::WorkContext context;
};
} // namespace mapweaver_test
