#include "ServiceBrowserModel.h"
#include "image/PngFormat.h"
#include "UiIcons.h"
#include <QColor>
#include <QDataStream>
#include <QIODevice>
#include <QMimeData>
#include <QPersistentModelIndex>
#include <algorithm>
#include <limits>
#include <unordered_map>

namespace mapweaver
{
namespace app
{
namespace
{
Status BrowserError(const StatusCode code, const char* text)
{
    return Status::Error(code, OperationStage::Validation, text);
}
bool SameRequest(const ConnectionRecord& first, const ConnectionRecord& second)
{
    if (first.protocol != second.protocol || first.url != second.url || first.preferredVersion != second.preferredVersion || first.crsAliases.size() != second.crsAliases.size())
    {
        return false;
    }
    for (std::size_t index = 0; index < first.crsAliases.size(); index++)
    {
        const auto& firstAlias = first.crsAliases[index];
        const auto& secondAlias = second.crsAliases[index];
        if (firstAlias.identifier != secondAlias.identifier || firstAlias.definition.dialect != secondAlias.definition.dialect || firstAlias.definition.text != secondAlias.definition.text)
        {
            return false;
        }
    }
    return true;
}
bool MatchesSource(const ConnectionRecord& connection, const WmsSourceSnapshot& source)
{
    const auto& original = source.GetConnectionSpec();
    ConnectionRecord sourceConnection;
    sourceConnection.url = QString::fromUtf8(original.url.data(), static_cast<qsizetype>(original.url.size()));
    sourceConnection.preferredVersion = original.preferredVersion;
    sourceConnection.allowHttp = original.allowHttp;
    sourceConnection.crsAliases = original.crsAliases;
    return connection.protocol == ConnectionProtocol::Wms && SameRequest(connection, sourceConnection);
}
QString DescribeDiagnostic(const WmsDiagnostic& diagnostic)
{
    const QStringList codes{QStringLiteral("非规范服务标签"), QStringLiteral("缺少显示标题"), QStringLiteral("无效范围"), QStringLiteral("子层覆盖同名样式"), QStringLiteral("重复等价样式"), QStringLiteral("样式声明冲突"), QStringLiteral("图层元数据无效"), QStringLiteral("继承元数据无效"), QStringLiteral("兼容安全的Vendor声明"), QStringLiteral("按已登记ESRI定义兼容服务CRS标识")};
    const QStringList fields{QStringLiteral("ServiceName"), QStringLiteral("Title"), QStringLiteral("Name"), QStringLiteral("Style"), QStringLiteral("CRS"), QStringLiteral("Bounds"), QStringLiteral("Dimension"), QStringLiteral("RequestConstraint"), QStringLiteral("Doctype")};
    const QStringList actions{QStringLiteral("保留并警告"), QStringLiteral("只替换显示标签"), QStringLiteral("忽略该字段"), QStringLiteral("使用子层声明"), QStringLiteral("合并等价项"), QStringLiteral("禁用受影响候选")};
    return QStringLiteral("%1 · %2 · %3：%4；%5（%6次）").arg(diagnostic.severity == WmsDiagnosticSeverity::Warning ? QStringLiteral("警告") : QStringLiteral("提示"), diagnostic.layerId ? QStringLiteral("图层 #%1").arg(diagnostic.layerId) : QStringLiteral("服务"), fields.value(static_cast<int>(diagnostic.field)), codes.value(static_cast<int>(diagnostic.code)), actions.value(static_cast<int>(diagnostic.action))).arg(diagnostic.numOccurrences);
}
} // namespace

struct ServiceBrowserModel::Private
{
    enum class Kind
    {
        Root,
        Connection,
        Failure,
        Loading,
        Layer,
        Diagnostics,
        Diagnostic
    };
    struct Connection
    {
        ConnectionRecord record;
        std::uint64_t revision = 0;
        bool loading = false;
        std::shared_ptr<const WmsSourceSnapshot> source;
        Status status = BrowserError(StatusCode::NotReady, "尚未发现服务能力");
        std::unordered_map<std::uint64_t, std::vector<std::size_t>> childLayers;
        std::unordered_map<std::string, std::size_t> crsCandidates;
    };
    struct Node
    {
        Kind kind = Kind::Root;
        Node* parent = nullptr;
        Connection* connection = nullptr;
        int row = 0;
        std::uint64_t token = 0;
        std::size_t layerIndex = 0;
        int styleIndex = -1;
        int formatIndex = -1;
        int crsIndex = -1;
        QString label;
        bool fetched = false;
        std::vector<std::unique_ptr<Node>> children;
    };
    std::vector<std::unique_ptr<Connection>> connections;
    std::vector<std::unique_ptr<Node>> roots;
    std::unordered_map<std::uint64_t, Node*> nodes;
    QUuid modelIdentity = QUuid::createUuid();
    std::uint64_t nextRevision = 1;
    std::uint64_t nextToken = 1;
    std::shared_ptr<const CrsSnapshot> preferredCrs;
    const QIcon serviceIcon = GetUiIcon(UiIcon::Crs);
    const QIcon connectionIcon = GetUiIcon(UiIcon::Connection);
    const QIcon folderIcon = GetUiIcon(UiIcon::Folder);
    const QIcon layerIcon = GetUiIcon(UiIcon::Raster);
    const QIcon informationIcon = GetUiIcon(UiIcon::Information);

