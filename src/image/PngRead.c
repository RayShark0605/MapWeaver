#include "PngRead.h"
#include <png.h>
#include <string.h>
#include <zlib.h>

static uint32_t ReadBigEndian(const unsigned char* bytes)
{
    return ((uint32_t)bytes[0] << 24) | ((uint32_t)bytes[1] << 16) | ((uint32_t)bytes[2] << 8) | bytes[3];
}
static int IsAnimationKind(const unsigned char* name)
{
    return memcmp(name, "acTL", 4) == 0 || memcmp(name, "fcTL", 4) == 0 || memcmp(name, "fdAT", 4) == 0;
}
/** 为未提交给 libpng 的动画块核验 CRC；即使一个 fdAT 很大也不整块分配，并保留取消切点。 */
static int CheckAnimationCrc(const struct PngReadState* state, const unsigned char* name, const size_t length)
{
    uLong checksum = crc32(0, Z_NULL, 0);
    size_t remaining = length + 4;
    const unsigned char* next = name;
    while (remaining)
    {
        const uInt count = (uInt)(remaining < 65536 ? remaining : 65536);
        if (state->IsStopped(state->context))
        {
            return 4;
        }
        checksum = crc32(checksum, next, count);
        next += count;
        remaining -= count;
    }
    return (uint32_t)checksum == ReadBigEndian(next) ? 0 : 1;
}
/** APNG 的后续帧不解压，但每条压缩流必须有实际数据、合法的 PNG zlib 首部和足够空间容纳尾校验。 */
static int HasFrameData(const int usesDefault, const size_t compressedSize, const unsigned char header[2])
{
    if (usesDefault)
    {
        return compressedSize > 0;
    }
    return compressedSize >= 8 && (header[0] & 15) == 8 && (header[0] >> 4) <= 7 && !(header[1] & 32) && ((header[0] * 256u + header[1]) % 31u) == 0;
}
/** 验证实际物理动画容器，不以播放或解码所有动画像素作为读取标准默认图的前提。
 * 普通 PNG 在首个 IDAT 返回原 libpng 路径；其后若出现孤立的动画块仍由 unknown 回调拒绝。 */
