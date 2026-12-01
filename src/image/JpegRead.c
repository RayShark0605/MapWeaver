#include "JpegRead.h"
#include <stdio.h>
#include <setjmp.h>
#include <string.h>
#include <PrivateJpegSymbols.h>
#ifndef jpeg_set_marker_processor
#error "Prepare the locked MapWeaver JPEG backend with the private APP marker import before compiling this revision"
#endif
#include <jpeglib.h>
#include <jerror.h>

struct JpegCall
{
    struct jpeg_error_mgr errors;
    struct jpeg_decompress_struct decoder;
    struct jpeg_progress_mgr progress;
    jmp_buf jump;
    struct JpegReadState* state;
    enum JpegReadResult result;
};

static void Fail(struct JpegCall* call, enum JpegReadResult result)
{
    call->result = result;
    longjmp(call->jump, 1);
}
static void ErrorExit(j_common_ptr decoder)
{
    Fail((struct JpegCall*)decoder->err, decoder->err->msg_code == JERR_OUT_OF_MEMORY ? JpegResourceLimit : JpegDamaged);
}
static void Message(j_common_ptr decoder, int level)
{
    if (level < 0)
    {
        /* 包括截断正文时库原本会警告并合成的 EOI；不能因此发布合成地图。 */
        Fail((struct JpegCall*)decoder->err, JpegDamaged);
    }
}
static void Progress(j_common_ptr decoder)
{
    struct JpegCall* const call = (struct JpegCall*)decoder->err;
    if (call->state->IsStopped(call->state->context))
    {
        Fail(call, JpegStopped);
    }
}
static uint16_t Read16(const unsigned char* bytes, int little)
{
    return (uint16_t)(little ? bytes[0] | ((uint16_t)bytes[1] << 8) : bytes[1] | ((uint16_t)bytes[0] << 8));
}
static void ReadExif(struct JpegCall* call, const unsigned char* bytes, size_t size)
{
    struct JpegReadState* const state = call->state;
    const enum MapExifResult result = ReadMapWeaverExif(bytes, size, &state->exif, &state->numMetadataNodes, state->maxTraversalNodes, state->maxExifDepth ? state->maxExifDepth : 2u, state->context, state->IsStopped);
    if (result != MapExifOk)
    {
        Fail(call, result == MapExifStopped ? JpegStopped : result == MapExifResourceLimit ? JpegResourceLimit : result == MapExifUnsupportedColor ? JpegUnsupportedColor : JpegDamaged);
    }
}
/** 对 jpeg_mem_src 的连续内存视图使用上游 marker 入口；与 APPn 无关的编码扫描、熵及 EOI 仍全由 libjpeg 处理。
 * 不要求输入源挂起或补流，ICC 片段零复制借用原正文，因此在 jpeg_finish_decompress 释放池以后仍有效。 */
