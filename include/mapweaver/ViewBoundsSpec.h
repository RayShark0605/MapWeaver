#pragma once
#include <mapweaver/ViewSpec.h>
namespace mapweaver
{
/** @brief 已有完整视野到另一显示平面的只读范围请求；不改来源请求或地图代。 */
struct ViewBoundsSpec
{
    ViewSpec sourceView; ///< 原显示轴、原单位的像素外边界，必须来自同Runtime的真实CRS。
    std::shared_ptr<const CrsSnapshot> targetCrs;
    DisplayAxisMapping targetDisplayMapping; ///< 结果连续片和包络的轴序、符号；仍采用目标原轴单位。
};
}
