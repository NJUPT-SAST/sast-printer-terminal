#include "printer_fonts.h"

#include <string.h>

LV_FONT_DECLARE(printer_font_14);
LV_FONT_DECLARE(printer_font_18);
LV_FONT_DECLARE(printer_font_24);
LV_FONT_DECLARE(printer_font_36);

enum { STRIKE_COUNT = 4, COMPLETE_STRIKE = 1 };

typedef struct {
    char magic[8];
    uint32_t length, index_bytes, index_crc, bitmap_crc;
} PackHeader;

typedef struct {
    uint32_t offset, count;
    int16_t height, baseline;
} Strike;

typedef struct {
    uint32_t point, bitmap;
    uint16_t advance;
    uint8_t width, height;
    int8_t x, y;
    uint16_t reserved;
} Glyph;

_Static_assert(sizeof(PackHeader) == 24, "Pack header layout");
_Static_assert(sizeof(Strike) == 12, "Font strike layout");
_Static_assert(sizeof(Glyph) == 16, "Glyph index layout");

typedef struct {
    uint8_t size, strike, fallback;
} FontView;

static const uint8_t strike_sizes[] = {14, 18, 24, 36};
static const FontView views[] = {
    {14, 0, 0}, {16, 1, 0}, {18, 1, 1}, {20, 1, 1}, {22, 2, 1}, {24, 2, 2}, {36, 3, 3},
};
static const lv_font_t *const fallbacks[] = {
    &printer_font_14, &printer_font_18, &printer_font_24, &printer_font_36,
};
static struct {
    lv_font_t fonts[sizeof(views) / sizeof(views[0])];
    const uint8_t *index;
    uint8_t *cache;
    uint32_t index_bytes, pack_bytes;
    uint32_t cached[PRINTER_FONTS_CACHE_SLOTS];
    PrinterFontsRead read;
    void *context;
} pack;

static uint32_t Crc32(const uint8_t *data, size_t length)
{
    static const uint32_t table[] = {
        0x00000000u, 0x1DB71064u, 0x3B6E20C8u, 0x26D930ACu,
        0x76DC4190u, 0x6B6B51F4u, 0x4DB26158u, 0x5005713Cu,
        0xEDB88320u, 0xF00F9344u, 0xD6D6A3E8u, 0xCB61B38Cu,
        0x9B64C2B0u, 0x86D3D2D4u, 0xA00AE278u, 0xBDBDF21Cu,
    };
    uint32_t crc = UINT32_MAX;
    for (size_t i = 0; i < length; ++i) {
        crc ^= data[i];
        crc = (crc >> 4) ^ table[crc & 15u];
        crc = (crc >> 4) ^ table[crc & 15u];
    }
    return ~crc;
}

static size_t BitmapBytes(const Glyph *glyph)
{
    return ((size_t)glyph->width * glyph->height + 3u) / 4u;
}

static bool ValidateIndex(const uint8_t *index, const PackHeader *header)
{
    const Strike *strikes = (const Strike *)index;
    const uint32_t first_bitmap = sizeof(*header) + header->index_bytes;
    uint32_t expected = STRIKE_COUNT * sizeof(Strike);
    for (unsigned i = 0; i < STRIKE_COUNT; ++i) {
        const Strike *strike = &strikes[i];
        if (strike->offset != expected || strike->count == 0 || strike->height <= 0 ||
            strike->baseline < 0 || strike->baseline >= strike->height ||
            strike->count > (header->index_bytes - expected) / sizeof(Glyph)) {
            return false;
        }
        const Glyph *glyphs = (const Glyph *)(index + expected);
        for (uint32_t j = 0; j < strike->count; ++j) {
            const Glyph *glyph = &glyphs[j];
            const size_t bitmap = BitmapBytes(glyph);
            if ((j != 0 && glyph->point <= glyphs[j - 1].point) ||
                glyph->bitmap < first_bitmap || glyph->bitmap > header->length ||
                bitmap > header->length - glyph->bitmap || bitmap > PRINTER_FONTS_SLOT_BYTES) {
                return false;
            }
        }
        expected += strike->count * sizeof(Glyph);
    }
    return expected == header->index_bytes;
}

