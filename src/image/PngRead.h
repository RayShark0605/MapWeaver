#pragma once

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C"
{
#endif

/** @brief 仅供C叶子使用的平凡上下文；外层C++拥有输入、像素与资源。 */
struct png_struct_def;
struct png_info_def;
struct PngReadState
{
    const unsigned char* bytes;
    size_t numBytes;
    size_t position;
    size_t staticSpanEnd;
    uint32_t numTraversalNodes;
    unsigned char* pixels;
    uint32_t width;
    uint32_t height;
    void* context;
    int (*IsStopped)(void* context);
    void* (*Allocate)(size_t numBytes);
    void (*Free)(void* memory);
    int failure;
    int phase;
    unsigned int colorFlags;
    int cicpIsSrgb;
    unsigned char cicp[4]; /**< cICP 四个字节按原顺序保存，不从颜色描述猜测缺省视频范围。 */
    uint32_t imageGamma; /**< gAMA 原整数，图像 gamma 是本数除以 100000。 */
    uint32_t chromaticities[8]; /**< cHRM 原整数，白、红、绿、蓝的 xy，按 100000 定标。 */
    int assumedSrgb;
    int sourceIsGray;
    int effectiveIcc;
    int effectiveSdr; /**< 非 ICC、非标准 sRGB 声明，需要对原样本执行单独的 SDR 转换。 */
    unsigned int outputDepth;
    unsigned char* compressedIcc;
    size_t numCompressedIcc;
    unsigned char* icc;
    size_t numIcc;
    unsigned char* widePixels; /**< 解码器私有的宿主序 RGBA16；C++ 按账本持有至转换结束。 */
    int isStaticPreview;
    int animationScanLimited;
    struct png_struct_def* png;
    struct png_info_def* info;
};

/** @return 0成功、1损坏、2不支持、3分配失败、4取消或到期；跳转只在C栈内。
 * @details compressedIcc、icc、widePixels 若非空，在任意返回状态下均由调用者用配对的 Free 释放。 */
int ReadPngLeaf(struct PngReadState* state, size_t numChunkBytes);

#ifdef __cplusplus
}
#endif
