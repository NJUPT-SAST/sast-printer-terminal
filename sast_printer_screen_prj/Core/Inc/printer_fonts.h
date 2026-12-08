#ifndef PRINTER_FONTS_H
#define PRINTER_FONTS_H

#include "lvgl.h"

#define PRINTER_FONTS_INDEX_BYTES (640u * 1024u)
#define PRINTER_FONTS_CACHE_SLOTS 128u
#define PRINTER_FONTS_SLOT_BYTES 512u
#define PRINTER_FONTS_WORKSPACE_BYTES \
    (PRINTER_FONTS_INDEX_BYTES + PRINTER_FONTS_CACHE_SLOTS * PRINTER_FONTS_SLOT_BYTES)

typedef bool (*PrinterFontsRead)(void *context, uint32_t offset, void *data, size_t bytes);

/* Workspace is aligned to four bytes and remains reserved while the UI is active. */
bool PrinterFonts_Mount(PrinterFontsRead read, void *context, uint32_t capacity,
                        void *workspace, size_t workspace_bytes);
const lv_font_t *PrinterFonts_Get(unsigned size);
uint32_t PrinterFonts_PackBytes(void);
uint32_t PrinterFonts_CompleteGlyphs(void);

#endif
