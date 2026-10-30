#pragma once
#include "ConnectionStore.h"
#include <mapweaver/Status.h>
#include <cstdint>
#include <QVector>

namespace mapweaver
{
namespace app
{
/** @brief 服务目录的真实节点类型；所属连接并不授予连接管理权限。 */
enum class BrowserNodeKind
{
    Invalid,
    Root,
    Connection,
    Group,
    Layer,
    UnavailableLayer,
    Failure,
    Loading,
    Diagnostics,
    Diagnostic
};
enum class BrowserCommand
{
    NewConnection,
    Connect,
    Stop,
    EditConnection,
    RemoveConnection,
    AddLayer,
    AddWithOptions,
    ShowInfo,
    ToggleExpansion
};
/** @brief GUI线程复制的菜单目标；执行时须由模型重验身份，不能保留裸节点/行号。 */
struct BrowserItemContext
{
    BrowserNodeKind kind = BrowserNodeKind::Invalid;
    ConnectionProtocol rootProtocol = ConnectionProtocol::Wms;
    QUuid connectionId;
    QUuid modelIdentity;
    std::uint64_t token = 0;
    std::uint64_t revision = 0;
    std::uint64_t layerId = 0;
    bool isLoading = false;
    bool hasSource = false;
    bool hasChildren = false;
    bool backendSupported = false;
    Status status = Status::Error(StatusCode::NotReady, OperationStage::Validation, "尚未读取连接");
};
struct BrowserAction
{
    BrowserCommand command;
    QString text;
};
/** @brief 只计算适用于实际节点/状态的动作；执行端必须对当前上下文再次调用。 */
QVector<BrowserAction> GetBrowserActions(const BrowserItemContext& context);
}
}
