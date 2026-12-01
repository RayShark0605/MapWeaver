#include "mapweaver_native_tiff_scope.h"
#include <cstdlib>

namespace
{
thread_local MapWeaverGtiffTiffScope* mapWeaverGtiffMemory = nullptr;
}

extern "C" MapWeaverGtiffTiffScope* MapWeaverPrivateGtiffSwapScope(MapWeaverGtiffTiffScope* scope)
{
    auto* const previous = mapWeaverGtiffMemory;
    mapWeaverGtiffMemory = scope;
    return previous;
}

extern "C" uint64_t MapWeaverPrivateGtiffNativeAllowance()
{
    return mapWeaverGtiffMemory ? mapWeaverGtiffMemory->maxBytes : 0;
}

extern "C" void MapWeaverPrivateGtiffObserveHandle(const uint64_t bytes)
{
    if (mapWeaverGtiffMemory && bytes > mapWeaverGtiffMemory->maxObservedHandleBytes)
    {
        mapWeaverGtiffMemory->maxObservedHandleBytes = bytes;
    }
}

extern "C" void MapWeaverPrivateGtiffReportRefusal()
{
    if (mapWeaverGtiffMemory)
    {
        mapWeaverGtiffMemory->refused = 1;
    }
}

extern "C" int MapWeaverPrivateGtiffCanCharge(const uint64_t bytes)
{
    if (mapWeaverGtiffMemory && bytes > mapWeaverGtiffMemory->maxBytes - mapWeaverGtiffMemory->tiffLive)
    {
        MapWeaverPrivateGtiffReportRefusal();
        return 0;
    }
    return 1;
}

extern "C" void MapWeaverPrivateGtiffCharge(const uint64_t bytes)
{
    if (auto* const scope = mapWeaverGtiffMemory)
    {
        scope->tiffLive += bytes;
        if (scope->tiffLive > scope->tiffPeak)
        {
            scope->tiffPeak = scope->tiffLive;
        }
    }
}

extern "C" void MapWeaverPrivateGtiffUncharge(const uint64_t bytes)
{
    if (auto* const scope = mapWeaverGtiffMemory)
    {
        if (bytes > scope->tiffLive)
        {
            scope->accountingError = 1;
            return;
        }
        scope->tiffLive -= bytes;
    }
}

extern "C" int MapWeaverPrivateGtiffCanOpen(const uint64_t bytes)
{
    if (mapWeaverGtiffMemory && mapWeaverGtiffMemory->numHandles >= sizeof(mapWeaverGtiffMemory->handles) / sizeof(mapWeaverGtiffMemory->handles[0]))
    {
        MapWeaverPrivateGtiffReportRefusal();
        return 0;
    }
    return MapWeaverPrivateGtiffCanCharge(bytes);
}

extern "C" void MapWeaverPrivateGtiffOpened(const void* handle, const uint64_t bytes)
{
    if (auto* const scope = mapWeaverGtiffMemory)
    {
        scope->handles[scope->numHandles++] = {handle, bytes};
        MapWeaverPrivateGtiffCharge(bytes);
    }
}

extern "C" void MapWeaverPrivateGtiffClosed(const void* handle)
{
    if (auto* const scope = mapWeaverGtiffMemory)
    {
        for (unsigned index = 0; index < scope->numHandles; index++)
        {
            if (scope->handles[index].key == handle)
            {
                MapWeaverPrivateGtiffUncharge(scope->handles[index].bytes);
                scope->numHandles--;
                scope->handles[index] = scope->handles[scope->numHandles];
                return;
            }
        }
        scope->accountingError = 1;
    }
}

extern "C" void* MapWeaverPrivateGtiffJpegAllocate(const size_t bytes)
{
    auto* const scope = mapWeaverGtiffMemory;
    if (scope && bytes > scope->maxJpegBytes - scope->jpegLive)
    {
        scope->jpegRefused = 1;
        return nullptr;
    }
    void* const allocation = std::malloc(bytes);
    if (allocation && scope)
    {
        scope->jpegLive += bytes;
        scope->jpegAllocations++;
        if (scope->jpegLive > scope->jpegPeak)
        {
            scope->jpegPeak = scope->jpegLive;
        }
    }
    return allocation;
}

extern "C" void MapWeaverPrivateGtiffJpegFree(void* memory, const size_t bytes)
{
    if (memory && mapWeaverGtiffMemory)
    {
        if (bytes > mapWeaverGtiffMemory->jpegLive)
        {
            mapWeaverGtiffMemory->accountingError = 1;
        }
        else
        {
            mapWeaverGtiffMemory->jpegLive -= bytes;
        }
    }
    std::free(memory);
}

extern "C" int MapWeaverPrivateGtiffAdmitDatasetBlock(const uint64_t bytes)
{
    if (auto* const scope = mapWeaverGtiffMemory)
    {
        if (!bytes || bytes > scope->maxDatasetBlockBytes - scope->admittedDatasetBytes)
        {
            scope->datasetRefused = 1;
            return 0;
        }
        scope->admittedDatasetBytes += bytes;
    }
    return 1;
}

extern "C" void MapWeaverPrivateGtiffMarkAttributeTable()
{
    if (mapWeaverGtiffMemory)
    {
        mapWeaverGtiffMemory->unsupportedAttributeTable = 1;
    }
}
