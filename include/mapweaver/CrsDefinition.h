#pragma once

#include <string>

namespace mapweaver
{
/** @brief CRS输入方言；Wkt由后台区分WKT2、常见WKT1和Esri WKT。 */
enum class CrsDialect
{
    Authority,
    Wkt,
    ProjJson,
    Proj
};

/**
 * @brief 拥有UTF-8完整定义的输入值，不是坐标操作或任意pipeline。
 * @details A批次接受最多64KiB、最多64层语法嵌套；更小的运行时预算仍适用。
 * 仅解析可完整解释的二维CRS，增加通用预算不会放宽后台解析器的安全输入边界。
 * 权威入口必须含明确命名空间及代码，不通过名称搜索、裸整数或网络猜测定义。
 * 显式资源导入另属资源管理，文本中的文件/URL不会授权额外访问。
 * 调用者在提交期间不得并发修改本值；入场成功后核心拥有独立副本。
 */
struct CrsDefinition
{
    CrsDialect dialect = CrsDialect::Authority;
    std::string text;
};
} // namespace mapweaver
