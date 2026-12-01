#include "Leaf.h"
#include "InspectPrimary.h"
#include "NativeTiffScope.h"
#include "NativeProjection.h"
#include <cpl_conv.h>
#include <cpl_string.h>
#include <cpl_vsi.h>
#include <gdal.h>
#include <gdal_frmts.h>
#include <ogr_srs_api.h>
#include <stdlib.h>
#include <string.h>
#include <limits.h>

static void CPL_STDCALL CountWarning(CPLErr severity, CPLErrorNum number, const char* message)
{
    (void)number;
    (void)message;
    if (severity >= CE_Warning)
    {
        struct MapWeaverGtiffEvidence* const evidence = (struct MapWeaverGtiffEvidence*)CPLGetErrorHandlerUserData();
        if (evidence)
        {
            evidence->numWarnings++;
        }
    }
}

static int AttachBytes(const char* path, const uint8_t* bytes, size_t size)
{
    VSILFILE* const file = VSIFileFromMemBuffer(path, (GByte*)bytes, size, FALSE);
    return file != NULL && VSIFCloseL(file) == 0;
}
void MapWeaverGtiffRegisterPrivateDriver(void)
{
    GDALRegister_GTiff();
}

struct ReadProgress
{
    const struct MapWeaverGtiffRequest* request;
    struct MapWeaverGtiffEvidence* evidence;
    int stopped;
};

static int CPL_STDCALL ContinueReading(double complete, const char* message, void* cookie)
{
    struct ReadProgress* const progress = (struct ReadProgress*)cookie;
    (void)complete;
    (void)message;
    if (progress->request->ShouldStop && progress->request->ShouldStop(progress->request->context, progress->evidence->completedBlocks))
    {
        progress->stopped = 1;
    }
    return !progress->stopped;
}

