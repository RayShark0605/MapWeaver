#pragma once

#include "ConnectionStore.h"

class QWidget;
namespace mapweaver
{
namespace app
{
/** @brief 编辑 XYZ 网格、瓦片和署名的非秘密草稿。取消不修改连接，应用也不发起地图请求。 */
bool EditXyzProfile(ConnectionRecord& draft, QWidget* parent);
}
}
