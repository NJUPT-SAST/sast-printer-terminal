#include "printer_ui.h"
#ifdef STM32_OTA
#include "stm32_ota.h"
#endif
#include "printer_fonts.h"
#include "printer_link.h"
#include "printer_ui_mock.h"

#include <stdio.h>
#include <string.h>


enum {
    BG = 0xF4F6FA, WHITE = 0xFFFFFF, NAV = 0x172B49, NAV_MUTED = 0xC6D4E7,
    BLUE = 0x2563EB, TEXT = 0x1E293B, MUTED = 0x64748B, GREEN = 0x15803D,
    AMBER = 0xA75A07, RED = 0xDC2626, RULE = 0xE5EAF1,
    PALE_BLUE = 0xECF3FF, PALE_GREEN = 0xE8F7EE, PALE_ORANGE = 0xFFF2E2,
    PALE_RED = 0xFEF0F0, PALE_GRAY = 0xEFF2F6,
    SCREEN_W = 850, SCREEN_H = 478, SIDE_W = 88, CONTENT_W = 730, CONTENT_H = 390,
    HOME_STATUS_W = 248, PRINTER_SWITCH_H = 200,
};

extern const lv_image_dsc_t printer_art_hp;
extern const lv_image_dsc_t printer_art_epson;

typedef enum { BLACK_WHITE, COLOR, PRINTER_COUNT } PrinterIndex;
typedef struct {
    const char *id;
    const char *name;
    const char *model;
    const lv_image_dsc_t *art;
} PrinterChoice;

static const PrinterChoice printers[PRINTER_COUNT] = {
    [BLACK_WHITE] = {"sast-printer", "黑白打印机", "HP M1136", &printer_art_hp},
    [COLOR] = {"sast-color-printer", "彩色打印机", "Epson L1110", &printer_art_epson},
};

typedef enum { HOME, QUEUE, STATUS, REPORT, SETTINGS, DUPLEX, REPORT_RESULT } Page;
typedef enum { FILTER_ALL, FILTER_PRINTING, FILTER_WAITING, FILTER_ERROR } QueueFilter;
typedef enum {
    SET_NETWORK, SET_SERVER, SET_BINDING, SET_DISPLAY, SET_SOUND, SET_PRIVACY,
    SET_ABOUT, SET_OTA, SET_DIAGNOSTIC, SET_SCENARIO
} SettingsTab;

#ifndef PRINTER_UI_START_PREVIEW
#define PRINTER_UI_START_PREVIEW PREVIEW_NORMAL
#endif

static const char *const page_titles[] = {
    "首页概览", "打印队列", "设备状态", "问题上报", "管理员设置", "双面续打", "上报结果"
};
static const char *const report_types[] = {
    "打印机卡纸", "缺纸", "耗材问题", "打印质量问题", "连接异常", "其他问题"
};
static const char *const settings_titles[] = {
    "网络配置", "服务器配置", "打印机绑定", "屏幕设置", "声音设置", "隐私设置",
    "系统信息", "固件升级", "网络诊断", "演示场景"
};

static struct {
    lv_obj_t *screen, *content, *title, *wifi, *server, *notice;
    lv_obj_t *wifi_icon, *server_icon, *other_notice;
    lv_obj_t *nav[5];
    lv_obj_t *overlay, *keyboard, *toast, *countdown, *pin_label;
    Page page;
    QueueFilter filter;
    SettingsTab setting;
    PrinterMock preview[PRINTER_COUNT];
    PrinterMock *mock;
    PrinterIndex selected_printer;
    uint16_t last_duplex[PRINTER_COUNT];
    uint32_t last_countdown, toast_until;
    unsigned report_type, submitted_report_type, pin_size, brightness, sleep_minutes;
    bool unlocked, sound, private_names, live;
    uint32_t link_revision;
    char pin[9], description[121], ssid[25], wifi_password[64], server_url[81], printer_id[33];
} ui;

static void ShowPage(Page page);
static void ShowPageEvent(lv_event_t *event);
static void ActionEvent(lv_event_t *event);

