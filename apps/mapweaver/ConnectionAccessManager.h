#pragma once

#include "ConnectionStore.h"
#include "ProtectedCredentialStore.h"
#include "ArcGisLoginJob.h"
#include <mapweaver/Runtime.h>
#include <QHash>
#include <QObject>
#include <QTimer>
#include <functional>

namespace mapweaver
{
namespace app
{
/** @brief 主窗口会话中的逐连接身份。只在操作需要时读取该连接主动记住的一项，不扫描凭据目录。
 * @details 调用限 GUI 线程。返回的核心身份可供后台读取，不返回明文。 */
class ConnectionAccessManager final : public QObject
{
public:
    ConnectionAccessManager(const QString& configPath, std::shared_ptr<Runtime> runtime, std::shared_ptr<MapSession> session = {});
    Result<std::shared_ptr<ConnectionAuthentication>> Resolve(const ConnectionRecord& record);
    Status Activate(const ConnectionRecord& record, QByteArray secret);
    Status ActivateArcGis(const ConnectionRecord& record, const std::shared_ptr<ConnectionAuthentication>& identity, QByteArray issuerAccount);
    bool IsRenewing(const ConnectionRecord& record) const;
    QUuid FindConnection(const std::shared_ptr<ConnectionAuthentication>& identity) const;
    void CancelRenewals();
    void CancelRenewal(const QUuid& revision);
    void SetRenewalFinished(std::function<void(const QUuid&, const QUuid&, const Status&)> finished);
    Status Forget(const ConnectionRecord& record);
    void Revoke(const ConnectionRecord& record);
private:
    struct Entry
    {
        QByteArray binding;
        std::shared_ptr<ConnectionAuthentication> identity;
        QUuid connectionId;
        QByteArray savedRevision; ///< 只存本连接 OAuth 的密文版本；不把已被删除或轮换的文件重新覆盖。
    };
    QByteArray Binding(const ConnectionRecord& record) const;
    Status SaveToken(const ConnectionRecord& record, const std::shared_ptr<ConnectionAuthentication>& identity);
    Status SaveOAuth(const ConnectionRecord& record, const std::shared_ptr<ConnectionAuthentication>& identity, bool includeRefresh, const QByteArray* expectedRevision, QByteArray* savedRevision);
    Result<std::shared_ptr<ConnectionAuthentication>> BeginRenewal(const ConnectionRecord& record);
    void PollRenewals();
    std::shared_ptr<Runtime> runtime;
    ProtectedCredentialStore vault;
    QHash<QUuid, Entry> entries;
    struct Renewal
    {
        ConnectionRecord connection;
        std::shared_ptr<ArcGisLoginJob> job;
    };
    std::shared_ptr<MapSession> session;
    QHash<QUuid, Renewal> renewals;
    QHash<QUuid, Status> renewalFailures;
    QTimer timer;
    std::function<void(const QUuid&, const QUuid&, const Status&)> finished;
};
}
}