static void CaptureNative(const struct MapWeaverGtiffTiffScope* scope, struct MapWeaverGtiffEvidence* evidence)
{
    evidence->maxObservedTiffHandleBytes = scope->maxObservedHandleBytes;
    evidence->aggregateTiffPeakBytes = scope->tiffPeak;
    evidence->tiffBudgetRefused = scope->refused;
    evidence->jpegPeakBytes = scope->jpegPeak;
    evidence->jpegAllocations = scope->jpegAllocations;
    evidence->datasetBlockBudgetRefused = scope->datasetRefused;
    evidence->admittedDatasetBlockBytes = scope->admittedDatasetBytes;
    evidence->jpegBudgetRefused = scope->jpegRefused;
    evidence->nativeAccountingError = scope->accountingError || scope->tiffLive || scope->jpegLive || scope->numHandles;
    evidence->tiffLiveAtClose = scope->tiffLive;
    evidence->jpegLiveAtClose = scope->jpegLive;
}
/* C++ 异常在调用方仍持有清理结构时截获，不让线程局部指针指向已退栈内存。 */
int MapWeaverGtiffInvokeProtected(int (*Run)(void*), void* cookie);
struct NativeRead
{
    const char* path;
    const struct MapWeaverGtiffRequest* request;
    const uint8_t* bytes;
    size_t size;
    struct MapWeaverGtiffEvidence* result;
    uint8_t* output;
    size_t capacity;
    char* wkt;
    size_t wktCapacity;
    struct MapWeaverGtiffTiffScope scope;
    struct MapWeaverGtiffTiffScope* previous;
    GDALDatasetH dataset;
    uint8_t* scratch;
    int attached, activeScope, handler;
};
static int ReadNativeBody(void* cookie)
{
    struct NativeRead* const call = (struct NativeRead*)cookie;
    const char* const path = call->path;
    const struct MapWeaverGtiffRequest* const request = call->request;
    const uint8_t* const bytes = call->bytes;
    const size_t size = call->size, capacity = call->capacity, wktCapacity = call->wktCapacity;
    struct MapWeaverGtiffEvidence* const result = call->result;
    uint8_t* const output = call->output;
    char* const wkt = call->wkt;
    if (!request || !bytes || !size || !result || !output || !capacity || !wkt || !wktCapacity)
    {
        return MapWeaverGtiffInvalidImage;
    }
    memset(result, 0, sizeof(*result));
    wkt[0] = 0;
    struct ReadProgress progress = {request, result, 0};
    if (!ContinueReading(0.0, NULL, &progress))
    {
        return MapWeaverGtiffStopped;
    }
    if (size > request->maxInputBytes || request->maxTiffHeapBytes == 0 || request->maxTiffHeapBytes >= INT64_MAX)
    {
        return MapWeaverGtiffExceeded;
    }
    const enum MapWeaverGtiffResult declared = MapWeaverGtiffInspect(bytes, size, request, result);
    if (declared != MapWeaverGtiffOk)
    {
        return declared;
    }
    if (!AttachBytes(path, bytes, size))
    {
        return MapWeaverGtiffInvalidImage;
    }
    call->attached = 1;
    const char* const drivers[] = {"GTiff", NULL};
    const char* const openOptions[] = {"GEOREF_SOURCES=INTERNAL", "NUM_THREADS=1", NULL};
    const char* const knownSiblings[] = {"fixture.tif", NULL};
    struct MapWeaverGtiffTiffScope* const scope = &call->scope;
    scope->maxBytes = request->maxTiffHeapBytes;
    scope->maxJpegBytes = request->maxJpegHeapBytes;
    scope->maxDatasetBlockBytes = request->maxBlockSampleBytes;
    call->previous = MapWeaverPrivateGtiffSwapScope(scope);
    call->activeScope = 1;
    CPLPushErrorHandlerEx(CountWarning, result);
    call->handler = 1;
    GDALDatasetH const dataset = GDALOpenEx(path, GDAL_OF_RASTER | GDAL_OF_READONLY, drivers, openOptions, knownSiblings);
    call->dataset = dataset;
    enum MapWeaverGtiffResult outcome = MapWeaverGtiffInvalidImage;
    if (!dataset)
    {
        return outcome;
    }
    uint8_t* scratch = NULL;
    do
    {
        if (strcmp(GDALGetDriverShortName(GDALGetDatasetDriver(dataset)), "GTiff") != 0)
        {
            break;
        }
        result->width = GDALGetRasterXSize(dataset);
        result->height = GDALGetRasterYSize(dataset);
        result->bands = GDALGetRasterCount(dataset);
        if (result->width < 1 || result->height < 1 || (request->expectedWidth && result->width != request->expectedWidth) ||
            (request->expectedHeight && result->height != request->expectedHeight))
        {
            break;
        }
        if ((uint32_t)result->width > request->maxImageSide || (uint32_t)result->height > request->maxImageSide)
        {
            outcome = MapWeaverGtiffExceeded;
            break;
        }
        if (result->bands < 1 || result->bands > 4)
        {
            outcome = MapWeaverGtiffUnsupported;
            break;
        }
        GDALRasterBandH const first = GDALGetRasterBand(dataset, 1);
        GDALDataType const type = GDALGetRasterDataType(first);
        if (type != GDT_Byte && type != GDT_UInt16)
        {
            outcome = MapWeaverGtiffUnsupported;
            break;
        }
        result->sampleBytes = type == GDT_UInt16 ? 2 : 1;
        GDALGetBlockSize(first, &result->blockWidth, &result->blockHeight);
        if (result->blockWidth < 1 || result->blockHeight < 1)
        {
            break;
        }
        const size_t pixelStride = (size_t)result->sampleBytes * (size_t)result->bands;
        const uint64_t sourceBlockPixels = (uint64_t)result->blockWidth * (uint64_t)result->blockHeight;
        const uint64_t blocksAcross = 1 + ((uint64_t)result->width - 1) / (uint64_t)result->blockWidth;
        const uint64_t blocksHigh = 1 + ((uint64_t)result->height - 1) / (uint64_t)result->blockHeight;
        const uint64_t pixels = (uint64_t)result->width * (uint64_t)result->height;
        if (sourceBlockPixels > request->maxBlockSampleBytes / pixelStride || pixels > request->maxFullSampleBytes / pixelStride || pixels > capacity / pixelStride ||
            blocksAcross > request->maxBlocks / blocksHigh)
        {
            outcome = MapWeaverGtiffExceeded;
            break;
        }
        const size_t rowStride = pixelStride * (size_t)result->width;
        int homogeneous = 1;
        GDALRasterBandH independentMask = NULL;
        for (int index = 0; index < result->bands; index++)
        {
            GDALRasterBandH const band = GDALGetRasterBand(dataset, index + 1);
            if (!band || GDALGetRasterDataType(band) != type)
            {
                homogeneous = 0;
                break;
            }
            result->colorRoles[index] = (int)GDALGetRasterColorInterpretation(band);
            result->noData[index] = GDALGetRasterNoDataValue(band, &result->hasNoData[index]);
            const int flags = GDALGetMaskFlags(band);
            result->maskFlags[index] = flags;
            if (!(flags & (GMF_ALL_VALID | GMF_ALPHA | GMF_NODATA)))
            {
                result->hasIndependentMask = 1;
                GDALRasterBandH const mask = GDALGetMaskBand(band);
                if (!mask || !(flags & GMF_PER_DATASET) || GDALGetRasterDataType(mask) != GDT_Byte || (independentMask && independentMask != mask))
                {
                    homogeneous = 0;
                    break;
                }
                independentMask = mask;
            }
            const char* const alpha = GDALGetMetadataItem(band, "ALPHA", "IMAGE_STRUCTURE");
            if (alpha && strcmp(alpha, "PREMULTIPLIED") == 0)
            {
                result->associated = 1;
            }
        }
        if (!homogeneous)
        {
            outcome = MapWeaverGtiffUnsupported;
            break;
        }
        if (scope->unsupportedAttributeTable)
        {
            outcome = MapWeaverGtiffUnsupported;
            break;
        }
        if ((result->hasMaskDirectory && !independentMask) || (independentMask && !request->independentMask))
        {
            outcome = MapWeaverGtiffUnsupported;
            break;
        }
        if (independentMask && pixels > request->maskCapacity)
        {
            outcome = MapWeaverGtiffExceeded;
            break;
        }
        /* MINISWHITE/BW 的 GDAL Palette 可能只是自动合成的反向灰阶表（16 位时 65536 项）。
         * RasterIO 原带仍是文件码值；不取该表，更不把它当作 TIFF 里的原始彩色表。 */
        GDALColorTableH const table = result->photometric == 3 ? GDALGetRasterColorTable(first) : NULL;
        result->paletteEntries = table ? GDALGetColorEntryCount(table) : 0;
        if (result->paletteEntries > 256 || (table && GDALGetPaletteInterpretation(table) != GPI_RGB))
        {
            outcome = MapWeaverGtiffUnsupported;
            break;
        }
        for (int index = 0; index < result->paletteEntries; index++)
        {
            const GDALColorEntry* const color = GDALGetColorEntry(table, index);
            result->palette[index][0] = (uint8_t)color->c1;
            result->palette[index][1] = (uint8_t)color->c2;
            result->palette[index][2] = (uint8_t)color->c3;
            result->palette[index][3] = (uint8_t)color->c4;
        }
        result->hasTransform = GDALGetGeoTransform(dataset, result->transform) == CE_None;
        OGRSpatialReferenceH const reference = GDALGetSpatialRef(dataset);
        if (result->hasTransform || reference)
        {
            result->hasGeoDeclaration = 1;
        }
        if (GDALGetGCPCount(dataset) || CSLCount(GDALGetMetadata(dataset, "RPC")) || CSLCount(GDALGetMetadata(dataset, "GEOLOCATION")))
        {
            result->hasGeoDeclaration = 1;
            result->hasUnknownGeoRegistration = 1;
        }
        if (result->hasGeoDeclaration && (!result->hasTransform || !reference))
        {
            result->hasUnknownGeoRegistration = 1;
        }
        const char* const authority = reference ? OSRGetAuthorityName(reference, NULL) : NULL;
        const char* const code = reference ? OSRGetAuthorityCode(reference, NULL) : NULL;
        result->epsg = code && authority && strcmp(authority, "EPSG") == 0 ? atoi(code) : 0;
        if (reference)
        {
            int numAxes = 0;
            const int* const axes = OSRGetDataAxisToSRSAxisMapping(reference, &numAxes);
            if (axes && numAxes == 2)
            {
                result->dataAxisToCrsAxis[0] = axes[0];
                result->dataAxisToCrsAxis[1] = axes[1];
            }
            else
            {
                result->hasUnknownGeoRegistration = 1;
            }
            const char* const wktOptions[] = {"FORMAT=WKT2_2019", NULL};
            char* text = NULL;
            if (OSRExportToWktEx(reference, &text, wktOptions) != OGRERR_NONE || !text)
            {
                CPLFree(text);
                break;
            }
            result->wktBytes = strlen(text);
            if (!result->wktBytes || result->wktBytes >= wktCapacity || result->wktBytes > request->maxWktBytes)
            {
                CPLFree(text);
                outcome = MapWeaverGtiffExceeded;
                break;
            }
            memcpy(wkt, text, result->wktBytes + 1);
            CPLFree(text);
        }
        const char* const rasterType = GDALGetMetadataItem(dataset, "AREA_OR_POINT", NULL);
        result->point = rasterType && strcmp(rasterType, "Point") == 0;
        if (independentMask)
        {
            int maskBlockWidth, maskBlockHeight;
            GDALGetBlockSize(independentMask, &maskBlockWidth, &maskBlockHeight);
            if (maskBlockWidth != result->blockWidth || maskBlockHeight != result->blockHeight)
            {
                outcome = MapWeaverGtiffUnsupported;
                break;
            }
        }
        if (!request->AcquireScratch || !request->ReleaseScratch)
        {
            outcome = MapWeaverGtiffExceeded;
            break;
        }
        const size_t planeBytes = (size_t)sourceBlockPixels * (size_t)result->sampleBytes;
        scratch = (uint8_t*)request->AcquireScratch(request->context, planeBytes);
        if (!scratch)
        {
            outcome = MapWeaverGtiffExceeded;
            break;
        }
        call->scratch = scratch;
        result->scratchBytes = planeBytes;
        int valid = 1;
        for (uint64_t tileRow = 0; tileRow < blocksHigh && valid; tileRow++)
        {
            const int top = (int)(tileRow * (uint64_t)result->blockHeight);
            const int height = result->blockHeight < result->height - top ? result->blockHeight : result->height - top;
            for (uint64_t tileColumn = 0; tileColumn < blocksAcross && valid; tileColumn++)
            {
                const int left = (int)(tileColumn * (uint64_t)result->blockWidth);
                const int width = result->blockWidth < result->width - left ? result->blockWidth : result->width - left;
                if (!ContinueReading(0.0, NULL, &progress))
                {
                    valid = 0;
                    break;
                }
                for (int bandIndex = 0; bandIndex < result->bands + (independentMask != NULL) && valid; bandIndex++)
                {
                    if (!ContinueReading(0.0, NULL, &progress))
                    {
                        valid = 0;
                        break;
                    }
                    const int maskBand = bandIndex == result->bands;
                    GDALRasterBandH const band = maskBand ? independentMask : GDALGetRasterBand(dataset, bandIndex + 1);
                    if (GDALReadBlock(band, (int)tileColumn, (int)tileRow, scratch) != CE_None)
                    {
                        valid = 0;
                        break;
                    }
                    for (int row = 0; row < height; row++)
                    {
                        if (row % 16 == 0 && !ContinueReading(0.0, NULL, &progress))
                        {
                            valid = 0;
                            break;
                        }
                        if (maskBand)
                        {
                            uint8_t* const target = request->independentMask + (size_t)(top + row) * (size_t)result->width + (size_t)left;
                            memcpy(target, scratch + (size_t)row * (size_t)result->blockWidth, (size_t)width);
                        }
                        else
                        {
                            uint8_t* target = output + (size_t)(top + row) * rowStride + (size_t)left * pixelStride + (size_t)bandIndex * (size_t)result->sampleBytes;
                            const uint8_t* source = scratch + (size_t)row * (size_t)result->blockWidth * (size_t)result->sampleBytes;
                            if (result->bands == 1)
                            {
                                memcpy(target, source, (size_t)width * (size_t)result->sampleBytes);
                            }
                            else if (result->sampleBytes == 1)
                            {
                                for (int column = 0; column < width; column++)
                                {
                                    *target = *source++;
                                    target += pixelStride;
                                }
                            }
                            else
                            {
                                for (int column = 0; column < width; column++)
                                {
                                    memcpy(target, source, 2);
                                    source += 2;
                                    target += pixelStride;
                                }
                            }
                        }
                    }
                }
                if (valid)
                {
                    result->completedBlocks++;
                }
            }
        }
        if (!ContinueReading(1.0, NULL, &progress))
        {
            outcome = MapWeaverGtiffStopped;
            break;
        }
        if (!valid)
        {
            break;
        }
        char** const files = GDALGetFileList(dataset);
        const int onlyInput = files && CSLCount(files) == 1 && strcmp(files[0], path) == 0;
        CSLDestroy(files);
        if (!onlyInput)
        {
            break;
        }
        outcome = MapWeaverGtiffOk;
    } while (0);
    return outcome;
}

