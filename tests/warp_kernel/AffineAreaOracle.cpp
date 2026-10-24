#include "warp/AffineArea.h"
#include <chrono>
#include <cstring>
#include <iostream>
#include <memory>

using namespace mapweaver::detail;

namespace
{
double ReadBinary64()
{
    std::uint64_t bits = 0;
    std::cin >> bits;
    double value = 0;
    std::memcpy(&value, &bits, sizeof(value));
    return value;
}
}

int main()
{
    std::uint32_t numCases = 0;
    std::cin >> numCases;
    if (!std::cin || numCases > 512)
    {
        return 1;
    }
    const BudgetLedger ledger(8 * 1024 * 1024);
    const WorkContext context{std::make_shared<StopRecord>(), std::chrono::steady_clock::now() + std::chrono::seconds(30)};
    for (std::uint32_t index = 0; index < numCases; index++)
    {
        AffinePixelMap mapping;
        for (auto& coefficient : mapping.coefficients)
        {
            coefficient = ReadBinary64();
        }
        const PixelRegion region{ReadBinary64(), ReadBinary64(), ReadBinary64(), ReadBinary64()};
        SourceGridShape source;
        std::cin >> source.width >> source.height;
        if (!std::cin)
        {
            return 2;
        }
        const auto result = BuildAffineAreaWeights(mapping, region, source, ledger, context);
        if (!result.IsSuccess())
        {
            return 3;
        }
        std::cout << index << " " << result.GetValue()->GetNumWeights() << "\n";
        // 测试协议的十进制格式化不属于产品工作路径；原权重不经过浮点转换。
        ExactArithmeticDomain domain(ledger, context);
        ExactArithmeticScope scope(domain);
        for (std::uint64_t weightIndex = 0; weightIndex < result.GetValue()->GetNumWeights(); weightIndex++)
        {
            const auto& weight = result.GetValue()->GetWeights()[weightIndex];
            std::cout << weight.sourceColumn << " " << weight.sourceRow << " " << boost::multiprecision::numerator(weight.fraction) << " " << boost::multiprecision::denominator(weight.fraction) << "\n";
        }
    }
    return std::cin && std::cout ? 0 : 4;
}
