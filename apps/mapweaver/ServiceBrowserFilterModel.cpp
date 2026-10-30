#include "ServiceBrowserFilterModel.h"
#include "ServiceBrowserModel.h"
#include <QTimer>
namespace mapweaver
{
namespace app
{
ServiceBrowserFilterModel::ServiceBrowserFilterModel(ServiceBrowserModel* model, QObject* parent)
    : QSortFilterProxyModel(parent)
{
    setSourceModel(model);
    connect(model, &QAbstractItemModel::dataChanged, this, [this]
            {
                ScheduleRefresh();
            });
}
void ServiceBrowserFilterModel::ScheduleRefresh()
{
    if (refreshPending)
    {
        return;
    }
    refreshPending = true;
    QTimer::singleShot(0, this, [this]
                       {
                           refreshPending = false;
                           invalidate();
                       }); // 不在fetchMore/插入通知的栈内废弃视图正在使用的代理映射。
}
void ServiceBrowserFilterModel::SetFilterText(const QString& input)
{
    text = input.trimmed();
    invalidate();
}
bool ServiceBrowserFilterModel::filterAcceptsRow(const int sourceRow, const QModelIndex& sourceParent) const
{
    const auto model = qobject_cast<ServiceBrowserModel*>(sourceModel());
    return model && model->MatchesFilter(model->index(sourceRow, 0, sourceParent), text);
}
}
}
