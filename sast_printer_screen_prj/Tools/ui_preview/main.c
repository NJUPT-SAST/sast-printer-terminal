#include "printer_ui.h"
#include "printer_fonts.h"
#include "printer_link.h"
#include "src/drivers/windows/lv_windows_display.h"
#include "src/drivers/windows/lv_windows_input.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { WIDTH = 850, HEIGHT = 478 };

static uint32_t now;
static lv_display_t *display;
static lv_indev_t *pointer;
static lv_point_t location;
static lv_indev_state_t pressed;
static FILE *font_package;
static uint32_t font_workspace[PRINTER_FONTS_WORKSPACE_BYTES / sizeof(uint32_t)];
LV_ATTRIBUTE_MEM_ALIGN static uint16_t frame[WIDTH * HEIGHT];
LV_ATTRIBUTE_MEM_ALIGN static uint16_t draw_buffer[WIDTH * 32];

static uint32_t TestClock(void)
{
    return now;
}

static bool ReadFontFile(void *context, uint32_t offset, void *data, size_t bytes)
{
    FILE *file = context;
    return fseek(file, (long)offset, SEEK_SET) == 0 && fread(data, 1, bytes, file) == bytes;
}

static void OpenFontPackage(void)
{
    char path[MAX_PATH];
    const DWORD length = GetModuleFileNameA(NULL, path, sizeof(path));
    if (length == 0 || length >= sizeof(path)) {
        return;
    }
    char *const backslash = strrchr(path, '\\');
    static const char suffix[] = "\\..\\flash-fonts\\w25q32-fonts.bin";
    if (backslash == NULL || (size_t)(backslash - path) + sizeof(suffix) > sizeof(path)) {
        return;
    }
    memcpy(backslash, suffix, sizeof(suffix));
    font_package = fopen(path, "rb");
    if (font_package != NULL &&
        !PrinterFonts_Mount(ReadFontFile, font_package, 4u * 1024u * 1024u,
                            font_workspace, sizeof(font_workspace))) {
        fclose(font_package);
        font_package = NULL;
    }
}

static void TestCompleteFont(void)
{
    if (font_package == NULL) {
        return;
    }
    static const unsigned sizes[] = {16, 18, 20, 22};
    unsigned last_width = 0;
    for (unsigned i = 0; i < sizeof(sizes) / sizeof(sizes[0]); ++i) {
        lv_font_glyph_dsc_t glyph;
        if (!lv_font_get_glyph_dsc(PrinterFonts_Get(sizes[i]), &glyph, 0x9F98, 0) ||
            glyph.box_w <= last_width) {
            fprintf(stderr, "Extended Chinese glyph U+9F98 is missing or not scaled at %u px\n",
                    sizes[i]);
            exit(2);
        }
        last_width = glyph.box_w;
        lv_draw_buf_t *bitmap = lv_draw_buf_create(glyph.box_w, glyph.box_h,
                                                   LV_COLOR_FORMAT_A8, LV_STRIDE_AUTO);
        if (bitmap == NULL || lv_font_get_glyph_bitmap(&glyph, bitmap) == NULL) {
            fprintf(stderr, "Extended Chinese glyph could not be rendered at %u px\n", sizes[i]);
            exit(2);
        }
        lv_draw_buf_destroy(bitmap);
    }
    printf("PASS: %lu packaged glyphs, including U+9F98\n",
           (unsigned long)PrinterFonts_CompleteGlyphs());
}

static void Flush(lv_display_t *target, const lv_area_t *area, uint8_t *pixels)
{
    const size_t width = (size_t)lv_area_get_width(area);
    const uint32_t stride = lv_display_get_buf_active(target)->header.stride;
    for (int32_t y = area->y1; y <= area->y2; ++y) {
        memcpy(frame + y * WIDTH + area->x1, pixels + (y - area->y1) * stride,
               width * sizeof(frame[0]));
    }
    lv_display_flush_ready(target);
}

