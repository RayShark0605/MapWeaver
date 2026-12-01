#include "WuffsRead.h"
#include "WuffsPrivateSymbols.h"
#define WUFFS_IMPLEMENTATION
#define WUFFS_CONFIG__STATIC_FUNCTIONS
#define WUFFS_CONFIG__MODULES
#define WUFFS_CONFIG__MODULE__BASE
#define WUFFS_CONFIG__MODULE__BMP
#define WUFFS_CONFIG__MODULE__GIF
#define WUFFS_CONFIG__MODULE__LZW
#include "wuffs-v0.3.6.c"

#if WUFFS_BMP__DECODER_WORKBUF_LEN_MAX_INCL_WORST_CASE != 0 || WUFFS_GIF__DECODER_WORKBUF_LEN_MAX_INCL_WORST_CASE != 0
#error The locked Wuffs adapters must account for the new per-decoder work buffer before use
#endif

size_t MapWeaverWuffsScratchBytes(const enum MapWeaverWuffsFormat format)
{
    return format == MapWeaverWuffsBmp ? sizeof__wuffs_bmp__decoder() : (format == MapWeaverWuffsGif ? sizeof__wuffs_gif__decoder() : 0);
}

static enum MapWeaverWuffsResult Classify(const wuffs_base__status status)
{
    if (status.repr == wuffs_bmp__error__unsupported_bmp_file || status.repr == wuffs_base__note__i_o_redirect || status.repr == wuffs_base__error__unsupported_pixel_swizzler_option || status.repr == wuffs_base__error__unsupported_option)
    {
        return MapWeaverWuffsUnsupported;
    }
    return MapWeaverWuffsInvalid;
}

enum MapWeaverWuffsResult MapWeaverWuffsRead(const enum MapWeaverWuffsFormat format, const struct MapWeaverWuffsReadState* state)
{
    const size_t required = MapWeaverWuffsScratchBytes(format);
    if (!state || !required || !state->bytes || !state->numBytes || !state->pixels || !state->scratch || state->numScratchBytes < required || !state->width || !state->height || !state->IsStopped)
    {
        return MapWeaverWuffsInvalid;
    }
    wuffs_base__image_decoder* decoder;
    wuffs_base__status status;
    if (format == MapWeaverWuffsBmp)
    {
        wuffs_bmp__decoder* typed = (wuffs_bmp__decoder*)state->scratch;
        status = wuffs_bmp__decoder__initialize(typed, required, WUFFS_VERSION, WUFFS_INITIALIZE__DEFAULT_OPTIONS);
        decoder = wuffs_bmp__decoder__upcast_as__wuffs_base__image_decoder(typed);
    }
    else
    {
        wuffs_gif__decoder* typed = (wuffs_gif__decoder*)state->scratch;
        status = wuffs_gif__decoder__initialize(typed, required, WUFFS_VERSION, WUFFS_INITIALIZE__DEFAULT_OPTIONS);
        decoder = wuffs_gif__decoder__upcast_as__wuffs_base__image_decoder(typed);
    }
    if (status.repr)
    {
        return Classify(status);
    }
    wuffs_base__image_config imageConfig = wuffs_base__null_image_config();
    wuffs_base__frame_config frameConfig = wuffs_base__null_frame_config();
    wuffs_base__pixel_config pixelConfig = wuffs_base__null_pixel_config();
    wuffs_base__pixel_buffer canvas = wuffs_base__null_pixel_buffer();
    wuffs_base__io_buffer reader = wuffs_base__ptr_u8__reader((uint8_t*)state->bytes, state->numBytes, false);
    reader.meta.wi = 0;
    int stage = 0;
    for (;;)
    {
        if (state->IsStopped(state->context))
        {
            return MapWeaverWuffsStopped;
        }
        if (stage == 0)
        {
            status = wuffs_base__image_decoder__decode_image_config(decoder, &imageConfig, &reader);
        }
        else if (stage == 1)
        {
            status = wuffs_base__image_decoder__decode_frame_config(decoder, &frameConfig, &reader);
        }
        else
        {
            status = wuffs_base__image_decoder__decode_frame(decoder, &canvas, &reader, WUFFS_BASE__PIXEL_BLEND__SRC, wuffs_base__empty_slice_u8(), NULL);
        }
        if (status.repr)
        {
            if (status.repr != wuffs_base__suspension__short_read || reader.meta.wi == state->numBytes)
            {
                return Classify(status);
            }
            // 每次只暴露下一段输入，让压缩图像解析/解码能合作检查取消或时限。
            const size_t remaining = state->numBytes - reader.meta.wi;
            reader.meta.wi += remaining < 1024 ? remaining : 1024;
            reader.meta.closed = reader.meta.wi == state->numBytes;
            continue;
        }
        if (stage == 0)
        {
            if (wuffs_base__pixel_config__width(&imageConfig.pixcfg) != state->width || wuffs_base__pixel_config__height(&imageConfig.pixcfg) != state->height)
            {
                return MapWeaverWuffsInvalid;
            }
            wuffs_base__pixel_config__set(&pixelConfig, WUFFS_BASE__PIXEL_FORMAT__RGBA_NONPREMUL, WUFFS_BASE__PIXEL_SUBSAMPLING__NONE, state->width, state->height);
            status = wuffs_base__pixel_buffer__set_from_slice(&canvas, &pixelConfig, wuffs_base__make_slice_u8(state->pixels, state->numPixelBytes));
            if (status.repr || wuffs_base__image_decoder__workbuf_len(decoder).max_incl != 0)
            {
                return MapWeaverWuffsInvalid;
            }
        }
        else if (stage == 1)
        {
            const wuffs_base__rect_ie_u32 bounds = wuffs_base__frame_config__bounds(&frameConfig);
            if (bounds.min_incl_x != state->frameLeft || bounds.min_incl_y != state->frameTop || bounds.max_excl_x < bounds.min_incl_x || bounds.max_excl_y < bounds.min_incl_y || bounds.max_excl_x - bounds.min_incl_x != state->frameWidth || bounds.max_excl_y - bounds.min_incl_y != state->frameHeight)
            {
                return MapWeaverWuffsInvalid;
            }
        }
        else
        {
            return state->IsStopped(state->context) ? MapWeaverWuffsStopped : MapWeaverWuffsOk;
        }
        stage++;
    }
}
