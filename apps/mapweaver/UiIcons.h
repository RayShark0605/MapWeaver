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
    FullExtent, Cancel, Crs, Options, Raster, Folder, Up, Down, Information,
    Workbench, Search, Collapse, More, Close, PreviousView, NextView, Tiles, Server, Plus
};
/** @brief 在 GUI 线程取得随系统调色板与设备像素比绘制的图标；不依赖 QtSvg，不进入 CoreSdk。 */
QIcon GetUiIcon(UiIcon icon);
}
}
