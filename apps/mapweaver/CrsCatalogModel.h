#pragma once
#include "CustomCrsLibrary.h"
#include <mapweaver/CrsCatalog.h>
#include <QAbstractTableModel>
#include <QSortFilterProxyModel>
#include <optional>
namespace mapweaver
{
namespace app
{
/** @brief 一行的轻量选择身份；actual保留原快照，不能以详情重解释替换其工程参考。 */
struct CrsChoice
{
    CrsCatalogEntry entry;
    std::optional<CustomCrsRecord> custom;
    std::shared_ptr<const CrsSnapshot> actual;
};
/** @brief GUI线程轻量目录，不为搜索/排序生成每条WKT；详情单独异步查询。 */
class CrsCatalogModel final : public QAbstractTableModel
{
  public:
    explicit CrsCatalogModel(QObject* parent = nullptr);
    void Rebuild(std::shared_ptr<const CrsCatalogSnapshot> catalog, CustomCrsLibrary* library);
    int AddActual(std::shared_ptr<const CrsSnapshot> crs, const QString& label);
    int FindActual(const std::shared_ptr<const CrsSnapshot>& crs) const;
    /** @brief 按条目id/定义修订、原快照或权威代码重定位；不按名称或WKT合并独立参考。 */
    int FindChoice(const CrsChoice& choice) const;
    const CrsChoice* GetChoice(const QModelIndex& index) const;
    int rowCount(const QModelIndex& parent = {}) const override;
    int columnCount(const QModelIndex& parent = {}) const override;
    QVariant data(const QModelIndex& index, int role = Qt::DisplayRole) const override;
    QVariant headerData(int section, Qt::Orientation orientation, int role) const override;

  private:
    std::shared_ptr<const CrsCatalogSnapshot> catalog;
    std::vector<CrsChoice> choices;
};
/** @brief 名称/权威/代码/类型分词组合筛选，无网络或CRS重新解释。 */
class CrsCatalogFilterModel final : public QSortFilterProxyModel
{
  public:
    explicit CrsCatalogFilterModel(CrsCatalogModel* source, QObject* parent = nullptr);
    void SetFilters(const QString& query, const QString& authority, int kind, bool includeDeprecated);
    /** @brief 目录重建后暂时保留选中行可见；下一次筛选或模型重置清除，不修改筛选值。 */
    void SetRetainedRow(int sourceRow);

  protected:
    bool filterAcceptsRow(int row, const QModelIndex& parent) const override;

  private:
    QStringList tokens;
    QString authority;
    int kind = -1;
    bool includeDeprecated = false;
    int retainedRow = -1;
};
}
}
