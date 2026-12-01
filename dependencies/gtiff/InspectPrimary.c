#include "InspectPrimary.h"
#include <limits.h>
#include <string.h>

static uint32_t Read16(const uint8_t* data, int bigEndian)
{
    return bigEndian ? ((uint32_t)data[0] << 8) | data[1] : data[0] | ((uint32_t)data[1] << 8);
}
static uint32_t Read32(const uint8_t* data, int bigEndian)
{
    return bigEndian ? (Read16(data, 1) << 16) | Read16(data + 2, 1) : Read16(data, 0) | (Read16(data + 2, 0) << 16);
}
static uint32_t TypeSize(uint32_t code)
{
    switch (code)
    {
    case 1:
    case 2:
    case 6:
    case 7:
        return 1;
    case 3:
    case 8:
        return 2;
    case 4:
    case 9:
    case 11:
    case 13:
        return 4;
    case 5:
    case 10:
    case 12:
    case 16:
    case 17:
    case 18:
        return 8;
    default:
        return 0;
    }
}
static int Contains(size_t offset, uint64_t length, size_t size)
{
    return offset <= size && length <= size - offset;
}
static int UnsignedScalar(const uint8_t* value, uint32_t type, uint32_t count, int bigEndian, uint32_t* output)
{
    if (count != 1 || (type != 3 && type != 4))
    {
        return 0;
    }
    *output = type == 3 ? Read16(value, bigEndian) : Read32(value, bigEndian);
    return 1;
}
struct Segments
{
    const uint8_t* data;
    uint32_t count, type;
};
static uint32_t SegmentValue(const struct Segments* segments, uint32_t index, int bigEndian)
{
    return segments->type == 3 ? Read16(segments->data + 2 * (size_t)index, bigEndian) : Read32(segments->data + 4 * (size_t)index, bigEndian);
}
enum MapWeaverGtiffResult MapWeaverGtiffInspect(const uint8_t* bytes, size_t size, const struct MapWeaverGtiffRequest* request, struct MapWeaverGtiffEvidence* result)
{
    if (!bytes || size < 8 || !request || !result)
    {
        return MapWeaverGtiffInvalidImage;
    }
    result->bigEndian = bytes[0] == 'M' && bytes[1] == 'M';
    if (!result->bigEndian && (bytes[0] != 'I' || bytes[1] != 'I'))
    {
        return MapWeaverGtiffInvalidImage;
    }
    const int bigEndian = result->bigEndian;
    const uint32_t magic = Read16(bytes + 2, bigEndian);
    if (magic != 42)
    {
        return magic == 43 ? MapWeaverGtiffUnsupported : MapWeaverGtiffInvalidImage;
    }
    uint32_t next = Read32(bytes + 4, bigEndian);
    uint32_t visited[96], pending[96];
    unsigned numPending = 0;
    int subdirectory = 0;
    uint64_t totalValues = 0;
    unsigned directories = 0;
    if (!next)
    {
        return MapWeaverGtiffInvalidImage;
    }
    result->orientation = 1;
    result->photometric = -1;
    result->compression = 1;
    result->planarConfiguration = 1;
    for (unsigned band = 0; band < 4; band++)
    {
        result->bitsPerSample[band] = 1;
        result->sampleFormat[band] = 1;
    }
    if (size > request->maxInputBytes)
    {
        return MapWeaverGtiffExceeded;
    }
    while (next || numPending)
    {
        if (!next)
        {
            numPending--;
            next = pending[numPending];
            subdirectory = 1;
        }
        if (request->ShouldStop && request->ShouldStop(request->context, 0))
        {
            return MapWeaverGtiffStopped;
        }
        if (directories >= request->maxDirectories || directories >= sizeof(visited) / sizeof(visited[0]))
        {
            return MapWeaverGtiffExceeded;
        }
        for (unsigned i = 0; i < directories; i++)
        {
            if (visited[i] == next)
            {
                return MapWeaverGtiffInvalidImage;
            }
        }
        visited[directories] = next;
        if (next < 8 || !Contains(next, 2, size))
        {
            return MapWeaverGtiffInvalidImage;
        }
        const uint32_t entries = Read16(bytes + next, bigEndian);
        const size_t entryBytes = entries * 12u;
        if (!entries || !Contains(next, 2u + entryBytes + 4u, size))
        {
            return MapWeaverGtiffInvalidImage;
        }
        totalValues += entryBytes + 6u;
        if (totalValues > request->maxDirectoryValueBytes)
        {
            return MapWeaverGtiffExceeded;
        }
        int auxiliary = 0, hasScale = 0, hasTie = 0, hasMatrix = 0, hasKeys = 0;
        uint32_t bands = 1, bitsCount = 0, formatCount = 0;
        uint32_t directoryWidth = 0, directoryHeight = 0, directoryBands = 1, directoryDepth = 1, directoryPhoto = 0, tileWidth = 0, tileHeight = 0, stripRows = UINT32_MAX;
        struct Segments offsets = {0}, lengths = {0};
        for (uint32_t item = 0; item < entries; item++)
        {
            if (item % 128u == 0 && request->ShouldStop && request->ShouldStop(request->context, 0))
            {
                return MapWeaverGtiffStopped;
            }
            const uint8_t* const raw = bytes + next + 2 + 12u * item;
            const uint32_t code = Read16(raw, bigEndian), type = Read16(raw + 2, bigEndian), count = Read32(raw + 4, bigEndian);
            const uint32_t unit = TypeSize(type);
            if (!unit)
            {
                return MapWeaverGtiffUnsupported;
            }
            const uint64_t length = (uint64_t)count * unit;
            const size_t valueOffset = length <= 4 ? (size_t)(raw + 8 - bytes) : Read32(raw + 8, bigEndian);
            if (!Contains(valueOffset, length, size))
            {
                return MapWeaverGtiffInvalidImage;
            }
            totalValues += length;
            if (totalValues > request->maxDirectoryValueBytes)
            {
                return MapWeaverGtiffExceeded;
            }
            const uint8_t* const value = bytes + valueOffset;
            uint32_t scalar = 0;
            if (code == 330)
            {
                if ((type != 4 && type != 13) || !count)
                {
                    return MapWeaverGtiffInvalidImage;
                }
                if (count > sizeof(pending) / sizeof(pending[0]) - numPending || count > request->maxDirectories)
                {
                    return MapWeaverGtiffExceeded;
                }
                for (uint32_t child = 0; child < count; child++)
                {
                    const uint32_t location = Read32(value + (size_t)4 * child, bigEndian);
                    if (!location)
                    {
                        return MapWeaverGtiffInvalidImage;
                    }
                    pending[numPending++] = location;
                }
            }
            if (code == 42112)
            {
                result->xmlMetadataBytes += length;
            }
            if (code == 258 && type == 3 && count)
            {
                directoryDepth = Read16(value, bigEndian);
            }
            if ((code == 256 || code == 257 || code == 277 || code == 262 || code == 259 || code == 278 || code == 322 || code == 323) && UnsignedScalar(value, type, count, bigEndian, &scalar))
            {
                if (code == 256)
                {
                    directoryWidth = scalar;
                }
                if (code == 257)
                {
                    directoryHeight = scalar;
                }
                if (code == 277)
                {
                    directoryBands = scalar;
                }
                if (code == 262)
                {
                    directoryPhoto = scalar;
                }
                if (code == 259 && scalar == 7)
                {
                    result->mayNeedJpeg = 1;
                }
                if (code == 278)
                {
                    stripRows = scalar;
                }
                if (code == 322)
                {
                    tileWidth = scalar;
                }
                if (code == 323)
                {
                    tileHeight = scalar;
                }
            }
            if (code == 254 || code == 255)
            {
                if (!UnsignedScalar(value, type, count, bigEndian, &scalar))
                {
                    return MapWeaverGtiffInvalidImage;
                }
                auxiliary |= code == 254 ? ((scalar & 5u) != 0) : (scalar == 2);
                if (code == 254 && (scalar & 5u) == 4u)
                {
                    result->hasMaskDirectory = 1;
                }
            }
            if (directories)
            {
                continue;
            } /* 后续页面只确认目录和类型，不继承其 CRS、色彩、像元。 */
            if (code == 256 || code == 257 || code == 277 || code == 274)
            {
                if (!UnsignedScalar(value, type, count, bigEndian, &scalar) || !scalar)
                {
                    return MapWeaverGtiffInvalidImage;
                }
                if (code == 256 || code == 257)
                {
                    const int expected = code == 256 ? request->expectedWidth : request->expectedHeight;
                    if (expected && (uint32_t)expected != scalar)
                    {
                        return MapWeaverGtiffInvalidImage;
                    }
                    if (scalar > request->maxImageSide || scalar > INT_MAX)
                    {
                        return MapWeaverGtiffExceeded;
                    }
                }
                if (code == 277)
                {
                    if (scalar > 4)
                    {
                        return MapWeaverGtiffUnsupported;
                    }
                    bands = scalar;
                }
                if (code == 274)
                {
                    if (scalar > 8)
                    {
                        return MapWeaverGtiffInvalidImage;
                    }
                    result->orientation = (int)scalar;
                }
            }
            else if (code == 258 || code == 339 || code == 338)
            {
                if (type != 3 || !count || count > 4)
                {
                    return count > 4 ? MapWeaverGtiffUnsupported : MapWeaverGtiffInvalidImage;
                }
                if ((code == 258 && bitsCount) || (code == 339 && formatCount) || (code == 338 && result->numExtraSamples))
                {
                    return MapWeaverGtiffInvalidImage;
                }
                if (code == 258)
                {
                    bitsCount = count;
                }
                else if (code == 339)
                {
                    formatCount = count;
                }
                else
                {
                    result->numExtraSamples = (int)count;
                }
                int* const fields = code == 258 ? result->bitsPerSample : (code == 339 ? result->sampleFormat : result->extraSamples);
                for (uint32_t band = 0; band < count; band++)
                {
                    fields[band] = (int)Read16(value + 2u * band, bigEndian);
                }
                if (count == 1 && code != 338)
                {
                    for (unsigned band = 1; band < 4; band++)
                    {
                        fields[band] = fields[0];
                    }
                }
            }
            else if (code == 262 || code == 259 || code == 284)
            {
                if (!UnsignedScalar(value, type, count, bigEndian, &scalar) || scalar > INT_MAX)
                {
                    return MapWeaverGtiffInvalidImage;
                }
                if (code == 262)
                {
                    if (result->photometric >= 0)
                    {
                        return MapWeaverGtiffInvalidImage;
                    }
                    result->photometric = (int)scalar;
                }
                else if (code == 259)
                {
                    result->compression = (int)scalar;
                }
                else
                {
                    result->planarConfiguration = (int)scalar;
                }
            }
            else if (code == 273 || code == 279 || code == 324 || code == 325)
            {
                if (type != 3 && type != 4)
                {
                    return MapWeaverGtiffInvalidImage;
                }
                struct Segments* const target = code == 273 || code == 324 ? &offsets : &lengths;
                if (target->data || !count)
                {
                    return MapWeaverGtiffInvalidImage;
                }
                if ((uint64_t)count > request->maxBlocks && (uint64_t)(count - 1) / 4u >= request->maxBlocks)
                {
                    return MapWeaverGtiffExceeded;
                }
                target->count = count;
                target->data = value;
                target->type = type;
            }
            else if (code == 33550 || code == 33922 || code == 34264 || code == 33920 || (code >= 34735 && code <= 34737) || code == 50844)
            {
                result->hasGeoDeclaration = 1;
                if (code == 33550)
                {
                    result->hasUnknownGeoRegistration |= hasScale || type != 12 || count != 3;
                    hasScale = 1;
                }
                else if (code == 33922)
                {
                    result->hasUnknownGeoRegistration |= hasTie || type != 12 || !count || count % 6u != 0;
                    hasTie = 1;
                }
                else if (code == 34264)
                {
                    result->hasUnknownGeoRegistration |= hasMatrix || type != 12 || count != 16;
                    hasMatrix = 1;
                }
                else if (code == 33920 || code == 50844)
                {
                    result->hasUnknownGeoRegistration = 1;
                }
                else if (code == 34735)
                {
                    result->hasUnknownGeoRegistration |= hasKeys || type != 3 || count < 4;
                    hasKeys = 1;
                    if (type == 3 && count >= 4)
                    {
                        const uint32_t keyCount = Read16(value + 6, bigEndian);
                        if (Read16(value, bigEndian) != 1 || Read16(value + 2, bigEndian) != 1 || Read16(value + 4, bigEndian) > 1 || 4u + 4u * keyCount > count)
                        {
                            result->hasUnknownGeoRegistration = 1;
                        }
                    }
                }
            }
            else if (code == 34675)
            {
                if (type != 7 || count < 128 || result->iccBytes)
                {
                    return MapWeaverGtiffInvalidImage;
                }
                if (count > request->maxIccBytes)
                {
                    return MapWeaverGtiffExceeded;
                }
                result->iccOffset = valueOffset;
                result->iccBytes = count;
            }
            else if (code == 301 || code == 318 || code == 319)
            {
                result->hasOtherColorDeclaration = 1;
            }
            else if (code == 320)
            {
                if (type != 3 || !count || count % 3u)
                {
                    return MapWeaverGtiffInvalidImage;
                }
                result->palette16Offset = valueOffset;
                result->palette16Bytes = (size_t)length;
            }
        }
        if (directories == 0)
        {
            if (auxiliary)
            {
                return MapWeaverGtiffUnsupported;
            }
            if (!directoryWidth || !directoryHeight || !directoryBands || !stripRows || (tileWidth == 0) != (tileHeight == 0))
            {
                return MapWeaverGtiffInvalidImage;
            }
            result->width = (int)directoryWidth;
            result->height = (int)directoryHeight;
            result->bands = (int)directoryBands;
            result->declaredBlockWidth = tileWidth ? tileWidth : directoryWidth;
            result->declaredBlockHeight = tileHeight ? tileHeight : (stripRows < directoryHeight ? stripRows : directoryHeight);
            if ((bitsCount > 1 && bitsCount != bands) || (formatCount > 1 && formatCount != bands))
            {
                return MapWeaverGtiffInvalidImage;
            }
            const int photo = result->photometric;
            if (photo != 0 && photo != 1 && photo != 2 && photo != 3 && photo != 6)
            {
                return MapWeaverGtiffUnsupported;
            }
            const int baseBands = photo == 2 || photo == 6 ? 3 : 1;
            if (result->orientation != 1 || (result->planarConfiguration != 1 && result->planarConfiguration != 2) || (int)bands != baseBands + result->numExtraSamples ||
                result->numExtraSamples > 1 || (result->numExtraSamples && result->extraSamples[0] != 1 && result->extraSamples[0] != 2))
            {
                return MapWeaverGtiffUnsupported;
            }
            if (result->compression != 1 && result->compression != 5 && result->compression != 7 && result->compression != 8 && result->compression != 32946 && result->compression != 32773)
            {
                return MapWeaverGtiffUnsupported;
            }
            if (photo == 6 && (result->compression != 7 || bands != 3 || result->bitsPerSample[0] != 8))
            {
                return MapWeaverGtiffUnsupported;
            }
            for (uint32_t band = 0; band < bands; band++)
            {
                const int bits = result->bitsPerSample[band];
                if ((bits != 1 && bits != 2 && bits != 4 && bits != 8 && bits != 16) || bits != result->bitsPerSample[0] || result->sampleFormat[band] != 1)
                {
                    return MapWeaverGtiffUnsupported;
                }
            }
            if (photo == 3 && ((result->bitsPerSample[0] > 8) || result->palette16Bytes != 6u * (1u << result->bitsPerSample[0])))
            {
                return MapWeaverGtiffUnsupported;
            }
            if (result->hasOtherColorDeclaration)
            {
                return MapWeaverGtiffUnsupported;
            }
            if (!offsets.data || !lengths.data || offsets.count != lengths.count)
            {
                return MapWeaverGtiffInvalidImage;
            }
            for (uint32_t segment = 0; segment < offsets.count; segment++)
            {
                if (segment % 256u == 0 && request->ShouldStop && request->ShouldStop(request->context, 0))
                {
                    return MapWeaverGtiffStopped;
                }
                const uint32_t location = SegmentValue(&offsets, segment, bigEndian), length = SegmentValue(&lengths, segment, bigEndian);
                if (length > result->largestPrimaryStrile)
                {
                    result->largestPrimaryStrile = length;
                }
                if (!location && !length)
                {
                    return MapWeaverGtiffUnsupported;
                } /* 不把未存储的 TIFF 稀疏块冒充有效地图像元。 */
                if (!location || !length || !Contains(location, length, size))
                {
                    return MapWeaverGtiffInvalidImage;
                }
            }
            result->hasUnknownGeoRegistration |= (hasMatrix && (hasTie || hasScale)) || (hasScale && !hasTie);
        }
        else if (!auxiliary && !subdirectory)
        {
            result->primaryIsPreview = 1;
        }
        if (directories && (auxiliary || subdirectory))
        {
            if (directoryWidth > request->maxImageSide || directoryHeight > request->maxImageSide)
            {
                return MapWeaverGtiffExceeded;
            }
            if (!directoryBands || directoryBands > 4 || (directoryPhoto == 3 && directoryDepth > 8))
            {
                return MapWeaverGtiffUnsupported;
            }
        }
        next = Read32(bytes + next + 2 + entryBytes, bigEndian);
        directories++;
    }
    result->observedDirectories = directories;
    result->directoryValueBytes = totalValues;
    return MapWeaverGtiffOk;
}