static boolean ReadApplicationMarker(j_decompress_ptr decoder)
{
    struct JpegCall* const call = (struct JpegCall*)decoder->err;
    struct JpegReadState* const state = call->state;
    struct jpeg_source_mgr* const source = decoder->src;
    Progress((j_common_ptr)decoder);
    if (state->numMetadataNodes >= state->maxTraversalNodes)
    {
        Fail(call, JpegResourceLimit);
    }
    state->numMetadataNodes++;
    if (source->bytes_in_buffer < 2)
    {
        Fail(call, JpegDamaged);
    }
    const unsigned char* const marker = source->next_input_byte;
    const size_t length = Read16(marker, 0);
    if (length < 2 || length > source->bytes_in_buffer)
    {
        Fail(call, JpegDamaged);
    }
    const unsigned char* const data = marker + 2;
    const size_t size = length - 2;
    if (decoder->unread_marker == JPEG_APP0 + 1)
    {
        if (size >= 6 && memcmp(data, "Exif\0\0", 6) == 0)
        {
            ReadExif(call, data + 6, size - 6);
        }
    }
    else if (size >= 4 && memcmp(data, "MPF\0", 4) == 0)
    {
        Fail(call, JpegUnsupportedCollection);
    }
    else if (size == 11 && memcmp(data, "ICC_PROFILE", 11) == 0)
    {
        Fail(call, JpegDamaged);
    }
    else if (size >= 12 && memcmp(data, "ICC_PROFILE\0", 12) == 0)
    {
        if (size < 14 || !data[12] || data[12] > data[13] || (state->numIccPieces && data[13] != state->numIccPieces))
        {
            Fail(call, JpegDamaged);
        }
        const unsigned int index = data[12] - 1u;
        if (state->icc[index].bytes)
        {
            Fail(call, JpegDamaged);
        }
        const size_t pieceBytes = size - 14;
        if (data[13] > state->maxTraversalNodes || pieceBytes > state->maxIccBytes - state->totalIccBytes)
        {
            Fail(call, JpegResourceLimit);
        }
        state->icc[index].bytes = data + 14;
        state->icc[index].length = pieceBytes;
        state->numIccPieces = data[13];
        state->numIccPresent++;
        state->totalIccBytes += pieceBytes;
    }
    source->next_input_byte += length;
    source->bytes_in_buffer -= length;
    return TRUE;
}
static enum JpegReadResult Decode(struct JpegCall* call)
{
    struct jpeg_decompress_struct* const decoder = &call->decoder;
    struct JpegReadState* const state = call->state;
    if (setjmp(call->jump))
    {
        jpeg_destroy_decompress(decoder);
        return call->result;
    }
    decoder->err = jpeg_std_error(&call->errors);
    call->errors.error_exit = ErrorExit;
    call->errors.emit_message = Message;
    jpeg_create_decompress(decoder);
    call->progress.progress_monitor = Progress;
    decoder->progress = &call->progress;
    jpeg_mem_src(decoder, state->bytes, state->numBytes);
    jpeg_set_marker_processor(decoder, JPEG_APP0 + 1, ReadApplicationMarker);
    jpeg_set_marker_processor(decoder, JPEG_APP0 + 2, ReadApplicationMarker);
    if (jpeg_read_header(decoder, TRUE) != JPEG_HEADER_OK || decoder->image_width != state->width || decoder->image_height != state->height)
    {
        Fail(call, JpegDamaged);
    }
    if (decoder->data_precision != 8 || decoder->arith_code || (!decoder->progressive_mode && (decoder->Ss != 0 || decoder->Se != 63)) || (decoder->jpeg_color_space != JCS_GRAYSCALE && decoder->jpeg_color_space != JCS_RGB && decoder->jpeg_color_space != JCS_YCbCr))
    {
        Fail(call, JpegUnsupportedSamples);
    }
    state->isGray = decoder->jpeg_color_space == JCS_GRAYSCALE;
    decoder->out_color_space = state->isGray ? JCS_GRAYSCALE : JCS_EXT_RGBA;
    if (!jpeg_start_decompress(decoder) || decoder->output_width != state->width || decoder->output_height != state->height || decoder->output_components != (state->isGray ? 1 : 4))
    {
        Fail(call, JpegDamaged);
    }
    while (decoder->output_scanline < decoder->output_height)
    {
        JSAMPROW destination = state->pixels + (size_t)decoder->output_scanline * state->width * (state->isGray ? 1 : 4);
        Progress((j_common_ptr)decoder);
        if (jpeg_read_scanlines(decoder, &destination, 1) != 1)
        {
            Fail(call, JpegDamaged);
        }
    }
    if (!jpeg_finish_decompress(decoder))
    {
        Fail(call, JpegDamaged);
    }
    if (state->numIccPresent != state->numIccPieces || (state->numIccPieces && !state->totalIccBytes))
    {
        Fail(call, JpegDamaged);
    }
    if (state->exif.uncalibrated && !state->numIccPieces)
    {
        Fail(call, JpegUnsupportedColor);
    }
    if (decoder->src && decoder->src->bytes_in_buffer >= 2 && decoder->src->next_input_byte[0] == 0xff && decoder->src->next_input_byte[1] == 0xd8)
    {
        Fail(call, JpegUnsupportedCollection);
    }
    jpeg_destroy_decompress(decoder);
    return JpegOk;
}
enum JpegReadResult ReadJpegLeaf(struct JpegReadState* state)
{
    /* longjmp 不跨 C++ 析构；可变的 libjpeg 记录位于建立 setjmp 的栈帧之外。 */
    struct JpegCall call;
    memset(&call, 0, sizeof(call));
    call.state = state;
    return Decode(&call);
}
