/* The regions RAM, RAM_STACK, FAST_CODE, FLASH_APP and FLASH_L1CONF are those of memory.ld,
   which the build generates from the chip node of the hardware description of
   the family and the link reads before this script
   (docs/hardware_descriptions.md) */

ENTRY(Reset_Handler)

/* The main stack: main() until the scheduler starts, then the interrupts. All
   interrupt levels nested take 972 bytes on the STM32 and 740 on the nRF52840,
   calculated from the image. The rest is room for one more level as deep as the
   interrupt of USB. */
_Main_Stack_Size = 1280;

PROVIDE_HIDDEN(__l1conf_start = ORIGIN(FLASH_L1CONF));
PROVIDE_HIDDEN(__l1conf_end = ORIGIN(FLASH_L1CONF) + LENGTH(FLASH_L1CONF));

SECTIONS
{
  .isr_vector :
  {
    . = ALIGN(4);
    KEEP(*(.isr_vector))
    . = ALIGN(4);
  } >FLASH_APP

  /* The build ID (--build-id), which core/identity.c reads at run time */
  .note.gnu.build-id :
  {
    PROVIDE_HIDDEN (__nf_build_id_start = .);
    KEEP (*(.note.gnu.build-id))
    PROVIDE_HIDDEN (__nf_build_id_end = .);
  } >FLASH_APP

  /* The code that runs most often, before .text, which takes the rest. On a chip
     with a RAM for code, fast_code.c copies it there from the flash. */
  .fast_code :
  {
    . = ALIGN(4);
    PROVIDE_HIDDEN (__fast_code_start = .);
    /* Our own functions, by FAST_CODE() of integration/fast_code.h. A function
       does not have the dot in its own name */
    *(.text.fast.*)

    /* What FreeRTOS executes in each run of a schedule. By the names of the
       functions, since vendor/ stays as it is: a new name drops out silently.
       None of them may run before fast_code.c */
    *(.text.vTaskSwitchContext .text.xTaskResumeAll .text.vTaskSuspendAll)
    *(.text.xTaskGetCurrentTaskHandle .text.uxTaskGetTaskNumber)
    *(.text.pvTaskGetThreadLocalStoragePointer)
    *(.text.xTaskGenericNotify .text.xTaskGenericNotifyFromISR .text.xTaskGenericNotifyWait)
    *(.text.uxListRemove .text.vListInsert .text.vListInsertEnd)
    *(.text.vPortEnterCritical .text.vPortExitCritical .text.vPortValidateInterruptPriority)
    . = ALIGN(4);
    PROVIDE_HIDDEN (__fast_code_end = .);
  } >FAST_CODE AT>FLASH_APP
  PROVIDE_HIDDEN (__fast_code_load = LOADADDR(.fast_code));

  .text :
  {
    . = ALIGN(4);
    *(.text)           /* .text sections (code) */
    *(.text*)          /* .text* sections (code) */
    *(.glue_7)         /* glue arm to thumb code */
    *(.glue_7t)        /* glue thumb to arm code */
    *(.eh_frame)

    KEEP (*(.init))
    KEEP (*(.fini))

    . = ALIGN(4);
    _etext = .;        /* define a global symbols at end of code */
  } >FLASH_APP

  .rodata :
  {
    . = ALIGN(4);
    *(.rodata)         /* .rodata sections (constants, strings, etc.) */
    *(.rodata*)        /* .rodata* sections (constants, strings, etc.) */

    . = ALIGN(4);
  } >FLASH_APP

  .ARM.extab   : { *(.ARM.extab* .gnu.linkonce.armextab.*) } >FLASH_APP
  .ARM : {
    __exidx_start = .;
    *(.ARM.exidx*)
    __exidx_end = .;
  } >FLASH_APP

  /* __libc_init_array() of picolibc runs the constructors between the symbols __bothinit_array_*: both arrays, one
     after the other. Without the symbols it runs none, and the link does not fail. */
  .preinit_array     :
  {
    PROVIDE_HIDDEN (__bothinit_array_start = .);
    PROVIDE_HIDDEN (__preinit_array_start = .);
    KEEP (*(.preinit_array*))
    PROVIDE_HIDDEN (__preinit_array_end = .);
  } >FLASH_APP

  .init_array :
  {
    PROVIDE_HIDDEN (__init_array_start = .);
    KEEP (*(SORT(.init_array.*)))
    KEEP (*(.init_array*))
    PROVIDE_HIDDEN (__init_array_end = .);
    PROVIDE_HIDDEN (__bothinit_array_end = .);
  } >FLASH_APP
  
  .fini_array :
  {
    PROVIDE_HIDDEN (__fini_array_start = .);
    KEEP (*(SORT(.fini_array.*)))
    KEEP (*(.fini_array*))
    PROVIDE_HIDDEN (__fini_array_end = .);
  } >FLASH_APP

  /* At the start of the RAM, with no memory below: an overflow reaches no
     other data. The MPU region of stack_guard.h below it turns the overflow into
     a fault; some chips drop a write there without a bus fault. */
  .main_stack (NOLOAD) :
  {
    ASSERT(. == ORIGIN(RAM_STACK), "Main stack not at start of RAM");
    __stack_guard_start = . - 8K;
    ASSERT(__stack_guard_start % 8K == 0, "Stack guard not aligned to its size");
    . += _Main_Stack_Size;
    ASSERT(. % 8 == 0, "End of main stack not aligned to 8");
    _estack = .;
  } >RAM_STACK

  /* used by the startup to initialize data */
  _sidata = LOADADDR(.data);

  /* Initialized data sections goes into RAM, load LMA copy after code */
  .data : 
  {
    . = ALIGN(4);
    _sdata = .;        /* create a global symbol at data start */
    *(.data)           /* .data sections */
    *(.data*)          /* .data* sections */

    . = ALIGN(4);
    _edata = .;        /* define a global symbol at data end */
  } >RAM AT> FLASH_APP

  /* Uninitialized data section */
  . = ALIGN(4);
  .bss :
  {
    /* This is used by the startup in order to initialize the .bss secion */
    _sbss = .;         /* define a global symbol at bss start */
    __bss_start__ = _sbss;
    *(.bss)
    *(.bss*)
    *(COMMON)

    . = ALIGN(4);
    _ebss = .;         /* define a global symbol at bss end */
    __bss_end__ = _ebss;
  } >RAM

  /* Allocate space for heap. NOLOAD: lld otherwise stores the section in the
     ELF file, and the .bin image spans from flash to RAM */
  .heap (NOLOAD) :
  {
    . = ALIGN(8);
    PROVIDE ( __heap_start = . );
    . = ORIGIN(RAM) + LENGTH(RAM);
    PROVIDE ( __heap_end = . );
    /* heap.c hands out blocks aligned to 8 without a check */
    ASSERT(__heap_start % 8 == 0 && __heap_end % 8 == 0, "Heap limits not aligned to 8");
  } >RAM

  

  /* Remove information from the standard libraries */
  /DISCARD/ :
  {
    libc.a ( * )
    libm.a ( * )
    libgcc.a ( * )
  }

  .ARM.attributes 0 : { *(.ARM.attributes) }
}

