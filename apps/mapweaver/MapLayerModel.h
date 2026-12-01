#pragma once

#include <mapweaver/SceneLayer.h>
#include "BrowserLayerInput.h"
#include <functional>
#include <optional>
#include <QAbstractListModel>
#include <QPointer>
#include <QIcon>
#include <QUuid>

namespace mapweaver
{
namespace app
{
class MapController;
class ServiceBrowserModel;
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
    bool canDropMimeData(const QMimeData* mime, Qt::DropAction action, int row, int column, const QModelIndex& parent) const override;
    bool dropMimeData(const QMimeData* data, Qt::DropAction action, int row, int column, const QModelIndex& parent) override;
    Qt::DropActions supportedDropActions() const override;
    Qt::DropActions supportedDragActions() const override;
    /** @brief 只接纳所属浏览器的有效快照；回调在 GUI 线程调用，第二项是插入位置紧上方的实例，顶部为空。 */
    void SetSourceDropHandler(ServiceBrowserModel* browser, std::function<Status(const BrowserLayerInput&, std::optional<std::uint64_t>)> handler);
    std::uint64_t GetInstanceId(const QModelIndex& index) const noexcept; ///< 无有效实例时为0。

private:
    void Synchronize();
    int FindMovingRow(const QMimeData* mime) const;
    QPointer<ServiceBrowserModel> browser;
    std::function<Status(const BrowserLayerInput&, std::optional<std::uint64_t>)> addSource;
    QPointer<MapController> controller;
    std::vector<SceneLayer> layers;
    QUuid modelIdentity = QUuid::createUuid();
    QIcon layerIcon;
};
} // namespace app
} // namespace mapweaver