static int CloseNative(void* cookie)
{
    return GDALClose(((struct NativeRead*)cookie)->dataset) == CE_None ? MapWeaverGtiffOk : MapWeaverGtiffInvalidImage;
}

static int ReleaseNativeScratch(void* cookie)
{
    const struct NativeRead* const call = (const struct NativeRead*)cookie;
    call->request->ReleaseScratch(call->request->context, call->scratch);
    return MapWeaverGtiffOk;
}

static enum MapWeaverGtiffResult ReadAt(const char* path, const struct MapWeaverGtiffRequest* request, const uint8_t* bytes, size_t size, struct MapWeaverGtiffEvidence* result, uint8_t* output,
                                        size_t capacity, char* wkt, size_t wktCapacity)
{
    struct NativeRead call = {path, request, bytes, size, result, output, capacity, wkt, wktCapacity};
    enum MapWeaverGtiffResult outcome = (enum MapWeaverGtiffResult)MapWeaverGtiffInvokeProtected(ReadNativeBody, &call);
    if (call.scratch)
    {
        const int released = MapWeaverGtiffInvokeProtected(ReleaseNativeScratch, &call);
        if (released != MapWeaverGtiffOk)
        {
            outcome = (enum MapWeaverGtiffResult)released;
        }
    }
    if (call.dataset)
    {
        const int closed = MapWeaverGtiffInvokeProtected(CloseNative, &call);
        if (closed != MapWeaverGtiffOk && outcome == MapWeaverGtiffOk)
        {
            outcome = (enum MapWeaverGtiffResult)closed;
        }
    }
    if (call.handler)
    {
        CPLPopErrorHandler();
    }
    if (call.activeScope)
    {
        MapWeaverPrivateGtiffSwapScope(call.previous);
        CaptureNative(&call.scope, result);
        if (result->nativeAccountingError && outcome == MapWeaverGtiffOk)
        {
            outcome = MapWeaverGtiffInvalidImage;
        }
        if ((call.scope.refused || call.scope.jpegRefused || call.scope.datasetRefused) && outcome != MapWeaverGtiffStopped)
        {
            outcome = MapWeaverGtiffExceeded;
        }
    }
    if (call.attached && VSIUnlink(path) != 0)
    {
        outcome = MapWeaverGtiffInvalidImage;
    }
    return outcome;
}