static lv_obj_t *Box(lv_obj_t *parent, int x, int y, int w, int h, uint32_t color,
                     int radius, uint32_t border)
{
    lv_obj_t *obj = lv_obj_create(parent);
    lv_obj_remove_style_all(obj);
    lv_obj_remove_flag(obj, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_pos(obj, x, y);
    lv_obj_set_size(obj, w, h);
    lv_obj_set_style_bg_color(obj, lv_color_hex(color), 0);
    lv_obj_set_style_bg_opa(obj, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(obj, radius, 0);
    if (border != 0) {
        lv_obj_set_style_border_color(obj, lv_color_hex(border), 0);
        lv_obj_set_style_border_width(obj, 1, 0);
        lv_obj_set_style_border_post(obj, true, 0);
    }
    return obj;
}

static lv_obj_t *Card(lv_obj_t *parent, int x, int y, int w, int h)
{
    return Box(parent, x, y, w, h, WHITE, 12, RULE);
}

static lv_obj_t *Text(lv_obj_t *parent, int x, int y, int w, const lv_font_t *font,
                      uint32_t color, const char *text)
{
    lv_obj_t *label = lv_label_create(parent);
    lv_obj_set_pos(label, x, y);
    lv_obj_set_style_text_font(label, font, 0);
    lv_obj_set_style_text_color(label, lv_color_hex(color), 0);
    if (w > 0) {
        lv_obj_set_width(label, w);
    }
    lv_label_set_text(label, text);
    return label;
}

static lv_obj_t *MidText(lv_obj_t *parent, int x, int center_y, int w, unsigned size,
                        uint32_t color, const char *text)
{
    const lv_font_t *font = PrinterFonts_Get(size);
    return Text(parent, x, center_y - font->line_height / 2, w, font, color, text);
}

static lv_obj_t *SingleLine(lv_obj_t *parent, int x, int y, int w,
                            const lv_font_t *font, uint32_t color, const char *value)
{
    lv_obj_t *label = Text(parent, x, y, w, font, color, value);
    lv_obj_set_height(label, font->line_height);
    lv_label_set_long_mode(label, LV_LABEL_LONG_MODE_DOTS);
    return label;
}

static void Rule(lv_obj_t *parent, int x, int y, int w)
{
    Box(parent, x, y, w, 1, RULE, 0, 0);
}

static lv_obj_t *Hit(lv_obj_t *parent, int x, int y, int w, int h, uint32_t fill,
                     uint32_t border, lv_event_cb_t callback, uintptr_t arg)
{
    lv_obj_t *button = Box(parent, x, y, w, h, fill, 10, border);
    lv_obj_add_flag(button, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(button, lv_color_hex(PALE_BLUE), LV_STATE_PRESSED);
    lv_obj_set_style_bg_color(button, lv_color_hex(PALE_GRAY), LV_STATE_DISABLED);
    if (callback != NULL) {
        lv_obj_add_event_cb(button, callback, LV_EVENT_CLICKED, (void *)arg);
    }
    return button;
}

static lv_obj_t *Button(lv_obj_t *parent, int x, int y, int w, int h, uint32_t fill,
                        uint32_t ink, const char *caption, lv_event_cb_t callback,
                        uintptr_t arg)
{
    lv_obj_t *button = Hit(parent, x, y, w, h, fill, fill == WHITE ? RULE : 0,
                          callback, arg);
    lv_obj_t *label = Text(button, 0, 0, 0, PrinterFonts_Get(20), ink, caption);
    lv_obj_center(label);
    if (ink == WHITE) {
        lv_obj_set_style_bg_color(button, lv_color_hex(fill == RED ? 0xB91C1C : 0x1D4ED8),
                                  LV_STATE_PRESSED);
    }
    return button;
}

static void DisableButton(lv_obj_t *button)
{
    lv_obj_add_state(button, LV_STATE_DISABLED);
    lv_obj_set_style_text_color(lv_obj_get_child(button, 0), lv_color_hex(MUTED), 0);
}

static lv_obj_t *Icon(lv_obj_t *parent, int center_x, int center_y, bool large,
                      uint32_t color, const char *icon)
{
    const lv_font_t *font = large ? &lv_font_montserrat_24 : &lv_font_montserrat_14;
    /* LV_SYMBOL glyphs are three-byte UTF-8. Center the visible glyph, not its line box. */
    const uint32_t point = (((uint32_t)(uint8_t)icon[0] & 0x0Fu) << 12) |
                           (((uint32_t)(uint8_t)icon[1] & 0x3Fu) << 6) |
                           ((uint32_t)(uint8_t)icon[2] & 0x3Fu);
    lv_font_glyph_dsc_t glyph;
    if (!lv_font_get_glyph_dsc(font, &glyph, point, 0)) {
        return Text(parent, center_x - 8, center_y - font->line_height / 2, 0,
                    font, color, icon);
    }
    const int ink_mid_y = font->line_height - font->base_line - glyph.ofs_y - glyph.box_h / 2;
    return Text(parent, center_x - glyph.ofs_x - glyph.box_w / 2, center_y - ink_mid_y,
                0, font, color, icon);
}

static void SetButtonFont(lv_obj_t *button, unsigned size)
{
    lv_obj_set_style_text_font(lv_obj_get_child(button, 0), PrinterFonts_Get(size), 0);
}

static void PrinterIcon(lv_obj_t *parent, int x, int y, bool hero, uint32_t ink)
{
    const int k = hero ? 2 : 1;
    lv_obj_t *paper = Box(parent, x + 7*k, y, 21*k, 17*k, WHITE, 3*k, ink);
    lv_obj_t *base = Box(parent, x, y + 10*k, 35*k, 20*k, hero ? 0xF8FAFC : NAV, 4*k, ink);
    lv_obj_t *tray = Box(parent, x + 7*k, y + 22*k, 21*k, 13*k, hero ? 0xD1FAE5 : WHITE, 2*k, ink);
    lv_obj_set_style_border_width(paper, k, 0);
    lv_obj_set_style_border_width(base, k, 0);
    lv_obj_set_style_border_width(tray, k, 0);
    Box(parent, x + 25*k,y + 15*k,  4*k,  3*k, hero ? GREEN : WHITE, 2*k, 0);
}

static bool IsOnline(void)
{
    return ui.live ? PrinterLink_Get()->server_online : PrinterMock_IsOnline(ui.mock);
}

static const char *LiveLinkStatus(const PrinterLinkSnapshot *link)
{
    if (!link->bridge_online) {
        return "ESP32 未连接";
    }
    if (!link->wifi_connected) {
        return "Wi-Fi 未连接";
    }
    return link->server_online ? "GoPrint 在线" : "等待 GoPrint";
}

static const char *LivePrinterMessage(const PrinterLinkSnapshot *link)
{
    if (!link->server_online) {
        return LiveLinkStatus(link);
    }
    switch (link->result) {
        case PRINTER_LINK_AUTH_REQUIRED: return "设备授权失败";
        case PRINTER_LINK_UNBOUND: return "请先绑定打印机";
        case PRINTER_LINK_UNAVAILABLE: return "打印机或 CUPS 不可用";
        case PRINTER_LINK_UNSUPPORTED: return "状态接口不可用";
        case PRINTER_LINK_BAD_RESPONSE: return "状态响应异常";
        case PRINTER_LINK_SERVER_ERROR: return "服务端查询失败";
        default: return "等待打印机状态";
    }
}

static void LivePrinterState(const PrinterLinkSnapshot *link, const char **state, const char **message,
                             uint32_t *ink, uint32_t *fill)
{
    switch (link->printer_valid ? link->state : PRINTER_UNKNOWN) {
        case PRINTER_IDLE:
            *state = "空闲"; *message = "当前没有打印动作"; *ink = GREEN; *fill = PALE_GREEN;
            break;
        case PRINTER_PROCESSING:
            *state = "打印中"; *message = "打印机正在处理任务"; *ink = BLUE; *fill = PALE_BLUE;
            break;
        case PRINTER_STOPPED:
            *state = "已停止"; *message = "请检查打印机"; *ink = RED; *fill = PALE_RED;
            break;
        default:
            *state = "未知"; *message = LivePrinterMessage(link); *ink = MUTED; *fill = PALE_GRAY;
            break;
    }
}

static bool DuplexEnabled(void)
{
    return IsOnline() && ui.mock->preview != PREVIEW_STOPPED &&
           ui.mock->action == MOCK_NONE && PrinterMock_Remaining(ui.mock, lv_tick_get()) != 0;
}

static void PrinterState(const char **title, const char **description, uint32_t *color,
                         uint32_t *background)
{
    if (ui.mock->preview == PREVIEW_STOPPED) {
        *title = "已停止"; *description = "请检查进纸通道";
        *color = RED; *background = PALE_RED;
    } else if (!IsOnline()) {
        *title = "不可用"; *description = "无法获取当前状态";
        *color = RED; *background = PALE_RED;
    } else if (ui.mock->duplex_id != 0) {
        *title = "待翻面"; *description = "请完成双面续打";
        *color = AMBER; *background = PALE_ORANGE;
    } else {
        *title = "打印中"; *description = "可接收新的任务";
        *color = BLUE; *background = PALE_GREEN;
    }
}

static void SafeFilename(char *out, size_t capacity, const char *name)
{
    size_t used = 0;
    while (*name != '\0' && used + 1 < capacity) {
        const unsigned char *bytes = (const unsigned char *)name;
        const uint8_t lead = bytes[0];
        size_t length = lead < 0x80 ? 1 : lead >= 0xC2 && lead <= 0xDF ? 2 :
                        lead >= 0xE0 && lead <= 0xEF ? 3 : lead >= 0xF0 && lead <= 0xF4 ? 4 : 0;
        uint32_t point = lead & (length == 1 ? 0x7Fu : length == 2 ? 0x1Fu :
                                 length == 3 ? 0x0Fu : 0x07u);
        for (size_t i = 1; i < length; ++i) {
            if ((bytes[i] & 0xC0u) != 0x80u) {
                length = 0;
                break;
            }
            point = (point << 6) | (bytes[i] & 0x3Fu);
        }
        lv_font_glyph_dsc_t glyph;
        if (length == 0 || point < 0x20 || point == 0x7f ||
            !lv_font_get_glyph_dsc(PrinterFonts_Get(18), &glyph, point, 0) || glyph.is_placeholder) {
            out[used++] = '?';
        } else if (used + length < capacity) {
            memcpy(out + used, name, length);
            used += length;
        } else {
            break;
        }
        name += length ? length : 1;
    }
    out[used] = '\0';
}

static void CloseKeyboard(void)
{
    if (ui.keyboard != NULL) {
        lv_obj_delete(ui.keyboard);
        ui.keyboard = NULL;
    }
}

static void CloseDialog(void)
{
    if (ui.overlay != NULL) {
        lv_obj_delete(ui.overlay);
        ui.overlay = NULL;
    }
}

static void CloseEvent(lv_event_t *event)
{
    LV_UNUSED(event);
    CloseDialog();
}

static lv_obj_t *Dialog(const char *title, int height)
{
    CloseDialog();
    ui.overlay = Box(ui.screen, 0, 0, SCREEN_W, SCREEN_H, NAV, 0, 0);
    lv_obj_add_flag(ui.overlay, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_opa(ui.overlay, LV_OPA_50, 0);
    lv_obj_t *card = Card(ui.overlay, 165, (SCREEN_H - height) / 2, 520, height);
    Text(card, 20, 17, 402, PrinterFonts_Get(24), TEXT, title);
    Button(card, 446, 6, 64, 56, WHITE, MUTED, "关闭", CloseEvent, 0);
    return card;
}

static void Toast(const char *message, bool alert)
{
    if (ui.toast != NULL) {
        lv_obj_delete(ui.toast);
    }
    ui.toast = Box(ui.screen, 226, 389, 400, 57, alert ? RED : NAV, 12, 0);
    lv_obj_t *text = Text(ui.toast, 0, 0, 376, PrinterFonts_Get(18), WHITE, message);
    lv_obj_set_style_text_align(text, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_center(text);
    ui.toast_until = lv_tick_get() + 2200u;
}

static void DetailsEvent(lv_event_t *event)
{
    const PrinterJob *job = lv_event_get_user_data(event);
    if (job->status == JOB_DUPLEX && job->id == ui.mock->duplex_id) {
        ShowPage(DUPLEX);
        return;
    }
    lv_obj_t *card = Dialog("任务详情", 300);
    lv_obj_t *body = Box(card, 20, 69, 480, 132, BG, 10, RULE);
    lv_obj_add_flag(body, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_scroll_dir(body, LV_DIR_VER);
    char filename[256];
    SafeFilename(filename, sizeof(filename), ui.private_names ? "文件名已隐藏" : job->name);
    Text(body, 12, 12, 451, PrinterFonts_Get(20), TEXT, filename);
    lv_obj_t *metadata = Text(card, 20, 221, 480, PrinterFonts_Get(18), MUTED, "");
    lv_label_set_text_fmt(metadata, "任务 #%u  ·  %u 页  ·  提交于 %s",
                          (unsigned)job->id, (unsigned)job->pages, job->time);
    const char *const status[] = {"正在打印", "等待打印", "等待人工翻面", "任务异常"};
    Text(card, 20, 254, 480, PrinterFonts_Get(18), MUTED, status[job->status]);
}

static void JobRow(lv_obj_t *parent, int x, int y, int w, int h, const PrinterJob *job)
{
    const char *const captions[] = {"打印中", "等待中", "待翻面", "异常"};
    const uint32_t ink[] = {WHITE, MUTED, AMBER, RED};
    const uint32_t fills[] = {BLUE, PALE_GRAY, 0xFDE4C2, PALE_RED};
    const uint32_t bg = job->status == JOB_PRINTING ? PALE_BLUE :
                        job->status == JOB_DUPLEX ? PALE_ORANGE : WHITE;
    lv_obj_t *row = Hit(parent, x, y, w, h, bg, RULE, DetailsEvent, (uintptr_t)job);
    const char *ext = strrchr(job->name, '.');
    const bool pdf = ext != NULL && strcmp(ext, ".pdf") == 0;
    const char *file_type = pdf ? "PDF" : ext != NULL && strcmp(ext, ".docx") == 0 ? "DOCX" : "文件";
    Icon(row, 33, h/2 - 10, true, 0x94A3B8, LV_SYMBOL_FILE);
    lv_obj_t *tab = Box(row, 8, h/2 + 4, 50, 23, pdf ? RED : BLUE, 5, 0);
    lv_obj_center(Text(tab, 0, 0, 0, PrinterFonts_Get(18), WHITE, file_type));

    char filename[256];
    SafeFilename(filename, sizeof(filename), ui.private_names ? "文件名已隐藏" : job->name);
    SingleLine(row, 66, h/2 - 26, w - 185, PrinterFonts_Get(22), TEXT, filename);
    lv_obj_t *meta = MidText(row, 66, h/2 + 15, w - 185, 18, MUTED, "");
    lv_label_set_text_fmt(meta, "#%u  ·  %u 页  ·  %s", (unsigned)job->id,
                          (unsigned)job->pages, job->time);

    lv_obj_t *badge = Box(row, w - 109, h/2 - 17, 96, 34, fills[job->status], 16, 0);
    Icon(badge, 16, 16, false, ink[job->status],
         job->status == JOB_PRINTING ? LV_SYMBOL_PLAY :
         job->status == JOB_WAITING ? LV_SYMBOL_MINUS : LV_SYMBOL_WARNING);
    lv_obj_t *caption = MidText(badge, 27, 17, 62, 18, ink[job->status], captions[job->status]);
    lv_obj_set_style_text_align(caption, LV_TEXT_ALIGN_CENTER, 0);
}

static void StatLine(lv_obj_t *parent, int y, const char *icon, const char *label,
                     const char *value, uint32_t ink)
{
    Rule(parent, 16, y, 216);
    Icon(parent, 26, y + 17, false, MUTED, icon);
    MidText(parent, 43, y + 17, 93, 18, MUTED, label);
    lv_obj_t *right = MidText(parent, 138, y + 17, 94, 20, ink, value);
    lv_obj_set_style_text_align(right, LV_TEXT_ALIGN_RIGHT, 0);
}

static const PrinterChoice *ActivePrinter(void)
{
    if (!ui.live) {
        return &printers[ui.selected_printer];
    }
    const char *id = PrinterLink_Get()->printer_id;
    for (unsigned i = 0; i < PRINTER_COUNT; ++i) {
        if (strcmp(id, printers[i].id) == 0) {
            return &printers[i];
        }
    }
    return NULL;
}

static void SwitchPrinter(lv_event_t *event)
{
    LV_UNUSED(event);
    const PrinterIndex next = ActivePrinter() == &printers[BLACK_WHITE] ? COLOR : BLACK_WHITE;
    if (ui.live) {
        if (!PrinterLink_SetPrinterId(printers[next].id, lv_tick_get())) {
            return;
        }
        ui.link_revision = PrinterLink_Revision();
    } else if (ui.mock->action != MOCK_NONE) {
        return;
    }
    ui.selected_printer = next;
    ui.mock = &ui.preview[next];
    strcpy(ui.printer_id, printers[next].id);
    ui.filter = FILTER_ALL;
    ShowPage(HOME);
}

static void UpdateOtherPrinterNotice(void)
{
    if (ui.other_notice == NULL) {
        return;
    }
    const PrinterIndex other = ui.selected_printer == BLACK_WHITE ? COLOR : BLACK_WHITE;
    if (PrinterMock_Remaining(&ui.preview[other], lv_tick_get()) != 0) {
        lv_obj_remove_flag(ui.other_notice, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_add_flag(ui.other_notice, LV_OBJ_FLAG_HIDDEN);
    }
}

static void HomePrinterHeader(lv_obj_t *card, const char *fallback_name, const char *state,
                              const char *message, uint32_t ink, uint32_t fill)
{
    const PrinterChoice *printer = ActivePrinter();
    lv_obj_t *header = Hit(card, 0, 0, HOME_STATUS_W, PRINTER_SWITCH_H, WHITE, 0, SwitchPrinter, 0);
    Text(header, 16, 11, 128, PrinterFonts_Get(24), TEXT, "打印机状态");
    Icon(header, 160, 25, false, BLUE, LV_SYMBOL_REFRESH);
    MidText(header, 172, 25, 52, 18, BLUE, "切换");
    if (!ui.live) {
        ui.other_notice = Box(header, 223, 13, 9, 9, 0xFCA93A, 5, 0);
        UpdateOtherPrinterNotice();
        if (ui.mock->action != MOCK_NONE) {
            lv_obj_add_state(header, LV_STATE_DISABLED);
        }
    }
    if (printer != NULL) {
        lv_obj_t *art = Box(header, 13, 77, printer->art->header.w, printer->art->header.h, WHITE, 0, 0);
        lv_obj_set_style_bg_image_src(art, printer->art, 0);
        SingleLine(header, 112, 55, 122, PrinterFonts_Get(22), TEXT, printer->name);
        Text(header, 112, 85, 122, PrinterFonts_Get(18), MUTED, printer->model);
    } else {
        Box(header, 16, 76, 84, 84, fill, 42, 0);
        PrinterIcon(header, 23, 83, true, NAV);
        SingleLine(header, 112, 56, 122, PrinterFonts_Get(20), TEXT, fallback_name);
    }
    Text(header, 112, 110, 125, PrinterFonts_Get(36), ink, state);
    SingleLine(header, 16, 167, 216, PrinterFonts_Get(18), MUTED, message);
}

static void Home(void)
{
    const PrinterJob *jobs[PRINTER_MOCK_MAX_JOBS];
    const size_t count = PrinterMock_ReadJobs(ui.mock, jobs);
    const char *state, *explanation;
    uint32_t color, fill;
    PrinterState(&state, &explanation, &color, &fill);
    lv_obj_t *left = Card(ui.content, 0, 0, HOME_STATUS_W, CONTENT_H);
    HomePrinterHeader(left, "", state, explanation, color, fill);
    char value[24];
    snprintf(value, sizeof(value), "%u 个任务", (unsigned)count);
    StatLine(left, 201, LV_SYMBOL_LIST, "当前队列", value, TEXT);
    StatLine(left, 236, LV_SYMBOL_WIFI, "网络状态",
             ui.mock->preview == PREVIEW_OFFLINE ? "未连接" : "已连接", TEXT);
    StatLine(left, 271, LV_SYMBOL_DRIVE, "服务器连接", IsOnline() ? "在线" : "离线",
             IsOnline() ? GREEN : RED);
    lv_obj_t *report = Button(left, 16, 318, 216, 56, RED, WHITE,
                               "一键问题上报", ActionEvent, MOCK_REPORT);
    SetButtonFont(report, 22);
    Icon(report, 37, 28, true, IsOnline() && ui.mock->action == MOCK_NONE ? WHITE : MUTED,
         LV_SYMBOL_WARNING);
    lv_obj_align(lv_obj_get_child(report, 0), LV_ALIGN_CENTER, 17, 0);
    if (!IsOnline() || ui.mock->action != MOCK_NONE) {
        DisableButton(report);
    }

    lv_obj_t *right = Card(ui.content, 264, 0, 466, CONTENT_H);
    Text(right, 16, 11, 225, PrinterFonts_Get(24), TEXT, "打印队列");
    Text(right, 16, 49, 240, PrinterFonts_Get(18), MUTED, "最近 3 项");
    SetButtonFont(Button(right, 303, 12, 146, 50, PALE_BLUE, BLUE,
                         "查看全部队列", ShowPageEvent, QUEUE), 20);
    for (size_t i = 0; i < count && i < 3; ++i) {
        JobRow(right, 16, 83 + (int)i * 89, 434, 77, jobs[i]);
    }
    Icon(right, 23, 365, false, IsOnline() ? MUTED : AMBER, LV_SYMBOL_REFRESH);
    MidText(right, 38, 365, 410, 18, IsOnline() ? MUTED : AMBER,
            IsOnline() ? "队列更新于 14:26" : "数据已过期 · 上次同步 14:26");
}

static void LiveHome(void)
{
    const PrinterLinkSnapshot *link = PrinterLink_Get();
    const char *state, *message;
    uint32_t ink, fill;
    LivePrinterState(link, &state, &message, &ink, &fill);
    lv_obj_t *left = Card(ui.content, 0, 0, HOME_STATUS_W, CONTENT_H);
    char printer_name[PRINTER_LINK_NAME_BYTES + 1u];
    SafeFilename(printer_name, sizeof(printer_name), link->printer_name);
    HomePrinterHeader(left, printer_name[0] != '\0' ? printer_name :
                      link->printer_id[0] != '\0' ? link->printer_id : "未绑定打印机",
                      state, message, ink, fill);
    StatLine(left, 201, LV_SYMBOL_LIST, "当前队列", "待接入", MUTED);
    StatLine(left, 236, LV_SYMBOL_WIFI, "网络状态", link->wifi_connected ? "已连接" : "未连接", TEXT);
    StatLine(left, 271, LV_SYMBOL_DRIVE, "服务器连接", link->server_online ? "在线" : "离线",
             link->server_online ? GREEN : RED);
    lv_obj_t *report = Button(left, 16, 318, 216, 56, RED, WHITE, "一键问题上报", NULL, 0);
    SetButtonFont(report, 22);
    DisableButton(report);

    lv_obj_t *right = Card(ui.content, 264, 0, 466, CONTENT_H);
    Text(right, 16, 11, 430, PrinterFonts_Get(24), TEXT, "打印队列");
    Text(right, 16, 80, 420, PrinterFonts_Get(20), TEXT, "实时队列接口待接入");
    Text(right, 16, 127, 420, PrinterFonts_Get(18), MUTED, "当前可查询打印机状态。");
    Button(right, 16, 200, 240, 56, PALE_BLUE, BLUE, "查看设备状态", ShowPageEvent, STATUS);
}

static void LiveUnavailable(Page page)
{
    lv_obj_t *card = Card(ui.content, 0, 0, 730, 390);
    Text(card, 24, 24, 666, PrinterFonts_Get(24), TEXT,
         page == QUEUE ? "实时队列接口待接入" : "故障上报接口待接入");
    Text(card, 24, 83, 666, PrinterFonts_Get(18), MUTED,
         page == QUEUE ? "GoPrint 需要提供物理打印任务接口。" : "当前 GoPrint 版本缺少设备故障上报接口。");
}

static void LiveStatus(void)
{
    const PrinterLinkSnapshot *link = PrinterLink_Get();
    const char *state, *message;
    uint32_t ink, fill;
    LivePrinterState(link, &state, &message, &ink, &fill);
    lv_obj_t *printer = Card(ui.content, 0, 0, 357, 168);
    lv_obj_t *network = Card(ui.content, 373, 0, 357, 168);
    lv_obj_t *device = Card(ui.content, 0, 184, 730, 206);
    Text(printer, 16, 8, 317, PrinterFonts_Get(24), TEXT, "打印机状态");
    Box(printer, 16, 51, 126, 39, fill, 10, 0);
    Text(printer, 29, 53, 105, PrinterFonts_Get(18), ink, state);
    const char *accepting = "接单状态：未知";
    if (link->printer_valid && link->accepting != PRINTER_ACCEPTING_UNKNOWN) {
        accepting = link->accepting == PRINTER_ACCEPTING ? "接单状态：接收新任务" : "接单状态：暂停接单";
    }
    Text(printer, 16, 99, 321, PrinterFonts_Get(18), MUTED, accepting);
    Text(printer, 16, 129, 321, PrinterFonts_Get(18), MUTED, message);
    Text(network, 16, 8, 317, PrinterFonts_Get(24), TEXT, "网络状态");
    Text(network, 16, 52, 322, PrinterFonts_Get(18), TEXT,
         link->bridge_online ? "ESP32 串口已连接" : "ESP32 串口未连接");
    Text(network, 16, 92, 322, PrinterFonts_Get(18), MUTED,
         link->wifi_connected ? "Wi-Fi 已连接" : "Wi-Fi 未连接");
    Text(network, 16, 127, 322, PrinterFonts_Get(18), MUTED, LiveLinkStatus(link));
    Text(device, 16, 8, 680, PrinterFonts_Get(24), TEXT, "设备信息");
    lv_obj_t *binding = Text(device, 16, 54, 680, PrinterFonts_Get(18), TEXT, "");
    lv_label_set_text_fmt(binding, "绑定 ID    %s", link->printer_id[0] != '\0' ?
                          link->printer_id : "未绑定");
    Text(device, 16, 94, 680, PrinterFonts_Get(18), TEXT, "PB13/PB14    38400 8N1");
    Text(device, 16, 134, 680, PrinterFonts_Get(18), TEXT, "屏幕分辨率    850 × 478");
}

static void FilterEvent(lv_event_t *event)
{
    ui.filter = (QueueFilter)(uintptr_t)lv_event_get_user_data(event);
    ShowPage(QUEUE);
}

static void Queue(void)
{
    static const char *const labels[] = {"全部", "正在打印", "等待中", "异常"};
    for (unsigned i = 0; i < 4; ++i) {
        const bool selected = i == (unsigned)ui.filter;
        Button(ui.content, (int)i * 134, 0, 122, 52, selected ? BLUE : WHITE,
               selected ? WHITE : TEXT, labels[i], FilterEvent, i);
    }
    if (!IsOnline()) {
        MidText(ui.content, 534, 26, 194, 18, AMBER, "数据已过期 · 14:26");
    }
    lv_obj_t *list = Box(ui.content, 0, 64, CONTENT_W, 326, BG, 0, 0);
    lv_obj_add_flag(list, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_scroll_dir(list, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(list, LV_SCROLLBAR_MODE_AUTO);
    const PrinterJob *jobs[PRINTER_MOCK_MAX_JOBS];
    const size_t count = PrinterMock_ReadJobs(ui.mock, jobs);
    int y = 0;
    for (size_t i = 0; i < count; ++i) {
        if (jobs[i]->status != JOB_DUPLEX && ui.filter != FILTER_ALL &&
            !((ui.filter == FILTER_PRINTING && jobs[i]->status == JOB_PRINTING) ||
              (ui.filter == FILTER_WAITING && jobs[i]->status == JOB_WAITING) ||
              (ui.filter == FILTER_ERROR && jobs[i]->status == JOB_ERROR))) {
            continue;
        }
        JobRow(list, 0, y, CONTENT_W - 5, 68, jobs[i]);
        y += 78;
    }
    if (y == 0) {
        lv_obj_center(Text(list, 0, 0, 0, PrinterFonts_Get(18), MUTED, "此筛选下暂无任务"));
    }
}

static void UpdateCountdown(uint32_t remaining)
{
    if (ui.countdown == NULL || remaining == ui.last_countdown) {
        return;
    }
    ui.last_countdown = remaining;
    if (remaining == 0) {
        lv_label_set_text(ui.countdown, "任务已过期");
    } else {
        lv_label_set_text_fmt(ui.countdown, "剩余等待 %02u:%02u",
                              (unsigned)(remaining / 60), (unsigned)(remaining % 60));
    }
}

static void ConfirmAction(lv_event_t *event)
{
    const uintptr_t action = (uintptr_t)lv_event_get_user_data(event);
    if (!DuplexEnabled()) {
        return;
    }
    const bool cancel = action == MOCK_CANCEL;
    lv_obj_t *card = Dialog(cancel ? "确认取消" : "确认继续打印", 240);
    Text(card, 20, 83, 474, PrinterFonts_Get(18), TEXT,
         cancel ? "取消后，本次任务的第二面将不会打印。"
                : "确认纸张已经正确翻面并放回进纸盒？");
    Button(card, 20, 157, 228, 60, WHITE, TEXT, "返回", CloseEvent, 0);
    Button(card, 264, 157, 236, 60, cancel ? RED : BLUE, WHITE,
           cancel ? "确认取消" : "确认继续", ActionEvent, action);
}

static void Duplex(void)
{
    const PrinterJob *job = PrinterMock_Duplex(ui.mock);
    if (job == NULL) {
        return;
    }
    const bool ready = DuplexEnabled();
    const uint32_t remaining = PrinterMock_Remaining(ui.mock, lv_tick_get());
    const bool fault = !IsOnline() || ui.mock->preview == PREVIEW_STOPPED;
    lv_obj_t *warning = Box(ui.content, 0, 0, 730, 64, fault ? PALE_RED : PALE_ORANGE, 12, 0);
    Icon(warning, 32, 32, true, fault ? RED : AMBER, LV_SYMBOL_WARNING);
    MidText(warning, 56, 32, 285, 24, fault ? RED : AMBER,
            fault ? "暂时无法续打" : "需要人工翻面");
    MidText(warning, 345, 32, 365, 20, fault ? RED : AMBER,
            !IsOnline() ? "连接异常 · 已禁用操作" : ui.mock->preview == PREVIEW_STOPPED ?
            "打印机已停止 · 请处理故障" : remaining ? "请翻转纸张" : "任务已过期");

    lv_obj_t *guide = Card(ui.content, 0, 76, 430, 172);
    Text(guide, 16, 8, 396, PrinterFonts_Get(24), TEXT, "翻面步骤");
    const char *const steps[] = {"取出已打印纸张。", "按打印机旁的说明翻面。", "将纸张放回进纸盒。"};
    for (unsigned i = 0; i < 3; ++i) {
        lv_obj_t *bubble = Box(guide, 16, 55 + (int)i*34, 26, 26, PALE_BLUE, 13, 0);
        lv_obj_t *number = Text(bubble, 0, 0, 0, PrinterFonts_Get(18), BLUE, "");
        lv_label_set_text_fmt(number, "%u", i + 1);
        lv_obj_center(number);
        MidText(guide, 54, 68 + (int)i*34, 345, 20, TEXT, steps[i]);
    }
    lv_obj_t *info = Card(ui.content, 446, 76, 284, 172);
    Text(info, 16, 8, 252, PrinterFonts_Get(24), TEXT, "任务信息");
    char filename[256];
    SafeFilename(filename, sizeof(filename), ui.private_names ? "文件名已隐藏" : job->name);
    Text(info, 16, 49, 252, PrinterFonts_Get(18), TEXT, filename);
    lv_obj_t *id = Text(info, 16, 103, 252, PrinterFonts_Get(18), MUTED, "");
    lv_label_set_text_fmt(id, "任务 #%u  ·  %u 页", (unsigned)job->id, (unsigned)job->pages);
    ui.countdown = Text(info, 16, 132, 252, PrinterFonts_Get(22), AMBER, "");
    ui.last_countdown = UINT32_MAX;
    UpdateCountdown(remaining);
    lv_obj_t *proceed = Button(ui.content, 0, 260, 730, 64, BLUE, WHITE,
          ui.mock->action != MOCK_NONE ? "正在处理…" : "纸张已放好，继续打印",
          ConfirmAction, MOCK_CONTINUE);
    SetButtonFont(proceed, 22);
    lv_obj_t *extend = Button(ui.content, 0, 336, 357, 54, WHITE, TEXT, "延长等待",
                               ActionEvent, MOCK_EXTEND);
    lv_obj_t *cancel = Button(ui.content, 373, 336, 357, 54, PALE_RED, RED, "取消本次打印",
                               ConfirmAction, MOCK_CANCEL);
    if (!ready) {
        DisableButton(proceed);
        DisableButton(extend);
        DisableButton(cancel);
    }
}

static void StatusPage(void)
{
    const char *state, *explanation;
    uint32_t color, fill;
    PrinterState(&state, &explanation, &color, &fill);
    lv_obj_t *printer = Card(ui.content, 0, 0, 357, 168);
    lv_obj_t *network = Card(ui.content, 373, 0, 357, 168);
    lv_obj_t *device = Card(ui.content, 0, 184, 730, 206);
    Text(printer, 16, 8, 317, PrinterFonts_Get(24), TEXT, "打印机状态");
    Box(printer, 16, 51, 126, 39, fill, 10, 0);
    Text(printer, 29, 53, 105, PrinterFonts_Get(18), color, state);
    Text(printer, 16, 99, 321, PrinterFonts_Get(18), MUTED,
         !IsOnline() ? "是否接单：无法确认" :
         ui.mock->preview == PREVIEW_STOPPED ? "是否接单：暂停接单" : "是否接单：接受新任务");
    Text(printer, 16, 129, 321, PrinterFonts_Get(18), MUTED, explanation);
    Text(network, 16, 8, 317, PrinterFonts_Get(24), TEXT, "网络状态");
    Text(network, 16, 52, 322, PrinterFonts_Get(18), TEXT,
         ui.mock->preview == PREVIEW_OFFLINE ? "Wi-Fi 未连接" : "Wi-Fi 已连接 · SAST-LAB");
    Text(network, 16, 92, 322, PrinterFonts_Get(18), MUTED,
         IsOnline() ? "GoPrint 在线 · 192.0.2.21" : "GoPrint 离线");
    Text(network, 16, 127, 322, PrinterFonts_Get(18), IsOnline() ? MUTED : AMBER,
         IsOnline() ? "最近同步 14:26" : "数据已过期 · 最近同步 14:26");
    Text(device, 16, 8, 680, PrinterFonts_Get(24), TEXT, "设备信息");
    Text(device, 16, 54, 335, PrinterFonts_Get(18), TEXT, "设备编号    SAST-TERM-01");
    Text(device, 16, 94, 335, PrinterFonts_Get(18), TEXT, "固件版本    UI Preview 1.0");
    Text(device, 16, 134, 335, PrinterFonts_Get(18), TEXT, "屏幕分辨率    850 × 478");
    lv_obj_t *binding = Text(device, 373, 54, 330, PrinterFonts_Get(18), TEXT, "");
    lv_label_set_text_fmt(binding, "绑定 ID    %s", ui.printer_id);
    lv_obj_t *uptime = Text(device, 373, 94, 330, PrinterFonts_Get(18), TEXT, "");
    lv_label_set_text_fmt(uptime, "运行时间    %lu 分钟", (unsigned long)(lv_tick_get() / 60000));
}

static void HideKeyboard(lv_event_t *event)
{
    LV_UNUSED(event);
    CloseKeyboard();
}

static void EditKeyboard(lv_event_t *event)
{
    lv_obj_t *field = lv_event_get_target_obj(event);
    if (ui.keyboard == NULL) {
        ui.keyboard = lv_keyboard_create(ui.screen);
        lv_obj_set_size(ui.keyboard, 726, 176);
        lv_obj_align(ui.keyboard, LV_ALIGN_TOP_LEFT, 104, SCREEN_H - 176);
        lv_obj_set_style_bg_color(ui.keyboard, lv_color_hex(PALE_GRAY), 0);
        lv_obj_set_style_bg_opa(ui.keyboard, LV_OPA_COVER, 0);
        lv_obj_set_style_border_width(ui.keyboard, 1, 0);
        lv_obj_set_style_border_color(ui.keyboard, lv_color_hex(0xCBD5E1), 0);
        lv_obj_set_style_radius(ui.keyboard, 10, 0);
        lv_obj_set_style_pad_all(ui.keyboard, 5, 0);
        lv_obj_set_style_pad_row(ui.keyboard, 4, 0);
        lv_obj_set_style_pad_column(ui.keyboard, 4, 0);
        lv_obj_set_style_bg_color(ui.keyboard, lv_color_hex(WHITE), LV_PART_ITEMS);
        lv_obj_set_style_bg_opa(ui.keyboard, LV_OPA_COVER, LV_PART_ITEMS);
        lv_obj_set_style_radius(ui.keyboard, 6, LV_PART_ITEMS);
        lv_obj_set_style_text_color(ui.keyboard, lv_color_hex(TEXT), LV_PART_ITEMS);
        lv_obj_set_style_text_font(ui.keyboard, &lv_font_montserrat_18, LV_PART_ITEMS);
        lv_obj_add_event_cb(ui.keyboard, HideKeyboard, LV_EVENT_READY, NULL);
        lv_obj_add_event_cb(ui.keyboard, HideKeyboard, LV_EVENT_CANCEL, NULL);
    }
    lv_keyboard_set_textarea(ui.keyboard, field);
}

static void EditValue(lv_event_t *event)
{
    char *destination = lv_event_get_user_data(event);
    /* Text areas enforce the buffer's allowed character set and length. */
    strcpy(destination, lv_textarea_get_text(lv_event_get_target_obj(event)));
}

static lv_obj_t *Edit(lv_obj_t *parent, int x, int y, int w, char *value, unsigned max,
                      const char *placeholder)
{
    lv_obj_t *field = lv_textarea_create(parent);
    lv_obj_set_pos(field, x, y);
    lv_obj_set_size(field, w, 56);
    lv_obj_set_style_text_font(field, PrinterFonts_Get(18), 0);
    lv_obj_set_style_bg_color(field, lv_color_hex(WHITE), 0);
    lv_obj_set_style_bg_opa(field, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(field, 1, 0);
    lv_obj_set_style_border_color(field, lv_color_hex(RULE), 0);
    lv_obj_set_style_radius(field, 9, 0);
    lv_obj_set_style_pad_all(field, 11, 0);
    lv_textarea_set_accepted_chars_static(field,
        " !\"#$%&'()*+,-./0123456789:;<=>?@ABCDEFGHIJKLMNOPQRSTUVWXYZ[\\]^_`abcdefghijklmnopqrstuvwxyz{|}~");
    lv_textarea_set_one_line(field, true);
    lv_obj_set_height(field, 56);
    lv_textarea_set_max_length(field, max);
    lv_textarea_set_placeholder_text(field, placeholder);
    lv_textarea_set_text(field, value);
    lv_obj_add_event_cb(field, EditKeyboard, LV_EVENT_CLICKED, NULL);
    lv_obj_add_event_cb(field, EditValue, LV_EVENT_VALUE_CHANGED, value);
    return field;
}

static void ReportTypeEvent(lv_event_t *event)
{
    ui.report_type = (unsigned)(uintptr_t)lv_event_get_user_data(event);
    ShowPage(REPORT);
}

static void ReportPage(void)
{
    lv_obj_t *card = Card(ui.content, 0, 0, 730, 390);
    Text(card, 16, 7, 690, PrinterFonts_Get(24), TEXT, "选择故障类型");
    for (unsigned i = 0; i < 6; ++i) {
        const bool selected = ui.report_type == i;
        Button(card, 16 + (int)(i % 3)*236, 51 + (int)(i / 3)*62,
               226, 54, selected ? BLUE : WHITE, selected ? WHITE : TEXT,
               report_types[i], ReportTypeEvent, i);
    }
    Edit(card, 16, 188, 698, ui.description, sizeof(ui.description) - 1, "选填描述 · 点击输入");
    Text(card, 16, 262, 690, PrinterFonts_Get(18), IsOnline() ? MUTED : RED,
         IsOnline() ? "演示模式 · 报告仅在本地模拟" : "连接异常，暂时无法上报");
    lv_obj_t *button = Button(card, 16, 313, 698, 61, RED, WHITE,
                              ui.mock->action == MOCK_REPORT ? "正在处理…" : "提交问题报告",
                              ActionEvent, MOCK_REPORT);
    SetButtonFont(button, 22);
    if (!IsOnline() || ui.mock->action != MOCK_NONE) {
        DisableButton(button);
    }
}

static void ReportResult(void)
{
    lv_obj_t *card = Card(ui.content, 0, 0, 730, 390);
    Box(card, 329, 27, 72, 72, PALE_GREEN, 36, 0);
    Icon(card, 365, 63, true, GREEN, LV_SYMBOL_OK);
    lv_obj_t *heading = Text(card, 0, 114, 730, PrinterFonts_Get(24), TEXT, "演示报告已记录");
    lv_obj_set_style_text_align(heading, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_t *id = Text(card, 0, 179, 730, PrinterFonts_Get(18), MUTED, "");
    lv_obj_set_style_text_align(id, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_text_fmt(id, "演示编号  R-%04u", (unsigned)ui.mock->report_id);
    lv_obj_t *status = Text(card, 0, 223, 730, PrinterFonts_Get(18), MUTED, "运维通知：演示模式，未发送");
    lv_obj_set_style_text_align(status, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_t *type = Text(card, 0, 256, 730, PrinterFonts_Get(18), MUTED,
                          ui.submitted_report_type < 6 ? report_types[ui.submitted_report_type] : "通用问题");
    lv_obj_set_style_text_align(type, LV_TEXT_ALIGN_CENTER, 0);
    Button(card, 189, 302, 352, 60, BLUE, WHITE, "返回首页", ShowPageEvent, HOME);
}

static void PinKey(lv_event_t *event)
{
    const unsigned key = (unsigned)(uintptr_t)lv_event_get_user_data(event);
    if (key < 10 && ui.pin_size < sizeof(ui.pin) - 1) {
        ui.pin[ui.pin_size++] = (char)('0' + key);
    } else if (key == 10 && ui.pin_size > 0) {
        --ui.pin_size;
    } else if (key == 11) {
        ui.pin[ui.pin_size] = '\0';
        ui.unlocked = strcmp(ui.pin, "2468") == 0;
        const bool ok = ui.unlocked;
        ui.pin_size = 0;
        memset(ui.pin, 0, sizeof(ui.pin));
        if (ok) {
            ShowPage(SETTINGS);
        } else {
            lv_label_set_text(ui.pin_label, "PIN 不正确");
        }
        return;
    }
    char stars[sizeof(ui.pin)];
    memset(stars, '*', ui.pin_size);
    stars[ui.pin_size] = '\0';
    lv_label_set_text(ui.pin_label, ui.pin_size ? stars : "输入 PIN");
}

static void PinPage(void)
{
    lv_obj_t *card = Card(ui.content, 0, 0, 730, 390);
    Icon(card, 40, 56, true, BLUE, LV_SYMBOL_SETTINGS);
    Text(card, 28, 99, 294, PrinterFonts_Get(24), TEXT, "管理员验证");
    Text(card, 28, 156, 300, PrinterFonts_Get(18), MUTED, "演示 PIN：2468");
    ui.pin_label = Text(card, 28, 224, 310, PrinterFonts_Get(24), BLUE, "输入 PIN");
    static const char *const keys[] = {"1", "2", "3", "4", "5", "6", "7", "8", "9", "删除", "0", "确认"};
    for (unsigned i = 0; i < 12; ++i) {
        const unsigned key = i < 9 ? i + 1 : i == 9 ? 10 : i == 10 ? 0 : 11;
        Button(card, 342 + (int)(i % 3)*120, 34 + (int)(i / 3)*81, 108, 68,
               i == 11 ? BLUE : WHITE, i == 11 ? WHITE : TEXT, keys[i], PinKey, key);
    }
}

static void SettingsTabEvent(lv_event_t *event)
{
    ui.setting = (SettingsTab)(uintptr_t)lv_event_get_user_data(event);
    ShowPage(SETTINGS);
}

static void CheckSimulation(lv_event_t *event)
{
    const char *message = lv_event_get_user_data(event);
    CloseKeyboard();
    Toast(message, false);
}

static void ScenarioEvent(lv_event_t *event)
{
    const uintptr_t choice = (uintptr_t)lv_event_get_user_data(event);
    if (ui.mock->action != MOCK_NONE) {
        return;
    }
    if (choice > PREVIEW_STOPPED) {
        if (ui.mock->duplex_id == 0) {
            PrinterMock_SetPreview(ui.mock, PREVIEW_DUPLEX, lv_tick_get());
        }
        ui.mock->duplex_due = lv_tick_get();
        ui.last_duplex[ui.selected_printer] = ui.mock->duplex_id;
        ShowPage(DUPLEX);
        return;
    }
    const PrinterPreview preview = (PrinterPreview)choice;
    const uint16_t previous = ui.mock->duplex_id;
    PrinterMock_SetPreview(ui.mock, preview, lv_tick_get());
    if (ui.mock->duplex_id == 0) {
        ui.last_duplex[ui.selected_printer] = 0;
    }
    if (ui.mock->duplex_id != 0 && ui.mock->duplex_id != previous && DuplexEnabled()) {
        ui.last_duplex[ui.selected_printer] = ui.mock->duplex_id;
        ShowPage(DUPLEX);
    } else {
        ShowPage(HOME);
    }
}

static void ApplyBinding(lv_event_t *event)
{
    LV_UNUSED(event);
    CloseKeyboard();
    if (PrinterLink_SetPrinterId(ui.printer_id, lv_tick_get())) {
        Toast(ui.printer_id[0] == '\0' ? "已清除打印机绑定" : "已应用打印机绑定", false);
    } else {
        Toast("请使用有效的打印机 ID", true);
    }
}

static void ToggleSetting(lv_event_t *event)
{
    unsigned key = (unsigned)(uintptr_t)lv_event_get_user_data(event);
    if (key == 0) {
        ui.sound = !ui.sound;
    } else if (key == 1) {
        ui.private_names = !ui.private_names;
    } else if (key == 2) {
        ui.brightness = ui.brightness == 100 ? 50 : ui.brightness + 25;
    } else {
        ui.sleep_minutes = ui.sleep_minutes == 10 ? 1 : ui.sleep_minutes == 1 ? 5 : 10;
    }
    ShowPage(SETTINGS);
}

#ifdef STM32_OTA
static lv_obj_t *ota_label;

static void StartOta(lv_event_t *event)
{
    LV_UNUSED(event);
    (void)Stm32Ota_Start();
}
#endif

static void SettingsPage(void)
{
    if (!ui.unlocked) {
        PinPage();
        return;
    }
    lv_obj_t *menu = Card(ui.content, 0, 0, 168, 390);
    lv_obj_add_flag(menu, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_scroll_dir(menu, LV_DIR_VER);
    lv_obj_t *active = NULL;
    for (unsigned i = 0; i < sizeof(settings_titles) / sizeof(settings_titles[0]); ++i) {
        if (ui.live && i == SET_SCENARIO) {
            continue;
        }
        const bool checked = i == (unsigned)ui.setting;
        lv_obj_t *item = Button(menu, 6, 6 + (int)i*59, 154, 55,
                checked ? BLUE : WHITE, checked ? WHITE : TEXT, settings_titles[i],
                SettingsTabEvent, i);
        if (checked) {
            active = item;
        }
    }
    if (active != NULL) {
        lv_obj_scroll_to_view(active, LV_ANIM_OFF);
    }
    lv_obj_t *detail = Card(ui.content, 184, 0, 546, 390);
    Text(detail, 16, 8, 490, PrinterFonts_Get(24), TEXT, settings_titles[ui.setting]);
    switch (ui.setting) {
        case SET_NETWORK: {
            if (ui.live) {
                Text(detail, 16, 65, 510, PrinterFonts_Get(18), TEXT, LiveLinkStatus(PrinterLink_Get()));
                Text(detail, 16, 112, 510, PrinterFonts_Get(18), MUTED, "Wi-Fi 由 ESP32 配置");
                break;
            }
            Edit(detail, 16, 65, 510, ui.ssid, sizeof(ui.ssid) - 1, "输入 Wi-Fi 名称");
            lv_obj_t *password = Edit(detail, 16, 130, 510, ui.wifi_password,
                                      sizeof(ui.wifi_password) - 1, "输入 Wi-Fi 密码");
            lv_textarea_set_password_mode(password, true);
            Text(detail, 16, 198, 510, PrinterFonts_Get(18), MUTED, "当前演示网络：SAST-LAB");
            Button(detail, 16, 238, 247, 59, WHITE, TEXT, "扫描网络", CheckSimulation,
                   (uintptr_t)"演示扫描发现 SAST-LAB");
            Button(detail, 279, 238, 247, 59, BLUE, WHITE, "模拟连接", CheckSimulation,
                   (uintptr_t)"演示连接已完成");
            break;
        }
        case SET_SERVER:
        case SET_BINDING:
            if (ui.live) {
                if (ui.setting == SET_SERVER) {
                    Text(detail, 16, 65, 510, PrinterFonts_Get(18), TEXT, LiveLinkStatus(PrinterLink_Get()));
                    Text(detail, 16, 112, 510, PrinterFonts_Get(18), MUTED, "服务器地址与授权由 ESP32 管理");
                } else {
                    Edit(detail, 16, 65, 510, ui.printer_id, PRINTER_LINK_ID_BYTES, "输入打印机 ID");
                    Button(detail, 16, 137, 510, 59, BLUE, WHITE, "应用绑定", ApplyBinding, 0);
                    Text(detail, 16, 217, 510, PrinterFonts_Get(18), MUTED, "绑定只在本次运行有效");
                }
                break;
            }
            if (ui.setting == SET_SERVER) {
                Edit(detail, 16, 65, 510, ui.server_url, sizeof(ui.server_url) - 1, "输入 GoPrint URL");
            } else {
                Edit(detail, 16, 65, 510, ui.printer_id, sizeof(ui.printer_id) - 1, "输入打印机 ID");
            }
            Button(detail, 16, 137, 510, 59, BLUE, WHITE, "演示连接测试", CheckSimulation,
                   (uintptr_t)"模拟检查已完成");
            break;
        case SET_DISPLAY: {
            char label[64];
            snprintf(label, sizeof(label), "亮度档位 %u%%", ui.brightness);
            Button(detail, 16, 65, 510, 59, WHITE, TEXT, label, ToggleSetting, 2);
            snprintf(label, sizeof(label), "自动休眠 %u 分钟", ui.sleep_minutes);
            Button(detail, 16, 136, 510, 59, WHITE, TEXT, label, ToggleSetting, 3);
            Text(detail, 16, 218, 510, PrinterFonts_Get(18), MUTED, "设置只在演示会话有效");
            break;
        }
        case SET_SOUND:
        case SET_PRIVACY:
            Button(detail, 16, 65, 510, 59, WHITE, TEXT,
                   ui.setting == SET_SOUND ? (ui.sound ? "按键音：开" : "按键音：关")
                                            : (ui.private_names ? "隐藏文件名" : "显示完整文件名"),
                   ToggleSetting, ui.setting == SET_SOUND ? 0 : 1);
            break;
        case SET_ABOUT:
            Text(detail, 16, 65, 491, PrinterFonts_Get(18), TEXT, "SAST-TERM-01 · UI Preview 1.0");
            Text(detail, 16, 113, 491, PrinterFonts_Get(18), MUTED, "STM32F429 · LVGL 9.5 · 850 × 478");
            break;
        case SET_OTA:
#ifdef STM32_OTA
            if (ui.live) {
                ota_label = Text(detail, 16, 65, 500, PrinterFonts_Get(20), TEXT, Stm32Ota_Message());
                Button(detail, 16, 125, 510, 59, BLUE, WHITE, "检查并安装更新", StartOta, 0);
                break;
            }
#endif
            Text(detail, 16, 65, 500, PrinterFonts_Get(18), MUTED, "当前版本 UI Preview 1.0");
            Button(detail, 16, 125, 510, 59, BLUE, WHITE, "检查更新", CheckSimulation,
                   (uintptr_t)"演示检查完成，无可用更新");
            break;
        case SET_DIAGNOSTIC:
            if (ui.live) {
                const PrinterLinkSnapshot *link = PrinterLink_Get();
                Text(detail, 16, 63, 510, PrinterFonts_Get(18), TEXT,
                     link->bridge_online ? "软件串口已连接" : "软件串口等待 ESP");
                Text(detail, 16, 110, 510, PrinterFonts_Get(18), TEXT, LiveLinkStatus(link));
                Text(detail, 16, 157, 510, PrinterFonts_Get(18), TEXT,
                     link->printer_valid ? "打印机查询成功" : LivePrinterMessage(link));
                break;
            }
            Text(detail, 16, 63, 510, PrinterFonts_Get(18), TEXT,
                 ui.mock->preview == PREVIEW_OFFLINE ? "Wi-Fi 连接    未连接" : "Wi-Fi 连接    演示正常");
            Text(detail, 16, 110, 510, PrinterFonts_Get(18), TEXT,
                 IsOnline() ? "服务器访问    演示正常" : "服务器访问    离线");
            Text(detail, 16, 157, 510, PrinterFonts_Get(18), TEXT, "设备鉴权    演示未校验");
            Text(detail, 16, 204, 510, PrinterFonts_Get(18), TEXT, "打印机绑定    演示已绑定");
            break;
        case SET_SCENARIO: {
            static const char *const scenarios[] = {
                "正常打印", "单个待翻面", "两个待翻面", "Wi-Fi 离线", "服务器离线", "打印机故障"
            };
            for (unsigned i = 0; i < 6; ++i) {
                Button(detail, 16 + (int)(i % 2)*260, 68 + (int)(i / 2)*73, 247, 60,
                       WHITE, TEXT, scenarios[i], ScenarioEvent, i);
            }
            Button(detail, 16, 289, 507, 60, WHITE, AMBER, "使当前双面任务过期",
                   ScenarioEvent, PREVIEW_STOPPED + 1);
            break;
        }
    }
}

static void UpdateChrome(void)
{
    Page active = ui.page == DUPLEX ? QUEUE : ui.page == REPORT_RESULT ? REPORT : ui.page;
    for (unsigned i = 0; i < 5; ++i) {
        const bool selected = (unsigned)active == i;
        lv_obj_set_style_bg_color(ui.nav[i], lv_color_hex(selected ? BLUE : NAV), 0);
        lv_obj_set_style_text_color(lv_obj_get_child(ui.nav[i], 1),
                                    lv_color_hex(selected ? WHITE : NAV_MUTED), 0);
    }
    lv_label_set_text(ui.title, page_titles[ui.page]);
    const bool wifi = ui.live ? PrinterLink_Get()->wifi_connected : ui.mock->preview != PREVIEW_OFFLINE;
    lv_label_set_text(ui.wifi, wifi ? "Wi-Fi 已连接" : "Wi-Fi 未连接");
    lv_label_set_text(ui.server, ui.live && !PrinterLink_Get()->bridge_online ? "ESP32 未连接" :
                                  IsOnline() ? "服务器在线" : "服务器离线");
    lv_obj_set_style_text_color(ui.wifi, lv_color_hex(wifi ? GREEN : RED), 0);
    lv_obj_set_style_text_color(ui.server, lv_color_hex(IsOnline() ? GREEN : RED), 0);
    lv_obj_set_style_text_color(ui.wifi_icon, lv_color_hex(wifi ? GREEN : RED), 0);
    lv_obj_set_style_text_color(ui.server_icon, lv_color_hex(IsOnline() ? GREEN : RED), 0);
    if (ui.mock->duplex_id == 0) {
        lv_obj_add_flag(ui.notice, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_remove_flag(ui.notice, LV_OBJ_FLAG_HIDDEN);
    }
}

static void ShowPage(Page page)
{
#ifdef STM32_OTA
    ota_label = NULL;
#endif
    if (page == DUPLEX && (ui.live || ui.mock->duplex_id == 0)) {
        page = HOME;
    }
    CloseKeyboard();
    CloseDialog();
    if (ui.toast != NULL) {
        lv_obj_delete(ui.toast);
        ui.toast = NULL;
    }
    if (page != SETTINGS) {
        ui.unlocked = false;
        ui.pin_size = 0;
        memset(ui.pin, 0, sizeof(ui.pin));
        memset(ui.wifi_password, 0, sizeof(ui.wifi_password));
    }
    ui.page = page;
    ui.countdown = NULL;
    ui.other_notice = NULL;
    lv_obj_clean(ui.content);
    UpdateChrome();
    if (ui.live) {
        switch (page) {
            case HOME: LiveHome(); return;
            case QUEUE:
            case REPORT: LiveUnavailable(page); return;
            case STATUS: LiveStatus(); return;
            default: break;
        }
    }
    switch (page) {
        case HOME: Home(); break;
        case QUEUE: Queue(); break;
        case STATUS: StatusPage(); break;
        case REPORT: ReportPage(); break;
        case SETTINGS: SettingsPage(); break;
        case DUPLEX: Duplex(); break;
        case REPORT_RESULT: ReportResult(); break;
    }
}

static void ShowPageEvent(lv_event_t *event)
{
    ShowPage((Page)(uintptr_t)lv_event_get_user_data(event));
}

static void ActionEvent(lv_event_t *event)
{
    if (ui.live) {
        return;
    }
    const PrinterMockAction action = (PrinterMockAction)(uintptr_t)lv_event_get_user_data(event);
    if (!PrinterMock_Start(ui.mock, action, lv_tick_get())) {
        if (ui.mock->action == MOCK_NONE) {
            Toast("当前无法执行，请检查连接或任务状态", true);
        }
        return;
    }
    if (action == MOCK_REPORT) {
        ui.submitted_report_type = ui.page == HOME ? 6 : ui.report_type;
    }
    if (action == MOCK_REPORT && ui.page == HOME) {
        ShowPage(HOME);
        Toast("正在模拟提交报告…", false);
    } else {
        ShowPage(ui.page);
    }
}

static void Update(lv_timer_t *timer)
{
    LV_UNUSED(timer);
    const uint32_t now = lv_tick_get();
    if (ui.toast != NULL && (int32_t)(now - ui.toast_until) >= 0) {
        lv_obj_delete(ui.toast);
        ui.toast = NULL;
    }
    if (ui.live) {
#ifdef STM32_OTA
        if (ui.page == SETTINGS && ui.unlocked && ui.setting == SET_OTA && ota_label) {
            char text[80];
            const unsigned progress = Stm32Ota_Progress();
            if (progress != 0) {
                lv_snprintf(text, sizeof(text), "%s %u%%", Stm32Ota_Message(), progress);
            } else {
                lv_snprintf(text, sizeof(text), "%s", Stm32Ota_Message());
            }
            if (strcmp(lv_label_get_text(ota_label), text) != 0) {
                lv_label_set_text(ota_label, text);
            }
        }
#endif
        const uint32_t revision = PrinterLink_Revision();
        if (revision != ui.link_revision) {
            ui.link_revision = revision;
            if (ui.page == HOME || ui.page == STATUS ||
                (ui.page == SETTINGS && ui.unlocked &&
                 (ui.setting == SET_NETWORK || ui.setting == SET_SERVER || ui.setting == SET_DIAGNOSTIC))) {
                ShowPage(ui.page);
            } else {
                UpdateChrome();
            }
        }
        return;
    }
    UpdateOtherPrinterNotice();
    bool success;
    const PrinterMockAction action = PrinterMock_Poll(ui.mock, now, &success);
    if (action != MOCK_NONE) {
        if (!success) {
            ShowPage(ui.page);
            Toast("操作未完成，请检查连接或任务状态", true);
        } else if (action == MOCK_REPORT) {
            ui.description[0] = '\0';
            ShowPage(REPORT_RESULT);
        } else if (action == MOCK_EXTEND) {
            ShowPage(DUPLEX);
            Toast("演示：等待时间已延长 5 分钟", false);
        } else {
            if (ui.mock->duplex_id == 0) {
                ShowPage(QUEUE);
                Toast(action == MOCK_CANCEL ? "演示：已取消本次打印" : "演示：已继续打印", false);
            }
        }
    }
    if (ui.mock->duplex_id != 0 && ui.mock->duplex_id != ui.last_duplex[ui.selected_printer] && DuplexEnabled()) {
        ui.last_duplex[ui.selected_printer] = ui.mock->duplex_id;
        ShowPage(DUPLEX);
    }
    if (ui.countdown != NULL) {
        const uint32_t remaining = PrinterMock_Remaining(ui.mock, now);
        if (remaining == 0 && ui.last_countdown != 0) {
            ShowPage(DUPLEX);
        } else {
            UpdateCountdown(remaining);
        }
    }
}

void PrinterUi_Init(lv_obj_t *screen)
{
    static const char *const names[] = {"首页", "队列", "状态", "报障", "设置"};
    static const char *const icons[] = {
        LV_SYMBOL_HOME, LV_SYMBOL_LIST, LV_SYMBOL_DRIVE, LV_SYMBOL_WARNING, LV_SYMBOL_SETTINGS
    };
    static const int positions[] = {80, 152, 224, 296, 398};
    ui.screen = screen;
    const uint32_t now = lv_tick_get();
    ui.selected_printer = BLACK_WHITE;
    ui.mock = &ui.preview[BLACK_WHITE];
    ui.preview[BLACK_WHITE].report_id = 41;
    ui.preview[COLOR].report_id = 41;
    ui.preview[COLOR].color_printer = true;
    PrinterMock_SetPreview(ui.mock, PRINTER_UI_START_PREVIEW, now);
    PrinterMock_SetPreview(&ui.preview[COLOR], PREVIEW_NORMAL, now);
    if (ui.live && PrinterLink_Get()->printer_id[0] == '\0') {
        (void)PrinterLink_SetPrinterId(printers[BLACK_WHITE].id, now);
    }
    ui.filter = FILTER_ALL;
    ui.report_type = 0;
    ui.brightness = 100;
    ui.sleep_minutes = 5;
    ui.sound = true;
    strcpy(ui.ssid, "SAST-LAB");
    strcpy(ui.server_url, "https://goprint.example");
    strcpy(ui.printer_id, ui.live ? PrinterLink_Get()->printer_id : printers[BLACK_WHITE].id);
    ui.link_revision = PrinterLink_Revision();
    lv_obj_remove_flag(screen, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_bg_color(screen, lv_color_hex(BG), 0);
    lv_obj_set_style_bg_opa(screen, LV_OPA_COVER, 0);
    lv_obj_t *sidebar = Box(screen, 0, 0, 88, 478, NAV, 0, 0);
    PrinterIcon(sidebar, 26, 12, false, WHITE);
    lv_obj_t *logo = Text(sidebar, 0, 48, 88, PrinterFonts_Get(18), WHITE, "SAST");
    lv_obj_set_style_text_align(logo, LV_TEXT_ALIGN_CENTER, 0);
    for (unsigned i = 0; i < 5; ++i) {
        ui.nav[i] = Hit(sidebar, 8, positions[i], 72, 64, NAV, 0, ShowPageEvent, i);
        Icon(ui.nav[i], 36, 19, true, WHITE, icons[i]);
        lv_obj_t *name = MidText(ui.nav[i], 0, 47, 72, 20, NAV_MUTED, names[i]);
        lv_obj_set_style_text_align(name, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_style_bg_color(ui.nav[i], lv_color_hex(0x264C79), LV_STATE_PRESSED);
    }
    ui.notice = Box(ui.nav[QUEUE], 57, 6, 9, 9, 0xFCA93A, 5, 0);
    Box(sidebar, 16, 379, 56, 1, 0x47607C, 0, 0);
    lv_obj_t *top = Box(screen, SIDE_W, 0, SCREEN_W-SIDE_W, 56, WHITE, 0, 0);
    ui.title = Text(top, 16, 8, 280, PrinterFonts_Get(24), TEXT, "");
    Box(top, 293, 15, 56, 27, PALE_BLUE, 8, 0);
    lv_obj_t *preview = MidText(top, 293, 28, 56, 18, BLUE, ui.live ? "设备" : "演示");
    lv_obj_set_style_text_align(preview, LV_TEXT_ALIGN_CENTER, 0);
    ui.wifi_icon = Icon(top, 379, 28, false, MUTED, LV_SYMBOL_WIFI);
    ui.wifi = MidText(top, 393, 28, 124, 18, MUTED, "");
    Box(top, 521, 17, 1, 23, RULE, 0, 0);
    ui.server_icon = Icon(top, 549, 28, false, MUTED, LV_SYMBOL_DRIVE);
    ui.server = MidText(top, 563, 28, 114, 18, MUTED, "");
    Box(top, 678, 17, 1, 23, RULE, 0, 0);
    MidText(top, 698, 28, 58, 20, TEXT, ui.live ? "--:--" : "14:26");
    Rule(top, 0, 55, SCREEN_W - SIDE_W);
    ui.content = Box(screen, 104, 72, CONTENT_W, CONTENT_H, BG, 0, 0);
    const bool interrupt = DuplexEnabled();
    ui.last_duplex[ui.selected_printer] = interrupt ? ui.mock->duplex_id : 0;
    ShowPage(interrupt ? DUPLEX : HOME);
    lv_timer_create(Update, 120, NULL);
}

void PrinterUi_UseLiveBridge(void)
{
    ui.live = true;
}
