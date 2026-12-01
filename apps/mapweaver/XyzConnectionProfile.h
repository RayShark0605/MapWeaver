#pragma once

#include <mapweaver/XyzSourceSpec.h>
#include <QJsonObject>

namespace mapweaver
{
namespace app
{
/** @brief 连接可保存的 XYZ 非秘密配置。只保存 CRS 的定义，不序列化运行时快照或访问身份。 */
struct XyzConnectionProfile
{
    CrsDefinition crs{CrsDialect::Authority, "EPSG:3857"};
    XyzGridSpec grid;
    double servicePixelRatio = 1;
    std::string format;
    std::vector<std::string> subdomains;
    std::vector<std::pair<std::string, std::string>> constants;
    std::string attribution, attributionUrl;
};
QJsonObject EncodeXyzProfile(const XyzConnectionProfile& profile);
bool DecodeXyzProfile(const QJsonObject& object, XyzConnectionProfile& profile);
}
}
