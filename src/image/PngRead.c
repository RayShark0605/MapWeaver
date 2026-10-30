#include "PngRead.h"
#include <png.h>
#include <string.h>

static void PNGCBAPI OnError(png_structp png, png_const_charp message)
{
    (void)message;
    png_longjmp(png, 1);
}
static void PNGCBAPI OnWarning(png_structp png, png_const_charp message)
{
    (void)message;
    png_error(png, "PNG input warning");
}
static png_voidp PNGCBAPI Allocate(png_structp png, png_alloc_size_t numBytes)
{
    struct PngReadState* const state = (struct PngReadState*)png_get_mem_ptr(png);
    return state->Allocate(numBytes);
}
static void PNGCBAPI Free(png_structp png, png_voidp memory)
{
    struct PngReadState* const state = (struct PngReadState*)png_get_mem_ptr(png);
    state->Free(memory);
}
static void CheckStop(png_structp png, struct PngReadState* state)
{
    if (state->IsStopped(state->context))
    {
        state->failure = 4;
        png_error(png, "PNG work stopped");
    }
}
static void PNGCBAPI Read(png_structp png, png_bytep destination, png_size_t count)
{
    struct PngReadState* const state = (struct PngReadState*)png_get_io_ptr(png);
    CheckStop(png, state);
    if (count > state->numBytes - state->position)
    {
        png_error(png, "PNG input truncated");
    }
    memcpy(destination, state->bytes + state->position, count);
    state->position += count;
}
static int IsChunk(const png_unknown_chunkp chunk, const char* name)
{
    return memcmp(chunk->name, name, 4) == 0;
}
static int PNGCBAPI InspectMetadata(png_structp png, png_unknown_chunkp chunk)
{
    struct PngReadState* const state = (struct PngReadState*)png_get_user_chunk_ptr(png);
    unsigned int flag = 0;
    CheckStop(png, state);
    if (IsChunk(chunk, "acTL") || IsChunk(chunk, "fcTL") || IsChunk(chunk, "fdAT"))
    {
        state->failure = 2;
        png_error(png, "Animated PNG is outside the static input profile");
    }
    if (IsChunk(chunk, "cICP"))
    {
        flag = 1;
    }
    else if (IsChunk(chunk, "iCCP"))
    {
        flag = 2;
    }
    else if (IsChunk(chunk, "sRGB"))
    {
        flag = 4;
    }
    else if (IsChunk(chunk, "gAMA"))
    {
        flag = 8;
    }
    else if (IsChunk(chunk, "cHRM"))
    {
        flag = 16;
    }
    if (flag == 0)
    {
        return (chunk->name[0] & 32) != 0 ? 1 : -1;
    }
    if (state->phase != 0 || (state->colorFlags & flag) != 0)
    {
        png_error(png, "Misplaced or repeated PNG color declaration");
    }
    state->colorFlags |= flag;
    if ((flag == 1 && (chunk->size != 4 || chunk->data[2] != 0 || chunk->data[3] > 1)) || (flag == 4 && (chunk->size != 1 || chunk->data[0] > 3)) || (flag == 8 && (chunk->size != 4 || (chunk->data[0] | chunk->data[1] | chunk->data[2] | chunk->data[3]) == 0)) || (flag == 16 && chunk->size != 32))
    {
        png_error(png, "Invalid PNG color declaration");
    }
    if (flag == 1)
    {
        state->cicpIsSrgb = chunk->data[0] == 1 && chunk->data[1] == 13 && chunk->data[2] == 0 && chunk->data[3] == 1;
    }
    return 1;
}
int ReadPngLeaf(struct PngReadState* state, const size_t numChunkBytes)
{
    png_structp png;
    png_infop info;
    int numPasses;
    int pass;
    uint32_t row;
    int colorType;
    int bitDepth;
    static const png_byte metadata[] = {'c','I','C','P',0,'i','C','C','P',0,'s','R','G','B',0,'g','A','M','A',0,'c','H','R','M',0,'a','c','T','L',0,'f','c','T','L',0,'f','d','A','T',0};
    state->failure = 1;
    state->png = png_create_read_struct_2(PNG_LIBPNG_VER_STRING, state, OnError, OnWarning, state, Allocate, Free);
    if (state->png == NULL)
    {
        return 3;
    }
    png = (png_structp)state->png;
    if (setjmp(png_jmpbuf(png)) != 0)
    {
        png_destroy_read_struct(&state->png, &state->info, NULL);
        return state->failure;
    }
    state->info = png_create_info_struct(png);
    if (state->info == NULL)
    {
        state->failure = 3;
        png_error(png, "PNG metadata allocation failed");
    }
    info = (png_infop)state->info;
    png_set_read_fn(png, state, Read);
    png_set_crc_action(png, PNG_CRC_ERROR_QUIT, PNG_CRC_ERROR_QUIT);
    png_set_user_limits(png, state->width, state->height);
    png_set_chunk_malloc_max(png, numChunkBytes);
    png_set_keep_unknown_chunks(png, PNG_HANDLE_CHUNK_NEVER, NULL, 0);
    png_set_keep_unknown_chunks(png, PNG_HANDLE_CHUNK_ALWAYS, metadata, 8);
    png_set_read_user_chunk_fn(png, state, InspectMetadata);
    png_read_info(png, info);
    state->phase = 1;
    if (png_get_image_width(png, info) != state->width || png_get_image_height(png, info) != state->height)
    {
        png_error(png, "PNG dimensions do not match the request");
    }
    colorType = png_get_color_type(png, info);
    bitDepth = png_get_bit_depth(png, info);
    if (bitDepth > 8 || ((state->colorFlags & 1) != 0 ? !state->cicpIsSrgb : (state->colorFlags & 2) != 0 || ((state->colorFlags & 4) == 0 && (state->colorFlags & 24) != 0)))
    {
        state->failure = 2;
        png_error(png, "Unsupported PNG samples or effective color declaration");
    }
    state->assumedSrgb = (state->colorFlags & 5) == 0;
    if (colorType == PNG_COLOR_TYPE_PALETTE)
    {
        png_set_palette_to_rgb(png);
    }
    if (colorType == PNG_COLOR_TYPE_GRAY && bitDepth < 8)
    {
        png_set_expand_gray_1_2_4_to_8(png);
    }
    if (colorType == PNG_COLOR_TYPE_GRAY || colorType == PNG_COLOR_TYPE_GRAY_ALPHA)
    {
        png_set_gray_to_rgb(png);
    }
    if (png_get_valid(png, info, PNG_INFO_tRNS))
    {
        png_set_tRNS_to_alpha(png);
    }
    else if ((colorType & PNG_COLOR_MASK_ALPHA) == 0)
    {
        png_set_add_alpha(png, 255, PNG_FILLER_AFTER);
    }
    numPasses = png_set_interlace_handling(png);
    png_read_update_info(png, info);
    if (png_get_bit_depth(png, info) != 8 || png_get_channels(png, info) != 4 || png_get_rowbytes(png, info) != (png_size_t)state->width * 4)
    {
        png_error(png, "Unexpected PNG sample layout");
    }
    for (pass = 0; pass < numPasses; pass++)
    {
        for (row = 0; row < state->height; row++)
        {
            CheckStop(png, state);
            png_read_row(png, state->pixels + (size_t)row * state->width * 4, NULL);
        }
    }
    png_read_end(png, info);
    png_destroy_read_struct(&state->png, &state->info, NULL);
    return state->position == state->numBytes ? 0 : 1;
}
