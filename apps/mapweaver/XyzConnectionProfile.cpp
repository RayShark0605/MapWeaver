#include "XyzConnectionProfile.h"
#include <QJsonArray>
#include <cmath>
#include <limits>

namespace mapweaver
{
namespace app
{
namespace
{
bool Count(const QJsonValue& value, std::uint32_t& result)
{
    const auto number = value.toDouble(-1);
    if (!value.isDouble() || !std::isfinite(number) || number < 0 || number > std::numeric_limits<std::uint32_t>::max() || std::trunc(number) != number)
    {
        return false;
    }
    result = static_cast<std::uint32_t>(number);
    return true;
}
bool Text(const QJsonValue& value, std::string& target)
{
    if (!value.isString() || value.toString().size() > 65536)
    {
        return false;
    }
    target = value.toString().toStdString();
    return target.size() <= 65536;
}
template <std::size_t Size>
bool Coordinates(const QJsonValue& value, std::array<double, Size>& target)
{
    const auto array = value.toArray();
    if (!value.isArray() || array.size() != static_cast<qsizetype>(Size))
    {
        return false;
    }
    for (std::size_t index = 0; index < Size; index++)
    {
        if (!array.at(index).isDouble() || !std::isfinite(array.at(index).toDouble()))
        {
            return false;
        }
        target[index] = array.at(index).toDouble();
    }
    return true;
}
}
QJsonObject EncodeXyzProfile(const XyzConnectionProfile& profile)
{
    const auto& grid = profile.grid;
    QJsonArray levels, domains, constants;
    for (const auto& level : grid.levels)
    {
        QJsonObject row{{"z", static_cast<qint64>(level.zoom)}, {"resolution", level.resolution}, {"columns", static_cast<qint64>(level.matrixWidth)}, {"rows", static_cast<qint64>(level.matrixHeight)}};
        if (level.hasLimits)
        {
            QJsonArray limits;
            for (const auto value : level.limits)
            {
                limits.append(static_cast<qint64>(value));
            }
            row.insert("limits", limits);
        }
        levels.append(row);
    }
    for (const auto& name : profile.subdomains)
    {
        domains.append(QString::fromStdString(name));
    }
    for (const auto& item : profile.constants)
    {
        constants.append(QJsonArray{QString::fromStdString(item.first), QString::fromStdString(item.second)});
    }
    QJsonObject out{{"kind", grid.kind == XyzGridKind::Regional ? "regional" : "web-mercator"}, {"crs", QJsonObject{{"dialect", static_cast<int>(profile.crs.dialect)}, {"text", QString::fromStdString(profile.crs.text)}}}, {"origin", QJsonArray{grid.origin[0], grid.origin[1]}}, {"tileSize", QJsonArray{static_cast<qint64>(grid.tileWidth), static_cast<qint64>(grid.tileHeight)}}, {"levels", levels}, {"pixelRatio", profile.servicePixelRatio}, {"format", QString::fromStdString(profile.format)}, {"subdomains", domains}, {"constants", constants}, {"attribution", QString::fromStdString(profile.attribution)}, {"attributionUrl", QString::fromStdString(profile.attributionUrl)}};
    if (grid.hasDisplayBounds)
    {
        out.insert("displayBounds", QJsonArray{grid.displayBounds[0], grid.displayBounds[1], grid.displayBounds[2], grid.displayBounds[3]});
    }
    return out;
}
bool DecodeXyzProfile(const QJsonObject& object, XyzConnectionProfile& profile)
{
    XyzConnectionProfile decoded;
    auto& grid = decoded.grid;
    grid.hasDisplayBounds = object.contains("displayBounds");
    const auto kind = object.value("kind").toString();
    const auto crs = object.value("crs").toObject();
    const auto dialect = crs.value("dialect").toInt(-1);
    const auto tile = object.value("tileSize").toArray();
    if (object.size() != (grid.hasDisplayBounds ? 12 : 11) || (kind != QStringLiteral("regional") && kind != QStringLiteral("web-mercator")) || crs.size() != 2 || dialect < 0 || dialect > static_cast<int>(CrsDialect::Proj) || !Text(crs.value("text"), decoded.crs.text) || decoded.crs.text.empty() || !Coordinates(object.value("origin"), grid.origin) || tile.size() != 2 || !Count(tile[0], grid.tileWidth) || !Count(tile[1], grid.tileHeight))
    {
        return false;
    }
    grid.kind = kind == QStringLiteral("regional") ? XyzGridKind::Regional : XyzGridKind::WebMercator;
    decoded.crs.dialect = static_cast<CrsDialect>(dialect);
    decoded.servicePixelRatio = object.value("pixelRatio").toDouble(-1);
    if (!std::isfinite(decoded.servicePixelRatio) || decoded.servicePixelRatio <= 0 || !Text(object.value("format"), decoded.format) || !Text(object.value("attribution"), decoded.attribution) || !Text(object.value("attributionUrl"), decoded.attributionUrl) || (grid.hasDisplayBounds && !Coordinates(object.value("displayBounds"), grid.displayBounds)))
    {
        return false;
    }
    const auto levels = object.value("levels").toArray(), domains = object.value("subdomains").toArray(), constants = object.value("constants").toArray();
    if (!object.value("levels").isArray() || !object.value("subdomains").isArray() || !object.value("constants").isArray() || levels.size() > 256 || domains.size() > 128 || constants.size() > 128)
    {
        return false;
    }
    for (const auto& value : levels)
    {
        const auto row = value.toObject();
        XyzGridLevel level;
        level.hasLimits = row.contains("limits");
        level.resolution = row.value("resolution").toDouble(-1);
        if (row.size() != (level.hasLimits ? 5 : 4) || !Count(row.value("z"), level.zoom) || !Count(row.value("columns"), level.matrixWidth) || !Count(row.value("rows"), level.matrixHeight) || !std::isfinite(level.resolution) || level.resolution <= 0)
        {
            return false;
        }
        if (level.hasLimits)
        {
            const auto limits = row.value("limits").toArray();
            if (limits.size() != 4)
            {
                return false;
            }
            for (std::size_t index = 0; index < 4; index++)
            {
                if (!Count(limits.at(index), level.limits[index]))
                {
                    return false;
                }
            }
        }
        grid.levels.push_back(level);
    }
    for (const auto& name : domains)
    {
        std::string domain;
        if (!Text(name, domain))
        {
            return false;
        }
        decoded.subdomains.push_back(std::move(domain));
    }
    for (const auto& pair : constants)
    {
        const auto values = pair.toArray();
        std::pair<std::string, std::string> entry;
        if (values.size() != 2 || !Text(values[0], entry.first) || !Text(values[1], entry.second))
        {
            return false;
        }
        decoded.constants.push_back(std::move(entry));
    }
    profile = std::move(decoded);
    return true;
}
}
}
