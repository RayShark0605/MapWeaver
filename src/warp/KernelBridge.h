#pragma once

#include <cstddef>
#include <cstdint>

namespace mapweaver
{
namespace detail
{
enum class KernelStatus : std::uint32_t
{
    Ok,
    InvalidArgument,
    UnsupportedSampling,
    ResourceExhausted,
    Canceled,
    DeadlineExceeded,
    TransformFailure,
    NativeFailure,
    PrecisionNotMet
};

enum class KernelSampling : std::uint32_t
{
    Nearest,
    Bilinear,
    TargetArea
};
enum class KernelTransformDirection : std::uint32_t
{
    SourceToTarget,
    TargetToSource
};
enum class KernelStopReason : std::uint32_t
{
    None,
    Canceled,
    DeadlineExceeded
};

/**
 * @brief 借用的逐像元面积计划/精确累加接缝；全部函数同步、不抛出。
 * @details begin只构造权重，source返回索引；真实核读mask/四通道后逐项add，finish才舍入。
 * retire在每个已尝试像元结束时无条件真实释放工作块；状态/权重/limb不得越过调用寿命。
 * 不允许begin预计算最终RGBA，不允许add自行回读源图像或另选坐标操作。
 */
struct KernelAreaProvider
{
    void* userData = nullptr;
    KernelStatus (*begin)(void*, std::uint32_t, std::uint32_t, std::uint64_t*) = nullptr;
    KernelStatus (*source)(void*, std::uint64_t, std::uint32_t*, std::uint32_t*) = nullptr;
    KernelStatus (*add)(void*, std::uint64_t, const float*) = nullptr;
    KernelStatus (*finish)(void*, float*, int*) = nullptr;
    void (*retire)(void*) = nullptr;
    std::uint32_t sourceWidth = 0;
    std::uint32_t sourceHeight = 0;
};

/**
 * @brief 同步私有核输入；RGBA为已线性化的预乘Float32，不借alpha表示独立有效性。
 * @details 行stride/容量单位为字节，宽高单位为像元；坐标回调在像元边界坐标中工作。
 * 输入/输出必须分别连续且不重叠；源有效性为可选的逐行紧排字节，非零有效。
 * 调用期间由调用者持续保留全部缓冲/回调状态；TargetArea必须提供已绑定网格/操作的面积接缝。
 */
struct KernelRequest
{
    KernelSampling sampling = KernelSampling::Nearest;
    std::uint32_t sourceWidth = 0;
    std::uint32_t sourceHeight = 0;
    const float* sourceRgba = nullptr;
    std::size_t sourceStrideBytes = 0;
    std::size_t sourceCapacityBytes = 0;
    const std::uint8_t* sourceValidity = nullptr;
    std::size_t validityCapacityBytes = 0;
    std::uint32_t targetWidth = 0;
    std::uint32_t targetHeight = 0;
    float* targetRgba = nullptr;
    std::size_t targetStrideBytes = 0;
    std::size_t targetCapacityBytes = 0;
    const KernelAreaProvider* areaProvider = nullptr;
};

/**
 * @brief 操作独占的分配、同一已选操作正/逆及停止回调；不设置任何进程全局后端状态。
 * @details allocate先计量再返回指定对齐的真实块，free退休原块/原账本。回调不可抛出异常。
 * transform整体失败返回0，逐点可计算性写succeeded；不能自行重新选取另一逆操作。
 */
struct KernelCallbacks
{
    void* userData = nullptr;
    void* (*allocate)(void*, std::size_t, std::size_t) = nullptr;
    void (*free)(void*, void*) = nullptr;
    int (*transform)(void*, KernelTransformDirection, int, double*, double*, double*, int*) = nullptr;
    KernelStopReason (*checkStop)(void*) = nullptr;
};

/** @brief 仅实际路径/分配次数；不声称完整覆盖、数学正确性或正式地图发布。 */
struct KernelObservation
{
    std::uint64_t numAllocations = 0;
    std::uint64_t numFrees = 0;
    std::uint64_t numDeniedAllocations = 0;
    std::uint64_t numNativeAllocations = 0;
    std::uint64_t numNativeFrees = 0;
    std::uint64_t numTransformCalls = 0;
    std::uint64_t numTransformedPoints = 0;
    std::uint64_t numForwardCalls = 0;
    std::uint64_t numInverseCalls = 0;
    std::uint64_t numNearestPaths = 0;
    std::uint64_t numBilinearPaths = 0;
    std::uint64_t numStopChecks = 0;
    std::uint64_t numAreaPaths = 0;
    std::uint64_t numAreaPixels = 0;
    std::uint64_t numCoveredAreaPixels = 0;
};

/**
 * @brief 真实GDAL低级核的私有同步接缝，非公开SDK；所有异常在边界封闭。
 * @return 成功才在最后门控后复制目标；其他结果不修改调用者输出，包括行填充。
 * @details 停止先撤资格，返回前真实清理；同步返回后没有后台线程或借用缓冲。
 */
KernelStatus MapWeaverRunKernel(const KernelRequest* request, const KernelCallbacks* callbacks, KernelObservation* observation) noexcept;
} // namespace detail
} // namespace mapweaver
