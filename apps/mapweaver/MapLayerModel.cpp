#include "MapLayerModel.h"
#include "MapController.h"
#include "UiIcons.h"
#include <QDataStream>
#include <QMimeData>
#include <QIODevice>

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
    const auto& selection = layer.source->GetSelection();
    const auto& info = selection.source->GetLayers()[static_cast<std::size_t>(selection.layerId - 1)];
    if (role == Qt::DisplayRole)
    {
        return QString::fromStdString(info.title.empty() ? info.name : info.title);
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
        auto summary = QStringLiteral("请求Name：%1\nSTYLES=%2\nFormat：%3\n来源请求CRS：%4\n来源是独立不可变实例；编辑连接不修改本实例。").arg(QString::fromStdString(info.name), QString::fromStdString(selection.styleName), QString::fromStdString(selection.format), QString::fromStdString(selection.crsIdentifier));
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
    return GetInstanceId(index) ? Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsUserCheckable | Qt::ItemIsDragEnabled | Qt::ItemIsDropEnabled : index.isValid() ? Qt::NoItemFlags : Qt::ItemIsDropEnabled;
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
    return {QStringLiteral("application/x-mapweaver-map-layer")};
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
    return Qt::MoveAction;
}
bool MapLayerModel::dropMimeData(const QMimeData* mime, const Qt::DropAction action, const int row, const int column, const QModelIndex& parent)
{
    if (!controller || !mime || action != Qt::MoveAction || column > 0 || !mime->hasFormat(mimeTypes().front()) || (parent.isValid() && parent.model() != this))
    {
        return false;
    }
    const auto encoded = mime->data(mimeTypes().front());
    if (encoded.size() != 24)
    {
        return false;
    }
    QDataStream stream(encoded);
    stream.setVersion(QDataStream::Qt_6_0);
    QUuid identity;
    quint64 instanceId = 0;
    stream >> identity >> instanceId;
    if (stream.status() != QDataStream::Ok || !stream.atEnd() || identity != modelIdentity || instanceId == 0)
    {
        return false;
    }
    int originalRow = -1;
    for (int currentRow = 0; currentRow < rowCount(); currentRow++)
    {
        if (GetInstanceId(index(currentRow, 0)) == instanceId)
        {
            originalRow = currentRow;
            break;
        }
    }
    if (originalRow < 0)
    {
        return false;
    }
    int destination = row < 0 ? parent.isValid() ? parent.row() : rowCount() : row;
    if (destination < 0 || destination > rowCount())
    {
        return false;
    }
    if (destination > originalRow)
    {
        destination--;
    }
    return destination == originalRow || controller->MoveLayer(instanceId, static_cast<std::size_t>(rowCount() - destination - 1)).IsSuccess();
}
} // namespace app
} // namespace mapweaver
