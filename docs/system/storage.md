# Storage

Configuration and recordings have different needs. The board configuration must survive every mistake, and recordings need space and write speed. Files therefore reside on separate **volumes**.

| Volume | Medium | Access | Typical content |
| ------ | ------ | ------ | --------------- |
| `/int`, internal disk | Processor flash | Read only | Board configuration, module descriptions |
| `/ext`, by convention | SD card | Read and write | Application configuration, recordings |

- The internal disk is always present. The configuration adds every other volume and selects its name.
- All volumes use FAT or exFAT file systems, so a computer can read a card directly.
- Only the firmware build changes the internal disk.

## Volume access

Two writers on one file system destroy it. One side at a time therefore owns a volume:

```mermaid
stateDiagram-v2
  direction LR
  [*] --> Device
  Device --> Computer: export request
  Computer --> Device: eject, unplug, restart
```

*Volume owner. "Computer" means access as a USB disk*

- **Device owner.** The loader, the recorder and the host protocol use the files. The USB disk appears without a medium.
- **Computer owner.** The computer uses the volume like a memory stick. Every file request over the host protocol is refused.
- **No forced change.** The device refuses an export while a file is open or a recording runs.

## File access rules

| Situation | Rule |
| --------- | ---- |
| Load in progress | No file changes from a host |
| File open for writing | No second writer, no rename, no removal. Reading is possible |
| Read-only volume | No changes |
| Configuration file update | The host writes a temporary file and renames it, so a broken transfer leaves the old file |

A new configuration file takes effect at the next start. The device never reloads a configuration in operation.

## Power loss

A recording ends without warning when the power fails. The recorder therefore completes its file on the card every second. After a power loss, the file contains all samples except about the last second.

[Recorders](../modules/recorder.md) describes the files, and [NFCP FILE](../nfcp-specification.md#73-file-class-2) the host requests.
