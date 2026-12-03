#include "ServiceBrowserModel.h"
#include "image/RasterFormat.h"
#include "wms/WmsRasterFormat.h"
#include "UiIcons.h"
#include <QColor>
#include <QDataStream>
#include <QIODevice>
#include <QMimeData>
#include <QHash>
#include <QSet>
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
    if (first.signedImageTargetRoots != second.signedImageTargetRoots)
    {
        return false;
    }
    if (first.xyzMinZoom != second.xyzMinZoom || first.xyzMaxZoom != second.xyzMaxZoom || first.xyzProfile.has_value() != second.xyzProfile.has_value() || (first.xyzProfile && EncodeXyzProfile(*first.xyzProfile) != EncodeXyzProfile(*second.xyzProfile)))
    {
        return false;
    }
    if (first.authProfile.has_value() != second.authProfile.has_value() || (first.authProfile && EncodeAuthProfile(*first.authProfile) != EncodeAuthProfile(*second.authProfile)))
    {
        return false;
    }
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
bool MatchesSource(const ConnectionRecord& connection, const WmsSourceSnapshot& source, const std::shared_ptr<ConnectionAuthentication>& identity)
{
    const auto& original = source.GetConnectionSpec();
    ConnectionRecord sourceConnection;
    if (identity != original.authentication || connection.authProfile.has_value() != static_cast<bool>(identity) || (identity && identity->IsRevoked()))
    {
        return false;
    }
    sourceConnection.authProfile = connection.authProfile;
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

// 目录中父层不一定排在子层之前；同一次搜索每条已命中的祖先链只回溯一次。
template<typename Layer, typename Id, typename Identifiers, typename Matches>
QSet<Id> MatchingLayerPaths(const std::vector<Layer>& layers, const Id root, const Identifiers& identifiers, const Matches& matches)
{
    QHash<Id, Id> parents;
    QVector<Id> hits;
    for (const auto& layer : layers)
    {
        const auto ids = identifiers(layer);
        parents.insert(ids.first, ids.second);
        if (matches(layer))
        {
            hits.push_back(ids.first);
        }
    }
    QSet<Id> paths;
    for (auto id : hits)
    {
        while (id != root && !paths.contains(id))
        {
            paths.insert(id);
            id = parents.value(id, root);
        }
    }
    return paths;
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
        WmsGroup,
        WmtsGroup,
        WmtsLayer,
        ArcResource,
        ArcWhole,
        ArcLayer,
        Diagnostics,
        Diagnostic
    };
    struct ArcBranch
    {
        std::shared_ptr<ConnectionAuthentication> identity;
        std::shared_ptr<const ArcGisSourceSnapshot> catalog;
        std::uint64_t revision = 0;
        bool pending = false;
        Status status = BrowserError(StatusCode::NotReady, "尚未读取 ArcGIS 资源");
    };
    struct Connection
    {
        struct Search
        {
            QString text;
            QSet<std::uint64_t> wmsLayers;
            QSet<std::size_t> wmtsLayers;
            QSet<QString> arcResources;
            QHash<QString, QSet<std::int32_t>> arcLayers;
        };
        mutable Search search;
        ConnectionRecord record;
        std::shared_ptr<ConnectionAuthentication> identity;
        std::uint64_t revision = 0;
        bool loading = false;
        bool wmsPending = false;
        bool wmtsPending = false;
        Status wmsFailure = Status::Ok();
        Status wmtsFailure = Status::Ok();
        std::shared_ptr<const WmtsSourceSnapshot> wmts;
        QHash<QString, ArcBranch> arcBranches;
        std::shared_ptr<const WmsSourceSnapshot> source;
        Status status = BrowserError(StatusCode::NotReady, "尚未发现服务能力");
        std::unordered_map<std::uint64_t, std::vector<std::size_t>> childLayers;
        std::unordered_map<std::string, std::size_t> crsCandidates;

        const Search& SearchCatalogs(const QString& text) const
        {
            if (search.text == text)
            {
                return search;
            }
            search = Search{};
            search.text = text;
            const auto matches = [&](const std::string& name) { return QString::fromStdString(name).contains(text, Qt::CaseInsensitive); };
            if (source)
            {
                search.wmsLayers = MatchingLayerPaths(source->GetLayers(), std::uint64_t(0), [](const WmsLayerInfo& layer) { return std::make_pair(layer.layerId, layer.parentLayerId); }, [&](const WmsLayerInfo& layer) { return matches(layer.title) || matches(layer.name); });
            }
            if (wmts)
            {
                const auto& layers = wmts->GetLayers();
                for (std::size_t index = 0; index < layers.size(); index++)
                {
                    if (matches(layers[index].identifier) || matches(layers[index].title))
                    {
                        search.wmtsLayers.insert(index);
                    }
                }
            }
            QMultiHash<QString, QString> parents;
            for (auto branch = arcBranches.cbegin(); branch != arcBranches.cend(); branch++)
            {
                if (!branch->catalog)
                {
                    continue;
                }
                for (const auto& entry : branch->catalog->GetEntries())
                {
                    const auto child = QString::fromStdString(entry.url);
                    if (arcBranches.contains(child))
                    {
                        parents.insert(child, branch.key());
                    }
                    if (matches(entry.name))
                    {
                        search.arcResources.insert(branch.key());
                    }
                }
                const auto& layers = branch->catalog->GetLayers();
                auto paths = MatchingLayerPaths(layers, std::int32_t(-1), [](const ArcGisMapLayerInfo& layer) { return std::make_pair(layer.id, layer.parentId); }, [&](const ArcGisMapLayerInfo& layer) { return matches(layer.name); });
                if (!paths.isEmpty())
                {
                    search.arcLayers.insert(branch.key(), std::move(paths));
                    search.arcResources.insert(branch.key());
                }
            }
            auto pending = search.arcResources.values();
            while (!pending.isEmpty())
            {
                const auto range = parents.equal_range(pending.takeLast());
                for (auto parent = range.first; parent != range.second; parent++)
                {
                    if (!search.arcResources.contains(parent.value()))
                    {
                        search.arcResources.insert(parent.value());
                        pending.push_back(parent.value());
                    }
                }
            }
            return search;
        }
    };
    struct Node
    {
        Kind kind = Kind::Root;
        Node* parent = nullptr;
        Connection* connection = nullptr;
        int row = 0;
        std::uint64_t token = 0;
        std::size_t layerIndex = 0;
        QString arcUrl;
        ArcGisResourceKind arcKind = ArcGisResourceKind::Other;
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
    const QIcon tileIcon = GetUiIcon(UiIcon::Tiles);
    const QIcon connectionIcon = GetUiIcon(UiIcon::Server);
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
    void ForgetTokens(const Node& node)
    {
        for (const auto& child : node.children)
        {
            ForgetTokens(*child);
        }
        nodes.erase(node.token);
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
        if (png == formats.end())
        {
            png = std::find_if(formats.begin(), formats.end(), mapweaver::detail::IsSupportedWmsRasterFormat);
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
        if (node.connection && node.connection->record.protocol == ConnectionProtocol::ArcGisRest)
        {
            const auto branch = node.connection->arcBranches.constFind(node.arcUrl);
            if (branch == node.connection->arcBranches.cend() || !branch->catalog)
            {
                return 0;
            }
            const bool resource = node.kind == Kind::Connection || node.kind == Kind::ArcResource;
            const auto& catalog = *branch->catalog;
            if (catalog.GetKind() == ArcGisResourceKind::Directory)
            {
                return resource ? static_cast<int>(catalog.GetEntries().size()) : 0;
            }
            if (!resource && node.kind != Kind::ArcLayer)
            {
                return 0;
            }
            const auto& layers = catalog.GetLayers();
            const auto parent = resource ? -1 : layers[node.layerIndex].id;
            return (resource ? 1 : 0) + static_cast<int>(std::count_if(layers.begin(), layers.end(), [&](const ArcGisMapLayerInfo& layer) { return layer.parentId == parent; }));
        }
        if (node.kind == Kind::Connection && node.connection && node.connection->source && node.connection->wmts)
        {
            return 2;
        }
        if (node.connection && node.connection->wmts && (node.kind == Kind::WmtsGroup || (node.kind == Kind::Connection && !node.connection->source)))
        {
            return static_cast<int>(node.connection->wmts->GetLayers().size());
        }
        if (!node.connection || !node.connection->source)
        {
            return 0;
        }
        if (node.kind == Kind::Diagnostics)
        {
            return static_cast<int>(node.connection->source->GetDiagnostics().size());
        }
        int count = 0;
        if (node.kind == Kind::Connection || node.kind == Kind::WmsGroup || node.kind == Kind::Layer)
        {
            const auto parentId = node.kind == Kind::Layer ? Layer(node).layerId : 0;
            const auto found = node.connection->childLayers.find(parentId);
            if (found != node.connection->childLayers.end())
            {
                count += static_cast<int>(found->second.size());
            }
        }
        if ((node.kind == Kind::Connection || node.kind == Kind::WmsGroup) && !node.connection->source->GetDiagnostics().empty())
        {
            count++;
        }
        return count;
    }
    Result<BrowserLayerInput> ArcInput(const Node& node) const
    {
        const auto branch = node.connection->arcBranches.constFind(node.arcUrl);
        if (branch == node.connection->arcBranches.cend() || !branch->catalog || (node.kind != Kind::ArcWhole && node.kind != Kind::ArcLayer))
        {
            return Result<BrowserLayerInput>::Failure(BrowserError(StatusCode::NotReady, "请选择已读取的 ArcGIS 地图、影像或子层"));
        }
        ArcGisLayerSelection result;
        result.source = branch->catalog;
        if (result.source->GetKind() == ArcGisResourceKind::MapServer)
        {
            result.mapDpi = node.connection->record.defaultServiceDpi > 0 ? static_cast<std::uint32_t>(node.connection->record.defaultServiceDpi) : 96;
        }
        if (node.kind == Kind::ArcLayer)
        {
            result.layerIds.push_back(result.source->GetLayers()[node.layerIndex].id);
        }
        if (!result.source->CanExport() && !(result.layerIds.empty() && result.source->GetTileInfo().rendered))
        {
            return Result<BrowserLayerInput>::Failure(BrowserError(StatusCode::UnsupportedInput, "这项选择没有可用的栅格渲染方式"));
        }
        return Result<BrowserLayerInput>::Success(std::move(result));
    }
    Result<BrowserLayerInput> WmtsInput(const Node& node, const int fixedLink = -2) const
    {
        const auto& source = node.connection->wmts;
        const auto& layer = source->GetLayers()[node.layerIndex];
        if (!layer.status.IsSuccess())
        {
            return Result<BrowserLayerInput>::Failure(layer.status);
        }
        WmtsLayerSelection selection;
        selection.source = source;
        selection.layer = layer.identifier;
        for (const auto& format : layer.formats)
        {
            if (mapweaver::detail::IsRenderedImageType(format) && (selection.format.empty() || mapweaver::detail::IsPngMediaType(format)))
            {
                selection.format = format;
            }
        }
        if (selection.format.empty())
        {
            return Result<BrowserLayerInput>::Failure(BrowserError(StatusCode::UnsupportedInput, "图层没有当前可显示的 WMTS 图像格式"));
        }
        std::size_t numDefaults = 0;
        for (const auto& style : layer.styles)
        {
            if (style.isDefault)
            {
                selection.style = style.identifier;
                numDefaults++;
            }
        }
        if (layer.styles.size() == 1)
        {
            selection.style = layer.styles.front().identifier;
        }
        else if (numDefaults != 1)
        {
            selection.style.clear();
        }
        int only = -1, preferred = -1;
        int numUsable = 0, numPreferred = 0;
        for (std::size_t index = 0; index < layer.links.size(); index++)
        {
            const auto& link = layer.links[index];
            const auto& sets = source->GetMatrixSets();
            const auto set = std::find_if(sets.begin(), sets.end(), [&](const WmtsMatrixSetInfo& candidate) { return candidate.identifier == link.matrixSet; });
            if (!link.status.IsSuccess() || set == sets.end() || !set->crs || !set->status.IsSuccess())
            {
                continue;
            }
            only = static_cast<int>(index);
            numUsable++;
            if (preferredCrs && set->crs->GetCanonicalWkt() == preferredCrs->GetCanonicalWkt())
            {
                preferred = only;
                numPreferred++;
            }
        }
        if (numUsable == 0)
        {
            return Result<BrowserLayerInput>::Failure(BrowserError(StatusCode::UnsupportedInput, "此图层没有可用的 WMTS 矩阵集"));
        }
        const auto chosen = fixedLink != -2 ? fixedLink : numPreferred == 1 ? preferred : numUsable == 1 ? only : -1;
        if (chosen >= 0 && static_cast<std::size_t>(chosen) < layer.links.size())
        {
            selection.matrixSet = layer.links[chosen].matrixSet;
        }
        return Result<BrowserLayerInput>::Success(std::move(selection));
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
            return failed(StatusCode::UnsupportedInput, "服务没有提供当前可读取的地图图像格式");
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
        selection.geoServerDpi = node->connection->record.defaultServiceDpi;
        selection.layerId = layer.layerId;
        selection.styleKind = node->styleIndex == 0 ? WmsStyleKind::ServiceDefault : WmsStyleKind::Named;
        selection.styleName = node->styleIndex == 0 ? std::string() : layer.styles[static_cast<std::size_t>(node->styleIndex - 1)].name;
        selection.format = selection.source->GetFormats()[static_cast<std::size_t>(node->formatIndex)];
        selection.crsIdentifier = layer.GetCrsIdentifiers()[static_cast<std::size_t>(crsIndex)];
        if (!mapweaver::detail::IsSupportedWmsRasterFormat(selection.format))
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
            return node->row == 0 ? QStringLiteral("分别读取 WMS 和 WMTS 的真实能力。") : node->row == 1 ? QStringLiteral("保存瓦片模板，双击连接或拖入画布加入地图。") : QStringLiteral("连接到 ArcGIS REST 目录、MapServer 或 ImageServer，按需展开和加载。");
        }
        const auto& connection = *node->connection;
        if (connection.record.protocol == ConnectionProtocol::ArcGisRest)
        {
            const auto branch = connection.arcBranches.constFind(node->arcUrl);
            if (node->kind == Kind::ArcWhole || node->kind == Kind::ArcLayer)
            {
                return node->label + (node->kind == Kind::ArcWhole ? QStringLiteral("\n整图优先使用可显示的融合缓存，也可选择动态出图。") : QStringLiteral("\n只加载所选的 MapServer 子层，不使用整图融合缓存。"));
            }
            if (node->kind == Kind::ArcResource && node->arcKind == ArcGisResourceKind::Other)
            {
                return node->label + QStringLiteral("\n该资源类型不属于在线栅格地图。");
            }
            return branch == connection.arcBranches.cend() ? QStringLiteral("展开以读取这个目录或服务，不扫描其他分支。") : branch->pending ? QStringLiteral("正在读取 ArcGIS 资源…") : !branch->status.IsSuccess() ? QString::fromStdString(branch->status.GetDiagnostic()) : QStringLiteral("已读取该资源，展开可查看其实际内容。");
        }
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
            if (connection.wmts)
            {
                return QStringLiteral("%1 · %2 个 WMTS 图层。双击或拖入地图；矩阵集、样式及维度可在添加时选择。").arg(connection.source ? QStringLiteral("WMS / WMTS") : QStringLiteral("WMTS")).arg(connection.wmts->GetLayers().size());
            }
            if (connection.record.protocol == ConnectionProtocol::Xyz)
            {
                const auto& profile = connection.record.xyzProfile;
                const XyzGridSpec defaultGrid;
                const auto& grid = profile ? profile->grid : defaultGrid;
                const auto crs = connection.record.GetXyzCrsDefinition();
                const auto crsLabel = crs.dialect == CrsDialect::Authority ? QString::fromStdString(crs.text) : QStringLiteral("自定义坐标系");
                return QStringLiteral("XYZ 瓦片 · %1 · %2\n逻辑瓦片 %3 × %4，服务像素比 %5\n双击连接或拖入地图添加。仅保存连接不会请求瓦片。").arg(grid.kind == XyzGridKind::Regional ? QStringLiteral("显式区域网格") : QStringLiteral("全球网格"), crsLabel).arg(grid.tileWidth).arg(grid.tileHeight).arg(profile ? profile->servicePixelRatio : 1.0);
            }
            if (connection.record.protocol != ConnectionProtocol::Wms && connection.record.protocol != ConnectionProtocol::Wmts)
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
        if (node->kind == Kind::WmtsGroup || node->kind == Kind::WmsGroup)
        {
            return node->label + QStringLiteral(" 服务图层");
        }
        if (node->kind == Kind::WmtsLayer)
        {
            const auto& layer = connection.wmts->GetLayers()[node->layerIndex];
            return QStringLiteral("WMTS 图层：%1\n标识：%2\n已声明的矩阵集链接：%3").arg(node->label, QString::fromStdString(layer.identifier)).arg(layer.links.size());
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
    for (const auto& label : {QStringLiteral("WMS/WMTS"), QStringLiteral("XYZ"), QStringLiteral("ArcGIS REST")})
    {
        state->MakeNode(state->roots, nullptr, Private::Kind::Root, nullptr, label)->fetched = true;
    }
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
        if (node->connection && node->connection->record.protocol == ConnectionProtocol::ArcGisRest)
        {
            const auto branch = node->connection->arcBranches.constFind(node->arcUrl);
            if ((node->kind == Private::Kind::Connection || node->kind == Private::Kind::ArcResource) && branch != node->connection->arcBranches.cend())
            {
                return node->label + (branch->pending ? QStringLiteral("（正在读取）") : branch->status.GetCode() == StatusCode::Canceled ? QStringLiteral("（已停止）") : !branch->status.IsSuccess() ? QStringLiteral("（读取失败）") : QString());
            }
            return node->label;
        }
        if (node->kind == Private::Kind::Connection)
        {
            if (node->connection->record.protocol == ConnectionProtocol::Xyz)
            {
                return node->label;
            }
            if (node->connection->record.protocol != ConnectionProtocol::Wms && node->connection->record.protocol != ConnectionProtocol::Wmts)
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
            return node->row == 1 ? state->tileIcon : node->row == 2 ? state->connectionIcon : state->serviceIcon;
        }
        if (node->kind == Private::Kind::Connection)
        {
            return state->connectionIcon;
        }
        if (node->kind == Private::Kind::WmtsLayer)
        {
            return state->tileIcon;
        }
        if (node->kind == Private::Kind::WmsGroup || node->kind == Private::Kind::WmtsGroup)
        {
            return state->folderIcon;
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
    if (GetLayerInput(index).IsSuccess())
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
        if (node->connection && node->connection->record.protocol == ConnectionProtocol::ArcGisRest && (node->kind == Private::Kind::Connection || (node->kind == Private::Kind::ArcResource && node->arcKind != ArcGisResourceKind::Other)))
        {
            const auto branch = node->connection->arcBranches.constFind(node->arcUrl);
            if (branch == node->connection->arcBranches.cend() || branch->pending)
            {
                return true;
            }
        }
        if (node->kind == Private::Kind::Connection && (node->connection->record.protocol == ConnectionProtocol::Wms || node->connection->record.protocol == ConnectionProtocol::Wmts) && !node->connection->source && !node->connection->wmts && node->connection->status.GetCode() == StatusCode::NotReady)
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
    if (node->connection && node->connection->record.protocol == ConnectionProtocol::ArcGisRest)
    {
        const auto& catalog = *node->connection->arcBranches.constFind(node->arcUrl)->catalog;
        if (catalog.GetKind() == ArcGisResourceKind::Directory)
        {
            for (const auto& entry : catalog.GetEntries())
            {
                const auto name = QString::fromStdString(entry.name) + (entry.kind == ArcGisResourceKind::Other ? QStringLiteral("（%1，不支持出图）").arg(QString::fromStdString(entry.serviceType)) : QString());
                const auto child = state->MakeNode(node->children, node, Private::Kind::ArcResource, node->connection, name);
                child->arcUrl = QString::fromStdString(entry.url);
                child->arcKind = entry.kind;
            }
        }
        else
        {
            const auto& layers = catalog.GetLayers();
            const bool service = node->kind != Private::Kind::ArcLayer;
            const auto parentId = service ? -1 : layers[node->layerIndex].id;
            if (service)
            {
                const auto whole = state->MakeNode(node->children, node, Private::Kind::ArcWhole, node->connection, catalog.GetKind() == ArcGisResourceKind::MapServer ? QStringLiteral("整张地图") : QStringLiteral("整幅影像"));
                whole->arcUrl = node->arcUrl;
            }
            for (std::size_t index = 0; index < layers.size(); index++)
            {
                if (layers[index].parentId != parentId)
                {
                    continue;
                }
                const auto child = state->MakeNode(node->children, node, Private::Kind::ArcLayer, node->connection, QString::fromStdString(layers[index].name));
                child->arcUrl = node->arcUrl;
                child->layerIndex = index;
            }
        }
        endInsertRows();
        return;
    }
    if (node->kind == Private::Kind::Connection && node->connection->source && node->connection->wmts)
    {
        state->MakeNode(node->children, node, Private::Kind::WmsGroup, node->connection, QStringLiteral("WMS"));
        state->MakeNode(node->children, node, Private::Kind::WmtsGroup, node->connection, QStringLiteral("WMTS"));
        endInsertRows();
        return;
    }
    if (node->kind == Private::Kind::WmtsGroup || (node->kind == Private::Kind::Connection && node->connection->wmts))
    {
        const auto& layers = node->connection->wmts->GetLayers();
        for (std::size_t index = 0; index < layers.size(); index++)
        {
            const auto& layer = layers[index];
            const auto child = state->MakeNode(node->children, node, Private::Kind::WmtsLayer, node->connection, QString::fromStdString(layer.title.empty() ? layer.identifier : layer.title));
            child->layerIndex = index;
            child->fetched = true;
        }
        endInsertRows();
        return;
    }
    if (node->kind == Private::Kind::Diagnostics)
    {
        for (const auto& diagnostic : node->connection->source->GetDiagnostics())
        {
            state->MakeNode(node->children, node, Private::Kind::Diagnostic, node->connection, DescribeDiagnostic(diagnostic))->fetched = true;
        }
    }
    if (node->kind == Private::Kind::Connection || node->kind == Private::Kind::WmsGroup || node->kind == Private::Kind::Layer)
    {
        const auto parentId = node->kind == Private::Kind::Layer ? state->Layer(*node).layerId : 0;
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
    if ((node->kind == Private::Kind::Connection || node->kind == Private::Kind::WmsGroup) && !node->connection->source->GetDiagnostics().empty())
    {
        state->MakeNode(node->children, node, Private::Kind::Diagnostics, node->connection, QStringLiteral("能力处理记录（%1项）").arg(node->connection->source->GetDiagnostics().size()));
    }
    endInsertRows();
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
QModelIndex ServiceBrowserModel::ArcResourceIndex(const QUuid& id, const QString& url) const
{
    for (const auto& entry : state->nodes)
    {
        const auto node = entry.second;
        if ((node->kind == Private::Kind::Connection || (node->kind == Private::Kind::ArcResource && node->arcKind != ArcGisResourceKind::Other)) && node->connection && node->connection->record.protocol == ConnectionProtocol::ArcGisRest && node->connection->record.id == id && node->arcUrl == url)
        {
            return createIndex(node->row, 0, node);
        }
    }
    return {};
}
Result<std::uint64_t> ServiceBrowserModel::BeginArcDiscovery(const QUuid& id, const QString& url, std::shared_ptr<ConnectionAuthentication> identity)
{
    using Output = Result<std::uint64_t>;
    const auto index = ArcResourceIndex(id, url);
    if (!index.isValid() || state->nextRevision == std::numeric_limits<std::uint64_t>::max())
    {
        return Output::Failure(BrowserError(index.isValid() ? StatusCode::IdentityExhausted : StatusCode::InvalidArgument, "ArcGIS 资源已失效或无法开始新的读取"));
    }
    const auto node = static_cast<Private::Node*>(index.internalPointer());
    auto& branches = node->connection->arcBranches;
    // 刷新一个分支时丢弃其旧子目录，即使部分节点还未物化；其他连接/同级目录的读取继续独立有效。
    QVector<QString> pending{url};
    while (!pending.isEmpty())
    {
        const auto address = pending.takeLast();
        const auto old = branches.take(address);
        if (old.catalog)
        {
            for (const auto& entry : old.catalog->GetEntries())
            {
                const auto child = QString::fromStdString(entry.url);
                if (branches.contains(child))
                {
                    pending.push_back(child);
                }
            }
        }
    }
    node->connection->search = {};
    ClearBranch(index);
    const auto revision = state->nextRevision++;
    auto& branch = branches[url];
    branch.revision = revision;
    branch.identity = std::move(identity);
    branch.pending = true;
    branch.status = BrowserError(StatusCode::NotReady, "正在读取 ArcGIS 资源");
    if (node->kind == Private::Kind::Connection)
    {
        node->connection->revision = revision;
        node->connection->status = branch.status;
    }
    emit dataChanged(index, index, {Qt::DisplayRole, Qt::ToolTipRole, Qt::StatusTipRole});
    return Output::Success(revision);
}
bool ServiceBrowserModel::FinishArcDiscovery(const QUuid& id, const QString& url, const std::uint64_t revision, const Result<std::shared_ptr<const ArcGisSourceSnapshot>>& result)
{
    const auto connection = state->Find(id);
    if (!connection || !revision)
    {
        return false;
    }
    auto found = connection->arcBranches.find(url);
    if (found == connection->arcBranches.end() || found->revision != revision || !found->pending || (result.IsSuccess() && (!*result.GetValue() || (*result.GetValue())->GetConnectionSpec().url != url.toStdString() || (*result.GetValue())->GetConnectionSpec().authentication != found->identity || (found->identity && found->identity->IsRevoked()))))
    {
        return false;
    }
    found->pending = false;
    connection->search = {};
    found->status = result.GetStatus();
    if (result.IsSuccess())
    {
        found->catalog = *result.GetValue();
    }
    if (url == connection->record.url)
    {
        connection->status = result.GetStatus();
    }
    const auto index = ArcResourceIndex(id, url);
    if (index.isValid())
    {
        static_cast<Private::Node*>(index.internalPointer())->fetched = false;
        fetchMore(index);
        emit dataChanged(index, index, {Qt::DisplayRole, Qt::ToolTipRole, Qt::StatusTipRole});
    }
    return true;
}
std::shared_ptr<const ArcGisSourceSnapshot> ServiceBrowserModel::GetArcSource(const QUuid& id, const QString& url) const
{
    const auto connection = state->Find(id);
    if (!connection)
    {
        return {};
    }
    const auto branch = connection->arcBranches.constFind(url);
    return branch == connection->arcBranches.cend() ? nullptr : branch->catalog;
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
    for (const auto& child : node->children)
    {
        state->ForgetTokens(*child);
    }
    node->children.clear();
    endRemoveRows();
}
void ServiceBrowserModel::SetConnections(const QVector<ConnectionRecord>& connections)
{
    std::vector<std::unique_ptr<Private::Connection>> next;
    next.reserve(static_cast<std::size_t>(connections.size()));
    beginResetModel();
    // Qt 索引、菜单和拖放一律换代。只有同一连接、同一请求的子树保留节点身份，
    // 供工作台恢复浏览位置；不按名称或旧行号去猜另一服务的同名图层。
    state->modelIdentity = QUuid::createUuid();
    QHash<QUuid, std::size_t> previous;
    for (std::size_t index = 0; index < state->connections.size(); index++)
    {
        previous.insert(state->connections[index]->record.id, index);
    }
    std::unordered_map<Private::Connection*, std::unique_ptr<Private::Node>> branches;
    for (const auto& root : state->roots)
    {
        for (auto& node : root->children)
        {
            branches.emplace(node->connection, std::move(node));
        }
        root->children.clear();
    }
    for (const auto& record : connections)
    {
        const auto found = previous.constFind(record.id);
        auto connection = found != previous.cend() && state->connections[*found] && SameRequest(state->connections[*found]->record, record) ? std::move(state->connections[*found]) : std::make_unique<Private::Connection>();
        connection->record = record;
        const auto rootIndex = GetConnectionRoot(record.protocol);
        if (rootIndex >= 0 && rootIndex < static_cast<int>(state->roots.size()))
        {
            const auto root = state->roots[static_cast<std::size_t>(rootIndex)].get();
            const auto kept = branches.find(connection.get());
            if (kept != branches.end())
            {
                auto& node = kept->second;
                node->row = static_cast<int>(root->children.size());
                node->label = record.name;
                root->children.push_back(std::move(node));
                branches.erase(kept);
            }
            else
            {
                const auto node = state->MakeNode(root->children, root, Private::Kind::Connection, connection.get(), record.name);
                if (record.protocol == ConnectionProtocol::ArcGisRest)
                {
                    node->arcUrl = record.url;
                }
            }
        }
        next.push_back(std::move(connection));
    }
    for (const auto& removed : branches)
    {
        state->ForgetTokens(*removed.second);
    }
    state->connections = std::move(next);
    endResetModel();
}
Result<std::uint64_t> ServiceBrowserModel::BeginDiscovery(const QUuid& connectionId, const bool readWms, const bool readWmts, std::shared_ptr<ConnectionAuthentication> identity)
{
    const auto connection = state->Find(connectionId);
    if (!connection || (connection->record.protocol != ConnectionProtocol::Wms && connection->record.protocol != ConnectionProtocol::Wmts) || (!readWms && !readWmts))
    {
        return Result<std::uint64_t>::Failure(BrowserError(StatusCode::UnsupportedInput, "该连接不能读取 WMS/WMTS 能力"));
    }
    if (state->nextRevision == std::numeric_limits<std::uint64_t>::max())
    {
        return Result<std::uint64_t>::Failure(BrowserError(StatusCode::IdentityExhausted, "发现修订身份已耗尽"));
    }
    const auto index = ConnectionIndex(connectionId);
    ClearBranch(index);
    connection->revision = state->nextRevision++;
    connection->loading = true;
    connection->wmsPending = readWms;
    connection->identity = std::move(identity);
    connection->wmtsPending = readWmts;
    connection->wmsFailure = Status::Ok();
    connection->wmtsFailure = Status::Ok();
    connection->status = BrowserError(StatusCode::NotReady, "正在发现服务能力");
    connection->source.reset();
    connection->wmts.reset();
    connection->search = {};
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
    if (!connection || !revision || connection->revision != revision || !connection->wmsPending || !source || !MatchesSource(connection->record, *source, connection->identity))
    {
        return false;
    }
    const bool firstResult = !connection->wmts;
    if (firstResult)
    {
        ClearBranch(ConnectionIndex(connectionId));
    }
    connection->source = std::move(source);
    connection->search = {};
    connection->wmsPending = false;
    connection->loading = connection->wmtsPending;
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
    CatalogArrived(connectionId, firstResult, false);
    return true;
}
bool ServiceBrowserModel::SetWmtsSource(const QUuid& id, const std::uint64_t revision, std::shared_ptr<const WmtsSourceSnapshot> source)
{
    const auto connection = state->Find(id);
    if (!source || !connection || !revision || connection->revision != revision || !connection->wmtsPending || connection->record.url.toStdString() != source->GetConnectionSpec().url || connection->identity != source->GetConnectionSpec().authentication || (connection->identity && connection->identity->IsRevoked()))
    {
        return false;
    }
    const bool firstResult = !connection->source;
    if (firstResult)
    {
        ClearBranch(ConnectionIndex(id));
    }
    connection->wmts = std::move(source);
    connection->search = {};
    connection->wmtsPending = false;
    connection->loading = connection->wmsPending;
    connection->status = Status::Ok();
    CatalogArrived(id, firstResult, true);
    return true;
}
void ServiceBrowserModel::CatalogArrived(const QUuid& id, const bool firstResult, const bool previousWasWms)
{
    const auto index = ConnectionIndex(id);
    if (!index.isValid())
    {
        return;
    }
    const auto node = static_cast<Private::Node*>(index.internalPointer());
    const int oldCount = static_cast<int>(node->children.size());
    if (firstResult || oldCount == 0)
    {
        node->fetched = false;
        fetchMore(index);
    }
    else
    {
        // 同一发现修订的第二份目录到达：移动已经存在的节点，不作重置或为旧拖放重新绑定身份。
        node->fetched = true;
        beginInsertRows(index, oldCount, oldCount + 1);
        const auto wms = state->MakeNode(node->children, node, Private::Kind::WmsGroup, node->connection, QStringLiteral("WMS"));
        const auto wmts = state->MakeNode(node->children, node, Private::Kind::WmtsGroup, node->connection, QStringLiteral("WMTS"));
        const auto group = previousWasWms ? wms : wmts;
        group->fetched = true;
        endInsertRows();
        const auto destination = createIndex(group->row, 0, group);
        if (beginMoveRows(index, 0, oldCount - 1, destination, 0))
        {
            group->children.reserve(static_cast<std::size_t>(oldCount));
            for (int row = 0; row < oldCount; row++)
            {
                node->children[row]->parent = group;
                group->children.push_back(std::move(node->children[row]));
            }
            node->children.erase(node->children.begin(), node->children.begin() + oldCount);
            wms->row = 0;
            wmts->row = 1;
            endMoveRows();
        }
    }
    emit dataChanged(index, index, {Qt::DisplayRole, Qt::ToolTipRole, Qt::StatusTipRole});
}
bool ServiceBrowserModel::SetFailure(const QUuid& connectionId, const std::uint64_t revision, const Status& status)
{
    return FinishDiscoveryFailure(connectionId, revision, status, false);
}
bool ServiceBrowserModel::SetWmtsFailure(const QUuid& connectionId, const std::uint64_t revision, const Status& status)
{
    return FinishDiscoveryFailure(connectionId, revision, status, true);
}
bool ServiceBrowserModel::FinishDiscoveryFailure(const QUuid& connectionId, const std::uint64_t revision, const Status& status, const bool wmts)
{
    const auto connection = state->Find(connectionId);
    if (!connection || !revision || connection->revision != revision || !(wmts ? connection->wmtsPending : connection->wmsPending) || status.IsSuccess())
    {
        return false;
    }
    (wmts ? connection->wmtsPending : connection->wmsPending) = false;
    (wmts ? connection->wmtsFailure : connection->wmsFailure) = status;
    connection->loading = connection->wmtsPending || connection->wmsPending;
    const auto index = ConnectionIndex(connectionId);
    if (connection->loading || connection->source || connection->wmts)
    {
        emit dataChanged(index, index, {Qt::DisplayRole, Qt::ToolTipRole, Qt::StatusTipRole});
        return true;
    }
    connection->status = connection->wmsFailure.IsSuccess() ? connection->wmtsFailure : connection->wmsFailure;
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
std::shared_ptr<const WmtsSourceSnapshot> ServiceBrowserModel::GetWmtsSource(const QUuid& id) const
{
    const auto connection = state->Find(id);
    return connection ? connection->wmts : nullptr;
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
        context.hasSource = node->connection->source || node->connection->wmts;
        context.backendSupported = node->connection->record.protocol == ConnectionProtocol::Wms || node->connection->record.protocol == ConnectionProtocol::Wmts;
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
    if (node->kind == Private::Kind::WmtsLayer)
    {
        context.kind = node->connection->wmts->GetLayers()[node->layerIndex].status.IsSuccess() ? BrowserNodeKind::Layer : BrowserNodeKind::UnavailableLayer;
        context.isWmts = true;
        context.layerId = node->layerIndex + 1;
    }
    if (node->connection && node->connection->record.protocol == ConnectionProtocol::ArcGisRest)
    {
        context.arcUrl = node->arcUrl;
        context.isArcResource = node->kind == Private::Kind::Connection || node->kind == Private::Kind::ArcResource;
        context.isArcLayer = node->kind == Private::Kind::ArcWhole || node->kind == Private::Kind::ArcLayer;
        const auto branch = node->connection->arcBranches.constFind(node->arcUrl);
        context.backendSupported = node->kind != Private::Kind::ArcResource || node->arcKind != ArcGisResourceKind::Other;
        context.hasSource = branch != node->connection->arcBranches.cend() && branch->catalog != nullptr;
        context.isLoading = branch != node->connection->arcBranches.cend() && branch->pending;
        if (branch != node->connection->arcBranches.cend())
        {
            context.revision = branch->revision;
            context.status = branch->status;
        }
        else
        {
            context.status = BrowserError(StatusCode::NotReady, "尚未读取这个 ArcGIS 资源");
        }
        if (context.isArcLayer)
        {
            context.kind = state->ArcInput(*node).IsSuccess() ? BrowserNodeKind::Layer : BrowserNodeKind::UnavailableLayer;
            context.layerId = node->kind == Private::Kind::ArcLayer ? node->layerIndex + 1 : 0;
        }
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
QModelIndex ServiceBrowserModel::RestorePosition(const BrowserItemContext& context) const
{
    if (context.kind == BrowserNodeKind::Connection)
    {
        return ConnectionIndex(context.connectionId);
    }
    auto position = context;
    position.modelIdentity = state->modelIdentity;
    return FindIndex(position);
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
        const auto& search = connection.SearchCatalogs(text);
        return !search.wmsLayers.isEmpty() || !search.wmtsLayers.isEmpty() || search.arcResources.contains(connection.record.url);
    };
    if (node->kind == Private::Kind::Root)
    {
        return std::any_of(node->children.begin(), node->children.end(), [&](const auto& child) { return matchesConnection(*child->connection); });
    }
    if (node->kind == Private::Kind::Connection)
    {
        return matchesConnection(*node->connection);
    }
    const auto& search = node->connection->SearchCatalogs(text);
    switch (node->kind)
    {
    case Private::Kind::WmsGroup:
        return !search.wmsLayers.isEmpty();
    case Private::Kind::Layer:
        return search.wmsLayers.contains(state->Layer(*node).layerId);
    case Private::Kind::WmtsGroup:
        return !search.wmtsLayers.isEmpty();
    case Private::Kind::WmtsLayer:
        return search.wmtsLayers.contains(node->layerIndex);
    case Private::Kind::ArcResource:
        return search.arcResources.contains(node->arcUrl);
    case Private::Kind::ArcLayer:
    {
        const auto paths = search.arcLayers.constFind(node->arcUrl);
        const auto branch = node->connection->arcBranches.constFind(node->arcUrl);
        return paths != search.arcLayers.cend() && branch != node->connection->arcBranches.cend() && branch->catalog && node->layerIndex < branch->catalog->GetLayers().size() && paths->contains(branch->catalog->GetLayers()[node->layerIndex].id);
    }
    default:
        break;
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
    if (connection->wmts)
    {
        fetchMore(result);
        result = index(0, 0, result);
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
    if (indexes.size() == 1 && GetLayerInput(indexes.front()).IsSuccess())
    {
        const auto node = static_cast<Private::Node*>(indexes.front().internalPointer());
        QByteArray encoded;
        QDataStream stream(&encoded, QIODevice::WriteOnly);
        stream.setVersion(QDataStream::Qt_6_0);
        int choice = node->crsIndex;
        if (node->kind == Private::Kind::WmtsLayer)
        {
            const auto input = state->WmtsInput(*node);
            const auto& selection = std::get<WmtsLayerSelection>(*input.GetValue());
            const auto& links = selection.source->GetLayers()[node->layerIndex].links;
            const auto link = std::find_if(links.begin(), links.end(), [&](const WmtsMatrixLink& candidate) { return candidate.matrixSet == selection.matrixSet; });
            choice = link != links.end() ? static_cast<int>(link - links.begin()) : -1;
        }
        stream << quint32(0x4d575332) << state->modelIdentity << quint64(node->token) << qint32(choice);
        result->setData(mimeTypes().front(), encoded);
    }
    return result.release();
}
Qt::DropActions ServiceBrowserModel::supportedDragActions() const
{
    return Qt::CopyAction;
}
Result<BrowserLayerInput> ServiceBrowserModel::GetLayerInput(const QModelIndex& index) const
{
    if (index.isValid() && index.model() == this)
    {
        const auto node = static_cast<Private::Node*>(index.internalPointer());
        if (node->kind == Private::Kind::Connection && node->connection->record.protocol == ConnectionProtocol::Xyz)
        {
            return Result<BrowserLayerInput>::Success(node->connection->record);
        }
        if (node->kind == Private::Kind::WmtsLayer)
        {
            return state->WmtsInput(*node);
        }
        if (node->kind == Private::Kind::ArcWhole || node->kind == Private::Kind::ArcLayer)
        {
            return state->ArcInput(*node);
        }
    }
    const auto wms = GetSelection(index);
    return wms.IsSuccess() ? Result<BrowserLayerInput>::Success(*wms.GetValue()) : Result<BrowserLayerInput>::Failure(wms.GetStatus());
}
Result<BrowserLayerInput> ServiceBrowserModel::DecodeLayerInput(const QMimeData* mime) const
{
    const auto failure = []
    {
        return Result<BrowserLayerInput>::Failure(BrowserError(StatusCode::InvalidArgument, "拖放来源已过期、不完整或不属于当前服务树，请重新选择"));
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
    if (stream.status() != QDataStream::Ok || !stream.atEnd() || magic != 0x4d575332 || identity != state->modelIdentity || found == state->nodes.end())
    {
        return failure();
    }
    const auto node = found->second;
    if ((node->kind == Private::Kind::ArcWhole || node->kind == Private::Kind::ArcLayer) && crsIndex == -1)
    {
        return state->ArcInput(*node);
    }
    if (node->kind == Private::Kind::WmtsLayer)
    {
        if (crsIndex < -1 || crsIndex >= static_cast<int>(node->connection->wmts->GetLayers()[node->layerIndex].links.size()))
        {
            return failure();
        }
        return state->WmtsInput(*node, crsIndex);
    }
    if (node->kind == Private::Kind::Connection && node->connection->record.protocol == ConnectionProtocol::Xyz && crsIndex == -1)
    {
        return Result<BrowserLayerInput>::Success(node->connection->record);
    }
    if (crsIndex < 0)
    {
        return failure();
    }
    const auto wms = state->Selection(node, crsIndex);
    return wms.IsSuccess() ? Result<BrowserLayerInput>::Success(*wms.GetValue()) : Result<BrowserLayerInput>::Failure(wms.GetStatus());
}
Result<WmsLayerSelection> ServiceBrowserModel::DecodeMimeData(const QMimeData* mime) const
{
    const auto input = DecodeLayerInput(mime);
    if (!input.IsSuccess())
    {
        return Result<WmsLayerSelection>::Failure(input.GetStatus());
    }
    const auto* wms = std::get_if<WmsLayerSelection>(input.GetValue());
    return wms ? Result<WmsLayerSelection>::Success(*wms) : Result<WmsLayerSelection>::Failure(BrowserError(StatusCode::UnsupportedInput, "该来源不是 WMS"));
}
} // namespace app
} // namespace mapweaver