static void Pointer(lv_indev_t *indev, lv_indev_data_t *data)
{
    LV_UNUSED(indev);
    data->point = location;
    data->state = pressed;
}

static void Advance(uint32_t milliseconds)
{
    now += milliseconds;
    lv_timer_handler();
    lv_refr_now(display);
}

static void Tap(int32_t x, int32_t y)
{
    location = (lv_point_t){x, y};
    pressed = LV_INDEV_STATE_PRESSED;
    lv_indev_read(pointer);
    now += 25;
    pressed = LV_INDEV_STATE_RELEASED;
    lv_indev_read(pointer);
    Advance(35);
}

static lv_obj_t *FindLabel(lv_obj_t *obj, const char *caption)
{
    if (lv_obj_has_flag(obj, LV_OBJ_FLAG_HIDDEN)) {
        return NULL;
    }
    if (lv_obj_check_type(obj, &lv_label_class) && strcmp(lv_label_get_text(obj), caption) == 0) {
        return obj;
    }
    for (uint32_t i = 0; i < lv_obj_get_child_count(obj); ++i) {
        lv_obj_t *found = FindLabel(lv_obj_get_child(obj, (int32_t)i), caption);
        if (found != NULL) {
            return found;
        }
    }
    return NULL;
}

static lv_obj_t *RequireLabel(const char *label)
{
    lv_obj_t *found = FindLabel(lv_screen_active(), label);
    if (found == NULL) {
        fprintf(stderr, "Missing label: %s\n", label);
        exit(2);
    }
    return found;
}

static void RequireSingleLine(const char *caption, unsigned size)
{
    lv_obj_t *label = RequireLabel(caption);
    const lv_font_t *font = PrinterFonts_Get(size);
    lv_obj_update_layout(lv_screen_active());
    if (lv_obj_get_style_text_font(label, 0) != font || lv_obj_get_height(label) > font->line_height) {
        fprintf(stderr, "Unexpected font or wrapping: %s\n", caption);
        exit(2);
    }
}

static lv_obj_t *FindEditor(lv_obj_t *obj)
{
    if (lv_obj_check_type(obj, &lv_textarea_class)) {
        return obj;
    }
    for (uint32_t i = 0; i < lv_obj_get_child_count(obj); ++i) {
        lv_obj_t *editor = FindEditor(lv_obj_get_child(obj, (int32_t)i));
        if (editor != NULL) {
            return editor;
        }
    }
    return NULL;
}

static void TapLabel(const char *caption)
{
    lv_obj_t *label = RequireLabel(caption);
    lv_obj_scroll_to_view_recursive(label, LV_ANIM_OFF);
    lv_obj_update_layout(lv_screen_active());
    lv_area_t coords;
    lv_obj_get_coords(label, &coords);
    Tap((coords.x1 + coords.x2) / 2, (coords.y1 + coords.y2) / 2);
}

static void Snapshot(const char *name)
{
    Advance(20);
    FILE *file = fopen(name, "wb");
    if (file == NULL || fwrite(frame, sizeof(frame), 1, file) != 1 || fclose(file) != 0) {
        perror(name);
        exit(3);
    }
}

static void OpenSettings(void)
{
    Tap(44, 430);
    TapLabel("2");
    TapLabel("4");
    TapLabel("6");
    TapLabel("8");
    TapLabel("确认");
    TapLabel("演示场景");
}

static void StartTestDisplay(void)
{
    lv_tick_set_cb(TestClock);
    display = lv_display_create(WIDTH, HEIGHT);
    lv_display_set_color_format(display, LV_COLOR_FORMAT_RGB565);
    lv_display_set_buffers(display, draw_buffer, NULL, sizeof(draw_buffer),
                           LV_DISPLAY_RENDER_MODE_PARTIAL);
    lv_display_set_flush_cb(display, Flush);
    pointer = lv_indev_create();
    lv_indev_set_type(pointer, LV_INDEV_TYPE_POINTER);
    lv_indev_set_display(pointer, display);
    lv_indev_set_mode(pointer, LV_INDEV_MODE_EVENT);
    lv_indev_set_read_cb(pointer, Pointer);
}