enum MapWeaverGtiffResult MapWeaverGtiffPlanRead(const struct MapWeaverGtiffRequest* request, const uint8_t* bytes, size_t size, struct MapWeaverGtiffPlan* plan)
{
    if (!request || !plan)
    {
        return MapWeaverGtiffInvalidImage;
    }
    memset(plan, 0, sizeof(*plan));
    struct MapWeaverGtiffEvidence observed;
    memset(&observed, 0, sizeof(observed));
    const enum MapWeaverGtiffResult status = MapWeaverGtiffInspect(bytes, size, request, &observed);
    if (status != MapWeaverGtiffOk)
    {
        return status;
    }
    const unsigned sampleBytes = observed.bitsPerSample[0] > 8 ? 2u : 1u;
    const unsigned colorStride = (unsigned)observed.bands * sampleBytes;
    const uint64_t pixels = (uint64_t)observed.width * (uint64_t)observed.height;
    const uint64_t block = (uint64_t)observed.declaredBlockWidth * observed.declaredBlockHeight;
    const unsigned workingStride = (colorStride > 4u ? colorStride : 4u) + (observed.hasMaskDirectory ? 1u : 0u);
    if (pixels > UINT64_MAX / colorStride || block > UINT64_MAX / workingStride || observed.directoryValueBytes > (UINT64_MAX - (UINT64_C(1) << 32)) / 8 ||
        observed.xmlMetadataBytes > (UINT64_MAX - (UINT64_C(1) << 32) - 8 * observed.directoryValueBytes) / 128)
    {
        return MapWeaverGtiffExceeded;
    }
    plan->rawSampleBytes = pixels * colorStride;
    plan->maskBytes = observed.hasMaskDirectory ? pixels : 0;
    plan->hostPlaneUpperBound = block * sampleBytes;
    plan->datasetBlockAllowance = block * workingStride;
    plan->directoryValueBytes = observed.directoryValueBytes;
    plan->xmlMetadataBytes = observed.xmlMetadataBytes;
    plan->largestPrimaryStrile = observed.largestPrimaryStrile;
    plan->directories = observed.observedDirectories;
    plan->mayNeedJpeg = observed.mayNeedJpeg;
    plan->metadataAllowance = UINT64_C(32768) * (1 + plan->directories) + 8 * plan->directoryValueBytes + 128 * plan->xmlMetadataBytes;
    return MapWeaverGtiffOk;
}
