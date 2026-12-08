#ifndef PRINTER_LINK_H
#define PRINTER_LINK_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define PRINTER_LINK_ID_BYTES 32u
#define PRINTER_LINK_NAME_BYTES 64u

typedef enum {
    PRINTER_UNKNOWN, PRINTER_IDLE, PRINTER_PROCESSING, PRINTER_STOPPED
} PrinterLinkState;

typedef enum {
    PRINTER_ACCEPTING_UNKNOWN, PRINTER_NOT_ACCEPTING, PRINTER_ACCEPTING
} PrinterLinkAccepting;

typedef enum {
    PRINTER_LINK_OK, PRINTER_LINK_NO_WIFI, PRINTER_LINK_UNREACHABLE,
    PRINTER_LINK_AUTH_REQUIRED, PRINTER_LINK_UNAVAILABLE, PRINTER_LINK_BAD_RESPONSE,
    PRINTER_LINK_UNSUPPORTED, PRINTER_LINK_SERVER_ERROR,
    PRINTER_LINK_WAITING, PRINTER_LINK_UNBOUND
} PrinterLinkResult;

typedef struct {
    bool bridge_online, wifi_connected, server_online, printer_valid;
    PrinterLinkResult result;
    PrinterLinkState state;
    PrinterLinkAccepting accepting;
    char printer_id[PRINTER_LINK_ID_BYTES + 1];
    char printer_name[PRINTER_LINK_NAME_BYTES + 1];
} PrinterLinkSnapshot;

/* Write must consume or copy the complete frame before returning. */
typedef bool (*PrinterLinkWrite)(const uint8_t *frame, size_t length);

void PrinterLink_Init(PrinterLinkWrite write, uint32_t now);
void PrinterLink_Poll(uint32_t now);
void PrinterLink_Receive(uint8_t byte, uint32_t now);
void PrinterLink_DiscardRx(void);
bool PrinterLink_SetPrinterId(const char *id, uint32_t now);
const PrinterLinkSnapshot *PrinterLink_Get(void);
uint32_t PrinterLink_Revision(void);

#endif
