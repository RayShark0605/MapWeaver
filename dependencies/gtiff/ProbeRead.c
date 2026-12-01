#include "ProbeRead.h"
#include <stdlib.h>
#include <cpl_conv.h>
#include <cpl_vsi.h>
#include <gdal.h>
#include <gdal_frmts.h>
#include <ogr_srs_api.h>

enum MapWeaverGtiffResult MapWeaverGtiffReadWithBaits(const struct MapWeaverGtiffRequest* request, const uint8_t* bytes, size_t size, struct MapWeaverGtiffEvidence* evidence, uint8_t* output,
                                                      size_t capacity, char* wkt, size_t wktCapacity);

/* 程序只测试一个候选；这三个私有 VSI 名字不接受调用方的 URI 或路径。 */
static const char auxiliaryPath[] = "/vsimem/mw-gtiff-proof/fixture.tif.aux.xml";
static const char worldPath[] = "/vsimem/mw-gtiff-proof/fixture.tfw";

void* MapWeaverGtiffProbeScratch(void* context, size_t bytes)
{
    (void)context;
    return malloc(bytes);
}
void MapWeaverGtiffProbeRelease(void* context, void* memory)
{
    (void)context;
    free(memory);
}
uint64_t MapWeaverGtiffProbeCacheUsed(void)
{
    return (uint64_t)GDALGetCacheUsed64();
}
int MapWeaverGtiffProbeStart(void)
{
    /* 独立进程的试验初始化。OSR 的搜索路径和网络设置不能照搬到可嵌入、多 Runtime 的 SDK 叶子里。 */
    const char* const search[] = {"/vsimem/mw-gtiff-no-ambient-proj", NULL};
    OSRSetPROJSearchPaths(search);
    OSRSetPROJEnableNetwork(0);
    CPLSetThreadLocalConfigOption("GDAL_DISABLE_READDIR_ON_OPEN", "EMPTY_DIR");
    CPLSetThreadLocalConfigOption("GDAL_PAM_ENABLED", "NO");
    CPLSetThreadLocalConfigOption("GDAL_NUM_THREADS", "1");
    CPLSetThreadLocalConfigOption("GTIFF_POINT_GEO_IGNORE", "FALSE");
    GDALRegister_MEM();
    GDALRegister_GTiff();
    const char auxiliary[] = "<PAMDataset><SRS>EPSG:3857</SRS><GeoTransform>9999,3,0,7777,0,-3</GeoTransform></PAMDataset>";
    const char world[] = "9\n0\n0\n-9\n500000\n2000000\n";
    /* 借用缓冲须活到 unlink；这两个诱饵直接写入 VSI 所有的副本。 */
    VSILFILE* file = VSIFOpenL(auxiliaryPath, "wb");
    if (!file || VSIFWriteL(auxiliary, 1, sizeof(auxiliary) - 1, file) != sizeof(auxiliary) - 1 || VSIFCloseL(file) != 0)
    {
        return 0;
    }
    file = VSIFOpenL(worldPath, "wb");
    if (!file || VSIFWriteL(world, 1, sizeof(world) - 1, file) != sizeof(world) - 1 || VSIFCloseL(file) != 0)
    {
        return 0;
    }
    return GDALGetDriverCount() == 2 && GDALGetDriverByName("GTiff") != NULL && GDALGetDriverByName("MEM") != NULL;
}

int MapWeaverGtiffProbeRead(void* approvedProjContext, const uint8_t* bytes, size_t size, struct MapWeaverGtiffEvidence* result, uint8_t* output, size_t capacity)
{
    const struct MapWeaverGtiffRequest limits = {0,
                                                 0,
                                                 1024,
                                                 4u << 20,
                                                 4u << 20,
                                                 1u << 20,
                                                 8191,
                                                 4096,
                                                 NULL,
                                                 NULL,
                                                 1u << 20,
                                                 32,
                                                 8u << 20,
                                                 approvedProjContext,
                                                 32u << 10,
                                                 NULL,
                                                 0,
                                                 8u << 20,
                                                 MapWeaverGtiffProbeScratch,
                                                 MapWeaverGtiffProbeRelease};
    char wkt[8192];
    return MapWeaverGtiffReadWithBaits(&limits, bytes, size, result, output, capacity, wkt, sizeof(wkt)) == MapWeaverGtiffOk;
}

void MapWeaverGtiffProbeEnd(void)
{
    VSIUnlink(auxiliaryPath);
    VSIUnlink(worldPath);
    GDALDestroyDriverManager();
}
