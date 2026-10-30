#pragma once

#include <mapweaver/SceneLayer.h>
#include <QAbstractListModel>
#include <QPointer>
#include <QIcon>
#include <QUuid>

namespace mapweaver
{
namespace app
{
class MapController;
/**
 * @brief 当前地图实例列表，上方行对应后合成；不与服务浏览目录混用。
 * @details GUI线程使用，独立持有已接收场景的来源引用。显隐由生产控制器/core准入，
 * 拒绝时模型不先修改勾选状态；同一来源组合的独立实例保持各自身份。
 */
class MapLayerModel final : public QAbstractListModel
{
    Q_OBJECT
public:
    explicit MapLayerModel(MapController* controller, QObject* parent = nullptr);
    int rowCount(const QModelIndex& parent = QModelIndex()) const override;
    QVariant data(const QModelIndex& index, int role = Qt::DisplayRole) const override;
    Qt::ItemFlags flags(const QModelIndex& index) const override;
    bool setData(const QModelIndex& index, const QVariant& value, int role) override;
    QVariant headerData(int section, Qt::Orientation orientation, int role) const override;
    QStringList mimeTypes() const override;
    QMimeData* mimeData(const QModelIndexList& indexes) const override;
    bool dropMimeData(const QMimeData* data, Qt::DropAction action, int row, int column, const QModelIndex& parent) override;
    Qt::DropActions supportedDropActions() const override;
    std::uint64_t GetInstanceId(const QModelIndex& index) const noexcept; ///< 无有效实例时为0。

private:
    void Synchronize();
    QPointer<MapController> controller;
    std::vector<SceneLayer> layers;
    QUuid modelIdentity = QUuid::createUuid();
    QIcon layerIcon;
};
} // namespace app
} // namespace mapweaver
