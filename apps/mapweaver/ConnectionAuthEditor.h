#pragma once

#include "ConnectionStore.h"

class QWidget;
namespace mapweaver
{
namespace app
{
/** @brief 仅编辑本次草稿；取消不改变身份、不联网、不写盘。秘密通过独立缓冲返回，不进入 ConnectionRecord。 */
bool EditConnectionAuthentication(ConnectionRecord& draft, QByteArray& secret, QWidget* parent);
}
}