static const Glyph *Lookup(const Strike *strike, uint32_t point)
{
    const Glyph *rows = (const Glyph *)(pack.index + strike->offset);
    uint32_t first = 0;
    uint32_t end = strike->count;
    while (first < end) {
        const uint32_t mid = first + (end - first) / 2u;
        if (rows[mid].point < point) {
            first = mid + 1u;
        } else {
            end = mid;
        }
    }
    return first < strike->count && rows[first].point == point ? &rows[first] : NULL;
}

static int Scale(int value, int target, int source)
{
    if (source == target) {
        return value;
    }
    const int scaled = value * target;
    const int half = source / 2;
    return (scaled < 0 ? scaled - half : scaled + half) / source;
}

static bool GlyphDescription(const lv_font_t *font, lv_font_glyph_dsc_t *dsc,
                             uint32_t point, uint32_t next)
{
    LV_UNUSED(next);
    const Strike *strikes = (const Strike *)pack.index;
    const FontView *view = &views[font - pack.fonts];
    unsigned strike = view->strike;
    const Glyph *glyph = Lookup(&strikes[strike], point);
    if (glyph == NULL && strike != COMPLETE_STRIKE) {
        strike = COMPLETE_STRIKE;
        glyph = Lookup(&strikes[strike], point);
    }
    if (glyph == NULL) {
        return false;
    }
    const int target = view->size;
    const int source = strike_sizes[strike];
    dsc->adv_w = (uint16_t)Scale(glyph->advance, target, source);
    dsc->box_w = (uint16_t)Scale(glyph->width, target, source);
    dsc->box_h = (uint16_t)Scale(glyph->height, target, source);
    dsc->ofs_x = (int16_t)Scale(glyph->x, target, source);
    dsc->ofs_y = (int16_t)Scale(glyph->y, target, source);
    dsc->format = LV_FONT_GLYPH_FORMAT_A2;
    dsc->gid.index = (uint32_t)((const uint8_t *)glyph - pack.index);
    return true;
}

static const uint8_t *FetchBitmap(const Glyph *glyph)
{
    const uint32_t offset = glyph->bitmap;
    const uint32_t slot = ((offset >> 3) ^ (offset >> 11)) % PRINTER_FONTS_CACHE_SLOTS;
    uint8_t *data = pack.cache + slot * PRINTER_FONTS_SLOT_BYTES;
    if (pack.cached[slot] != offset) {
        pack.cached[slot] = 0;
        if (!pack.read(pack.context, offset, data, BitmapBytes(glyph))) {
            return NULL;
        }
        pack.cached[slot] = offset;
    }
    return data;
}

static uint32_t Alpha(const uint8_t *bitmap, uint32_t pixel)
{
    return ((bitmap[pixel / 4u] >> (6u - 2u * (pixel % 4u))) & 3u) * 85u;
}

static uint32_t SamplePosition(int32_t position, uint32_t length)
{
    const int32_t end = (int32_t)(length - 1u) * 256;
    if (position <= 0) {
        return 0;
    }
    return position >= end ? (uint32_t)end : (uint32_t)position;
}

static void Resample(const uint8_t *bitmap, const Glyph *glyph, const lv_font_glyph_dsc_t *dsc,
                     uint8_t *row, uint32_t stride)
{
    const int32_t step_x = (int32_t)glyph->width * 256 / dsc->box_w;
    const int32_t step_y = (int32_t)glyph->height * 256 / dsc->box_h;
    int32_t py = step_y / 2 - 128;
    for (uint32_t y = 0; y < dsc->box_h; ++y, row += stride, py += step_y) {
        const uint32_t sy = SamplePosition(py, glyph->height);
        const uint32_t y0 = sy >> 8;
        const uint32_t y1 = y0 + (y0 + 1u < glyph->height);
        const uint32_t top = y0 * glyph->width;
        const uint32_t bottom = y1 * glyph->width;
        const uint32_t wy = sy & 255u;
        int32_t px = step_x / 2 - 128;
        for (uint32_t x = 0; x < dsc->box_w; ++x, px += step_x) {
            const uint32_t sx = SamplePosition(px, glyph->width);
            const uint32_t x0 = sx >> 8;
            const uint32_t x1 = x0 + (x0 + 1u < glyph->width);
            const uint32_t wx = sx & 255u;
            const uint32_t upper = Alpha(bitmap, top + x0) * (256u - wx) + Alpha(bitmap, top + x1) * wx;
            const uint32_t lower = Alpha(bitmap, bottom + x0) * (256u - wx) + Alpha(bitmap, bottom + x1) * wx;
            row[x] = (uint8_t)((upper * (256u - wy) + lower * wy + 32768u) >> 16);
        }
    }
}

