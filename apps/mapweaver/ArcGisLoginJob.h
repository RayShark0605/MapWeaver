#pragma once

#include "ConnectionAuthProfile.h"
#include <mapweaver/MapSession.h>
#include <QByteArray>

namespace mapweaver
{
namespace app
{
/** @brief 桌面按原配置启动的一次签发及可选联邦交换；所有网络交给异步核心。
 * @details 在 GUI 线程轮询，不阻塞等待。取消后不继续交换，不安装晚到身份。 */
class ArcGisLoginJob final
{
public:
    static Result<std::shared_ptr<ArcGisLoginJob>> Start(std::shared_ptr<MapSession> session, const ConnectionAuthProfile& profile, const QByteArray& account);
    static Result<std::shared_ptr<ArcGisLoginJob>> StartBrowser(std::shared_ptr<MapSession> session, const ConnectionAuthProfile& profile);
    static Result<std::shared_ptr<ArcGisLoginJob>> RenewOAuth(std::shared_ptr<MapSession> session, const std::shared_ptr<ConnectionAuthentication>& identity);
    const std::string& GetBrowserUrl() const; ///< 只用于 StartBrowser 成功后的系统浏览器交接；不得记录该短时 URL。
    Result<std::shared_ptr<ConnectionAuthentication>> Poll();
    void Cancel();
    ~ArcGisLoginJob();
private:
    std::shared_ptr<MapSession> session;
    std::shared_ptr<TaskHandle> task;
    std::shared_ptr<ArcGisOAuthLogin> oauth;
    std::shared_ptr<ConnectionAuthentication> portal;
    ArcGisFederationRequest exchange;
    bool exchanging = false;
};
}
}