static void Smoke(void)
{
    StartTestDisplay();
    PrinterUi_Init(lv_screen_active());
    RequireLabel("首页概览");
    RequireSingleLine("Wi-Fi 已连接", 18);
    RequireSingleLine("服务器在线", 18);
    RequireSingleLine("首页", 20);
    RequireSingleLine("黑白打印机", 22);
    RequireSingleLine("当前队列", 18);
    RequireSingleLine("等待中", 18);
    RequireSingleLine("DOCX", 18);
    RequireSingleLine("查看全部队列", 20);
    RequireSingleLine("一键问题上报", 22);
    Snapshot("home.rgb565");
    Tap(151, 182);
    RequireSingleLine("彩色打印机", 22);
    RequireLabel("Epson L1110");
    RequireLabel("课程设计说明书.pdf");
    if (FindLabel(lv_screen_active(), "课程作业_数据结构.pdf") != NULL) {
        fputs("Black-and-white job remained visible after switching to color\n", stderr);
        exit(2);
    }
    Tap(159, 286);
    RequireLabel("彩色打印机");
    Snapshot("home-color.rgb565");
    Tap(294, 96);
    RequireLabel("黑白打印机");
    TapLabel("查看全部队列");
    Tap(340, 312);
    RequireLabel("任务详情");
    RequireLabel("计算机网络复习资料_期末考试重点与习题解析_2026.pdf");
    Snapshot("detail.rgb565");
    TapLabel("关闭");
    TapLabel("异常");
    Tap(44, 252);
    RequireLabel("设备信息");
    Snapshot("status.rgb565");
    Tap(44, 330);
    TapLabel("缺纸");
    Tap(300, 281);
    Tap(205, 323);
    Snapshot("keyboard.rgb565");
    lv_obj_t *editor = FindEditor(lv_screen_active());
    if (editor == NULL || strcmp(lv_textarea_get_text(editor), "q") != 0) {
        fprintf(stderr, "Unexpected report description: %s\n",
                editor == NULL ? "<missing field>" : lv_textarea_get_text(editor));
        exit(2);
    }
    Tap(775, 456);
    TapLabel("提交问题报告");
    Advance(600);
    RequireLabel("缺纸");
    TapLabel("返回首页");
    TapLabel("一键问题上报");
    Advance(600);
    RequireLabel("演示报告已记录");
    RequireLabel("运维通知：演示模式，未发送");
    TapLabel("返回首页");
    OpenSettings();
    Snapshot("settings.rgb565");
    TapLabel("两个待翻面");
    RequireLabel("双面续打");
    RequireSingleLine("纸张已放好，继续打印", 22);
    RequireSingleLine("请翻转纸张", 20);
    Snapshot("duplex.rgb565");
    TapLabel("延长等待");
    Advance(600);
    RequireLabel("演示：等待时间已延长 5 分钟");
    TapLabel("纸张已放好，继续打印");
    RequireLabel("确认继续打印");
    TapLabel("确认继续");
    Advance(600);
    RequireLabel("课程设计说明书_双面.pdf");
    Tap(44, 110);
    Advance(600);
    RequireLabel("首页概览");
    OpenSettings();
    TapLabel("Wi-Fi 离线");
    RequireLabel("数据已过期 · 上次同步 14:26");
    Tap(44, 184);
    Tap(310, 162);
    RequireLabel("暂时无法续打");
    Snapshot("duplex-offline.rgb565");
    OpenSettings();
    TapLabel("正常打印");
    OpenSettings();
    TapLabel("单个待翻面");
    TapLabel("取消本次打印");
    RequireLabel("确认取消");
    Tap(547, 306);
    Advance(600);
    RequireLabel("演示：已取消本次打印");
    OpenSettings();
    TapLabel("使当前双面任务过期");
    RequireLabel("任务已过期");
    TapLabel("纸张已放好，继续打印");
    if (FindLabel(lv_screen_active(), "确认继续打印") != NULL) {
        fputs("Expired duplex task can still be confirmed\n", stderr);
        exit(2);
    }
    lv_mem_monitor_t memory;
    lv_mem_monitor(&memory);
    printf("PASS: 850x478 dashboard, printer switching, queue, full filename, reports, PIN, duplex, offline and expiration. LVGL peak: %lu bytes\n",
           (unsigned long)memory.max_used);
}

