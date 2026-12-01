#pragma once

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C"
{
#endif
    /** @brief 私有 C 叶子接口；不暴露 Wuffs 数据类型或独立分配器，不打开文件。 */
    enum MapWeaverWuffsFormat
    {
        MapWeaverWuffsBmp = 1,
        MapWeaverWuffsGif = 2
    };
    enum MapWeaverWuffsResult
    {
        MapWeaverWuffsOk,
        MapWeaverWuffsInvalid,
        MapWeaverWuffsUnsupported,
        MapWeaverWuffsStopped
    };
    /** @brief 叶子同步借用输入、已按账本预留的对齐解码状态和非预乘 RGBA8 画布；均由调用者管理。
     * @details width/height 是协议原图网格；frame* 是已验证首图块或整幅 BMP 的像素范围。
     * 调用前像素已按产品背景规则初始化；叶子保留框外像素，框内使用源透明度。 */
    struct MapWeaverWuffsReadState
    {
        const uint8_t* bytes;
        size_t numBytes;
        uint32_t width, height;
        uint32_t frameLeft, frameTop, frameWidth, frameHeight;
        uint8_t* pixels;
        size_t numPixelBytes;
        void* scratch;
        size_t numScratchBytes;
        void* context;
        int (*IsStopped)(void* context);
    };
    size_t MapWeaverWuffsScratchBytes(enum MapWeaverWuffsFormat format);
    enum MapWeaverWuffsResult MapWeaverWuffsRead(enum MapWeaverWuffsFormat format, const struct MapWeaverWuffsReadState* state);
#ifdef __cplusplus
}
#endif
