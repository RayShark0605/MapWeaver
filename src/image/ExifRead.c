#include "ExifRead.h"
#include <string.h>

static uint16_t ExifRead16(const unsigned char* bytes, int little)
{
    return (uint16_t)(little ? bytes[0] | ((uint16_t)bytes[1] << 8) : bytes[1] | ((uint16_t)bytes[0] << 8));
}
static uint32_t ExifRead32(const unsigned char* bytes, int little)
{
    return little ? (uint32_t)ExifRead16(bytes, 1) | ((uint32_t)ExifRead16(bytes + 2, 1) << 16) : ((uint32_t)ExifRead16(bytes, 0) << 16) | ExifRead16(bytes + 2, 0);
}
static enum MapExifResult VisitExifNode(uint32_t* visited, uint32_t limit, void* context, int (*isStopped)(void*))
{
    if (isStopped && isStopped(context))
    {
        return MapExifStopped;
    }
    if (*visited >= limit)
    {
        return MapExifResourceLimit;
    }
    (*visited)++;
    return MapExifOk;
}
static uint32_t FieldWidth(uint16_t type)
{
    static const unsigned char widths[] = {0, 1, 1, 2, 4, 8, 1, 1, 2, 4, 8, 4, 8, 4};
    return type < sizeof(widths) ? widths[type] : 0;
}
enum MapExifResult ReadMapWeaverExif(const unsigned char* bytes, size_t size, struct MapExifHints* hints, uint32_t* visited, uint32_t maxNodes, uint32_t maxDepth, void* context, int (*isStopped)(void*))
{
    if (!bytes || !hints || !visited || size < 8 || (memcmp(bytes, "II", 2) != 0 && memcmp(bytes, "MM", 2) != 0))
    {
        return MapExifDamaged;
    }
    const int little = bytes[0] == 'I';
    if (ExifRead16(bytes + 2, little) != 42)
    {
        return MapExifDamaged;
    }
    struct MapExifHints parsed = *hints;
    const uint32_t first = ExifRead32(bytes + 4, little);
    uint32_t offset = first;
    for (unsigned int directory = 0; directory < 2; directory++)
    {
        const enum MapExifResult node = VisitExifNode(visited, maxNodes, context, isStopped);
        if (node != MapExifOk || directory >= maxDepth)
        {
            return node == MapExifOk ? MapExifResourceLimit : node;
        }
        if (offset < 8 || offset > size - 2)
        {
            return MapExifDamaged;
        }
        const uint16_t count = ExifRead16(bytes + offset, little);
        if (size - offset < 6 || count > (size - offset - 6) / 12)
        {
            return MapExifDamaged;
        }
        uint32_t exif = 0;
        for (uint32_t index = 0; index < count; index++)
        {
            const enum MapExifResult entryStatus = VisitExifNode(visited, maxNodes, context, isStopped);
            if (entryStatus != MapExifOk)
            {
                return entryStatus;
            }
            const unsigned char* const entry = bytes + offset + 2 + (size_t)index * 12;
            const uint16_t tag = ExifRead16(entry, little);
            const uint16_t type = ExifRead16(entry + 2, little);
            const uint32_t items = ExifRead32(entry + 4, little);
            const uint32_t width = FieldWidth(type);
            if (width && items > 4u / width)
            {
                const uint32_t dataOffset = ExifRead32(entry + 8, little);
                if (dataOffset < 8 || dataOffset > size || items > (size - dataOffset) / width)
                {
                    return MapExifDamaged;
                }
            }
            if ((directory == 0 && tag == 0x0112) || tag == 0xa001)
            {
                const uint16_t value = ExifRead16(entry + 8, little);
                if (type != 3 || items != 1)
                {
                    return MapExifDamaged;
                }
                if (tag == 0x0112)
                {
                    if (value < 1 || value > 8 || (parsed.orientation && parsed.orientation != value))
                    {
                        return MapExifDamaged;
                    }
                    parsed.orientation = (unsigned char)value;
                }
                else if (value == 1)
                {
                    if (parsed.uncalibrated)
                    {
                        return MapExifDamaged;
                    }
                    parsed.explicitSrgb = 1;
                }
                else if (value == 0xffff)
                {
                    if (parsed.explicitSrgb)
                    {
                        return MapExifDamaged;
                    }
                    parsed.uncalibrated = 1;
                }
                else
                {
                    return MapExifUnsupportedColor;
                }
            }
            else if (directory == 0 && tag == 0x8769)
            {
                const uint32_t target = ExifRead32(entry + 8, little);
                if (type != 4 || items != 1 || exif || target < 8 || target == first || target > size - 2)
                {
                    return MapExifDamaged;
                }
                exif = target;
            }
        }
        /* 下一 IFD 可能描述缩略图；只核对内部地址，绝不把其中的方向或图像当成主图。 */
        const uint32_t next = ExifRead32(bytes + offset + 2 + (size_t)count * 12, little);
        if (next && (next < 8 || next > size - 2 || next == first || next == offset || next == exif))
        {
            return MapExifDamaged;
        }
        if (!exif)
        {
            break;
        }
        offset = exif;
    }
    *hints = parsed;
    return MapExifOk;
}
