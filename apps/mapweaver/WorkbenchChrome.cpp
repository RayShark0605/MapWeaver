#include "WorkbenchChrome.h"
#include "UiIcons.h"
#include <QAction>
#include <QDockWidget>
#include <QDialog>
#include <QFormLayout>
#include <QFrame>
#include <QScrollArea>
#include <QEvent>
#include <QHBoxLayout>
#include <QLabel>
#include <QMenu>
#include <QPainter>
#include <QPushButton>
#include <QStyledItemDelegate>
#include <QToolButton>
#include <QTreeView>
#include <QVBoxLayout>
#include <algorithm>

namespace mapweaver
{
namespace app
{
namespace
{
/** 带分割器的页面先让表格、文本区自行收缩；只有连最小布局也容不下时才滚动外层。 */
class PaneScrollArea final : public QScrollArea
{
public:
    using QScrollArea::QScrollArea;

protected:
    void resizeEvent(QResizeEvent* event) override
    {
        QScrollArea::resizeEvent(event);
        FitBody();
    }
    bool eventFilter(QObject* watched, QEvent* event) override
    {
        const bool handled = QScrollArea::eventFilter(watched, event);
        if (watched == widget() && event->type() == QEvent::LayoutRequest)
        {
            FitBody();
        }
        return handled;
    }

private:
    void FitBody()
    {
        if (!widget())
        {
            return;
        }
        const auto size = viewport()->size().expandedTo(widget()->minimumSizeHint()).expandedTo(widget()->minimumSize());
        if (size != widget()->size())
        {
            widget()->resize(size);
        }
    }
};

class WorkbenchRowDelegate final : public QStyledItemDelegate
{
public:
    using QStyledItemDelegate::QStyledItemDelegate;

