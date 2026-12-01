#pragma once

#include <mapweaver/ArcGisSourceSnapshot.h>

class QWidget;
namespace mapweaver
{
namespace app
{
/** @brief 在服务确实可用的渲染路径间选择。显示对话框不联网，取消不创建来源。 */
bool ChooseArcGisLayer(ArcGisLayerSelection& selection, QWidget* parent);
}
}
