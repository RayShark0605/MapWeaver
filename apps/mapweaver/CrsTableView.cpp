#include "CrsTableView.h"
#include <QPainter>
#include <QStyledItemDelegate>
namespace mapweaver
{
namespace app
{
namespace
{
class CrsRowBackground final : public QStyledItemDelegate
{
  public:
    explicit CrsRowBackground(QObject* parent)
        : QStyledItemDelegate(parent)
    {
    }
    void paint(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const override
    {
        if (option.state & QStyle::State_Selected)
        {
            // QTableView先逐格绘制原生行背景。分数DPI下，下一格的抗锯齿背景可
            // 覆盖前一格的边缘；整行选中时用一像素逻辑重叠盖住这一细缝。
            const auto group = !(option.state & QStyle::State_Enabled) ? QPalette::Disabled : option.state & QStyle::State_Active ? QPalette::Active
                                                                                                                                  : QPalette::Inactive;
            painter->save();
            painter->setRenderHint(QPainter::Antialiasing, false);
            painter->fillRect(option.rect.adjusted(-1, 0, 1, 0), option.palette.brush(group, QPalette::Highlight));
            painter->restore();
        }
        QStyledItemDelegate::paint(painter, option, index);
    }
};
}
CrsTableView::CrsTableView(QWidget* parent)
    : QTableView(parent)
{
    setShowGrid(false);
    setItemDelegate(new CrsRowBackground(this));
    // 交给Qt样式表引擎完整绘制选中背景，避免原生样式逐单元格圆角及分数DPI边缘。
    // 规则只作用于本表格，颜色继续来自当前调色板，不替换全局主题或文本委托。
    setStyleSheet(QStringLiteral("QTableView { outline: none; } QTableView::item:selected { background: palette(highlight); color: palette(highlighted-text); border: 0px; border-radius: 0px; margin: 0px; }"));
}
}
}
