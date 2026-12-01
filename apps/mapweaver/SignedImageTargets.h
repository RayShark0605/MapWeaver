#pragma once

#include <QJsonValue>
#include <QString>
#include <string>
#include <vector>

namespace mapweaver
{
namespace app
{
/** @brief 每行一个不含查询或用户信息的精确 HTTP(S) 原点/路径；不接受实际签名引用。 */
bool ReadSignedImageTargets(const QString& text, std::vector<std::string>& roots);
QString WriteSignedImageTargets(const std::vector<std::string>& roots);
QJsonArray EncodeSignedImageTargets(const std::vector<std::string>& roots);
bool DecodeSignedImageTargets(const QJsonValue& value, std::vector<std::string>& roots);
}
}
