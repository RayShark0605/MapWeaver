#ifndef MAPWEAVER_WARP_VALIDATION_H
#define MAPWEAVER_WARP_VALIDATION_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C"
{
#endif

/** @brief 仅用于非产品验证的C/POD边界，不是MapWeaver公开API或稳定ABI。 */
typedef struct WarpValidationOperation WarpValidationOperation;
typedef enum WarpValidationStatus
{
    WarpOk = 0, WarpInvalidInput = 1, WarpResourceExhausted = 2,
    WarpCanceled = 3, WarpDeadlineExceeded = 4, WarpBackendFailure = 5
} WarpValidationStatus;
typedef enum WarpStopReason
{
    WarpStopCanceled = 1, WarpStopDeadline = 2
} WarpStopReason;
typedef enum WarpGeometry
{
    WarpIdentity = 0, WarpAffine = 1, WarpQuadraticColumns = 2, WarpProj = 3
} WarpGeometry;
typedef enum WarpSampling
{
    WarpNearest = 0, WarpBilinear = 1, WarpAverage = 2
} WarpSampling;
typedef enum WarpCheckpoint
{
    WarpTransformEntered = 1, WarpProgressEntered = 2, WarpCleanupEntered = 3, WarpKernelEntered = 4
} WarpCheckpoint;

/** @brief 回调只供确定性测试屏障；须不抛异常，禁止在回调中销毁operation。 */
typedef void (*WarpCheckpointCallback)(void* userData, WarpCheckpoint checkpoint);
typedef struct WarpValidationOptions
{
    const char* resourceDirectoryUtf8; /**< 显式绝对UTF-8位置；创建时校验固定数据库。 */
    uint64_t numBudgetBytes; /**< 原账本上限；不代表未覆盖的第三方分配已封顶。 */
    uint32_t isAdapted; /**< 0为未适配，1为唯一派生；与链接库身份必须一致。 */
    WarpCheckpointCallback checkpoint;
    void* checkpointData;
    uint64_t failAtNativeAllocation; /**< 独立故障子进程专用；0不注入。 */
} WarpValidationOptions;

/** @brief 线性sRGB预乘Float32 RGBA；validity是独立0/1平面，不是alpha。 */
typedef struct WarpImageView
{
    const float* rgba;
    const uint8_t* validity;
    uint32_t width;
    uint32_t height;
    size_t strideBytes;
    size_t capacityBytes;
    size_t validityCapacity;
} WarpImageView;
/** @brief 调用者拥有全部缓冲；Run返回后不再访问。失败时缓冲不可作成功图像。 */
typedef struct WarpOutputView
{
    float* rgba;
    float* coverage;
    uint32_t width;
    uint32_t height;
    size_t strideBytes;
    size_t capacityBytes;
    size_t coverageCapacity; /**< 元素个数；无padding的独立覆盖平面。 */
} WarpOutputView;
typedef struct WarpCaseSpec
{
    WarpGeometry geometry;
    WarpSampling sampling;
    double affine[6]; /**< 目标角坐标到源角坐标：x=a0+a1*u+a2*v，y=a3+a4*u+a5*v。 */
    double sourceToWorld[6]; /**< Proj源网格仿射，单位米，EPSG:3857。 */
    double targetToWorld[6]; /**< Proj目标显示网格仿射，x经度/y纬度，单位度。 */
    uint32_t useGdalValidityMask; /**< 仅行为刻画；严格模式无效值作为零贡献，不用mask重归一。 */
    double numWarpMemoryBytes; /**< 低级options字段，不是总账本上限。0使用GDAL缺省。 */
    uint32_t useConvenienceFunction; /**< 仅比较GDALReprojectImage参数行为，不用于受控几何。 */
    double convenienceMemoryArgument;
    uint32_t probeMissingResource; /**< 固定缺失格网注入；只证明拒绝回落，不是实际格网验收。 */
} WarpCaseSpec;
typedef struct WarpObservation
{
    uint64_t numTransformerCalls;
    uint64_t numTransformedPoints;
    uint64_t numDeniedExternalAccesses;
    uint64_t peakBytes;
    uint64_t retainedBytes;
    uint64_t afterCleanupBytes;
    uint64_t numNativeAllocations;
    uint64_t numNativeFrees;
    uint64_t numProgressCalls;
    uint64_t numKernelChunks; /**< 固定版本内部pre-chunk观测，不是产品稳定扩展点。 */
    uint32_t isQuiescent;
    uint32_t hasCompleteAllocationCoverage;
    uint32_t hasCompleteStopCoverage;
    double probeNativeFirst; /**< 真实PROJ输入：EPSG:4326原生纬度。 */
    double probeNativeSecond; /**< 真实PROJ输入：EPSG:4326原生经度。 */
    double probeProjectedX;
    double probeProjectedY;
    double effectiveWarpMemoryBytes;
} WarpObservation;

/** @brief 失败输出空句柄；同步创建，不联网，不修改默认PROJ上下文。 */
WarpValidationStatus WarpValidationCreate(const WarpValidationOptions* options, WarpValidationOperation** operation);
/** @brief 每句柄同时最多一个Run；不得在工作返回/线程join前Destroy。C边界封闭异常。 */
WarpValidationStatus WarpValidationRun(WarpValidationOperation* operation, const WarpCaseSpec* spec, const WarpImageView* source, WarpOutputView* output, WarpObservation* observation);
/** @brief 可与Run并发；第一个确定停止原因不被后来的请求覆盖。 */
void WarpValidationRequestStop(WarpValidationOperation* operation, WarpStopReason reason);
/** @brief 仅工作返回且join后调用；nullptr无操作，不卸载宿主全局状态。 */
void WarpValidationDestroy(WarpValidationOperation* operation);

#ifdef __cplusplus
}
#endif
#endif
