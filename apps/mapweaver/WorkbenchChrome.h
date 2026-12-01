#pragma once
#include "UiIcons.h"

class QAction;
class QDialog;
class QDockWidget;
class QFormLayout;
class QMenu;
class QTreeView;
class QWidget;
class QVBoxLayout;

namespace mapweaver
{
namespace app
{
/** @brief 为停靠面板安装标题、就近操作菜单与关闭入口；控件归面板所有，未命中按钮的拖动仍由 Qt 管理。 */
void InstallPanelHeader(QDockWidget* dock, QMenu* commands, QAction* collapse = nullptr);

/** @brief 使资源树和实例列表的行高随系统字号变化；不修改模型与拖放判定。 */
void SetWorkbenchTreeMetrics(QTreeView* tree);

/** @brief 创建画布中的首次使用引导。新建按钮复用窗口动作，容器归画布所有且不接管地图布局与核心状态。 */
QWidget* CreateCanvasWelcome(QWidget* canvas, QAction* create);

/** @brief 对话框正文与固定操作区，两份布局均由创建它们的对话框所有。 */
struct WorkbenchDialogPage
{
    QVBoxLayout* body;
    QVBoxLayout* footer;
};
/** @brief 使用系统控件建立标题、可滚动正文及固定页脚；heading 按纯文本显示。 */
WorkbenchDialogPage CreateWorkbenchDialogPage(QDialog* dialog, UiIcon symbol, const QString& heading, bool fitPanes = false);
/** @brief 窄窗允许过长的表单换行，接口输入值不因显示收缩而截断。 */
void ConfigureWorkbenchForm(QFormLayout* form);
}
}
