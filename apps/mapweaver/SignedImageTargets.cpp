#include "SignedImageTargets.h"
#include "http/SignedImageReference.h"
#include <QJsonArray>
#include <QStringList>

namespace mapweaver
{
namespace app
{
bool ReadSignedImageTargets(const QString& text, std::vector<std::string>& roots)
{
    if (text.size() > 65536)
    {
        return false;
    }
    std::vector<std::string> parsed;
    for (const auto& line : text.split(QLatin1Char('\n')))
    {
        const auto value = line.trimmed();
        if (!value.isEmpty())
        {
            parsed.push_back(value.toStdString());
        }
    }
    if (!mapweaver::detail::ValidateSignedImageTargets(parsed).IsSuccess())
    {
        return false;
    }
    roots = std::move(parsed);
    return true;
}
QString WriteSignedImageTargets(const std::vector<std::string>& roots)
{
    QStringList lines;
    for (const auto& root : roots)
    {
        lines.push_back(QString::fromStdString(root));
    }
    return lines.join(QLatin1Char('\n'));
}
QJsonArray EncodeSignedImageTargets(const std::vector<std::string>& roots)
{
    QJsonArray values;
    for (const auto& root : roots)
    {
        values.append(QString::fromStdString(root));
    }
    return values;
}
bool DecodeSignedImageTargets(const QJsonValue& value, std::vector<std::string>& roots)
{
    if (!value.isArray() || value.toArray().size() > 32)
    {
        return false;
    }
    std::vector<std::string> parsed;
    for (const auto& target : value.toArray())
    {
        if (!target.isString() || target.toString().size() > 4096)
        {
            return false;
        }
        parsed.push_back(target.toString().toStdString());
    }
    if (!mapweaver::detail::ValidateSignedImageTargets(parsed).IsSuccess())
    {
        return false;
    }
    roots = std::move(parsed);
    return true;
}
}
}