static int InspectAnimation(struct PngReadState* state)
{
    static const unsigned char signature[8] = {137, 80, 78, 71, 13, 10, 26, 10};
    size_t offset = sizeof(signature);
    uint32_t declaredFrames = 0, frames = 0;
    uint32_t remainingNodes = state->numTraversalNodes;
    uint64_t sequence = 0;
    int seenIdat = 0, idatClosed = 0, usesDefault = 0;
    size_t frameBytes = 0;
    unsigned char compressedHeader[2] = {0, 0};
    if (state->numBytes < offset || memcmp(state->bytes, signature, offset) != 0)
    {
        return 1;
    }
    while (offset < state->numBytes)
    {
        if (state->IsStopped(state->context))
        {
            return 4;
        }
        if (!remainingNodes)
        {
            if (declaredFrames || frames)
            {
                return 3;
            }
            // 未见动画时停止主动遍历，不让普通 PNG 的原解码路径新增节点门槛；
            // 若 libpng 稍后确实发现动画块，明确报告扫描预算不足，不接受为普通静态图。
            state->animationScanLimited = 1;
            return 0;
        }
        remainingNodes--;
        const size_t remaining = state->numBytes - offset;
        if (remaining < 12)
        {
            return 1;
        }
        const uint32_t length = ReadBigEndian(state->bytes + offset);
        if (length > 0x7fffffffu || length > remaining - 12)
        {
            return 1;
        }
        const unsigned char* const name = state->bytes + offset + 4;
        const unsigned char* const data = name + 4;
        if (offset == 8 && (memcmp(name, "IHDR", 4) != 0 || length != 13))
        {
            return 1;
        }
        offset += (size_t)length + 12;
        if (memcmp(name, "IDAT", 4) == 0)
        {
            if (!declaredFrames)
            {
                return frames ? 1 : 0;
            }
            if (idatClosed)
            {
                return 1;
            }
            seenIdat = 1;
            if (usesDefault)
            {
                frameBytes += length;
            }
            continue;
        }
        if (seenIdat)
        {
            idatClosed = 1;
        }
        if (memcmp(name, "IEND", 4) == 0)
        {
            if (offset != state->numBytes || length || !seenIdat || !declaredFrames || frames != declaredFrames || !HasFrameData(usesDefault, frameBytes, compressedHeader))
            {
                return 1;
            }
            state->isStaticPreview = 1;
            state->staticSpanEnd = sizeof(signature);
            return 0;
        }
        if (!IsAnimationKind(name))
        {
            continue;
        }
        if (memcmp(name, "acTL", 4) == 0)
        {
            if (seenIdat || declaredFrames || length != 8)
            {
                return 1;
            }
            declaredFrames = ReadBigEndian(data);
            if (declaredFrames == 0 || declaredFrames > 0x7fffffffu || ReadBigEndian(data + 4) > 0x7fffffffu)
            {
                return 1;
            }
        }
        else
        {
            const int frameControl = memcmp(name, "fcTL", 4) == 0;
            // acTL 和唯一的默认图 fcTL 都必须位于 IDAT 前，规范不规定这两个块本身的先后。
            if ((!declaredFrames && (!frameControl || seenIdat)) || length < 4 || ReadBigEndian(data) != sequence || sequence > 0x7fffffffu)
            {
                return 1;
            }
            sequence++;
            if (frameControl)
            {
                if (length != 26 || (declaredFrames && frames >= declaredFrames) || (frames && !HasFrameData(usesDefault, frameBytes, compressedHeader)))
                {
                    return 1;
                }
                const uint32_t width = ReadBigEndian(data + 4), height = ReadBigEndian(data + 8);
                const uint32_t x = ReadBigEndian(data + 12), y = ReadBigEndian(data + 16);
                if (!width || !height || width > state->width || height > state->height || x > state->width - width || y > state->height - height || data[24] > 2 || data[25] > 1)
                {
                    return 1;
                }
                usesDefault = !seenIdat;
                if (usesDefault && (x || y || width != state->width || height != state->height))
                {
                    return 1;
                }
                frames++;
                frameBytes = 0;
            }
            else
            {
                if (!seenIdat || !frames || usesDefault)
                {
                    return 1;
                }
                const size_t payload = length - 4;
                for (size_t index = 0; index < payload && frameBytes + index < 2; index++)
                {
                    compressedHeader[frameBytes + index] = data[4 + index];
                }
                frameBytes += payload;
            }
        }
        const int crcStatus = CheckAnimationCrc(state, name, length);
        if (crcStatus)
        {
            return crcStatus;
        }
    }
    return 1;
}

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
    if (state->isStaticPreview)
    {
        // 只送已验证的非动画块；IDAT、PLTE、色彩声明、IEND 与原 CRC 字节完全不改。
        while (count)
        {
            if (state->position == state->staticSpanEnd)
            {
                CheckStop(png, state);
                if (state->numBytes - state->position < 12)
                {
                    png_error(png, "PNG static stream truncated");
                }
                const unsigned char* const start = state->bytes + state->position;
                const uint32_t length = ReadBigEndian(start);
                if (length > state->numBytes - state->position - 12)
                {
                    png_error(png, "PNG static chunk overflows input");
                }
                state->staticSpanEnd += (size_t)length + 12;
                if (IsAnimationKind(start + 4))
                {
                    state->position = state->staticSpanEnd;
                    continue;
                }
            }
            const size_t available = state->staticSpanEnd - state->position;
            const size_t piece = count < available ? count : available;
            memcpy(destination, state->bytes + state->position, piece);
            state->position += piece;
            destination += piece;
            count -= piece;
        }
        return;
    }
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
static voidpf IccZAllocate(voidpf opaque, const uInt count, const uInt unit)
{
    struct PngReadState* const state = (struct PngReadState*)opaque;
    if (state->IsStopped(state->context) || (unit && (size_t)count > SIZE_MAX / unit))
    {
        return NULL;
    }
    return state->Allocate((size_t)count * unit);
}
static void IccZFree(voidpf opaque, voidpf memory)
{
    struct PngReadState* const state = (struct PngReadState*)opaque;
    if (memory != NULL)
    {
        state->Free(memory);
    }
}
// 元数据通过 unknown-chunk 入口保留物理来源、严格优先级和 CRC。只对实际生效的 iCCP 解压，
// 不整块盲目扩容：先取 128 字节 ICC 头，再以声明长度预留一次，有限步推进并验证真实结尾。
static int ReadEffectiveIcc(struct PngReadState* state, const size_t limit)
{
    z_stream stream;
    unsigned char header[128];
    unsigned char scratch = 0;
    size_t supplied = 0, produced = 0;
    int result = 1;
    memset(&stream, 0, sizeof(stream));
    stream.opaque = state;
    stream.zalloc = IccZAllocate;
    stream.zfree = IccZFree;
    const int initialized = inflateInit(&stream);
    if (initialized != Z_OK)
    {
        return state->IsStopped(state->context) ? 4 : initialized == Z_MEM_ERROR ? 3 : 1;
    }
    for (;;)
    {
        if (state->IsStopped(state->context))
        {
            result = 4;
            break;
        }
        if (stream.avail_in == 0 && supplied < state->numCompressedIcc)
        {
            const size_t remaining = state->numCompressedIcc - supplied;
            const uInt piece = (uInt)(remaining < 32768 ? remaining : 32768);
            stream.next_in = state->compressedIcc + supplied;
            stream.avail_in = piece;
            supplied += piece;
        }
        if (!state->icc && produced == sizeof(header))
        {
            const size_t length = ReadBigEndian(header);
            if (length < 132 || memcmp(header + 36, "acsp", 4) != 0)
            {
                break;
            }
            if (length > limit)
            {
                result = 3;
                break;
            }
            state->icc = (unsigned char*)state->Allocate(length);
            if (state->icc == NULL)
            {
                result = 3;
                break;
            }
            state->numIcc = length;
            memcpy(state->icc, header, sizeof(header));
        }
        const size_t capacity = state->icc ? state->numIcc : sizeof(header);
        const size_t room = capacity - produced;
        const uInt piece = (uInt)(room < 32768 ? room : 32768);
        stream.next_out = piece ? (state->icc ? state->icc : header) + produced : &scratch;
        stream.avail_out = piece ? piece : 1;
        const uInt beforeInput = stream.avail_in;
        const uInt beforeOutput = stream.avail_out;
        const int code = inflate(&stream, Z_NO_FLUSH);
        const size_t written = beforeOutput - stream.avail_out;
        if (written > room)
        {
            break;
        }
        produced += written;
        if (code == Z_STREAM_END)
        {
            result = state->icc && produced == state->numIcc && stream.avail_in == 0 && supplied == state->numCompressedIcc ? 0 : 1;
            break;
        }
        if (code != Z_OK || (beforeInput == stream.avail_in && !written))
        {
            result = code == Z_MEM_ERROR ? 3 : 1;
            break;
        }
    }
    inflateEnd(&stream);
    return state->IsStopped(state->context) ? 4 : result;
}
static int PNGCBAPI InspectMetadata(png_structp png, png_unknown_chunkp chunk)
{
    struct PngReadState* const state = (struct PngReadState*)png_get_user_chunk_ptr(png);
    unsigned int flag = 0;
    CheckStop(png, state);
    if (IsChunk(chunk, "acTL") || IsChunk(chunk, "fcTL") || IsChunk(chunk, "fdAT"))
    {
        if (state->animationScanLimited)
        {
            state->failure = 3;
            png_error(png, "APNG traversal budget exhausted");
        }
        png_error(png, "Animation chunk without an eligible animation control");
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
    if (state->phase != 0 || (chunk->location & PNG_HAVE_PLTE) != 0 || (state->colorFlags & flag) != 0)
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
        memcpy(state->cicp, chunk->data, sizeof(state->cicp));
        state->cicpIsSrgb = chunk->data[0] == 1 && chunk->data[1] == 13 && chunk->data[2] == 0 && chunk->data[3] == 1;
    }
    else if (flag == 2)
    {
        size_t length = 0;
        // iCCP 关键字遵循 PNG Latin-1 printable keyword 规范；不得记录原名称。
        while (length < chunk->size && length < 80 && chunk->data[length] != 0)
        {
            const unsigned int ch = chunk->data[length];
            if (ch < 32 || (ch > 126 && ch < 161) || (ch == 32 && (length == 0 || chunk->data[length-1] == 32)))
            {
                png_error(png, "Invalid iCCP keyword");
            }
            length++;
        }
        if (!length || length > 79 || chunk->data[length-1] == 32 || chunk->size < length + 3 || chunk->data[length] || chunk->data[length + 1])
        {
            png_error(png, "Invalid iCCP chunk header or compression method");
        }
        state->numCompressedIcc = chunk->size - length - 2;
        state->compressedIcc = (unsigned char*)state->Allocate(state->numCompressedIcc);
        if (state->compressedIcc == NULL)
        {
            state->failure = 3;
            png_error(png, "No storage for iCCP data");
        }
        memcpy(state->compressedIcc, chunk->data + length + 2, state->numCompressedIcc);
    }
    else if (flag == 8)
    {
        state->imageGamma = ReadBigEndian(chunk->data);
    }
    else if (flag == 16)
    {
        for (size_t index = 0; index < 8; index++)
        {
            state->chromaticities[index] = ReadBigEndian(chunk->data + 4 * index);
        }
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
    const int inputStatus = InspectAnimation(state);
    if (inputStatus)
    {
        return inputStatus;
    }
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
    // 压缩正文的上界受整个实际 HTTP 图像字节和账本约束；numChunkBytes 是解压后的 ICC 域，不能混作压缩长度。
    png_set_chunk_malloc_max(png, state->numBytes);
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
    state->effectiveIcc = (state->colorFlags & 3) == 2;
    state->sourceIsGray = colorType == PNG_COLOR_TYPE_GRAY || colorType == PNG_COLOR_TYPE_GRAY_ALPHA;
    state->outputDepth = bitDepth == 16 ? 16 : 8;
    state->effectiveSdr = (state->colorFlags & 1) ? !state->cicpIsSrgb : (state->colorFlags & 7) == 0 && (state->colorFlags & 24) != 0;
    if (state->effectiveSdr)
    {
        const int cicp = (state->colorFlags & 1) != 0;
        const int graphicsRgb = (state->cicp[0] == 1 || state->cicp[0] == 9 || state->cicp[0] == 12) && (state->cicp[1] == 8 || state->cicp[1] == 13) && state->cicp[3] == 1;
        // cICP 最高，不能退回 ICC/sRGB。RGB 的 gAMA 或 cHRM 单独不足以定义全色空间；灰度可只以 gAMA 解释相对中性亮度。
        if (cicp ? !graphicsRgb : !(state->colorFlags & 8) || (!(state->colorFlags & 16) && !state->sourceIsGray))
        {
            state->failure = 2;
            png_error(png, "Unsupported or incomplete effective PNG color declaration");
        }
    }
    state->assumedSrgb = state->colorFlags == 0;
    if (state->effectiveIcc)
    {
        const int code = ReadEffectiveIcc(state, numChunkBytes);
        if (code != 0)
        {
            state->failure = code;
            png_error(png, "Cannot read the effective bounded iCCP profile");
        }
    }
    if (state->compressedIcc != NULL)
    {
        state->Free(state->compressedIcc);
        state->compressedIcc = NULL;
    }
    if (bitDepth == 16)
    {
        const uint16_t one = 1;
        if (*(const unsigned char*)&one)
        {
            png_set_swap(png);
        }
        if ((uint64_t)state->width * state->height > SIZE_MAX / 8)
        {
            state->failure = 3;
            png_error(png, "16-bit PNG sample plane too large");
        }
        state->widePixels = (unsigned char*)state->Allocate((size_t)state->width * state->height * 8);
        if (state->widePixels == NULL)
        {
            state->failure = 3;
            png_error(png, "No storage for 16-bit PNG samples");
        }
        memset(state->widePixels, 0, (size_t)state->width * state->height * 8);
    }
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
        png_set_add_alpha(png, bitDepth == 16 ? 65535 : 255, PNG_FILLER_AFTER);
    }
    numPasses = png_set_interlace_handling(png);
    png_read_update_info(png, info);
    const size_t stride = (size_t)state->width * (bitDepth == 16 ? 8u : 4u);
    if ((unsigned int)png_get_bit_depth(png, info) != state->outputDepth || png_get_channels(png, info) != 4 || png_get_rowbytes(png, info) != stride)
    {
        png_error(png, "Unexpected PNG sample layout");
    }
    for (pass = 0; pass < numPasses; pass++)
    {
        for (row = 0; row < state->height; row++)
        {
            CheckStop(png, state);
            png_read_row(png, (state->widePixels ? state->widePixels : state->pixels) + (size_t)row * stride, NULL);
        }
    }
    png_read_end(png, info);
    png_destroy_read_struct(&state->png, &state->info, NULL);
    return state->position == state->numBytes ? 0 : 1;
}