    QSize sizeHint(const QStyleOptionViewItem& option, const QModelIndex& index) const override
    {
        auto size = QStyledItemDelegate::sizeHint(option, index);
        size.setHeight(std::max(size.height(), option.fontMetrics.height() + 9));
        return size;
    }
};

class WelcomeMark final : public QWidget
{
public:
    explicit WelcomeMark(QWidget* parent) : QWidget(parent)
    {
        setFixedSize(78, 60);
        setAttribute(Qt::WA_TransparentForMouseEvents);
    }

protected:
    void paintEvent(QPaintEvent*) override
    {
        QPainter painter(this);
        GetUiIcon(UiIcon::Workbench).paint(&painter, rect());
    }
};

QToolButton* HeaderButton(QWidget* parent, const QString& name, const UiIcon icon)
{
    const auto button = new QToolButton(parent);
    button->setAutoRaise(true);
    button->setFocusPolicy(Qt::StrongFocus);
    button->setIcon(GetUiIcon(icon));
    button->setIconSize(QSize(16, 16));
    button->setToolTip(name);
    button->setAccessibleName(name);
    return button;
}
}

void InstallPanelHeader(QDockWidget* dock, QMenu* commands, QAction* collapse)
{
    const auto bar = new QWidget(dock);
    bar->setObjectName(QStringLiteral("workbenchPanelHeader"));
    bar->setAutoFillBackground(true);
    bar->setBackgroundRole(QPalette::Window);
    const auto layout = new QHBoxLayout(bar);
    layout->setContentsMargins(11, 3, 5, 3);
    layout->setSpacing(2);
    const auto label = new QLabel(dock->windowTitle(), bar);
    auto font = label->font();
    font.setWeight(QFont::DemiBold);
    label->setFont(font);
    label->setAttribute(Qt::WA_TransparentForMouseEvents);
    layout->addWidget(label, 1);
    if (collapse)
    {
        const auto button = HeaderButton(bar, collapse->text(), UiIcon::Collapse);
        button->setDefaultAction(collapse);
        layout->addWidget(button);
    }
    if (commands)
    {
        const auto menu = HeaderButton(bar, dock->windowTitle() + QStringLiteral("操作"), UiIcon::More);
        menu->setObjectName(dock->objectName() + QStringLiteral("MenuButton"));
        menu->setMenu(commands);
        menu->setPopupMode(QToolButton::InstantPopup);
        layout->addWidget(menu);
    }
    const auto close = HeaderButton(bar, QStringLiteral("关闭") + dock->windowTitle() + QStringLiteral("面板"), UiIcon::Close);
    QObject::connect(close, &QToolButton::clicked, dock, &QWidget::hide);
    layout->addWidget(close);
    dock->setTitleBarWidget(bar);
}

void SetWorkbenchTreeMetrics(QTreeView* tree)
{
    tree->setItemDelegate(new WorkbenchRowDelegate(tree));
    tree->setUniformRowHeights(true);
    tree->setIconSize(QSize(17, 17));
}

QWidget* CreateCanvasWelcome(QWidget* canvas, QAction* create)
{
    const auto guide = new QWidget(canvas);
    guide->setMouseTracking(true);
    guide->setObjectName(QStringLiteral("canvasWelcome"));
    const auto layout = new QVBoxLayout(guide);
    layout->setContentsMargins(4, 4, 4, 4);
    layout->setSpacing(8);
    layout->addWidget(new WelcomeMark(guide), 0, Qt::AlignHCenter);
    const auto heading = new QLabel(QStringLiteral("添加第一张地图"), guide);
    auto font = heading->font();
    if (font.pointSizeF() > 0)
    {
        font.setPointSizeF(font.pointSizeF() * 1.55);
    }
    else if (font.pixelSize() > 0)
    {
        font.setPixelSize(qRound(font.pixelSize() * 1.55));
    }
    font.setWeight(QFont::DemiBold);
    heading->setFont(font);
    heading->setAttribute(Qt::WA_TransparentForMouseEvents);
    heading->setAlignment(Qt::AlignCenter);
    layout->addWidget(heading);
    const auto hint = new QLabel(QStringLiteral("新建服务连接，或从左侧浏览器双击图层。"), guide);
    hint->setAlignment(Qt::AlignCenter);
    hint->setAttribute(Qt::WA_TransparentForMouseEvents);
    hint->setWordWrap(true);
    layout->addWidget(hint);
    layout->addSpacing(5);
    const auto button = new QPushButton(QStringLiteral("新建连接…"), guide);
    button->setObjectName(QStringLiteral("emptyCreateConnection"));
    button->setAccessibleName(button->text());
    button->setFocusPolicy(Qt::StrongFocus);
    button->setCursor(Qt::PointingHandCursor);
    button->setStyleSheet(QStringLiteral("QPushButton { padding: 6px 16px; border: 2px solid palette(highlight); border-radius: 4px; background-color: palette(highlight); color: palette(highlighted-text); } QPushButton:focus { border-color: palette(highlighted-text); } QPushButton:pressed { border-color: palette(text); }"));
    QObject::connect(button, &QPushButton::clicked, create, &QAction::trigger);
    layout->addWidget(button, 0, Qt::AlignHCenter);
    const auto center = new QVBoxLayout(canvas);
    center->setContentsMargins(6, 6, 6, 6);
    // 正文按画布的可用宽度换行；居中一个按 sizeHint 收缩的容器会在宽屏也折成两行。
    center->addWidget(guide, 0, Qt::AlignVCenter);
    return guide;
}

WorkbenchDialogPage CreateWorkbenchDialogPage(QDialog* dialog, const UiIcon symbol, const QString& heading, const bool fitPanes)
{
    dialog->setWindowIcon(GetUiIcon(symbol));
    const auto outer = new QVBoxLayout(dialog);
    outer->setContentsMargins(0, 0, 0, 0);
    outer->setSpacing(0);
    const auto titleRow = new QHBoxLayout;
    titleRow->setContentsMargins(16, 11, 16, 9);
    titleRow->setSpacing(9);
    const auto mark = new QLabel(dialog);
    mark->setPixmap(GetUiIcon(symbol).pixmap(QSize(22, 22), dialog->devicePixelRatioF()));
    titleRow->addWidget(mark);
    const auto title = new QLabel(heading, dialog);
    title->setObjectName(QStringLiteral("dialogHeading"));
    title->setTextFormat(Qt::PlainText);
    title->setWordWrap(true);
    auto titleFont = dialog->font();
    titleFont.setWeight(QFont::DemiBold);
    title->setFont(titleFont);
    titleRow->addWidget(title, 1);
    outer->addLayout(titleRow);
    QScrollArea* const scroll = fitPanes ? new PaneScrollArea(dialog) : new QScrollArea(dialog);
    scroll->setObjectName(QStringLiteral("dialogScrollableBody"));
    scroll->setWidgetResizable(!fitPanes);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setFocusPolicy(Qt::NoFocus);
    const auto content = new QWidget(scroll);
    content->setBackgroundRole(QPalette::Base);
    const auto body = new QVBoxLayout(content);
    body->setContentsMargins(16, 12, 16, 12);
    body->setSpacing(9);
    scroll->setWidget(content);
    outer->addWidget(scroll, 1);
    const auto rule = new QFrame(dialog);
    rule->setFrameShape(QFrame::HLine);
    rule->setFrameShadow(QFrame::Plain);
    rule->setForegroundRole(QPalette::Midlight);
    outer->addWidget(rule);
    const auto footerPanel = new QWidget(dialog);
    footerPanel->setObjectName(QStringLiteral("dialogActionFooter"));
    const auto footer = new QVBoxLayout(footerPanel);
    footer->setContentsMargins(14, 8, 14, 9);
    outer->addWidget(footerPanel);
    return {body, footer};
}

void ConfigureWorkbenchForm(QFormLayout* form)
{
    form->setLabelAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    form->setRowWrapPolicy(QFormLayout::WrapLongRows);
    form->setVerticalSpacing(8);
    form->setHorizontalSpacing(12);
}
}
}
