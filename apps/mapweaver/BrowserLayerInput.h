#pragma once

#include "ConnectionStore.h"
#include <mapweaver/WmsLayerSelection.h>
#include <mapweaver/WmtsSourceSnapshot.h>
#include <mapweaver/ArcGisSourceSnapshot.h>
#include <variant>

namespace mapweaver
{
namespace app
{
/** @brief 浏览器的一次可加载选择；XYZ 复制连接配置，无能力文档或伪造的 WMS 层。 */
using BrowserLayerInput = std::variant<WmsLayerSelection, ConnectionRecord, WmtsLayerSelection, ArcGisLayerSelection>;
}
}
