#pragma once
#include <QAbstractItemView>
#include <QAbstractProxyModel>
namespace mapweaver_test
{
/** @brief 用正式代理的公开映射驱动视图；测试仍以核心真实身份/输出作断言。 */
inline QModelIndex MapIndexToView(const QAbstractItemView& view, const QModelIndex& index)
{
    if (!index.isValid() || index.model() == view.model())
    {
        return index;
    }
    const auto proxy = qobject_cast<QAbstractProxyModel*>(view.model());
    return proxy && proxy->sourceModel() == index.model() ? proxy->mapFromSource(index) : QModelIndex();
}
}
