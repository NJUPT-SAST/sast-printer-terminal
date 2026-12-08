ENTRY(Loader)
SECTIONS
{
  . = 0x20000000;
  .text : { KEEP(*(.text.entry)) *(.text*) *(.rodata*) }
  ASSERT(. <= 0x20003f00, "Loader overlaps mailbox")
}
