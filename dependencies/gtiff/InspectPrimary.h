#pragma once
#include "Leaf.h"

/** 只核验经典 TIFF 目录与有界字节范围。GeoKeys、投影和光栅的解释全部由 GTiff/PROJ 完成。 */
enum MapWeaverGtiffResult MapWeaverGtiffInspect(const uint8_t* bytes, size_t size, const struct MapWeaverGtiffRequest* request, struct MapWeaverGtiffEvidence* result);