static uint8_t wire_request[48];
static size_t wire_length;

static bool CaptureRequest(const uint8_t *bytes, size_t length)
{
    if (length > sizeof(wire_request)) {
        return false;
    }
    memcpy(wire_request, bytes, length);
    wire_length = length;
    return true;
}

static void Check(bool condition, const char *reason)
{
    if (!condition) {
        fprintf(stderr, "Bridge smoke failed: %s\n", reason);
        exit(2);
    }
}

static void SerialReply(const uint8_t *frame, size_t length, uint32_t tick)
{
    for (size_t i = 0; i < length; ++i) {
        PrinterLink_Receive(frame[i], tick);
    }
}

static void ExpectRequest(const uint8_t *expected, size_t length)
{
    Check(wire_length == length && memcmp(wire_request, expected, length) == 0, "request wire format");
}

static void BridgeSmoke(void)
{
    static const uint8_t hello_request[] = {0x04, 0x01, 0x01, 0x01, 0x01, 0x01, 0x03, 0x55, 0x97, 0x00};
    static const uint8_t hello_reply[] = {0x04, 0x01, 0x81, 0x01, 0x02, 0x01, 0x04, 0x01, 0x6f, 0x55, 0x00};
    static const uint8_t health_request[] = {0x04, 0x01, 0x02, 0x02, 0x01, 0x01, 0x03, 0x5b, 0xe2, 0x00};
    static const uint8_t health_reply[] = {0x04, 0x01, 0x82, 0x02, 0x02, 0x01, 0x01, 0x03, 0x7c, 0x65, 0x00};
    static const uint8_t printer_request[] = {0x04, 0x01, 0x03, 0x03, 0x02, 0x09, 0x0c, 0x73, 0x61, 0x6d, 0x70, 0x6c, 0x65, 0x2d, 0x30, 0x31, 0x96, 0x18, 0x00};
    static const uint8_t printer_reply[] = {0x04, 0x01, 0x83, 0x03, 0x02, 0x0a, 0x01, 0x02, 0x02, 0x0a, 0x06, 0xe8, 0xae, 0xbe, 0xe5, 0xa4, 0x87, 0x93, 0xc9, 0x00};
    static const uint8_t bad_utf8[] = {0x04, 0x01, 0x83, 0x03, 0x02, 0x05, 0x01, 0x02, 0x02, 0x05, 0x01, 0xff, 0xf7, 0xcd, 0x00};
    static const uint8_t wrong_sequence[] = {0x04, 0x01, 0x81, 0x02, 0x02, 0x01, 0x04, 0x01, 0xbd, 0xbb, 0x00};
    static const uint8_t hello_next[] = {0x04, 0x01, 0x81, 0x04, 0x02, 0x01, 0x04, 0x01, 0x38, 0x76, 0x00};
    static const uint8_t health_next[] = {0x04, 0x01, 0x82, 0x05, 0x02, 0x01, 0x01, 0x03, 0xa8, 0x02, 0x00};
    static const uint8_t auth_required[] = {0x04, 0x01, 0x83, 0x06, 0x02, 0x01, 0x04, 0x03, 0xb9, 0x99, 0x00};
    static const uint8_t wifi_lost[] = {0x04, 0x01, 0x81, 0x07, 0x02, 0x01, 0x01, 0x03, 0xcb, 0x88, 0x00};
    static const uint8_t reconnect[] = {0x04, 0x01, 0x81, 0x08, 0x02, 0x01, 0x04, 0x01, 0x13, 0xfd, 0x00};
    static const uint8_t outage[] = {0x04, 0x01, 0x82, 0x09, 0x02, 0x01, 0x04, 0x02, 0xc1, 0xa9, 0x00};
    StartTestDisplay();
    PrinterLink_Init(CaptureRequest, 0);
    Check(PrinterLink_SetPrinterId("sample-01", 0), "bind a printer");
    Check(!PrinterLink_SetPrinterId("../printer", 0) && !PrinterLink_SetPrinterId("..", 0),
          "reject ambiguous printer IDs");
    PrinterUi_UseLiveBridge();
    PrinterUi_Init(lv_screen_active());
    Advance(5);
    RequireLabel("ESP32 未连接");
    RequireLabel("实时队列接口待接入");
    PrinterLink_Poll(0);
    ExpectRequest(hello_request, sizeof(hello_request));

    uint8_t bad_crc[sizeof(hello_reply)];
    memcpy(bad_crc, hello_reply, sizeof(bad_crc));
    bad_crc[sizeof(bad_crc) - 2u] ^= 1u;
    SerialReply(bad_crc, sizeof(bad_crc), 10);
    SerialReply(wrong_sequence, sizeof(wrong_sequence), 11);
    for (unsigned i = 0; i < 200; ++i) {
        PrinterLink_Receive(0xFF, 12);
    }
    PrinterLink_Receive(0, 12);
    Check(!PrinterLink_Get()->bridge_online, "bad CRC, sequence and oversize frame are discarded");

    SerialReply(hello_reply, 4, 13);
    Check(!PrinterLink_Get()->bridge_online, "fragment does not advance the state");
    SerialReply(hello_reply + 4, sizeof(hello_reply) - 4, 14);
    Check(PrinterLink_Get()->bridge_online && PrinterLink_Get()->wifi_connected, "serial handshakes");
    PrinterLink_Poll(14);
    ExpectRequest(health_request, sizeof(health_request));
    SerialReply(health_reply, sizeof(health_reply), 15);
    PrinterLink_Poll(15);
    ExpectRequest(printer_request, sizeof(printer_request));
    SerialReply(bad_utf8, sizeof(bad_utf8), 16);
    Check(!PrinterLink_Get()->printer_valid, "reject invalid UTF-8 display name");
    SerialReply(printer_reply, sizeof(printer_reply), 17);
    Check(PrinterLink_Get()->printer_valid && PrinterLink_Get()->state == PRINTER_PROCESSING &&
          PrinterLink_Get()->accepting == PRINTER_ACCEPTING_UNKNOWN,
          "use actual printer state and expose unknown accepting status");
    Advance(150);
    RequireLabel("设备");
    RequireLabel("打印中");
    Snapshot("bridge-live.rgb565");
    Tap(44, 253);
    RequireLabel("接单状态：未知");

    PrinterLink_Poll(5017);
    SerialReply(hello_next, sizeof(hello_next), 5020);
    PrinterLink_Poll(5020);
    SerialReply(health_next, sizeof(health_next), 5021);
    PrinterLink_Poll(5021);
    SerialReply(auth_required, sizeof(auth_required), 5022);
    Check(PrinterLink_Get()->server_online && !PrinterLink_Get()->printer_valid &&
          PrinterLink_Get()->result == PRINTER_LINK_AUTH_REQUIRED, "auth differs from offline");
    SerialReply(printer_reply, sizeof(printer_reply), 5023);
    Check(!PrinterLink_Get()->printer_valid, "late or duplicate reply cannot restore stale data");
    Advance(150);
    RequireLabel("设备授权失败");

    PrinterLink_Poll(10022);
    SerialReply(wifi_lost, sizeof(wifi_lost), 10023);
    Check(PrinterLink_Get()->bridge_online && !PrinterLink_Get()->wifi_connected &&
          !PrinterLink_Get()->server_online, "Wi-Fi loss invalidates network state");
    PrinterLink_Poll(15023);
    SerialReply(reconnect, sizeof(reconnect), 15024);
    PrinterLink_Poll(15024);
    SerialReply(outage, sizeof(outage), 15025);
    Check(PrinterLink_Get()->bridge_online && PrinterLink_Get()->wifi_connected &&
          !PrinterLink_Get()->server_online, "GoPrint outage differs from Wi-Fi loss");
    PrinterLink_Poll(20025);
    PrinterLink_Poll(21025);
    Check(!PrinterLink_Get()->bridge_online, "HELLO timeout invalidates the session");
    Advance(150);
    RequireLabel("ESP32 未连接");
    Tap(44, 120);
    Tap(153, 182);
    RequireLabel("黑白打印机");
    Check(strcmp(PrinterLink_Get()->printer_id, "sast-printer") == 0 &&
          !PrinterLink_Get()->printer_valid, "home selects the black-and-white queue");
    Tap(153, 182);
    RequireLabel("彩色打印机");
    Check(strcmp(PrinterLink_Get()->printer_id, "sast-color-printer") == 0 &&
          !PrinterLink_Get()->printer_valid, "home selects the color queue without stale status");
    printf("PASS: UART protocol frames, fragmentation, overflow, CRC, UTF-8, auth, offline and timeout UI\n");
}

