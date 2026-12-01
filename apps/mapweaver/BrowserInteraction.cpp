#include "BrowserInteraction.h"
namespace mapweaver
{
namespace app
{
QVector<BrowserAction> GetBrowserActions(const BrowserItemContext& context)
{
    QVector<BrowserAction> actions;
    if (context.kind == BrowserNodeKind::Invalid)
    {
        return actions;
    }
    if (context.kind == BrowserNodeKind::Root)
    {
        const auto group = context.rootProtocol == ConnectionProtocol::Wms ? QStringLiteral("WMS/WMTS") : GetConnectionProtocolName(context.rootProtocol);
        actions.push_back({BrowserCommand::NewConnection, QStringLiteral("新建%1连接…").arg(group)});
    }
    else if (context.isArcResource && context.kind != BrowserNodeKind::Connection)
    {
        if (context.backendSupported)
        {
            actions.push_back({context.isLoading ? BrowserCommand::Stop : BrowserCommand::Connect, context.isLoading ? QStringLiteral("停止读取") : context.hasSource ? QStringLiteral("刷新此目录或服务") : QStringLiteral("读取服务资源")});
        }
    }
    else if (context.kind == BrowserNodeKind::Connection)
    {
        if (context.rootProtocol == ConnectionProtocol::Xyz)
        {
            actions.push_back({BrowserCommand::AddLayer, QStringLiteral("添加到地图")});
        }
        else if (context.backendSupported)
        {
            actions.push_back(context.isLoading ? BrowserAction{BrowserCommand::Stop, QStringLiteral("停止读取")} : BrowserAction{BrowserCommand::Connect, context.hasSource ? QStringLiteral("刷新连接") : context.status.GetCode() == StatusCode::Canceled ? QStringLiteral("重新连接")
                                                                                                                                                                                                        : context.status.GetCode() == StatusCode::NotReady   ? QStringLiteral("连接")
                                                                                                                                                                                                                                                             : QStringLiteral("重试连接")});
        }
        actions.push_back({BrowserCommand::EditConnection, QStringLiteral("编辑连接…")});
        actions.push_back({BrowserCommand::RemoveConnection, QStringLiteral("删除连接…")});
    }
    else if (context.kind == BrowserNodeKind::Layer)
    {
        actions.push_back({BrowserCommand::AddLayer, QStringLiteral("添加到地图")});
        actions.push_back({BrowserCommand::AddWithOptions, QStringLiteral("选择参数并添加…")});
    }
    else if ((context.kind == BrowserNodeKind::Failure || context.kind == BrowserNodeKind::Loading) && context.backendSupported)
    {
        actions.push_back(context.isLoading ? BrowserAction{BrowserCommand::Stop, QStringLiteral("停止读取所属连接")} : BrowserAction{BrowserCommand::Connect, QStringLiteral("重试所属连接")});
    }
    if (context.kind != BrowserNodeKind::Root)
    {
        actions.push_back({BrowserCommand::ShowInfo, context.kind == BrowserNodeKind::Connection ? QStringLiteral("连接信息") : context.kind == BrowserNodeKind::Failure                                                  ? QStringLiteral("查看错误详情")
                                                                                                                            : context.kind == BrowserNodeKind::UnavailableLayer                                           ? QStringLiteral("查看不可用原因")
                                                                                                                            : context.kind == BrowserNodeKind::Diagnostics || context.kind == BrowserNodeKind::Diagnostic ? QStringLiteral("查看处理说明")
                                                                                                                                                                                                                          : QStringLiteral("图层信息")});
    }
    if (context.hasChildren)
    {
        actions.push_back({BrowserCommand::ToggleExpansion, QStringLiteral("展开 / 折叠")});
    }
    return actions;
}
}
}
