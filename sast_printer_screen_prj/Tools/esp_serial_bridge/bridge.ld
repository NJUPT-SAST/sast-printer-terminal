ENTRY(Loader)

MEMORY
{
  CODE (rx) : ORIGIN = 0x20000000, LENGTH = 8K
}

SECTIONS
{
  .text :
  {
    KEEP(*(.text.entry))
    *(.text*) *(.rodata*)
  } > CODE

  .data : { *(.data*) } > CODE
  .bss (NOLOAD) : { *(.bss*) *(COMMON) } > CODE

  ASSERT(SIZEOF(.data) == 0, "SRAM bridge cannot use startup-initialized data")
  ASSERT(SIZEOF(.bss) == 0, "SRAM bridge must explicitly initialize its state")
}
