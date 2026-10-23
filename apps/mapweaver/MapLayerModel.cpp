#include "MapLayerModel.h"
#include "MapController.h"

namespace mapweaver
{
namespace app
{
MapLayerModel::MapLayerModel(MapController* inputController, QObject* parent)
    : QAbstractListModel(parent), controller(inputController)
{
    if (controller)
    {
        connect(controller, &MapController::SceneChanged, this, &MapLayerModel::Synchronize);
        connect(controller, &MapController::StateChanged, this, [this]
                {
                    if (!layers.empty())
                    {
                        emit dataChanged(index(0, 0), index(static_cast<int>(layers.size()) - 1, 0), {Qt::ToolTipRole});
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
        return QStringLiteral("%1 · #%2").arg(QString::fromStdString(info.title.empty() ? info.name : info.title)).arg(layer.source->GetInstanceId());
    }
    if (role == Qt::CheckStateRole)
    {
        return layer.isVisible ? Qt::Checked : Qt::Unchecked;
    }
    if (role == Qt::ToolTipRole)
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
                    break;
                }
            }
        }
        return QStringLiteral("<qt>") + summary.toHtmlEscaped().replace(QLatin1Char('\n'), QStringLiteral("<br>")) + QStringLiteral("</qt>");
    }
    return {};
}
Qt::ItemFlags MapLayerModel::flags(const QModelIndex& index) const
{
    return GetInstanceId(index) ? Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsUserCheckable : Qt::NoItemFlags;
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
} // namespace app
} // namespace mapweaver