static const void *GlyphBitmap(lv_font_glyph_dsc_t *dsc, lv_draw_buf_t *buffer)
{
    if (buffer == NULL || dsc->gid.index >= pack.index_bytes || dsc->box_w == 0 ||
        dsc->box_h == 0) {
        return NULL;
    }
    const Glyph *glyph = (const Glyph *)(pack.index + dsc->gid.index);
    const uint8_t *bitmap = FetchBitmap(glyph);
    if (bitmap == NULL) {
        return NULL;
    }
    uint8_t *row = buffer->data;
    const uint32_t stride = lv_draw_buf_width_to_stride(dsc->box_w, LV_COLOR_FORMAT_A8);
    if (dsc->box_w != glyph->width || dsc->box_h != glyph->height) {
        Resample(bitmap, glyph, dsc, row, stride);
        return buffer;
    }
    for (uint32_t y = 0; y < dsc->box_h; ++y, row += stride) {
        const uint32_t src_row = y * glyph->width;
        for (uint32_t x = 0; x < dsc->box_w; ++x) {
            row[x] = (uint8_t)Alpha(bitmap, src_row + x);
        }
    }
    return buffer;
}

bool PrinterFonts_Mount(PrinterFontsRead read, void *context, uint32_t capacity,
                        void *workspace, size_t workspace_bytes)
{
    PackHeader header;
    pack.pack_bytes = 0;
    if (read == NULL || workspace == NULL || ((uintptr_t)workspace & 3u) != 0 ||
        workspace_bytes < PRINTER_FONTS_WORKSPACE_BYTES || capacity < sizeof(header) ||
        !read(context, 0, &header, sizeof(header)) ||
        memcmp(header.magic, "SASTFNT1", sizeof(header.magic)) != 0 ||
        header.length > capacity || header.length < sizeof(header) ||
        header.index_bytes < STRIKE_COUNT * sizeof(Strike) ||
        header.index_bytes > PRINTER_FONTS_INDEX_BYTES ||
        header.index_bytes > header.length - sizeof(header) ||
        !read(context, sizeof(header), workspace, header.index_bytes) ||
        Crc32(workspace, header.index_bytes) != header.index_crc ||
        !ValidateIndex(workspace, &header)) {
        return false;
    }

    const Strike *strikes = workspace;
    pack.index = workspace;
    pack.index_bytes = header.index_bytes;
    pack.cache = (uint8_t *)workspace + PRINTER_FONTS_INDEX_BYTES;
    pack.read = read;
    pack.context = context;
    memset(pack.cached, 0, sizeof(pack.cached));
    for (unsigned i = 0; i < sizeof(views) / sizeof(views[0]); ++i) {
        const FontView *view = &views[i];
        const Strike *strike = &strikes[view->strike];
        const int source = strike_sizes[view->strike];
        pack.fonts[i] = (lv_font_t){
            .get_glyph_dsc = GlyphDescription,
            .get_glyph_bitmap = GlyphBitmap,
            .line_height = Scale(strike->height, view->size, source),
            .base_line = Scale(strike->baseline, view->size, source),
            .kerning = LV_FONT_KERNING_NONE,
            .fallback = fallbacks[view->fallback],
        };
    }
    pack.pack_bytes = header.length;
    return true;
}

const lv_font_t *PrinterFonts_Get(unsigned size)
{
    for (unsigned i = 0; i < sizeof(views) / sizeof(views[0]); ++i) {
        if (size == views[i].size) {
            return pack.pack_bytes != 0 ? &pack.fonts[i] : fallbacks[views[i].fallback];
        }
    }
    return fallbacks[COMPLETE_STRIKE];
}

uint32_t PrinterFonts_PackBytes(void)
{
    return pack.pack_bytes;
}

uint32_t PrinterFonts_CompleteGlyphs(void)
{
    return pack.pack_bytes != 0 ? ((const Strike *)pack.index)[COMPLETE_STRIKE].count : 0;
}
