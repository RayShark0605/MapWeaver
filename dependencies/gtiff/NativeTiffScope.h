#pragma once
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C"
{
#endif
    /** 单次同步读操作的本线程配额。句柄对象、TIFF 自带分配头和 IJG 内存池分别按实际字节计账。
     * 不收编未进入本作用域的普通 GDAL 读写，也不把这些值当整个进程的堆占用。 */
    struct MapWeaverGtiffTiffScope
    {
        uint64_t maxBytes, maxJpegBytes, maxDatasetBlockBytes, maxObservedHandleBytes;
        uint64_t tiffLive, tiffPeak, jpegLive, jpegPeak, jpegAllocations;
        uint64_t admittedDatasetBytes;
        int refused, jpegRefused, accountingError, datasetRefused, unsupportedAttributeTable;
        unsigned numHandles;
        struct { const void* key; uint64_t bytes; } handles[100];
    };
    struct MapWeaverGtiffTiffScope* MapWeaverPrivateGtiffSwapScope(struct MapWeaverGtiffTiffScope* scope);
    uint64_t MapWeaverPrivateGtiffNativeAllowance(void);
    void MapWeaverPrivateGtiffObserveHandle(uint64_t bytes);
    void MapWeaverPrivateGtiffReportRefusal(void);
    int MapWeaverPrivateGtiffCanCharge(uint64_t bytes);
    void MapWeaverPrivateGtiffCharge(uint64_t bytes);
    void MapWeaverPrivateGtiffUncharge(uint64_t bytes);
    int MapWeaverPrivateGtiffCanOpen(uint64_t bytes);
    void MapWeaverPrivateGtiffOpened(const void* handle, uint64_t bytes);
    void MapWeaverPrivateGtiffClosed(const void* handle);
    int MapWeaverPrivateGtiffAdmitDatasetBlock(uint64_t bytes);
    void MapWeaverPrivateGtiffMarkAttributeTable(void);
    void* MapWeaverPrivateGtiffJpegAllocate(size_t bytes);
    void MapWeaverPrivateGtiffJpegFree(void* memory, size_t bytes);
#ifdef __cplusplus
}
#endif
