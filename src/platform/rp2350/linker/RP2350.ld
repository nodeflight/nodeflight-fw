/* The regions RAM, FLASH_APP and FLASH_L1CONF are those of memory.ld, which
   the build generates from the chip node of the hardware description of the
   family and the link reads before this script (docs/hardware_descriptions.md) */

ENTRY(Reset_Handler)

/* The main stack: main() until the scheduler starts, then the interrupts.
   Reset_Handler sets the stack limit to its start, 8-byte aligned */
_Main_Stack_Size = 2K;
_estack = ORIGIN(RAM) + LENGTH(RAM);
_smain_stack = _estack - _Main_Stack_Size;

PROVIDE_HIDDEN(__l1conf_start = ORIGIN(FLASH_L1CONF));
PROVIDE_HIDDEN(__l1conf_end = ORIGIN(FLASH_L1CONF) + LENGTH(FLASH_L1CONF));

SECTIONS
{
  /* At the start of the image: the bootrom takes the vector table from there,
     and searches the first 4 kB for the image definition (datasheet 5.9.5.1,
     page 389) */
  .isr_vector :
  {
    KEEP(*(.isr_vector))
    . = ALIGN(4);
    KEEP(*(.image_def))
    ASSERT(. - ORIGIN(FLASH_APP) <= 4K, "Image definition outside the first 4 kB");
  } >FLASH_APP

  /* The build ID (--build-id), which core/identity.c reads at run time */
  .note.gnu.build-id :
  {
    PROVIDE_HIDDEN(__nf_build_id_start = .);
    KEEP(*(.note.gnu.build-id))
    PROVIDE_HIDDEN(__nf_build_id_end = .);
  } >FLASH_APP

  .text :
  {
    . = ALIGN(4);
    *(.text .text*)
    . = ALIGN(4);
  } >FLASH_APP

  .rodata :
  {
    . = ALIGN(4);
    *(.rodata .rodata*)
    . = ALIGN(4);
  } >FLASH_APP

  .ARM.extab : { *(.ARM.extab* .gnu.linkonce.armextab.*) } >FLASH_APP
  .ARM.exidx :
  {
    __exidx_start = .;
    *(.ARM.exidx*)
    __exidx_end = .;
  } >FLASH_APP

  /* The reset handler copies it from its load address after the code */
  _sidata = LOADADDR(.data);
  .data :
  {
    . = ALIGN(4);
    _sdata = .;
    *(.data .data*)
    /* Code that runs from RAM: __not_in_flash() of the Pico SDK, which the
       interrupt path of TinyUSB uses */
    *(.time_critical*)
    . = ALIGN(4);
    _edata = .;
  } >RAM AT> FLASH_APP

  .bss (NOLOAD) :
  {
    . = ALIGN(4);
    _sbss = .;
    *(.bss .bss*)
    *(COMMON)
    . = ALIGN(4);
    _ebss = .;
  } >RAM

  /* The heap, up to the main stack. NOLOAD: lld otherwise stores the section in
     the ELF file, and the .bin image spans from flash to RAM */
  .heap (NOLOAD) :
  {
    . = ALIGN(8);
    PROVIDE(__heap_start = .);
    . = _smain_stack;
    PROVIDE(__heap_end = .);
    /* heap.c hands out blocks aligned to 8 without a check */
    ASSERT(__heap_start % 8 == 0 && __heap_end % 8 == 0, "Heap limits not aligned to 8");
  } >RAM

  .ARM.attributes 0 : { *(.ARM.attributes) }
}