    Connection* Find(const QUuid& id) const
    {
        const auto found = std::find_if(connections.begin(), connections.end(), [&](const auto& connection)
                                        {
                                            return connection && connection->record.id == id;
                                        });
        return found == connections.end() ? nullptr : found->get();
    }
    Node* MakeNode(std::vector<std::unique_ptr<Node>>& siblings, Node* parent, const Kind kind, Connection* connection, const QString& label)
    {
        auto node = std::make_unique<Node>();
        node->kind = kind;
        node->parent = parent;
        node->row = static_cast<int>(siblings.size());
        node->connection = connection;
        node->label = label;
        node->token = nextToken++;
        const auto result = node.get();
        nodes.emplace(node->token, result);
        siblings.push_back(std::move(node));
        return result;
    }
    const WmsLayerInfo& Layer(const Node& node) const
    {
        return node.connection->source->GetLayers()[node.layerIndex];
    }
    void MakeFailureNode(Node& parent)
    {
        const auto& status = parent.connection->status;
        const auto description = status.GetCode() == StatusCode::Canceled                    ? QStringLiteral("已停止读取，可重新连接")
                                 : status.GetCode() == StatusCode::HttpError                 ? QStringLiteral("服务器拒绝了请求")
                                 : status.GetCode() == StatusCode::ProxyResolutionFailed     ? QStringLiteral("无法读取或解析系统代理，请检查代理设置")
                                 : status.GetCode() == StatusCode::ProxyAuthenticationFailed ? QStringLiteral("代理认证失败，请检查用户名和密码")
                                 : status.GetCode() == StatusCode::ProxyConnectionFailed     ? QStringLiteral("无法连接代理，请检查代理是否运行及地址端口")
                                 : status.GetCode() == StatusCode::DeadlineExceeded          ? QStringLiteral("连接或发现超时")
                                 : status.GetCode() == StatusCode::TlsValidationFailed       ? QStringLiteral("无法验证服务器证书")
                                 : status.GetCode() == StatusCode::TransportError            ? QStringLiteral("无法连接服务器")
                                 : status.GetCode() == StatusCode::InvalidCapabilities       ? QStringLiteral("无法解析服务能力文档")
                                 : status.GetCode() == StatusCode::UnexpectedResponse        ? QStringLiteral("服务器未返回WMS能力文档")
                                                                                             : QStringLiteral("未能发现服务能力");
        MakeNode(parent.children, &parent, Kind::Failure, parent.connection, description + QStringLiteral("：") + QString::fromStdString(status.GetDiagnostic()))->fetched = true;
    }
    void InitializeSelection(Node& node)
    {
        if (Layer(node).name.empty())
        {
            return;
        }
        node.styleIndex = 0;
        node.crsIndex = -1;
        const auto& formats = node.connection->source->GetFormats();
        auto png = std::find(formats.begin(), formats.end(), "image/png");
        if (png == formats.end())
        {
            png = std::find_if(formats.begin(), formats.end(), mapweaver::detail::IsPngMediaType);
        }
        node.formatIndex = png == formats.end() ? -1 : static_cast<int>(png - formats.begin());
        int bestRank = 1000;
        const auto& identifiers = Layer(node).GetCrsIdentifiers();
        for (std::size_t index = 0; index < identifiers.size(); index++)
        {
            const auto found = node.connection->crsCandidates.find(identifiers[index]);
            if (found == node.connection->crsCandidates.end())
            {
                continue;
            }
            const auto& candidate = node.connection->source->GetCrsCandidates()[found->second];
            if (!candidate.status.IsSuccess() || !candidate.crs || !candidate.crs->GetDefaultDisplayMapping().IsSuccess())
            {
                continue;
            }
            const int rank = preferredCrs && candidate.crs->GetCanonicalWkt() == preferredCrs->GetCanonicalWkt() ? 0 : identifiers[index] == "CRS:84" ? 10 : identifiers[index] == "EPSG:4326" ? 20 : 100;
            if (rank < bestRank)
            {
                bestRank = rank;
                node.crsIndex = static_cast<int>(index);
            }
        }
    }
    int ChildCount(const Node& node) const
    {
        if (!node.connection || !node.connection->source)
        {
            return 0;
        }
        if (node.kind == Kind::Diagnostics)
        {
            return static_cast<int>(node.connection->source->GetDiagnostics().size());
        }
        int count = 0;
        if (node.kind == Kind::Connection || node.kind == Kind::Layer)
        {
            const auto parentId = node.kind == Kind::Layer ? Layer(node).layerId : 0;
            const auto found = node.connection->childLayers.find(parentId);
            if (found != node.connection->childLayers.end())
            {
                count += static_cast<int>(found->second.size());
            }
        }
        if (node.kind == Kind::Connection && !node.connection->source->GetDiagnostics().empty())
        {
            count++;
        }
        return count;
    }
    Result<WmsLayerSelection> Selection(const Node* node, const int fixedCrsIndex = -1) const
    {
        const auto failed = [](const StatusCode code, const char* text)
        {
            return Result<WmsLayerSelection>::Failure(BrowserError(code, text));
        };
        if (!node || !node->connection || !node->connection->source || node->kind != Kind::Layer)
        {
            return failed(StatusCode::NotReady, "请选择要添加的地图图层");
        }
        const auto& layer = Layer(*node);
        if (!layer.metadataStatus.IsSuccess())
        {
            return Result<WmsLayerSelection>::Failure(layer.metadataStatus);
        }
        if (layer.name.empty())
        {
            return failed(StatusCode::NotReady, "这是图层分组，请选择其中的地图图层");
        }
        if (node->formatIndex < 0)
        {
            return failed(StatusCode::UnsupportedInput, "服务没有提供当前可读取的PNG地图格式");
        }
        const auto crsIndex = fixedCrsIndex >= 0 ? fixedCrsIndex : node->crsIndex;
        if (crsIndex < 0 || static_cast<std::size_t>(crsIndex) >= layer.GetCrsIdentifiers().size())
        {
            return failed(StatusCode::InvalidCrs, "该图层没有可解释的二维坐标系，无法确定正确地图位置");
        }
        if (node->styleIndex > 0 && !layer.styles[static_cast<std::size_t>(node->styleIndex - 1)].metadataStatus.IsSuccess())
        {
            return Result<WmsLayerSelection>::Failure(layer.styles[static_cast<std::size_t>(node->styleIndex - 1)].metadataStatus);
        }
        WmsLayerSelection selection;
        selection.source = node->connection->source;
        selection.layerId = layer.layerId;
        selection.styleKind = node->styleIndex == 0 ? WmsStyleKind::ServiceDefault : WmsStyleKind::Named;
        selection.styleName = node->styleIndex == 0 ? std::string() : layer.styles[static_cast<std::size_t>(node->styleIndex - 1)].name;
        selection.format = selection.source->GetFormats()[static_cast<std::size_t>(node->formatIndex)];
        selection.crsIdentifier = layer.GetCrsIdentifiers()[static_cast<std::size_t>(crsIndex)];
        if (!mapweaver::detail::IsPngMediaType(selection.format))
        {
            return failed(StatusCode::UnsupportedInput, "当前批次尚未支持此真实图像格式");
        }
        const auto candidateIndex = node->connection->crsCandidates.find(selection.crsIdentifier);
        if (candidateIndex == node->connection->crsCandidates.end())
        {
            return failed(StatusCode::InvalidCrs, "该图层的坐标系目前无法解释");
        }
        const auto& candidate = selection.source->GetCrsCandidates()[candidateIndex->second];
        if (!candidate.status.IsSuccess() || !candidate.crs)
        {
            return Result<WmsLayerSelection>::Failure(candidate.status.IsSuccess() ? BrowserError(StatusCode::InvalidCrs, "该来源CRS尚无可靠解释") : candidate.status);
        }
        return Result<WmsLayerSelection>::Success(std::move(selection));
    }
    QString Summary(const Node* node) const
    {
        if (!node || !node->connection)
        {
            if (!node)
            {
                return {};
            }
            return node->row == 0 ? QStringLiteral("WMS当前可发现/选择；WMTS仅保存配置，后续批次接入。两种协议只在展示合根。") : node->label + QStringLiteral("后端由后续批次接入；当前只保存连接配置，不伪造地图功能。");
        }
        const auto& connection = *node->connection;
        if (node->kind == Kind::Failure)
        {
            return node->label + QStringLiteral("\n可重新双击连接或使用“连接 / 刷新”重试。\n") + QString::fromStdString(connection.status.GetDiagnostic());
        }
        if (node->kind == Kind::Diagnostics || node->kind == Kind::Diagnostic)
        {
            return node->label + QStringLiteral("\n这是核心对当前能力快照的处理结果，不表示全部候选或地图请求成功。");
        }
        if (node->kind == Kind::Connection || node->kind == Kind::Loading)
        {
            if (connection.record.protocol != ConnectionProtocol::Wms)
            {
                return GetConnectionProtocolName(connection.record.protocol) + QStringLiteral("：后续批次支持；当前仅保存连接配置。");
            }
            if (connection.loading)
            {
                return QStringLiteral("正在发现能力；不请求地图图像。");
            }
            if (!connection.status.IsSuccess())
            {
                return QString::fromStdString(connection.status.GetDiagnostic());
            }
            return QStringLiteral("双击图层或将图层拖入地图即可添加。格式和坐标系自动适配；需要时可选择参数后添加。处理记录：%1项。").arg(connection.source ? connection.source->GetDiagnostics().size() : 0);
        }
        const auto& layer = Layer(*node);
        QString text = QStringLiteral("图层：%1\n请求Name：%2").arg(QString::fromStdString(layer.title), QString::fromStdString(layer.name));
        if (node->styleIndex >= 0)
        {
            const auto style = node->styleIndex ? QString::fromStdString(layer.styles[static_cast<std::size_t>(node->styleIndex - 1)].name) : QString();
            text += QStringLiteral("\nSTYLES=%1%2").arg(style, node->styleIndex == 0 ? QStringLiteral("（服务缺省）") : QString());
        }
        if (node->formatIndex >= 0)
        {
            text += QStringLiteral("\nFormat：%1（GetMap操作声明）").arg(QString::fromStdString(connection.source->GetFormats()[static_cast<std::size_t>(node->formatIndex)]));
        }
        if (node->crsIndex >= 0)
        {
            text += QStringLiteral("\n来源请求CRS：%1").arg(QString::fromStdString(layer.GetCrsIdentifiers()[static_cast<std::size_t>(node->crsIndex)]));
        }
        const auto selected = Selection(node);
        text += selected.IsSuccess() ? QStringLiteral("\n双击或拖入地图即可添加。") : QStringLiteral("\n不可加入：") + QString::fromStdString(selected.GetStatus().GetDiagnostic());
        return text;
    }
};

ServiceBrowserModel::ServiceBrowserModel(QObject* parent)
    : QAbstractItemModel(parent), state(new Private())
{
    beginResetModel();
    Rebuild();
    endResetModel();
}
ServiceBrowserModel::~ServiceBrowserModel() = default;
QModelIndex ServiceBrowserModel::index(const int row, const int column, const QModelIndex& parentIndex) const
{
    if (column != 0 || row < 0 || (parentIndex.isValid() && (parentIndex.model() != this || parentIndex.column() != 0)))
    {
        return {};
    }
    const auto& siblings = parentIndex.isValid() ? static_cast<Private::Node*>(parentIndex.internalPointer())->children : state->roots;
    return static_cast<std::size_t>(row) < siblings.size() ? createIndex(row, column, siblings[static_cast<std::size_t>(row)].get()) : QModelIndex();
}
QModelIndex ServiceBrowserModel::parent(const QModelIndex& index) const
{
    if (!index.isValid() || index.model() != this)
    {
        return {};
    }
    const auto parent = static_cast<Private::Node*>(index.internalPointer())->parent;
    return parent ? createIndex(parent->row, 0, parent) : QModelIndex();
}
int ServiceBrowserModel::rowCount(const QModelIndex& parent) const
{
    if (parent.isValid() && (parent.model() != this || parent.column() != 0))
    {
        return 0;
    }
    return static_cast<int>(parent.isValid() ? static_cast<Private::Node*>(parent.internalPointer())->children.size() : state->roots.size());
}
int ServiceBrowserModel::columnCount(const QModelIndex&) const
{
    return 1;
}
QVariant ServiceBrowserModel::data(const QModelIndex& index, const int role) const
{
    if (!index.isValid() || index.model() != this)
    {
        return {};
    }
    const auto node = static_cast<Private::Node*>(index.internalPointer());
    if (role == Qt::DisplayRole)
    {
        if (node->kind == Private::Kind::Connection)
        {
            if (node->connection->record.protocol != ConnectionProtocol::Wms)
            {
                return node->label + QStringLiteral("（后端尚未支持）");
            }
            if (node->connection->loading)
            {
                return node->label + QStringLiteral("（正在发现）");
            }
            if (!node->connection->status.IsSuccess() && node->connection->status.GetCode() != StatusCode::NotReady)
            {
                return node->label + (node->connection->status.GetCode() == StatusCode::Canceled ? QStringLiteral("（已停止）") : QStringLiteral("（连接失败）"));
            }
        }
        return node->label;
    }
    if (role == Qt::ToolTipRole)
    {
        return QStringLiteral("<qt>") + state->Summary(node).toHtmlEscaped().replace(QLatin1Char('\n'), QStringLiteral("<br>")) + QStringLiteral("</qt>");
    }
    if (role == Qt::StatusTipRole)
    {
        return state->Summary(node);
    }
    if (role == Qt::DecorationRole)
    {
        if (node->kind == Private::Kind::Root)
        {
            return state->serviceIcon;
        }
        if (node->kind == Private::Kind::Connection)
        {
            return state->connectionIcon;
        }
        if (node->kind == Private::Kind::Layer)
        {
            return state->Layer(*node).name.empty() ? state->folderIcon : state->layerIcon;
        }
        return state->informationIcon;
    }
    if (role == Qt::ForegroundRole && node->kind == Private::Kind::Layer && !state->Layer(*node).name.empty() && !state->Selection(node).IsSuccess())
    {
        return QColor(Qt::darkGray);
    }
    return {};
}
QVariant ServiceBrowserModel::headerData(const int section, const Qt::Orientation orientation, const int role) const
{
    return section == 0 && orientation == Qt::Horizontal && role == Qt::DisplayRole ? QVariant(QStringLiteral("服务浏览器")) : QVariant();
}
Qt::ItemFlags ServiceBrowserModel::flags(const QModelIndex& index) const
{
    if (!index.isValid() || index.model() != this)
    {
        return Qt::NoItemFlags;
    }
    auto result = Qt::ItemIsEnabled | Qt::ItemIsSelectable;
    if (GetSelection(index).IsSuccess())
    {
        result |= Qt::ItemIsDragEnabled;
    }
    return result;
}
bool ServiceBrowserModel::hasChildren(const QModelIndex& parent) const
{
    if (parent.isValid() && parent.model() == this)
    {
        const auto node = static_cast<Private::Node*>(parent.internalPointer());
        if (node->kind == Private::Kind::Connection && node->connection->record.protocol == ConnectionProtocol::Wms && !node->connection->source && node->connection->status.GetCode() == StatusCode::NotReady)
        {
            return true;
        }
    }
    return rowCount(parent) > 0 || canFetchMore(parent);
}
bool ServiceBrowserModel::canFetchMore(const QModelIndex& parent) const
{
    if (!parent.isValid() || parent.model() != this || parent.column() != 0)
    {
        return false;
    }
    const auto node = static_cast<Private::Node*>(parent.internalPointer());
    return !node->fetched && state->ChildCount(*node) > 0;
}
void ServiceBrowserModel::fetchMore(const QModelIndex& parent)
{
    if (!canFetchMore(parent))
    {
        return;
    }
    const auto node = static_cast<Private::Node*>(parent.internalPointer());
    const auto count = state->ChildCount(*node);
    beginInsertRows(parent, 0, count - 1);
    node->fetched = true;
    if (node->kind == Private::Kind::Diagnostics)
    {
        for (const auto& diagnostic : node->connection->source->GetDiagnostics())
        {
            state->MakeNode(node->children, node, Private::Kind::Diagnostic, node->connection, DescribeDiagnostic(diagnostic))->fetched = true;
        }
    }
    if (node->kind == Private::Kind::Connection || node->kind == Private::Kind::Layer)
    {
        const auto parentId = node->kind == Private::Kind::Connection ? 0 : state->Layer(*node).layerId;
        const auto found = node->connection->childLayers.find(parentId);
        if (found != node->connection->childLayers.end())
        {
            for (const auto layerIndex : found->second)
            {
                const auto& layer = node->connection->source->GetLayers()[layerIndex];
                const auto label = QString::fromStdString(layer.title.empty() ? layer.name : layer.title);
                const auto child = state->MakeNode(node->children, node, Private::Kind::Layer, node->connection, label);
                child->layerIndex = layerIndex;
                state->InitializeSelection(*child);
            }
        }
    }
    if (node->kind == Private::Kind::Connection && !node->connection->source->GetDiagnostics().empty())
    {
        state->MakeNode(node->children, node, Private::Kind::Diagnostics, node->connection, QStringLiteral("能力处理记录（%1项）").arg(node->connection->source->GetDiagnostics().size()));
    }
    endInsertRows();
}
void ServiceBrowserModel::Rebuild()
{
    state->roots.clear();
    state->nodes.clear();
    state->modelIdentity = QUuid::createUuid();
    for (const auto& label : {QStringLiteral("WMS/WMTS"), QStringLiteral("XYZ"), QStringLiteral("ArcGIS REST")})
    {
        state->MakeNode(state->roots, nullptr, Private::Kind::Root, nullptr, label)->fetched = true;
    }
    for (const auto& connection : state->connections)
    {
        const auto rootIndex = GetConnectionRoot(connection->record.protocol);
        if (rootIndex < 0 || rootIndex > 2)
        {
            continue;
        }
        const auto root = state->roots[static_cast<std::size_t>(rootIndex)].get();
        const auto node = state->MakeNode(root->children, root, Private::Kind::Connection, connection.get(), connection->record.name);
        if (connection->loading)
        {
            state->MakeNode(node->children, node, Private::Kind::Loading, connection.get(), QStringLiteral("正在读取服务图层…"))->fetched = true;
        }
        if (connection->record.protocol == ConnectionProtocol::Wms && !connection->loading && !connection->status.IsSuccess() && connection->status.GetCode() != StatusCode::NotReady)
        {
            state->MakeFailureNode(*node);
        }
    }
}
QModelIndex ServiceBrowserModel::ConnectionIndex(const QUuid& connectionId) const
{
    for (const auto& root : state->roots)
    {
        for (const auto& node : root->children)
        {
            if (node->connection && node->connection->record.id == connectionId)
            {
                return createIndex(node->row, 0, node.get());
            }
        }
    }
    return {};
}
void ServiceBrowserModel::ClearBranch(const QModelIndex& index)
{
    if (!index.isValid())
    {
        return;
    }
    const auto node = static_cast<Private::Node*>(index.internalPointer());
    node->fetched = true; // 变更期间禁止Qt在rowsRemoved回调中重新取旧能力子项。
    if (node->children.empty())
    {
        return;
    }
    beginRemoveRows(index, 0, static_cast<int>(node->children.size()) - 1);
    const auto removeTokens = [&](const auto& visit, const Private::Node& removed) -> void
    {
        for (const auto& child : removed.children)
        {
            visit(visit, *child);
        }
        state->nodes.erase(removed.token);
    };
    for (const auto& child : node->children)
    {
        removeTokens(removeTokens, *child);
    }
    node->children.clear();
    endRemoveRows();
}
void ServiceBrowserModel::SetConnections(const QVector<ConnectionRecord>& connections)
{
    std::vector<std::unique_ptr<Private::Connection>> next;
    next.reserve(static_cast<std::size_t>(connections.size()));
    beginResetModel();
    for (const auto& record : connections)
    {
        const auto found = std::find_if(state->connections.begin(), state->connections.end(), [&](const auto& item)
                                        {
                                            return item && item->record.id == record.id && SameRequest(item->record, record);
                                        });
        auto connection = found != state->connections.end() ? std::move(*found) : std::make_unique<Private::Connection>();
        connection->record = record;
        next.push_back(std::move(connection));
    }
    // aboutToBeReset已观察完整旧快照；其后才撤去旧节点及连接拥有者。
    state->connections = std::move(next);
    Rebuild();
    endResetModel();
}
Result<std::uint64_t> ServiceBrowserModel::BeginDiscovery(const QUuid& connectionId)
{
    const auto connection = state->Find(connectionId);
    if (!connection || connection->record.protocol != ConnectionProtocol::Wms)
    {
        return Result<std::uint64_t>::Failure(BrowserError(StatusCode::UnsupportedInput, "当前批次只接入WMS能力发现"));
    }
    if (state->nextRevision == std::numeric_limits<std::uint64_t>::max())
    {
        return Result<std::uint64_t>::Failure(BrowserError(StatusCode::IdentityExhausted, "发现修订身份已耗尽"));
    }
    const auto index = ConnectionIndex(connectionId);
    ClearBranch(index);
    connection->revision = state->nextRevision++;
    connection->loading = true;
    connection->status = BrowserError(StatusCode::NotReady, "正在发现服务能力");
    connection->source.reset();
    connection->childLayers.clear();
    connection->crsCandidates.clear();
    const auto revision = connection->revision;
    beginInsertRows(index, 0, 0);
    const auto node = static_cast<Private::Node*>(index.internalPointer());
    state->MakeNode(node->children, node, Private::Kind::Loading, connection, QStringLiteral("正在读取服务图层…"))->fetched = true;
    endInsertRows();
    emit dataChanged(index, index, {Qt::DisplayRole, Qt::ToolTipRole, Qt::StatusTipRole});
    return Result<std::uint64_t>::Success(revision);
}
bool ServiceBrowserModel::SetSource(const QUuid& connectionId, const std::uint64_t revision, std::shared_ptr<const WmsSourceSnapshot> source)
{
    const auto connection = state->Find(connectionId);
    if (!connection || !revision || connection->revision != revision || !connection->loading || !source || !MatchesSource(connection->record, *source))
    {
        return false;
    }
    ClearBranch(ConnectionIndex(connectionId));
    connection->source = std::move(source);
    connection->loading = false;
    connection->status = Status::Ok();
    connection->childLayers.clear();
    connection->crsCandidates.clear();
    const auto& layers = connection->source->GetLayers();
    for (std::size_t index = 0; index < layers.size(); index++)
    {
        connection->childLayers[layers[index].parentLayerId].push_back(index);
    }
    const auto& candidates = connection->source->GetCrsCandidates();
    for (std::size_t index = 0; index < candidates.size(); index++)
    {
        connection->crsCandidates.emplace(candidates[index].identifier, index);
    }
    const auto index = ConnectionIndex(connectionId);
    if (index.isValid())
    {
        static_cast<Private::Node*>(index.internalPointer())->fetched = false;
        fetchMore(index); // 仅建立真实层级的首层，不物化任何参数组合积。
        emit dataChanged(index, index, {Qt::DisplayRole, Qt::ToolTipRole, Qt::StatusTipRole});
    }
    return true;
}
bool ServiceBrowserModel::SetFailure(const QUuid& connectionId, const std::uint64_t revision, const Status& status)
{
    const auto connection = state->Find(connectionId);
    if (!connection || !revision || connection->revision != revision || !connection->loading || status.IsSuccess())
    {
        return false;
    }
    connection->loading = false;
    connection->status = status;
    const auto index = ConnectionIndex(connectionId);
    ClearBranch(index);
    if (index.isValid())
    {
        const auto node = static_cast<Private::Node*>(index.internalPointer());
        beginInsertRows(index, 0, 0);
        state->MakeFailureNode(*node);
        endInsertRows();
    }
    emit dataChanged(index, index, {Qt::DisplayRole, Qt::ToolTipRole, Qt::StatusTipRole});
    return true;
}
const ConnectionRecord* ServiceBrowserModel::GetConnection(const QModelIndex& index) const
{
    if (!index.isValid() || index.model() != this)
    {
        return nullptr;
    }
    const auto connection = static_cast<Private::Node*>(index.internalPointer())->connection;
    return connection ? &connection->record : nullptr;
}
const ConnectionRecord* ServiceBrowserModel::FindConnection(const QUuid& connectionId) const
{
    const auto connection = state->Find(connectionId);
    return connection ? &connection->record : nullptr;
}
std::shared_ptr<const WmsSourceSnapshot> ServiceBrowserModel::GetSource(const QUuid& connectionId) const
{
    const auto connection = state->Find(connectionId);
    return connection ? connection->source : nullptr;
}
Status ServiceBrowserModel::GetDiscoveryStatus(const QUuid& connectionId) const
{
    const auto connection = state->Find(connectionId);
    return connection ? connection->status : BrowserError(StatusCode::InvalidArgument, "连接不存在");
}
Result<WmsLayerSelection> ServiceBrowserModel::GetSelection(const QModelIndex& index) const
{
    return state->Selection(index.isValid() && index.model() == this ? static_cast<Private::Node*>(index.internalPointer()) : nullptr);
}
void ServiceBrowserModel::SetPreferredCrs(std::shared_ptr<const CrsSnapshot> crs)
{
    if (state->preferredCrs == crs || (state->preferredCrs && crs && state->preferredCrs->GetCanonicalWkt() == crs->GetCanonicalWkt()))
    {
        return;
    }
    state->preferredCrs = std::move(crs);
    QVector<QPersistentModelIndex> changed;
    for (const auto& entry : state->nodes)
    {
        const auto node = entry.second;
        if (node->kind == Private::Kind::Layer)
        {
            const auto previous = node->crsIndex;
            state->InitializeSelection(*node);
            if (node->crsIndex != previous)
            {
                changed.push_back(createIndex(node->row, 0, node));
            }
        }
    }
    for (const auto& index : changed)
    {
        if (index.isValid())
        {
            emit dataChanged(index, index, {Qt::ToolTipRole});
        }
    }
}
QString ServiceBrowserModel::GetSummary(const QModelIndex& index) const
{
    return state->Summary(index.isValid() && index.model() == this ? static_cast<Private::Node*>(index.internalPointer()) : nullptr);
}
QStringList ServiceBrowserModel::mimeTypes() const
{
    return {QStringLiteral("application/x-mapweaver-source-selection")};
}
BrowserItemContext ServiceBrowserModel::DescribeItem(const QModelIndex& index) const
{
    BrowserItemContext context;
    if (!index.isValid() || index.model() != this)
    {
        return context;
    }
    const auto node = static_cast<Private::Node*>(index.internalPointer());
    context.modelIdentity = state->modelIdentity;
    context.token = node->token;
    context.hasChildren = hasChildren(index);
    auto root = node;
    while (root->parent)
    {
        root = root->parent;
    }
    context.rootProtocol = root->row == 1 ? ConnectionProtocol::Xyz : root->row == 2 ? ConnectionProtocol::ArcGisRest
                                                                                     : ConnectionProtocol::Wms;
    if (node->connection)
    {
        context.connectionId = node->connection->record.id;
        context.revision = node->connection->revision;
        context.isLoading = node->connection->loading;
        context.hasSource = node->connection->source != nullptr;
        context.backendSupported = node->connection->record.protocol == ConnectionProtocol::Wms;
        context.status = node->connection->status;
    }
    context.kind = node->kind == Private::Kind::Root ? BrowserNodeKind::Root : node->kind == Private::Kind::Connection ? BrowserNodeKind::Connection
                                                                           : node->kind == Private::Kind::Failure      ? BrowserNodeKind::Failure
                                                                           : node->kind == Private::Kind::Loading      ? BrowserNodeKind::Loading
                                                                           : node->kind == Private::Kind::Diagnostics  ? BrowserNodeKind::Diagnostics
                                                                           : node->kind == Private::Kind::Diagnostic   ? BrowserNodeKind::Diagnostic
                                                                                                                       : BrowserNodeKind::Group;
    if (node->kind == Private::Kind::Layer)
    {
        const auto& layer = state->Layer(*node);
        context.layerId = layer.layerId;
        context.kind = layer.name.empty() ? BrowserNodeKind::Group : GetSelection(index).IsSuccess() ? BrowserNodeKind::Layer
                                                                                                     : BrowserNodeKind::UnavailableLayer;
    }
    return context;
}
QModelIndex ServiceBrowserModel::FindIndex(const BrowserItemContext& context) const
{
    if (context.kind == BrowserNodeKind::Root)
    {
        return index(GetConnectionRoot(context.rootProtocol), 0);
    }
    if (context.modelIdentity != state->modelIdentity)
    {
        return {};
    }
    const auto found = state->nodes.find(context.token);
    if (found == state->nodes.end())
    {
        return {};
    }
    const auto node = found->second;
    const auto result = createIndex(node->row, 0, node);
    const auto current = DescribeItem(result);
    return current.kind == context.kind && current.connectionId == context.connectionId && current.revision == context.revision && current.layerId == context.layerId ? result : QModelIndex();
}
bool ServiceBrowserModel::MatchesFilter(const QModelIndex& index, const QString& text) const
{
    if (text.isEmpty())
    {
        return true;
    }
    if (!index.isValid() || index.model() != this)
    {
        return false;
    }
    const auto node = static_cast<Private::Node*>(index.internalPointer());
    const auto matches = [&](const QString& value)
    {
        return value.contains(text, Qt::CaseInsensitive);
    };
    for (auto ancestor = node; ancestor; ancestor = ancestor->parent)
    {
        if (matches(ancestor->label) || (ancestor->kind == Private::Kind::Layer && matches(QString::fromStdString(state->Layer(*ancestor).name))))
        {
            return true;
        }
    }
    const auto matchesConnection = [&](const Private::Connection& connection)
    {
        if (matches(connection.record.name))
        {
            return true;
        }
        if (connection.source)
        {
            for (const auto& layer : connection.source->GetLayers())
            {
                if (matches(QString::fromStdString(layer.title)) || matches(QString::fromStdString(layer.name)))
                {
                    return true;
                }
            }
        }
        return false;
    };
    if (node->kind == Private::Kind::Root)
    {
        for (const auto& connection : state->connections)
        {
            if (GetConnectionRoot(connection->record.protocol) == node->row && matchesConnection(*connection))
            {
                return true;
            }
        }
    }
    else if (node->kind == Private::Kind::Connection)
    {
        return matchesConnection(*node->connection);
    }
    else if (node->kind == Private::Kind::Layer)
    {
        std::vector<std::uint64_t> pending{state->Layer(*node).layerId};
        while (!pending.empty())
        {
            const auto parentId = pending.back();
            pending.pop_back();
            const auto found = node->connection->childLayers.find(parentId);
            if (found == node->connection->childLayers.end())
            {
                continue;
            }
            for (const auto layerIndex : found->second)
            {
                const auto& layer = node->connection->source->GetLayers()[layerIndex];
                if (matches(QString::fromStdString(layer.name)) || matches(QString::fromStdString(layer.title)))
                {
                    return true;
                }
                pending.push_back(layer.layerId);
            }
        }
    }
    return false;
}
QModelIndex ServiceBrowserModel::FindLayerIndex(const QUuid& connectionId, const std::uint64_t layerId)
{
    auto result = ConnectionIndex(connectionId);
    const auto connection = state->Find(connectionId);
    if (!layerId || !connection || !connection->source)
    {
        return layerId ? QModelIndex() : result;
    }
    std::vector<std::uint64_t> path;
    const auto& layers = connection->source->GetLayers();
    auto currentId = layerId;
    while (currentId && path.size() < layers.size())
    {
        const auto found = std::find_if(layers.begin(), layers.end(), [currentId](const WmsLayerInfo& layer)
                                        {
                                            return layer.layerId == currentId;
                                        });
        if (found == layers.end())
        {
            return {};
        }
        path.push_back(currentId);
        currentId = found->parentLayerId;
    }
    for (auto iterator = path.rbegin(); iterator != path.rend(); iterator++)
    {
        fetchMore(result);
        QModelIndex child;
        for (int row = 0; row < rowCount(result); row++)
        {
            const auto candidate = index(row, 0, result);
            const auto node = static_cast<Private::Node*>(candidate.internalPointer());
            if (node->kind == Private::Kind::Layer && state->Layer(*node).layerId == *iterator)
            {
                child = candidate;
                break;
            }
        }
        if (!child.isValid())
        {
            return {};
        }
        result = child;
    }
    return result;
}
QMimeData* ServiceBrowserModel::mimeData(const QModelIndexList& indexes) const
{
    auto result = std::make_unique<QMimeData>();
    const auto selection = indexes.size() == 1 ? GetSelection(indexes.front()) : Result<WmsLayerSelection>::Failure(BrowserError(StatusCode::NotReady, "请选择一个图层"));
    if (selection.IsSuccess())
    {
        const auto node = static_cast<Private::Node*>(indexes.front().internalPointer());
        QByteArray encoded;
        QDataStream stream(&encoded, QIODevice::WriteOnly);
        stream.setVersion(QDataStream::Qt_6_0);
        stream << quint32(0x4d575332) << state->modelIdentity << quint64(node->token) << qint32(node->crsIndex);
        result->setData(mimeTypes().front(), encoded);
    }
    return result.release();
}
Qt::DropActions ServiceBrowserModel::supportedDragActions() const
{
    return Qt::CopyAction;
}
Result<WmsLayerSelection> ServiceBrowserModel::DecodeMimeData(const QMimeData* mime) const
{
    const auto failure = []
    {
        return Result<WmsLayerSelection>::Failure(BrowserError(StatusCode::InvalidArgument, "拖放来源已过期、不完整或不属于当前服务树，请重新选择"));
    };
    if (!mime || !mime->hasFormat(mimeTypes().front()))
    {
        return failure();
    }
    const auto encoded = mime->data(mimeTypes().front());
    if (encoded.size() != 32)
    {
        return failure();
    }
    QDataStream stream(encoded);
    stream.setVersion(QDataStream::Qt_6_0);
    quint32 magic = 0;
    QUuid identity;
    quint64 token = 0;
    qint32 crsIndex = -1;
    stream >> magic >> identity >> token >> crsIndex;
    const auto found = state->nodes.find(token);
    if (stream.status() != QDataStream::Ok || !stream.atEnd() || magic != 0x4d575332 || identity != state->modelIdentity || found == state->nodes.end() || crsIndex < 0)
    {
        return failure();
    }
    return state->Selection(found->second, crsIndex);
}
} // namespace app
} // namespace mapweaver
