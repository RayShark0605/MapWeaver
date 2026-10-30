#pragma once

#include <mapweaver/CrsSnapshot.h>

namespace mapweaver
{
/** @brief 同一已选操作的可保留描述；未知精度不填0，不含原生指针、地址或本机路径。 */
struct CoordinateOperationDescription
{
    std::shared_ptr<const CrsSnapshot> sourceCrs;
    std::shared_ptr<const CrsSnapshot> targetCrs;
    DisplayAxisMapping sourceDisplayMapping;
    DisplayAxisMapping targetDisplayMapping;
    std::string identity; ///< 原CRS、操作定义和数据库逻辑身份的SHA-256，不是可执行句柄。
    std::string databaseHash;
    bool hasAccuracy = false;
    double accuracyMetres = 0; ///< 仅hasAccuracy时有效，是后端报告精度，不是影像积分误差保证。
    bool isBallpark = false; ///< 是否实际采用了近似基准操作；不代表完成了真实基准偏移修正。
    bool usedFallback = false; ///< 是否采用近似或首选之外的可用替代；不是任务失败或Partial标志。
};
}
