#pragma once
#include <QSortFilterProxyModel>
namespace mapweaver
{
namespace app
{
class ServiceBrowserModel;
/** @brief 仅筛选已经持有的能力元数据；不为搜索联网或展开参数组合。 */
class ServiceBrowserFilterModel final : public QSortFilterProxyModel
{
  public:
    ServiceBrowserFilterModel(ServiceBrowserModel* model, QObject* parent = nullptr);
    void SetFilterText(const QString& text);

  protected:
    bool filterAcceptsRow(int sourceRow, const QModelIndex& sourceParent) const override;

  private:
    void ScheduleRefresh();
    bool refreshPending = false;
    QString text;
};
}
}
