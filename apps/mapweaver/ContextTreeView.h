#pragma once
#include <QTreeView>
#include <functional>
namespace mapweaver
{
namespace app
{
/** @brief 鼠标上下文以命中项为准；键盘以当前项为准；空白不借用旧选择。 */
class ContextTreeView final : public QTreeView
{
  public:
    using QTreeView::QTreeView;
    void SetContextMenuHandler(std::function<void(const QModelIndex&, const QPoint&)> handler);

  protected:
    void contextMenuEvent(QContextMenuEvent* event) override;

  private:
    std::function<void(const QModelIndex&, const QPoint&)> handler;
};
}
}
