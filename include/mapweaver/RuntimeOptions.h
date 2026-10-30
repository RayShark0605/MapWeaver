#pragma once

#include <mapweaver/BudgetLimits.h>
#include <mapweaver/ResourceLocations.h>
#include <mapweaver/ProxyOptions.h>
#include <mapweaver/CoordinateOperationPolicy.h>

namespace mapweaver
{
/** @brief 创建时复制的资源/预算配置；不热调默认档，代理可通过独立接口显式更新。 */
struct RuntimeOptions
{
    ResourceLocations resourceLocations; ///< 显式资源位置；创建成功不等于资源已经通过检查。
    BudgetLimits budgetLimits; ///< 只约束所属Runtime的资源，不合并其他Runtime或GUI分配。
    ProxyOptions proxyOptions; ///< 旧SDK缺省直连；官方桌面显式采用System，可独立更新。
    CoordinateOperationPolicy coordinateOperationPolicy = CoordinateOperationPolicy::Strict; ///< 创建后固定；桌面显式采用BestAvailable。
};
} // namespace mapweaver
