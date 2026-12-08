#include "printer_ui_mock.h"

static const PrinterJob jobs[] = {
    {"课程作业_数据结构.pdf", "14:22", 3421, 28, JOB_PRINTING},
    {"实验报告-第3次.docx", "14:18", 3420, 12, JOB_WAITING},
    {"计算机网络复习资料_期末考试重点与习题解析_2026.pdf", "14:17", 3419, 56, JOB_WAITING},
    {"图书馆值班表_12月.xlsx", "14:12", 3418, 4, JOB_WAITING},
    {"课程设计_打印参数测试.pdf", "14:05", 3416, 8, JOB_ERROR},
};

static const PrinterJob duplex_jobs[] = {
    {"操作系统实验报告_双面.pdf", "14:24", 3422, 16, JOB_DUPLEX},
    {"课程设计说明书_双面.pdf", "14:25", 3423, 24, JOB_DUPLEX},
};

static const PrinterJob color_jobs[] = {
    {"课程设计说明书.pdf", "14:23", 4421, 12, JOB_PRINTING},
    {"实验报告.docx", "14:19", 4420, 8, JOB_WAITING},
};

static const PrinterJob color_duplex_jobs[] = {
    {"实验报告_双面.pdf", "14:24", 4422, 12, JOB_DUPLEX},
    {"课程作业_双面.pdf", "14:25", 4423, 8, JOB_DUPLEX},
};

static const PrinterJob *DuplexJobs(const PrinterMock *mock)
{
    return mock->color_printer ? color_duplex_jobs : duplex_jobs;
}

void PrinterMock_SetPreview(PrinterMock *mock, PrinterPreview preview, uint32_t now)
{
    mock->preview = preview;
    if (preview == PREVIEW_NORMAL) {
        mock->duplex_id = 0;
        mock->second_duplex = false;
    } else if (preview == PREVIEW_DUPLEX || preview == PREVIEW_TWO_DUPLEX) {
        mock->duplex_id = DuplexJobs(mock)[0].id;
        mock->duplex_due = now + 480000u;
        mock->second_duplex = preview == PREVIEW_TWO_DUPLEX;
    }
}

const PrinterJob *PrinterMock_Duplex(const PrinterMock *mock)
{
    const PrinterJob *items = DuplexJobs(mock);
    for (size_t i = 0; i < sizeof(duplex_jobs) / sizeof(duplex_jobs[0]); ++i) {
        if (items[i].id == mock->duplex_id) {
            return &items[i];
        }
    }
    return NULL;
}

size_t PrinterMock_ReadJobs(const PrinterMock *mock, const PrinterJob **list)
{
    size_t count = 0;
    const PrinterJob *duplex = PrinterMock_Duplex(mock);
    if (duplex != NULL) {
        list[count++] = duplex;
    }
    const PrinterJob *items = mock->color_printer ? color_jobs : jobs;
    const size_t n = mock->color_printer ? sizeof(color_jobs) / sizeof(color_jobs[0]) :
                                          sizeof(jobs) / sizeof(jobs[0]);
    for (size_t i = 0; i < n; ++i) {
        list[count++] = &items[i];
    }
    return count;
}

uint32_t PrinterMock_Remaining(const PrinterMock *mock, uint32_t now)
{
    const int32_t remaining = (int32_t)(mock->duplex_due - now);
    return mock->duplex_id != 0 && remaining > 0 ? ((uint32_t)remaining + 999u) / 1000u : 0u;
}

bool PrinterMock_IsOnline(const PrinterMock *mock)
{
    return mock->preview != PREVIEW_OFFLINE && mock->preview != PREVIEW_SERVER_DOWN;
}

static bool CanAct(const PrinterMock *mock, PrinterMockAction action, uint32_t now)
{
    return PrinterMock_IsOnline(mock) &&
           (action == MOCK_REPORT ||
            (mock->preview != PREVIEW_STOPPED && PrinterMock_Remaining(mock, now) != 0));
}

bool PrinterMock_Start(PrinterMock *mock, PrinterMockAction action, uint32_t now)
{
    if (action == MOCK_NONE || mock->action != MOCK_NONE || !CanAct(mock, action, now)) {
        return false;
    }
    mock->action = action;
    mock->action_due = now + 450u;
    return true;
}

PrinterMockAction PrinterMock_Poll(PrinterMock *mock, uint32_t now, bool *success)
{
    const PrinterMockAction action = mock->action;
    if (action == MOCK_NONE || (int32_t)(now - mock->action_due) < 0) {
        return MOCK_NONE;
    }
    mock->action = MOCK_NONE;
    *success = CanAct(mock, action, now);
    if (!*success) {
        return action;
    }
    switch (action) {
        case MOCK_REPORT:
            ++mock->report_id;
            break;
        case MOCK_EXTEND:
            mock->duplex_due += 300000u;
            break;
        case MOCK_CONTINUE:
        case MOCK_CANCEL:
            mock->duplex_id = mock->second_duplex ? DuplexJobs(mock)[1].id : 0;
            mock->second_duplex = false;
            mock->duplex_due = now + 480000u;
            break;
        default:
            break;
    }
    return action;
}