static bool WindowHasRendered(HWND window)
{
    RECT client;
    if (!GetClientRect(window, &client) || client.right <= 0 || client.bottom <= 0) {
        return false;
    }
    HDC dc = GetDC(window);
    if (dc == NULL) {
        return false;
    }
    /* The left edge of the sidebar is navy on the home page. */
    const COLORREF pixel = GetPixel(dc, client.right / 250, client.bottom / 2);
    ReleaseDC(window, dc);
    return pixel != CLR_INVALID && GetRValue(pixel) < 45 && GetGValue(pixel) < 70 &&
           GetBValue(pixel) >= 55 && GetBValue(pixel) < 110;
}

int main(int argc, char **argv)
{
    lv_init();
    const bool fallback = argc > 1 && strcmp(argv[1], "--fallback-smoke") == 0;
    if (!fallback) {
        OpenFontPackage();
    }
    if (argc > 1 && (strcmp(argv[1], "--smoke") == 0 || fallback)) {
        TestCompleteFont();
        Smoke();
        return 0;
    }
    if (argc > 1 && strcmp(argv[1], "--bridge-smoke") == 0) {
        BridgeSmoke();
        return 0;
    }
    const bool check_window = argc > 1 && strcmp(argv[1], "--window-smoke") == 0;
    display = lv_windows_create_display(L"SAST Printer Terminal - Preview",
                                        WIDTH, HEIGHT, 100, true, true);
    if (display == NULL || lv_windows_acquire_pointer_indev(display) == NULL) {
        return 1;
    }
    const HWND window = lv_windows_get_display_window_handle(display);
    if (!IsWindow(window)) {
        return 1;
    }
    PrinterUi_Init(lv_screen_active());
    const uint32_t started = lv_tick_get();
    bool repaint_requested = false;
    bool close_requested = false;
    for (;;) {
        lv_timer_handler();
        if (check_window && !close_requested) {
            const uint32_t elapsed = lv_tick_get() - started;
            if (elapsed >= 5000u) {
                fputs("Windows preview did not paint the home page\n", stderr);
                return 2;
            }
            if (!repaint_requested && elapsed >= 150u && WindowHasRendered(window)) {
                InvalidateRect(window, NULL, TRUE);
                repaint_requested = true;
            }
            if (repaint_requested && elapsed >= 600u && WindowHasRendered(window)) {
                printf("PASS: First paint and repaint of Windows LVGL home (%ld x %ld)\n",
                       (long)lv_display_get_horizontal_resolution(display),
                       (long)lv_display_get_vertical_resolution(display));
                fflush(stdout);
                PostMessageW(window, WM_CLOSE, 0, 0);
                close_requested = true;
            }
        }
        Sleep(5);
    }
}
