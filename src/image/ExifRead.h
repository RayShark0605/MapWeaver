#pragma once

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C"
{
#endif

/** @brief 只记录主图的显示提示与已认识的颜色声明，不保留原始元数据或外部路径。 */
struct MapExifHints
{
    unsigned char orientation;
    int explicitSrgb;
    int uncalibrated;
};
enum MapExifResult
{
    MapExifOk,
    MapExifDamaged,
    MapExifUnsupportedColor,
    MapExifResourceLimit,
    MapExifStopped
};
/** @brief 借用内嵌 TIFF 头起始的 Exif 正文；只解释主图 IFD0 及其 ExifIFD，不读取缩略图、外部资源或厂商负载。
 * @param hints JPEG 可跨多个 APP1 累计已认可提示；冲突失败，不发布部分变更。
 * @param visited 与本次容器共用的节点计数。目录和条目均受预算及停止回调约束；不分配额外缓冲。 */
enum MapExifResult ReadMapWeaverExif(const unsigned char* bytes, size_t size, struct MapExifHints* hints, uint32_t* visited, uint32_t maxNodes, uint32_t maxDepth, void* context, int (*isStopped)(void*));
#ifdef __cplusplus
}
#endif
