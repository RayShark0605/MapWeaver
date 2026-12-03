#pragma once

#include "ConnectionStore.h"
#include "BrowserInteraction.h"
#include "BrowserLayerInput.h"
#include <mapweaver/WmsLayerSelection.h>
#include <QAbstractItemModel>

class QMimeData;

namespace mapweaver
{
namespace app
{
/**
 * @brief 正式服务浏览树；只消费核心能力，不联网、不创建地图实例、不复制参数组合积。
 * @details 所有操作在所属GUI线程调用。每连接发现修订独立；重新发现只撤去该连接的旧选择/
 * 拖放，不使其他连接的完整选择失效，也不修改其他拥有者持有的核心来源。目录更新仍重置
 * 全部模型索引。树只展示真实图层/分组，不展开格式和坐标系的组合积。
 * 自动默认CRS随画布目标更新，详细候选由原能力快照提供；已复制选择和来源不变，索引依附当前模型版本。
 */
class ServiceBrowserModel final : public QAbstractItemModel
{
    Q_OBJECT
public:
    explicit ServiceBrowserModel(QObject* parent = nullptr);
    ~ServiceBrowserModel() override;
    QModelIndex index(int row, int column, const QModelIndex& parent = QModelIndex()) const override;
    QModelIndex parent(const QModelIndex& index) const override;
    int rowCount(const QModelIndex& parent = QModelIndex()) const override;
    int columnCount(const QModelIndex& parent = QModelIndex()) const override;
    QVariant data(const QModelIndex& index, int role = Qt::DisplayRole) const override;
    QVariant headerData(int section, Qt::Orientation orientation, int role) const override;
    Qt::ItemFlags flags(const QModelIndex& index) const override;
    bool hasChildren(const QModelIndex& parent = QModelIndex()) const override;
    bool canFetchMore(const QModelIndex& parent) const override;
    void fetchMore(const QModelIndex& parent) override;
    QStringList mimeTypes() const override;
    QMimeData* mimeData(const QModelIndexList& indexes) const override;
    Qt::DropActions supportedDragActions() const override;

    /** @brief 同步目录值；请求配置未变的能力保留，所有旧模型索引和拖放身份失效。 */
    void SetConnections(const QVector<ConnectionRecord>& connections);
    /** @return 新的连接发现修订；未支持协议/未知连接明确拒绝，不进行任何网络请求。 */
    Result<std::uint64_t> BeginDiscovery(const QUuid& connectionId, bool readWms = true, bool readWmts = false, std::shared_ptr<ConnectionAuthentication> identity = {});
    /** @return 仅当前连接修订接收结果；迟到/已删除/已编辑连接的结果返回false。 */
    bool SetSource(const QUuid& connectionId, std::uint64_t revision, std::shared_ptr<const WmsSourceSnapshot> source);
    bool SetFailure(const QUuid& connectionId, std::uint64_t revision, const Status& status);
    bool SetWmtsSource(const QUuid& connectionId, std::uint64_t revision, std::shared_ptr<const WmtsSourceSnapshot> source);
    bool SetWmtsFailure(const QUuid& connectionId, std::uint64_t revision, const Status& status);
    std::shared_ptr<const WmtsSourceSnapshot> GetWmtsSource(const QUuid& connectionId) const;
    Result<std::uint64_t> BeginArcDiscovery(const QUuid& connectionId, const QString& url, std::shared_ptr<ConnectionAuthentication> identity = {}); ///< 只接受当前树中已有的目录/服务节点。
    bool FinishArcDiscovery(const QUuid& connectionId, const QString& url, std::uint64_t revision, const Result<std::shared_ptr<const ArcGisSourceSnapshot>>& result);
    std::shared_ptr<const ArcGisSourceSnapshot> GetArcSource(const QUuid& connectionId, const QString& url) const;
    const ConnectionRecord* GetConnection(const QModelIndex& index) const; ///< 借用到下一次目录修改。
    const ConnectionRecord* FindConnection(const QUuid& connectionId) const;
    std::shared_ptr<const WmsSourceSnapshot> GetSource(const QUuid& connectionId) const;
    /** @return 发现中/尚未发现为NotReady；终态返回真实错误或成功，未知连接为InvalidArgument。 */
    Status GetDiscoveryStatus(const QUuid& connectionId) const;
    /** @brief 更新已展开及新图层的后续自动默认CRS；不改已复制选择、来源、拖放快照或显式参数。 */
    void SetPreferredCrs(std::shared_ptr<const CrsSnapshot> crs);
    /** @return 仅完整且当前可用的结构化选择；最终来源/场景准入仍由核心验证。 */
    Result<WmsLayerSelection> GetSelection(const QModelIndex& index) const;
    Result<BrowserLayerInput> GetLayerInput(const QModelIndex& index) const; ///< 复制双击或拖放应加入的真实来源选择。
    QString GetSummary(const QModelIndex& index) const; ///< 普通文本，不作为HTML执行。
    BrowserItemContext DescribeItem(const QModelIndex& index) const;              ///< 复制当前节点类型、状态和身份，不借用节点。
    QModelIndex FindIndex(const BrowserItemContext& context) const;               ///< 过期或类型不符返回无效索引，绝不回退到当前行。
    QModelIndex RestorePosition(const BrowserItemContext& context) const;         ///< 仅在目录重置后恢复视图：连接按标识，子项只接受被保留的原节点。不能用于执行旧命令。
    bool MatchesFilter(const QModelIndex& index, const QString& text) const;      ///< 直接检查只读能力子树，包含尚未展开的图层。
    QModelIndex FindLayerIndex(const QUuid& connectionId, std::uint64_t layerId); ///< 仅恢复GUI位置；0表示连接，图层路径按需展开，不授予旧命令身份。
    /** @return 本模型来源/图层仍有效的拖放选择快照；不随默认CRS改变，不信任外部序列化参数。 */
    Result<WmsLayerSelection> DecodeMimeData(const QMimeData* mime) const;
    Result<BrowserLayerInput> DecodeLayerInput(const QMimeData* mime) const; ///< 用本树的存活节点解码，不采信外部模板或参数。

private:
    struct Private;
    std::unique_ptr<Private> state;
    QModelIndex ConnectionIndex(const QUuid& connectionId) const;
    QModelIndex ArcResourceIndex(const QUuid& connectionId, const QString& url) const;
    void ClearBranch(const QModelIndex& index);
    void CatalogArrived(const QUuid& connectionId, bool firstResult, bool previousWasWms);
    bool FinishDiscoveryFailure(const QUuid& connectionId, std::uint64_t revision, const Status& status, bool wmts);
};
} // namespace app
} // namespace mapweaver
