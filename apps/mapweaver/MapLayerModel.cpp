#include "MapLayerModel.h"
#include "MapController.h"
#include "ServiceBrowserModel.h"
#include "UiIcons.h"
#include <QDataStream>
#include <QMimeData>
#include <QIODevice>
#include <algorithm>

namespace mapweaver
{
namespace app
{
MapLayerModel::MapLayerModel(MapController* inputController, QObject* parent)
    : QAbstractListModel(parent), controller(inputController), layerIcon(GetUiIcon(UiIcon::Raster))
{
    if (controller)
    {
        connect(controller, &MapController::SceneChanged, this, &MapLayerModel::Synchronize);
        connect(controller, &MapController::StateChanged, this, [this]
                {
                    if (!layers.empty())
                    {
                        emit dataChanged(index(0, 0), index(static_cast<int>(layers.size()) - 1, 0), {Qt::ToolTipRole, Qt::UserRole});
                    }
                });
        Synchronize();
    }
}
void MapLayerModel::Synchronize()
{
    beginResetModel();
    const auto scene = controller ? controller->GetScene() : nullptr;
    layers = scene ? scene->layers : std::vector<SceneLayer>();
    endResetModel();
}
int MapLayerModel::rowCount(const QModelIndex& parent) const
{
    return parent.isValid() ? 0 : static_cast<int>(layers.size());
}
QVariant MapLayerModel::data(const QModelIndex& index, const int role) const
{
    if (!index.isValid() || index.model() != this || index.column() != 0 || index.row() < 0 || static_cast<std::size_t>(index.row()) >= layers.size())
    {
        return {};
    }
    const auto& layer = layers[layers.size() - static_cast<std::size_t>(index.row()) - 1];
    if (role == Qt::DisplayRole)
    {
        return QString::fromStdString(layer.source->GetDisplayName());
    }
    if (role == Qt::DecorationRole)
    {
        return layerIcon;
    }
    if (role == Qt::CheckStateRole)
    {
        return layer.isVisible ? Qt::Checked : Qt::Unchecked;
    }
    if (role == Qt::ToolTipRole || role == Qt::UserRole)
    {
        const auto* selection = layer.source->GetWmsSelection();
        auto summary = selection ? QStringLiteral("请求Name：%1\nSTYLES=%2\nFormat：%3\n来源请求CRS：%4").arg(QString::fromStdString(selection->source->GetLayers()[selection->layerId - 1].name), QString::fromStdString(selection->styleName), QString::fromStdString(selection->format), QString::fromStdString(selection->crsIdentifier))
                                 : QStringLiteral("%1\nFormat：%2\n来源请求CRS：%3").arg(layer.source->GetKind() == LayerSourceKind::ArcGisRest ? QStringLiteral("ArcGIS REST") : layer.source->GetKind() == LayerSourceKind::Wmts ? QStringLiteral("WMTS 瓦片") : QStringLiteral("XYZ 瓦片"), layer.source->GetFormat().empty() ? QStringLiteral("自动（PNG / JPEG）") : QString::fromStdString(layer.source->GetFormat()), QString::fromStdString(layer.source->GetCrs()->GetDefinition().text));
        if (selection)
        {
            const auto& dimensions = selection->source->GetLayers()[selection->layerId - 1].dimensions;
            for (std::size_t index = 0; index < std::min<std::size_t>(8, dimensions.size()); index++)
            {
                const auto& dimension = dimensions[index];
                const auto name = QString::fromStdString(dimension.name);
                const auto explicitValue = std::find_if(selection->dimensions.begin(), selection->dimensions.end(), [&](const auto& entry) { return name.compare(QString::fromStdString(entry.first), Qt::CaseInsensitive) == 0; });
                const bool useDefault = explicitValue == selection->dimensions.end();
                summary += QStringLiteral("\n%1%2：%3").arg(name, useDefault ? QStringLiteral("（声明默认）") : QStringLiteral("（请求单值）"), QString::fromStdString(useDefault ? dimension.defaultValue : explicitValue->second));
            }
        }
        if (const auto* arcGis = layer.source->GetArcGisSelection())
        {
            summary += QStringLiteral("\n出图方式：%1").arg(arcGis->mode == ArcGisRenderMode::CachedTiles ? QStringLiteral("服务缓存瓦片") : QStringLiteral("动态出图（使用实际范围）"));
            if (arcGis->hasTimeInstant)
            {
                summary += QStringLiteral("\n请求时刻：%1（UTC 毫秒）").arg(arcGis->timeUtcMilliseconds);
            }
            else if (arcGis->source->GetTimeInfo().supportsTime && arcGis->mode == ArcGisRenderMode::DynamicExport)
            {
                summary += QStringLiteral("\n时间：服务默认（实际时刻未确认）");
            }
        }
        if (const auto* xyz = layer.source->GetXyzSpec())
        {
            summary += QStringLiteral("\n网格：%1，逻辑瓦片 %2 × %3，服务像素比 %4").arg(xyz->grid.kind == XyzGridKind::Regional ? QStringLiteral("显式区域") : QStringLiteral("全球 Web Mercator")).arg(xyz->grid.tileWidth).arg(xyz->grid.tileHeight).arg(xyz->servicePixelRatio);
            if (!xyz->attribution.empty()) { summary += QStringLiteral("\n来源署名：") + QString::fromStdString(xyz->attribution); }
            if (!xyz->attributionUrl.empty()) { summary += QStringLiteral("\n署名或使用条款链接：") + QString::fromStdString(xyz->attributionUrl); }
        }
        if (const auto* wmts = layer.source->GetWmtsSelection())
        {
            summary += QStringLiteral("\n矩阵集：%1\n样式：%2").arg(QString::fromStdString(wmts->matrixSet), QString::fromStdString(wmts->style));
        }
        summary += QStringLiteral("\n来源是独立不可变实例；编辑连接不修改本实例。");
        const auto frame = controller ? controller->GetFrame() : nullptr;
        if (frame)
        {
            const auto& metadata = frame->GetMetadata();
            for (const auto& result : metadata.layers)
            {
                if (result.source == layer.source)
                {
                    summary += controller->IsFrameCurrent() ? QStringLiteral("\n当前帧：") : QStringLiteral("\n上一合法帧（代%1）：").arg(metadata.generation);
                    summary += !result.status.IsSuccess() ? QStringLiteral("失败；") + QString::fromStdString(result.status.GetDiagnostic()) : result.acquired ? QStringLiteral("已成功获取并解释")
                                                                                                                                                               : QStringLiteral("隐藏，未发图像请求");
                    if (result.processing)
                    {
                        const auto& processing = *result.processing;
                        if (std::any_of(processing.requests.begin(), processing.requests.end(), [](const SourceRequestResult& request) { return request.usedIccProfile; }))
                        {
                            summary += QStringLiteral("\n已使用嵌入 ICC，将源颜色转换为线性 sRGB 后合成。");
                        }
                        if (result.containsStaticPreview)
                        {
                            summary += QStringLiteral("\n含多图内容：仅显示静态预览，并非所有帧或页。");
                        }
                        if (selection && !selection->source->GetLayers()[selection->layerId - 1].dimensions.empty())
                        {
                            std::size_t shown = 0;
                            for (std::size_t index = 0; index < processing.requests.size() && shown < 8; index++)
                            {
                                const auto& reports = processing.requests[index].wmsReportedDimensions;
                                if (!reports)
                                {
                                    continue;
                                }
                                for (const auto& report : *reports)
                                {
                                    summary += QStringLiteral("\n原片 %1 服务报告%2：%3=%4 %5").arg(index + 1).arg(report.usedNearest ? QStringLiteral("最近值") : QStringLiteral("默认值"), QString::fromStdString(report.name), QString::fromStdString(report.value), QString::fromStdString(report.units));
                                    shown++;
                                    if (shown == 8)
                                    {
                                        break;
                                    }
                                }
                            }
                            if (shown == 0 && result.acquired)
                            {
                                summary += QStringLiteral("\n服务未报告实际采用的维度值。");
                            }
                        }
                        const auto& operation = processing.operation;
                        if (operation.targetCrs)
                        {
                            summary += QStringLiteral("\n显示目标CRS：") + QString::fromStdString(operation.targetCrs->GetDefinition().text).left(160);
                        }
                        if (processing.path == LayerProcessingPath::Warp)
                        {
                            summary += operation.isBallpark ? QStringLiteral("\n近似重投影；精度未知") : operation.usedFallback ? QStringLiteral("\n使用可用替代坐标变换") : QStringLiteral("\n采用有定义的重投影操作");
                            if (!operation.isBallpark)
                            {
                                summary += operation.hasAccuracy ? QStringLiteral("\n坐标操作声明精度：%1 m").arg(operation.accuracyMetres, 0, 'g', 10) : QStringLiteral("\n坐标操作声明精度：未知");
                            }
                        }
                    }
                    break;
                }
            }
        }
        if (controller)
        {
            summary += QStringLiteral("\n地图状态：") + controller->GetStatusText();
        }
        return role == Qt::UserRole ? summary : QStringLiteral("<qt>") + summary.toHtmlEscaped().replace(QLatin1Char('\n'), QStringLiteral("<br>")) + QStringLiteral("</qt>");
    }
    return {};
}
Qt::ItemFlags MapLayerModel::flags(const QModelIndex& index) const
{
    // 平面列表只有行间插入缝，没有可接收子项的行；Qt 据此在行的上下半部显示插入线。
    return GetInstanceId(index) ? Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsUserCheckable | Qt::ItemIsDragEnabled : index.isValid() ? Qt::NoItemFlags : Qt::ItemIsDropEnabled;
}
bool MapLayerModel::setData(const QModelIndex& index, const QVariant& value, const int role)
{
    const auto instanceId = GetInstanceId(index);
    if (!controller || !instanceId || role != Qt::CheckStateRole || (value.toInt() != Qt::Checked && value.toInt() != Qt::Unchecked))
    {
        return false;
    }
    return controller->SetLayerVisible(instanceId, value.toInt() == Qt::Checked).IsSuccess();
}
QVariant MapLayerModel::headerData(const int section, const Qt::Orientation orientation, const int role) const
{
    return section == 0 && orientation == Qt::Horizontal && role == Qt::DisplayRole ? QVariant(QStringLiteral("地图图层（上方在前）")) : QVariant();
}
std::uint64_t MapLayerModel::GetInstanceId(const QModelIndex& index) const noexcept
{
    return index.isValid() && index.model() == this && index.column() == 0 && index.row() >= 0 && static_cast<std::size_t>(index.row()) < layers.size() ? layers[layers.size() - static_cast<std::size_t>(index.row()) - 1].source->GetInstanceId() : 0;
}
QStringList MapLayerModel::mimeTypes() const
{
    QStringList types{QStringLiteral("application/x-mapweaver-map-layer")};
    if (browser && addSource)
    {
        types.append(browser->mimeTypes());
    }
    return types;
}
QMimeData* MapLayerModel::mimeData(const QModelIndexList& indexes) const
{
    auto result = std::make_unique<QMimeData>();
    if (indexes.size() == 1 && GetInstanceId(indexes.front()) != 0)
    {
        QByteArray encoded;
        QDataStream stream(&encoded, QIODevice::WriteOnly);
        stream.setVersion(QDataStream::Qt_6_0);
        stream << modelIdentity << quint64(GetInstanceId(indexes.front()));
        result->setData(mimeTypes().front(), encoded);
    }
    return result.release();
}
Qt::DropActions MapLayerModel::supportedDropActions() const
{
    return browser && addSource ? Qt::CopyAction | Qt::MoveAction : Qt::MoveAction;
}
Qt::DropActions MapLayerModel::supportedDragActions() const
{
    return Qt::MoveAction;
}
void MapLayerModel::SetSourceDropHandler(ServiceBrowserModel* inputBrowser, std::function<Status(const BrowserLayerInput&, std::optional<std::uint64_t>)> handler)
{
    browser = inputBrowser;
    addSource = std::move(handler);
}
int MapLayerModel::FindMovingRow(const QMimeData* mime) const
{
    if (!mime)
    {
        return -1;
    }
    const auto encoded = mime->data(mimeTypes().front());
    if (encoded.size() != 24)
    {
        return -1;
    }
    QDataStream stream(encoded);
    stream.setVersion(QDataStream::Qt_6_0);
    QUuid identity;
    quint64 instanceId = 0;
    stream >> identity >> instanceId;
    if (stream.status() != QDataStream::Ok || !stream.atEnd() || identity != modelIdentity || instanceId == 0)
    {
        return -1;
    }
    for (int currentRow = 0; currentRow < rowCount(); currentRow++)
    {
        if (GetInstanceId(index(currentRow, 0)) == instanceId)
        {
            return currentRow;
        }
    }
    return -1;
}
bool MapLayerModel::canDropMimeData(const QMimeData* mime, const Qt::DropAction action, const int row, const int column, const QModelIndex& parent) const
{
    if (!controller || !mime || column < -1 || column > 0 || row < -1 || row > rowCount() || (parent.isValid() && !GetInstanceId(parent)))
    {
        return false;
    }
    return action == Qt::MoveAction ? FindMovingRow(mime) >= 0 : action == Qt::CopyAction && browser && addSource && browser->DecodeLayerInput(mime).IsSuccess();
}
bool MapLayerModel::dropMimeData(const QMimeData* mime, const Qt::DropAction action, const int row, const int column, const QModelIndex& parent)
{
    if (!canDropMimeData(mime, action, row, column, parent))
    {
        return false;
    }
    int destination = row < 0 ? parent.isValid() ? parent.row() : rowCount() : row;
    if (action == Qt::CopyAction)
    {
        const auto target = destination > 0 ? std::optional<std::uint64_t>(GetInstanceId(index(destination - 1, 0))) : std::nullopt;
        const auto selection = browser->DecodeLayerInput(mime);
        return selection.IsSuccess() && addSource(*selection.GetValue(), target).IsSuccess();
    }
    const int originalRow = FindMovingRow(mime);
    const auto instanceId = GetInstanceId(index(originalRow, 0));
    if (destination > originalRow)
    {
        destination--;
    }
    return destination == originalRow || controller->MoveLayer(instanceId, static_cast<std::size_t>(rowCount() - destination - 1)).IsSuccess();
}
} // namespace app
} // namespace mapweaver