struct ScopedRead
{
    const char* name;
    const struct MapWeaverGtiffRequest* request;
    const uint8_t* bytes;
    size_t size;
    struct MapWeaverGtiffEvidence* evidence;
    uint8_t* output;
    size_t capacity;
    char* wkt;
    size_t wktCapacity;
};
static int ReadInScope(void* cookie)
{
    const struct ScopedRead* const call = (const struct ScopedRead*)cookie;
    return (int)ReadAt(call->name, call->request, call->bytes, call->size, call->evidence, call->output, call->capacity, call->wkt, call->wktCapacity);
}
static enum MapWeaverGtiffResult UseProjection(const char* name, const struct MapWeaverGtiffRequest* request, const uint8_t* bytes, size_t size, struct MapWeaverGtiffEvidence* result,
                                               uint8_t* output, size_t capacity, char* wkt, size_t wktCapacity)
{
    if (!request || !request->approvedProjContext)
    {
        return MapWeaverGtiffMissingProjectionResource;
    }
    struct ScopedRead call = {name, request, bytes, size, result, output, capacity, wkt, wktCapacity};
    const int status = MapWeaverPrivateGtiffWithProjection(request->approvedProjContext, ReadInScope, &call);
    return status == -1 ? MapWeaverGtiffExceeded : (status < 0 ? MapWeaverGtiffInvalidImage : (enum MapWeaverGtiffResult)status);
}
#ifdef MAPWEAVER_GTIFF_PROBE
enum MapWeaverGtiffResult MapWeaverGtiffReadWithBaits(const struct MapWeaverGtiffRequest* request, const uint8_t* bytes, size_t size, struct MapWeaverGtiffEvidence* result, uint8_t* output,
                                                      size_t capacity, char* wkt, size_t wktCapacity)
{
    return UseProjection("/vsimem/mw-gtiff-proof/fixture.tif", request, bytes, size, result, output, capacity, wkt, wktCapacity);
}
#endif
enum MapWeaverGtiffResult MapWeaverGtiffCandidateRead(const struct MapWeaverGtiffRequest* request, const uint8_t* bytes, size_t size, struct MapWeaverGtiffEvidence* result, uint8_t* output,
                                                      size_t capacity, char* wkt, size_t wktCapacity)
{
    const char* const generated = VSIMemGenerateHiddenFilename("fixture.tif");
    char hidden[192];
    if (!generated || strlen(generated) >= sizeof(hidden))
    {
        return MapWeaverGtiffInvalidImage;
    }
    memcpy(hidden, generated, strlen(generated) + 1); /* CPLSPrintf 的线程缓冲不能借过其他 GDAL 调用。 */
    char** const originalOptions = CPLGetThreadLocalConfigOptions();
    CPLSetThreadLocalConfigOption("GDAL_DISABLE_READDIR_ON_OPEN", "EMPTY_DIR");
    CPLSetThreadLocalConfigOption("GDAL_PAM_ENABLED", "NO");
    CPLSetThreadLocalConfigOption("GTIFF_POINT_GEO_IGNORE", "FALSE");
    CPLSetThreadLocalConfigOption("GDAL_NUM_THREADS", "1");
    CPLSetThreadLocalConfigOption("GTIFF_VIRTUAL_MEM_IO", "NO");
    CPLSetThreadLocalConfigOption("GTIFF_USE_MMAP", "NO");
    CPLSetThreadLocalConfigOption("GTIFF_IGNORE_READ_ERRORS", "NO");
    CPLSetThreadLocalConfigOption("GDAL_TIFF_INTERNAL_MASK_TO_8BIT", "YES");
    const enum MapWeaverGtiffResult outcome = UseProjection(hidden, request, bytes, size, result, output, capacity, wkt, wktCapacity);
    CPLSetThreadLocalConfigOptions((const char* const*)originalOptions);
    CSLDestroy(originalOptions);
    return outcome;
}
