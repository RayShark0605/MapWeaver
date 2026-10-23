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
    int assumedSrgb;
    struct png_struct_def* png;
    struct png_info_def* info;
};

/** @return 0成功、1损坏、2不支持、3分配失败、4取消或到期；跳转只在C栈内。 */
int ReadPngLeaf(struct PngReadState* state, size_t numChunkBytes);

#ifdef __cplusplus
}
#endif
