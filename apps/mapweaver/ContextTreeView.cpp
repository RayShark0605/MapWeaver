#include "ContextTreeView.h"
#include <QContextMenuEvent>
namespace mapweaver
{
namespace app
{
void ContextTreeView::SetContextMenuHandler(std::function<void(const QModelIndex&, const QPoint&)> input)
{
    handler = std::move(input);
}
void ContextTreeView::contextMenuEvent(QContextMenuEvent* event)
{
    const auto index = event->reason() == QContextMenuEvent::Keyboard ? currentIndex() : indexAt(event->pos());
    if (handler && index.isValid())
    {
        setCurrentIndex(index);
        handler(index, event->reason() == QContextMenuEvent::Keyboard ? viewport()->mapToGlobal(visualRect(index).center()) : event->globalPos());
    }
    event->accept();
}
}
}
