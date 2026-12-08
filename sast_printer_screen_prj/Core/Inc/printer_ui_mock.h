#ifndef PRINTER_UI_MOCK_H
#define PRINTER_UI_MOCK_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef enum {
    JOB_PRINTING, JOB_WAITING, JOB_DUPLEX, JOB_ERROR
} PrinterJobStatus;

typedef struct {
    const char *name;
    const char *time;
    uint16_t id;
    uint16_t pages;
    PrinterJobStatus status;
} PrinterJob;

typedef enum {
    PREVIEW_NORMAL, PREVIEW_DUPLEX, PREVIEW_TWO_DUPLEX, PREVIEW_OFFLINE,
    PREVIEW_SERVER_DOWN, PREVIEW_STOPPED
} PrinterPreview;

typedef enum {
    MOCK_NONE, MOCK_CONTINUE, MOCK_EXTEND, MOCK_CANCEL, MOCK_REPORT
} PrinterMockAction;

typedef struct {
    PrinterPreview preview;
    PrinterMockAction action;
    uint32_t action_due;
    uint32_t duplex_due;
    uint16_t duplex_id;
    uint16_t report_id;
    bool second_duplex;
    bool color_printer;
} PrinterMock;

void PrinterMock_SetPreview(PrinterMock *mock, PrinterPreview preview, uint32_t now);
size_t PrinterMock_ReadJobs(const PrinterMock *mock, const PrinterJob **jobs);
const PrinterJob *PrinterMock_Duplex(const PrinterMock *mock);
uint32_t PrinterMock_Remaining(const PrinterMock *mock, uint32_t now);
bool PrinterMock_IsOnline(const PrinterMock *mock);
bool PrinterMock_Start(PrinterMock *mock, PrinterMockAction action, uint32_t now);
PrinterMockAction PrinterMock_Poll(PrinterMock *mock, uint32_t now, bool *success);

#define PRINTER_MOCK_MAX_JOBS 8

#endif
