#pragma once

#include <string>

namespace mapweaver
{
/**
 * @brief 调用者显式提供的资源包位置，字符串为UTF-8，不搜索环境或其他GIS安装。
 * @details 运行时创建不读取或下载该位置；需要资源的后续后台操作独立验证。
 * 空位置不代表自动发现资源，使用依赖资源的操作时必须明确失败。
 */
struct ResourceLocations
{
    std::string resourceDirectory; ///< 显式资源目录；相应操作负责验证其版本、内容与可用性。
};
} // namespace mapweaver
