#pragma once

#include <QIcon>

namespace mapweaver
{
namespace app
{
/** @brief 应用自绘的常用地图工具图标，不依赖外部主题、QtSvg或第三方图标资源。 */
enum class UiIcon
{
    Connection, Edit, Remove, Save, Refresh, AddLayer, Pan, ZoomIn, ZoomOut,
    FullExtent, Cancel, Crs, Options, Raster, Folder, Up, Down, Information
};
/** @brief 在GUI线程取得多尺寸透明图标；仅用于界面，不进入CoreSdk。 */
QIcon GetUiIcon(UiIcon icon);
}
}
