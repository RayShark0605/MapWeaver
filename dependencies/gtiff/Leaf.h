#pragma once

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C"
{
#endif
    /** 独立候选证据，不是公开 SDK 接口。像元交错保存，16 位按本机字节序，不拉伸数值。 */
    struct MapWeaverGtiffEvidence
    {
        int width, height, bands, sampleBytes, blockWidth, blockHeight;
        int paletteEntries, colorRoles[4], associated, hasTransform, epsg, point, numWarnings;
        uint64_t completedBlocks;
        size_t wktBytes;
        int hasNoData[4];
        double noData[4];
        int hasGeoDeclaration, hasUnknownGeoRegistration, dataAxisToCrsAxis[2], primaryIsPreview;
        int orientation, hasOtherColorDeclaration, bigEndian;
        size_t iccOffset, iccBytes, palette16Offset, palette16Bytes;
        uint64_t maxObservedTiffHandleBytes;
        int tiffBudgetRefused;
        int photometric, compression, planarConfiguration, bitsPerSample[4], sampleFormat[4], extraSamples[4], numExtraSamples;
        int maskFlags[4], hasIndependentMask, hasMaskDirectory;
        double transform[6];
        uint8_t palette[256][4];
        uint64_t aggregateTiffPeakBytes, jpegPeakBytes, jpegAllocations, tiffLiveAtClose, jpegLiveAtClose, scratchBytes;
        int jpegBudgetRefused, nativeAccountingError, datasetBlockBudgetRefused;
        uint64_t admittedDatasetBlockBytes;
        uint64_t directoryValueBytes, xmlMetadataBytes, largestPrimaryStrile;
        uint32_t observedDirectories, declaredBlockWidth, declaredBlockHeight;
        int mayNeedJpeg;
    };
    /** 候选叶子入参。expected* 为服务声称的实际返回尺寸；0 仅供探针读取未知尺寸。
     * 色带、输出/工作块、元数据和累计块数分别约束；已预留输出失败后应整块丢弃，不作为正常帧发布。
     * 这些上限不代表已经控制 GDAL/PROJ/libtiff/libjpeg 在打开目录或解析单块时的全部内部暂存。 */
    struct MapWeaverGtiffRequest
    {
        int expectedWidth, expectedHeight;
        uint32_t maxImageSide;
        size_t maxInputBytes, maxFullSampleBytes, maxBlockSampleBytes, maxWktBytes;
        uint64_t maxBlocks;
        void* context;
        int (*ShouldStop)(void* context, uint64_t completedBlocks);
        size_t maxDirectoryValueBytes;
        unsigned maxDirectories;
        uint64_t maxTiffHeapBytes;
        void* approvedProjContext; /**< 本次实际 Runtime 只读内存数据库/VFS 对应的 PJ_CONTEXT，在本线程借用，不转移所有权。 */
        size_t maxIccBytes;
        uint8_t* independentMask; /**< 可选宿主预留的独立逐像元 mask；仅实际存在共同的显式 mask 时写入。 */
        size_t maskCapacity;
        uint64_t maxJpegHeapBytes;                            /**< 本次 TIFF 内置 IJG 6b 的合计池字节上限；0 明确禁止 IJG 实际申请。 */
        void* (*AcquireScratch)(void* context, size_t bytes); /**< 宿主按账本申请平面物理块；不允许返回少于请求的有效内存。 */
        void (*ReleaseScratch)(void* context, void* buffer);  /**< 无论成功、错误或取消，成功借入的缓冲恰释放一次。 */
    };
    enum MapWeaverGtiffResult
    {
        MapWeaverGtiffOk,
        MapWeaverGtiffInvalidImage,
        MapWeaverGtiffUnsupported,
        MapWeaverGtiffExceeded,
        MapWeaverGtiffStopped,
        MapWeaverGtiffMissingProjectionResource
    };
    /** 仅读有限目录的结果；所有字节数是额外活动内存，不包含借用的 HTTP 正文。 */
    struct MapWeaverGtiffPlan
    {
        uint64_t rawSampleBytes, maskBytes, hostPlaneUpperBound, datasetBlockAllowance;
        uint64_t directoryValueBytes, xmlMetadataBytes, largestPrimaryStrile, metadataAllowance;
        uint32_t directories;
        int mayNeedJpeg;
    };
    /** 解析与正式读取共用的目录，不启动 GDAL，不分配堆内存。调用方可按本图申请原带/掩码及原生预算。
     * metadataAllowance 是针对已准入图像项目的保守预留，不是整个运行时或投影引擎的进程堆上限。 */
    enum MapWeaverGtiffResult MapWeaverGtiffPlanRead(const struct MapWeaverGtiffRequest* request, const uint8_t* bytes, size_t size, struct MapWeaverGtiffPlan* plan);
    /** 运行时事先准备 GDAL/PROJ；本函数只借用原图字节、已分配目标及 WKT 缓冲，在独立内存名下同步读取。
     * 成功时返回原始 Byte/UInt16 色带、TIFF 调色板/alpha 关联标记、像元边缘仿射和内部 WKT2；
     * 不做 CRS 等价判决、不把 NoData 当透明、不把整数原带拉伸或量化为显示色。 */
    enum MapWeaverGtiffResult MapWeaverGtiffCandidateRead(const struct MapWeaverGtiffRequest* request, const uint8_t* bytes, size_t size, struct MapWeaverGtiffEvidence* evidence, uint8_t* output,
                                                          size_t capacity, char* wkt, size_t wktCapacity);
    void MapWeaverGtiffRegisterPrivateDriver(void); /**< 由产品初始化层按进程 call_once，只注册 GTiff，不改其他驱动。 */
#ifdef __cplusplus
}
#endif
