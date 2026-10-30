#pragma once
#include <QTableView>
namespace mapweaver
{
namespace app
{
/**
 * @brief CRS目录的连续整行高亮表格，仅在GUI线程使用。
 * @details 使用当前调色板，选中行不分割为逐单元格圆角；非选中行、键盘选择、
 * 排序及可访问性仍由Qt视图管理，不修改应用的全局样式。
 */
class CrsTableView final : public QTableView
{
  public:
    explicit CrsTableView(QWidget* parent = nullptr);
};
}
}
