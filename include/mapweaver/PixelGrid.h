#pragma once

#include <array>
#include <cstdint>

namespace mapweaver
{
/**
 * @brief 以物理像素外边界定义的完整二维仿射网格，不隐含任何CRS或轴单位。
 * @details transform按{originX,columnX,rowX,originY,columnY,rowY}排列。
 * 外边界(i,j)映射为(originX+i*columnX+j*rowX,originY+i*columnY+j*rowY)。
 * 像素中心使用(i+0.5,j+0.5)，不重复作半像素校正；旋转与斜切不丢弃。
 * 行列须为正，系数/边界须有限且矩阵非奇异；具体操作另验证尺寸与资源限额。
 */
struct PixelGrid
{
    std::uint32_t numColumns = 0;
    std::uint32_t numRows = 0;
    std::array<double, 6> transform{{0.0, 1.0, 0.0, 0.0, 0.0, -1.0}};
};
} // namespace mapweaver
