#include <stdint.h>
#include "stm32f429xx.h"

#define MAILBOX ((volatile uint32_t *)0x20003F00u)
#define BUFFER ((const uint8_t *)0x20004000u)
#define CAPACITY (4u * 1024u * 1024u)
#define BUFFER_SIZE (128u * 1024u)
#define CS (1u << 6)

enum { OP_IDENTIFY = 1, OP_CHIP_ERASE, OP_PROGRAM };

static uint8_t Exchange(uint8_t data)
{
    while ((SPI5->SR & SPI_SR_TXE) == 0) {}
    *(volatile uint8_t *)&SPI5->DR = data;
    while ((SPI5->SR & SPI_SR_RXNE) == 0) {}
    return *(volatile uint8_t *)&SPI5->DR;
}

static void Select(void)
{
    GPIOF->BSRR = CS << 16;
}

static void Deselect(void)
{
    while ((SPI5->SR & SPI_SR_BSY) != 0) {}
    GPIOF->BSRR = CS;
}

static void Send(uint8_t command)
{
    Select();
    Exchange(command);
    Deselect();
}

static uint8_t Status(void)
{
    Select();
    Exchange(0x05);
    const uint8_t result = Exchange(0xFF);
    Deselect();
    return result;
}

static void Address(uint32_t address)
{
    Exchange((uint8_t)(address >> 16));
    Exchange((uint8_t)(address >> 8));
    Exchange((uint8_t)address);
}

static uint32_t Identify(void)
{
    Send(0xAB);
    for (volatile uint32_t i = 0; i < 1000u; ++i) {}
    Select();
    Exchange(0x9F);
    uint32_t id = Exchange(0xFF);
    id = (id << 8) | Exchange(0xFF);
    id = (id << 8) | Exchange(0xFF);
    Deselect();
    MAILBOX[4] = id;
    return id;
}

static uint32_t WaitReady(void)
{
    /* SWD also imposes a wall-clock timeout, including on a stopped SPI clock. */
    for (uint32_t i = 0; i < 12000000u; ++i) {
        if ((Status() & 1u) == 0) {
            return 0;
        }
    }
    return 3;
}

static uint32_t Verify(uint32_t address, uint32_t length, const uint8_t *data)
{
    Select();
    Exchange(0x03);
    Address(address);
    for (uint32_t i = 0; i < length; ++i) {
        if (Exchange(0xFF) != (data != 0 ? data[i] : 0xFF)) {
            Deselect();
            MAILBOX[5] = address + i;
            return 5;
        }
    }
    Deselect();
    return 0;
}

static uint32_t WriteEnable(void)
{
    Send(0x06);
    return (Status() & 2u) != 0 ? 0 : 4;
}

static uint32_t Erase(void)
{
    if (WriteEnable() != 0) {
        return 4;
    }
    Send(0xC7);
    uint32_t result = WaitReady();
    if (result == 0) {
        result = Verify(0, CAPACITY, 0);
    }
    return result;
}

static uint32_t Program(uint32_t address, uint32_t length)
{
    if (address >= CAPACITY || length == 0 || length > CAPACITY - address ||
        length > BUFFER_SIZE || (address & 255u) != 0) {
        return 2;
    }
    for (uint32_t offset = 0; offset < length; offset += 256u) {
        if (WriteEnable() != 0) {
            return 4;
        }
        Select();
        Exchange(0x02);
        Address(address + offset);
        const uint32_t count = length - offset < 256u ? length - offset : 256u;
        for (uint32_t i = 0; i < count; ++i) {
            Exchange(BUFFER[offset + i]);
        }
        Deselect();
        const uint32_t result = WaitReady();
        if (result != 0) {
            return result;
        }
    }
    return Verify(address, length, BUFFER);
}

static void InitSpi(void)
{
    RCC->AHB1ENR |= RCC_AHB1ENR_GPIOFEN;
    RCC->APB2ENR |= RCC_APB2ENR_SPI5EN;
    (void)RCC->APB2ENR;
    GPIOF->BSRR = CS;
    GPIOF->OTYPER &= ~(CS | (7u << 7));
    GPIOF->PUPDR = (GPIOF->PUPDR & ~(0xFFu << 12)) | (1u << 12) | (1u << 16);
    GPIOF->OSPEEDR = (GPIOF->OSPEEDR & ~(0xFFu << 12)) | (0x55u << 12);
    GPIOF->AFR[0] = (GPIOF->AFR[0] & ~(0xFu << 28)) | (5u << 28);
    GPIOF->AFR[1] = (GPIOF->AFR[1] & ~0xFFu) | 0x55u;
    GPIOF->MODER = (GPIOF->MODER & ~(0xFFu << 12)) | (0xA9u << 12);
    SPI5->CR1 = 0;
    SPI5->CR2 = 0;
    SPI5->CR1 = SPI_CR1_MSTR | SPI_CR1_SSM | SPI_CR1_SSI | SPI_CR1_BR_2 | SPI_CR1_SPE;
}

__attribute__((used, section(".text.entry"), noreturn))
void Loader(void)
{
    InitSpi();
    uint32_t result = Identify() == 0xEF4016u ? WaitReady() : 1;
    const uint32_t operation = MAILBOX[0];
    if (result == 0 && operation == OP_CHIP_ERASE) {
        result = Erase();
    } else if (result == 0 && operation == OP_PROGRAM) {
        result = Program(MAILBOX[1], MAILBOX[2]);
    } else if (result == 0 && operation != OP_IDENTIFY) {
        result = 2;
    }
    MAILBOX[3] = result;
    __DSB();
    __BKPT(0);
    for (;;) {}
}
