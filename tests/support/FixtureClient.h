#pragma once

#include <catch2/catch_amalgamated.hpp>
#include "http/HttpTransport.h"
#include "http/HttpRequest.h"
#include "ControlledClock.h"
#include <proj/internal/vendor/nlohmann/json.hpp>
#include <fstream>
#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#endif

namespace mapweaver_test
{
inline std::ifstream OpenFixtureInput(const std::string& path)
{
#ifdef _WIN32
    const auto numCharacters = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, path.c_str(), -1, nullptr, 0);
    REQUIRE(numCharacters > 0);
    std::wstring nativePath(static_cast<std::size_t>(numCharacters), L'\0');
    REQUIRE(MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, path.c_str(), -1, &nativePath[0], numCharacters) == numCharacters);
    return std::ifstream(nativePath.c_str(), std::ios::binary);
#else
    return std::ifstream(path, std::ios::binary);
#endif
}
inline std::string GetFixturePath()
{
#ifdef _WIN32
    const auto numCharacters = GetEnvironmentVariableW(L"MAPWEAVER_HTTP_FIXTURE", nullptr, 0);
    REQUIRE(numCharacters > 0);
    std::wstring nativePath(numCharacters, L'\0');
    REQUIRE(GetEnvironmentVariableW(L"MAPWEAVER_HTTP_FIXTURE", &nativePath[0], numCharacters) > 0);
    const auto numBytes = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, nativePath.c_str(), -1, nullptr, 0, nullptr, nullptr);
    REQUIRE(numBytes > 0);
    std::string path(static_cast<std::size_t>(numBytes), '\0');
    REQUIRE(WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, nativePath.c_str(), -1, &path[0], numBytes, nullptr, nullptr) == numBytes);
    path.pop_back();
    return path;
#else
    const auto* path = std::getenv("MAPWEAVER_HTTP_FIXTURE");
    REQUIRE(path != nullptr);
    return path;
#endif
}
class FixtureClient
{
public:
    explicit FixtureClient(mapweaver::BudgetLimits limits = mapweaver::BudgetLimits(), const bool createTransport = true)
        : ledger(limits.numTotalBytes), limits(std::move(limits))
    {
        auto input = OpenFixtureInput(GetFixturePath());
        REQUIRE(input.good());
        metadata = nlohmann::json::parse(input);
        if (createTransport)
        {
            const auto created = mapweaver::detail::HttpTransport::Create(ledger, this->limits);
            REQUIRE(created.IsSuccess());
            transport = *created.GetValue();
        }
    }
    ~FixtureClient()
    {
        if (!transport)
        {
            return;
        }
        transport->Close();
        WaitFor([&]
                {
                    transport->Poll();
                    return transport->IsIdle();
                });
    }
    std::string Url(const std::string& name, const std::string& route) const
    {
        return metadata.at("urls").at(name).get<std::string>() + route;
    }
    mapweaver::detail::HttpRequest Request(const std::string& name, const std::string& route, const std::string& trustName = "trusted", const std::chrono::milliseconds duration = std::chrono::seconds(5))
    {
        mapweaver::ResourceLocations locations;
        locations.resourceDirectory = metadata.at("resources").at(trustName).get<std::string>();
        const auto resources = mapweaver::detail::HttpTrustStore::Open(locations, ledger);
        REQUIRE(resources.IsSuccess());
        mapweaver::detail::HttpRequest request;
        request.url = Url(name, route);
        request.allowHttp = name == "http";
        request.sourceId = 1;
        request.trustStore = *resources.GetValue();
        request.numBodyBytes = limits.numMetadataBytes;
        request.deadline = std::chrono::steady_clock::now() + duration;
        return request;
    }
    mapweaver::Result<mapweaver::detail::HttpResponse> Run(mapweaver::detail::HttpRequest request)
    {
        const auto completed = std::make_shared<std::unique_ptr<mapweaver::Result<mapweaver::detail::HttpResponse>>>();
        const auto started = transport->Start(std::move(request), [completed](mapweaver::Result<mapweaver::detail::HttpResponse> response)
                                              {
                                                  completed->reset(new mapweaver::Result<mapweaver::detail::HttpResponse>(std::move(response)));
                                              });
        REQUIRE(started.IsSuccess());
        REQUIRE(WaitFor([&]
                        {
                            transport->Poll();
                            return *completed != nullptr;
                        }));
        return std::move(**completed);
    }
    unsigned RequestCount(const std::string& route) const
    {
        auto input = OpenFixtureInput(metadata.at("requestLog").get<std::string>());
        std::string line;
        unsigned count = 0;
        while (std::getline(input, line))
        {
            REQUIRE(line.size() < 4096);
            if (nlohmann::json::parse(line).at("route").get<std::string>() == route)
            {
                count++;
            }
        }
        return count;
    }
    static std::string Body(const mapweaver::detail::HttpResponse& response)
    {
        REQUIRE(response.body != nullptr);
        return std::string(reinterpret_cast<const char*>(response.body->GetData()), response.body->GetNumBytes());
    }
    mapweaver::detail::BudgetLedger ledger;
    mapweaver::BudgetLimits limits;
    std::shared_ptr<mapweaver::detail::HttpTransport> transport;
    nlohmann::json metadata;
};
} // namespace mapweaver_test
