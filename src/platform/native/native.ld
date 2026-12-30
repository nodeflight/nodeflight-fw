/*
 * The linker script of the native target: an addition to the default script
 * of the host's linker, given with -Wl,-T,native.ld. It adds what
 * src/platform/cortex_m/linker/cortex_m.ld gives the core: the heap of
 * FreeRTOS, the region of the internal disk (l1conf), and the bounds of the
 * build ID.
 */

/*
 * The build ID (--build-id), which core/identity.c reads at run time. The
 * default script places its note in a loaded segment.
 */
PROVIDE_HIDDEN (__nf_build_id_start = ADDR (.note.gnu.build-id));
PROVIDE_HIDDEN (__nf_build_id_end = ADDR (.note.gnu.build-id) + SIZEOF (.note.gnu.build-id));

/*
 * Memory that the program fills at run time, zeroed at the start as .bss:
 * the heap of FreeRTOS (integration/heap.c), and the internal disk, which
 * platform_init loads from the image file of NODEFLIGHT_L1CONF.
 */
SECTIONS
{
  .nf_heap (NOLOAD) : ALIGN(16)
  {
    PROVIDE_HIDDEN (__heap_start = .);
    . += 1M;
    PROVIDE_HIDDEN (__heap_end = .);
    /* heap.c hands out blocks aligned to 8 without a check */
    ASSERT(__heap_start % 8 == 0 && __heap_end % 8 == 0, "Heap limits not aligned to 8");
  }

  .nf_l1conf (NOLOAD) : ALIGN(16)
  {
    PROVIDE_HIDDEN (__l1conf_start = .);
    . += 128K;
    PROVIDE_HIDDEN (__l1conf_end = .);
  }
}
INSERT AFTER .bss;
