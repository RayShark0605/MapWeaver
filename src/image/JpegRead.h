#pragma once
#include "ExifRead.h"

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C"
{
#endif

/** @brief ICC APP2 用户数据在本次输入正文内的只读切片，不持有 libjpeg 池内的地址。 */
struct JpegIccPiece
{
    const unsigned char* bytes;
    size_t length;
};

/** @brief 一次地图原图解码借用的输入/输出。错误跳转仅发生在 C 调用栈中。
 * 灰度解码时 pixels 的前 width*height 字节为真实单通道。ICC 序号从 1 开始，按序存入 0..254。 */
struct JpegReadState
{
    const unsigned char* bytes;
    unsigned long numBytes;
    uint32_t width;
    uint32_t height;
    unsigned char* pixels;
    void* context;
    int (*IsStopped)(void* context);
    size_t maxIccBytes;
    uint32_t maxTraversalNodes;
    uint32_t numMetadataNodes;
    uint32_t maxExifDepth; /**< 直调 C 叶子未设置时沿用主 IFD 加一个 ExifIFD 的既有深度。 */
    size_t totalIccBytes;
    unsigned int numIccPieces;
    unsigned int numIccPresent;
    struct JpegIccPiece icc[255];
    struct MapExifHints exif;
    int isGray;
};

enum JpegReadResult
{
    JpegOk,
    JpegDamaged,
    JpegUnsupportedSamples,
    JpegUnsupportedColor,
    JpegResourceLimit,
    JpegStopped,
    JpegUnsupportedCollection
};

/** @return 仅实际尺寸匹配、全部扫描完成且无损坏警告才成功。 */
enum JpegReadResult ReadJpegLeaf(struct JpegReadState* state);

#ifdef __cplusplus
}
#endif
