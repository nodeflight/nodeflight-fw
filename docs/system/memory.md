# Memory

A control system runs for hours without supervision. Memory that is allocated and released in operation can fragment and fail at any time. The firmware therefore takes all memory during the load, and never releases it.

## Memory layout

```mermaid
flowchart LR
  subgraph flash["Flash"]
    direction TB
    prog["Firmware<br/>code, constants"] --- free["Free"] --- int["Internal disk<br/>board configuration,<br/>read only"]
  end
  subgraph ram["RAM"]
    direction TB
    isr["Interrupt stack"] --- st["Static data<br/>kernel, drivers, system tasks"] --- heap["Heap, from its start<br/>memory of the stages"] --- hf["Free"] --- kh["Heap, from its end<br/>kernel and driver objects"]
  end
  classDef fwc fill:#eaf1fa,stroke:#7a9cc6
  classDef app fill:#eaf6ec,stroke:#7fb08a
  classDef none fill:#ffffff,stroke:#aaaaaa,stroke-dasharray:4
  class prog,st,kh,isr fwc
  class int,heap app
  class free,hf none
  style flash fill:#fdf0e3,stroke:#d09a6a
  style ram fill:#fff3c4,stroke:#b8962e
```

*Memory areas, lowest address at the top. Blue: firmware. Green: content from the configuration*

- **Separate flash areas.** Firmware and board configuration have their own flash sectors, so each can be written alone.
- **Interrupt stack.** All interrupts share one stack. Task stacks need no reserve for interrupt functions. An overflow is a fault and runs the [fault handlers](safety.md#fault-halt): the stack lies at the start of the RAM, and the memory protection unit forbids every access directly below. On the RP2350 it lies at the end, and a limit register of the processor detects the overflow.
- **Hardware description.** The build generates the memory map for each chip from its [description file](descriptions.md).

Chips differ mainly in RAM. The heap limits the application size:

| Chip | Flash for firmware | Internal disk | Heap | Unused RAM |
| ---- | ------------------ | ------------- | ---- | ---------- |
| STM32F405 | 896 KB | 128 KB | 110 KB | 64 KB, not reachable by DMA |
| STM32F411, F446 | 384 KB | 128 KB | 110 KB | None |
| STM32F722 | 384 KB | 128 KB | 224 KB | None |
| STM32F745, F746 | 768 KB | 256 KB | 288 KB | None |
| STM32F765 | 1792 KB | 256 KB | 338 KB | 143 KB |
| nRF52840 | 896 KB | 128 KB | 239 KB | None |
| RP2350, 2 MB flash | 1920 KB | 128 KB | 500 KB | None |
| RP2350, 4 MB flash | 3968 KB | 128 KB | 500 KB | None |

*Heap values are rounded and change slightly with each firmware version. The unused RAM is a separate address range, which the heap does not include. On the F765, the interrupt stack lies there*

### Fast memory

On the STM32F722, F745 and F746, the first 64 KB of the RAM are fast memory (DTCM), which the processor reaches directly. The rest lies behind a bus. The firmware places nothing by hand: the order of the areas decides.

| Area | Place |
| ---- | ----- |
| Interrupt stack, static data | Fast |
| Kernel objects that the calls of a stage use, see below | Fast for the first 12 KB, then slow |
| Memory of the stages, with the stacks of the schedules | Fast for the first 32 KB of all stages together, then slow |
| Other kernel and driver objects | Slow, unless the application fills almost the whole RAM |

A schedule in the fast memory runs in less time. A stage that loads later than the first 32 KB is slower, but works the same.

Each call from a stage into the kernel uses the control block of its task, the second stack of the task in the kernel, the table of kernel objects and often a schedule. The static data has a pool for these, on all STM32F7. It has room for 12 tasks of stages, 63 kernel objects and 6 schedules. The later ones are at the end of the heap. The pool does not count as heap. On the STM32F765, the static data is in the slow memory too.

On all STM32F7, the code of the kernel that runs in each run of a schedule is in a fast memory of its own (ITCM): task switch, notifications, time, permits and the start of a motor frame. It has no cache, so its time does not depend on the place of other code. A function of the firmware gets there by the tag `FAST_CODE` in its source, a FreeRTOS function by its name in `cortex_m.ld`.

## Heap

The heap fills from both ends, in configuration order:

```mermaid
flowchart LR
  a["Stage 1<br/>modules, values of parameters,<br/>task stacks"] --- b["Stage 2"] --- c["Stage 3"] --- d["Unused"] --- k["Kernel memory<br/>of all stages<br/>tasks, drivers, links,<br/>privileged modules,<br/>names of parameters"]
  classDef fwc fill:#eaf1fa,stroke:#7a9cc6
  classDef app fill:#eaf6ec,stroke:#7fb08a
  classDef none fill:#ffffff,stroke:#aaaaaa,stroke-dasharray:4
  class a,b,c app
  class d none
  class k fwc
```

*Heap content after the load. The memory of a stage is one block, and holds what its modules write.*

The name and the range of a parameter are in the memory of the kernel, and its value in that of the stage.

A privileged module has its storage in the memory of the kernel. The firmware calls functions through that storage, or tasks of several stages use it: the log output, NFCP and its monitors, the recorder, the fault report and the SD card. The [module description](../module_description_format.md#nodes) marks them.

- Only the loader takes memory. The firmware refuses each request after the load, also after a load that stopped, and logs `[memory error]: Request after load: <n> B`. The free memory then stays the same until a restart, and a task cannot run out of heap in operation.
- One exception exists, in the native program only: the [batch mode](../simulation.md) of the simulation opens its recordings after the load, when it knows the channels of the configuration. Its memory comes from the same heap. No device has this mode, and the interactive simulation refuses as a device does.
- A line that needs too much memory stops the load, and the error gives the missing size. Started stages continue.
- The log shows the heap use after the load.
- Sample buffers for a host or a recording are often the largest blocks. Their size is a configuration value.

## Task stacks

Each task has its own stack with a fixed size. The size follows the task type, not the configuration:

| Task type | Stack | Location |
| --------- | ----- | -------- |
| Schedule | 1 KB | Heap |
| Sensor, receiver and memory card driver | 1 KB | Heap |
| Host protocol, recorder | 3 KB, since file access needs more | Heap |
| System tasks: load, log, fault monitoring, USB | 0.5 to 4 KB | Static data |

All modules in a schedule share its stack, one after the other. More modules therefore need no larger stack.

An overflow damages the memory below the stack. Two checks detect it, and each leads to a [fault halt](safety.md#fault-halt):

| Check | CPU family | Detection |
| ----- | ---------- | --------- |
| Stack pointer at each task switch | All | Late, and only if the overflow still exists at the switch |
| Stack limit register | RP2350 | At once, by the processor |

The log lists the smallest free stack that each task had so far.
