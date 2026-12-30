# System overview

NodeFlight separates the application from the firmware. The firmware provides building blocks, and a configuration file connects them at startup. One firmware image therefore serves many applications, and an application change needs no compiler.

The pages in this category describe the system level: concepts, behaviour and limits that hold for every configuration. Actual modules, chips and boards appear only as examples.

- [Building blocks](building_blocks.md): peripherals, modules, links and parameters.
- [Configuration and start](startup.md): netlists, boot sequence, stages, load errors and identity.
- [Scheduling](scheduling.md): module execution, preemption, data exchange and fault protection.
- [Time and simulation](time.md): model time, RTOS time and simulated time.
- [Safety concept](safety.md): responsibility split, fault reactions, output states, evaluation and documented limits.
- [Arming](arming.md): permits, arming sequence and heartbeats.
- [Memory](memory.md): memory layout, heap and task stacks.
- [Storage](storage.md): volumes, access rules and power loss.
- [Host access](host_access.md): protocol layers, sessions, operation classes and write protection.
- [Observation](observation.md): log, monitor, recorder and USB functions.
- [CPU families](platforms.md): platform layer, family comparison and design decisions.
- [Description files](descriptions.md): one source for firmware, documentation and host tools.

[Modules](../module_descriptions.md) lists the actual modules. The category Reference holds the implementation level: file formats, protocol bytes and task priorities.
