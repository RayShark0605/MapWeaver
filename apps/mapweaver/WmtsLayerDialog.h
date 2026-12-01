#pragma once

#include <mapweaver/WmtsSourceSnapshot.h>

class QWidget;
namespace mapweaver
{
namespace app
{
/** @brief 从能力快照选择样式、格式、矩阵集、维度和按用途区分的模板。
 * @details 普通加入优先已声明的 KVP；没有 KVP 且须在多个有效地图模板中择一时才为此询问。
 * 未决的可选点查地址不阻拦地图。显式对话框可改变图像或各点查格式的来源，取消完全保留输入；此处绝不试取地址。 */
bool ChooseWmtsLayer(WmtsLayerSelection& selection, QWidget* parent, bool forceDialog);
}
}
