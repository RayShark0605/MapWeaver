#pragma once

#include "warp/OperationBridge.h"

namespace mapweaver
{
namespace detail
{
/**
 * @brief 解释本项目慢字段归约器的有界结果，不调用CRT strtod/errno。
 * @param normalized 借用的零结尾字段；只能来自OperationText的768位整数系数及有界指数归约。
 * @param value 成功解释后的值；语法/范围失败写零，工作失败不发布候选。
 * @param valid 正常解释成功为true；正常范围失败为false。
 * @return 原Scope首失败，或Ok；Ok不表示字段一定在原库成功范围内。
 * @details 私有C++17实现，只读当前舍入模式；不保留参数、不申请拥有型容器、不改变errno/locale。
 * 当前原库范围策略绑定受测Windows组合，不由该原语签发完整CRT/PROJ或其他平台资格。
 */
OperationStatus ConvertOperationSlowField(const char* normalized, double& value, bool& valid) noexcept;
} // namespace detail
} // namespace mapweaver
