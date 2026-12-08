#ifndef W25Q32_H
#define W25Q32_H

#include <stddef.h>
#include <stdint.h>

#define W25Q32_CAPACITY_BYTES (4u * 1024u * 1024u)
#define W25Q32_PAGE_BYTES     256u
#define W25Q32_SECTOR_BYTES   4096u

typedef enum
{
    W25Q32_OK,
    W25Q32_BAD_ARGUMENT,
    W25Q32_NOT_DETECTED,
    W25Q32_SPI_ERROR,
    W25Q32_TIMEOUT,
    W25Q32_WRITE_REJECTED,
    W25Q32_NEEDS_ERASE,
    W25Q32_VERIFY_ERROR,
} W25Q32_Result;

typedef struct
{
    uint8_t jedec_id[3];
    uint8_t status[3];
    uint8_t sfdp_signature[4];
} W25Q32_Info;

/* Blocking foreground API. Call Probe after GPIO and SPI5 initialization. */
W25Q32_Result W25Q32_Probe(W25Q32_Info *info);
W25Q32_Result W25Q32_Read(uint32_t address, void *data, size_t length);
/* The write must fit in one 256-byte page. No implicit sector erase. */
W25Q32_Result W25Q32_ProgramPage(uint32_t address, const void *data, size_t length);
/* Use a 4 KiB-aligned address in a sector assigned to the caller. */
W25Q32_Result W25Q32_EraseSector(uint32_t address);

#endif
