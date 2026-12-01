#include "arcgis/OAuthLoopback.h"
#include "arcgis/OAuthProof.h"
#include <chrono>
#include <iostream>
#include <thread>

/** 仅供受控测试：标准输出通过管道把测试事务的回环地址、state 交给测试浏览器，不输出 verifier 或收到的 code。 */
int main(const int count, char** arguments)
{
    using namespace mapweaver;
    using namespace mapweaver::detail;
    if (count != 4)
    {
        return 2;
    }
    const auto vector = OAuthS256("dBjftJeZ4CVP-mB92K27uhbUJU1p1r_wW1gFWFOEjXk");
    if (!vector.IsSuccess() || *vector.GetValue() != "E9Melhoa2OwvFrEMTJguCHaoeK1t8URWbuGJSstw-cM" || OAuthS256("short").IsSuccess())
    {
        return 3;
    }
    const auto first = CreateOAuthProof(), second = CreateOAuthProof();
    if (!first.IsSuccess() || !second.IsSuccess())
    {
        return 4;
    }
    const auto& proof = **first.GetValue();
    if (proof.state == (*second.GetValue())->state || proof.verifier == (*second.GetValue())->verifier || proof.verifier == proof.state || proof.verifier.size() != 43 || proof.challenge.size() != 43)
    {
        return 5;
    }
    const std::string scenario = arguments[3];
    const auto requestedPort = static_cast<std::uint16_t>(std::stoul(arguments[2]));
    const auto listener = OAuthLoopback::Open(arguments[1], requestedPort, scenario != "unregistered-port", "/map/oauth-return");
    if (scenario == "occupied" || scenario == "unregistered-port" || scenario == "not-loopback")
    {
        return !listener.IsSuccess() && listener.GetStatus().GetCode() == (scenario == "occupied" ? StatusCode::TransportError : StatusCode::InvalidArgument) ? 0 : 6;
    }
    if (!listener.IsSuccess())
    {
        return 7;
    }
    const auto server = *listener.GetValue();
    std::cout << server->GetRedirectUri() << '\n'
              << proof.state << std::endl;
    const auto issuer = "https://issuer.example.invalid";
    if (scenario == "cancel")
    {
        std::string command;
        std::getline(std::cin, command);
        server->Close();
        return command == "cancel" && server->Poll(proof.state, issuer).GetStatus().GetCode() == StatusCode::Closed ? 0 : 8;
    }
    const auto limit = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    do
    {
        const auto result = server->Poll(proof.state, issuer);
        if (result.GetStatus().GetCode() != StatusCode::NotReady)
        {
            const bool correct = scenario == "denied" ? result.GetStatus().GetCode() == StatusCode::Canceled : result.IsSuccess() && *result.GetValue() == "synthetic +/ret";
            return correct && server->Poll(proof.state, issuer).GetStatus().GetCode() == StatusCode::Closed ? 0 : 9;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(3));
    } while (std::chrono::steady_clock::now() < limit);
    return 10;
}
