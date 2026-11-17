/* The ESP32-S3 regions heaptrap-iram.sh reasons about. */
ENTRY(heapTrapBegin)
SECTIONS {
  .iram0.text 0x40378000 : { *(.iram1*) }
  .flash.text 0x42000000 : { *(.text*) *(.literal*) }
  .flash.rodata 0x3C000020 : { *(.rodata*) }
  .dram0.bss 0x3FC90000 : { *(.data*) *(.bss*) *(COMMON) }
  .odd 0x3FF00000 (NOLOAD) : { *(.odd*) }
  /DISCARD/ : { *(.comment) *(.xtensa.info) *(.xt.*) }
}
