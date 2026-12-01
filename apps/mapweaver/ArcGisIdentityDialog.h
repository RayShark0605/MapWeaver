#pragma once

#include "ConnectionStore.h"
#include <mapweaver/Runtime.h>

class QWidget;
namespace mapweaver
{
namespace app
{
/** @brief 用户明确选择“登录并应用”才向显示的签发方提交凭据；取消不落盘，不激活晚到令牌。 */
bool ChooseArcGisIdentity(ConnectionRecord& draft, std::shared_ptr<ConnectionAuthentication>& granted, QByteArray& issuerAccount, const std::shared_ptr<Runtime>& runtime, const std::shared_ptr<MapSession>& session, QWidget* parent);
}
}
