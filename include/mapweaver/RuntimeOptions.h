#pragma once

#include <mapweaver/BudgetLimits.h>
#include <mapweaver/ResourceLocations.h>

namespace mapweaver
{
/** @brief 创建时复制的运行时配置；创建后不提供热调整，不根据机器自动改变默认档。 */
struct RuntimeOptions
{
    ResourceLocations resourceLocations; ///< 显式资源位置；创建成功不等于资源已经通过检查。
    BudgetLimits budgetLimits; ///< 只约束所属Runtime的资源，不合并其他Runtime或GUI分配。
};
} // namespace mapweaver
