/* The ESP32-S3 regions net-task-flash.sh reads. __eh_frame names an empty
   table (one zero terminator): the fixture has no landing pads. */
ENTRY(netReapLoop)
SECTIONS {
  .flash.text 0x42000000 : { *(.literal*) *(.text*) }
  .flash.rodata 0x3C000020 : { *(.rodata*) . = ALIGN(4); __eh_frame = .; LONG(0) }
  .dram0.data 0x3FC90000 : { *(.data*) *(.bss*) *(COMMON) }
  /DISCARD/ : { *(.comment) *(.xtensa.info) *(.eh_frame*) }
}
