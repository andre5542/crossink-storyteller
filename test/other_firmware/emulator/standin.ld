ENTRY(standin_entry)
MEMORY
{
  iram (rwx) : org = 0x40380000, len = 0x10000
  dram (rw)  : org = 0x3FC90000, len = 0x10000
}
SECTIONS
{
  .app_desc : { KEEP(*(.app_desc)) } > dram
  .dram0.rodata : { *(.rodata .rodata.* .srodata .srodata.*) } > dram
  .iram0.text : { *(.text .text.*) } > iram
  /DISCARD/ : { *(.comment) *(.note*) *(.riscv.attributes) *(.eh_frame*) }
}
