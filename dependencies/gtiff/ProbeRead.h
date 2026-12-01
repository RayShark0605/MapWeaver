#pragma once
#include "Leaf.h"
#ifdef __cplusplus
extern "C"
{
#endif
    void* MapWeaverGtiffProbeScratch(void* context, size_t bytes);
    void MapWeaverGtiffProbeRelease(void* context, void* memory);
    uint64_t MapWeaverGtiffProbeCacheUsed(void);
    int MapWeaverGtiffProbeStart(void);
    int MapWeaverGtiffProbeRead(void* approvedProjContext, const uint8_t* bytes, size_t size, struct MapWeaverGtiffEvidence* result, uint8_t* output, size_t capacity);
    void MapWeaverGtiffProbeEnd(void);
#ifdef __cplusplus
}
#endif
