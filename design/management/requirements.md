# Requirements on Management

Management connects a device with a host: the NodeFlight Control Protocol (NFCP), the live values, the recorder and the common part of USB.

```kdl {nfreq}
part management in=nodeflight prefix=nffwmgt
```

| Chapter | Topics |
| ------- | ------ |
| [Effect on the schedules](#effect-on-the-schedules) | Work outside the schedules |
| [Protocol](#protocol) | Connections, damaged and lost packets, end of a session |
| [Files](#files) | Replacement of the application, files in use |
| [Control and state](#control-and-state) | Restart, update, parameters, write protection, identity |
| [Live values and recordings](#live-values-and-recordings) | Samples, gaps, loss of power |
| [USB](#usb) | Several functions on one connector |

```mermaid
flowchart LR
  h["Host"] <-->|"USB,<br/>serial port"| n["<b>NFCP</b>"]
  n <--> f["Files"]
  n <--> p["Parameters"]
  s["Schedule"] -->|"copy of<br/>the values"| b["Buffer"] --> n
  s -->|"copy of<br/>the values"| b2["Buffer"] --> r["<b>Recorder</b>"] --> f
  classDef ext fill:#fdf0e3,stroke:#d09a6a
  classDef fw fill:#eaf1fa,stroke:#7a9cc6
  classDef base fill:#eaf6ec,stroke:#7fb08a
  class h ext
  class n,r,b,b2 fw
  class f,p,s base
```

*Blue: Management. Only the copy of the values runs in a schedule*

## Effect on the schedules

```kdl {nfreq}
requirement load-1 rev=1 {
    title "Only the copy runs in a schedule"
    text "Management shall do no work in a schedule except the copy of selected values, whose time has an upper limit set by the number of values."
    allocated "nffwd-des-28@1"
    test "Period and execution time of a fast schedule during a file transfer, with live values and a recording." on=board
}
```

## Protocol

```kdl {nfreq}
requirement nfcp-1 rev=1 {
    title "Same protocol on each connection"
    text "NFCP shall offer the same requests over USB and over a serial port."
    allocated "nffwd-des-20@1"
    test "Each request over a port that receives byte by byte, as a serial one, and over one that receives packets, as USB, gives the same reply." on=computer
}
requirement nfcp-2 rev=1 {
    title "Damaged packet is dropped"
    text "NFCP shall not act on a damaged packet, and shall accept the next undamaged one."
    allocated "nffwd-des-20@1"
    test "Single wrong bits, missing bytes and noise before a valid packet." on=computer
}
requirement nfcp-3 rev=1 {
    title "Repeated request acts once"
    text "When a host repeats a request after a lost reply, NFCP shall send the same reply and not act again."
    allocated "nffwd-des-20@1"
    test "Each request that changes something, sent twice." on=computer
}
requirement nfcp-4 rev=1 {
    title "Host that disappears"
    text "When the host stays silent for the time in the specification, NFCP shall close its file and stop its live values."
    derived "nffwd-des-20@1" {
        reason "A cable can be unplugged at any time, and the next host needs the same file and buffer."
    }
    test "Silence during a transfer and during live values. The next host can use both." on=computer
}
```

NFCP does not check who sends a request. Everyone with access to the connection has full access.

## Files

```kdl {nfreq}
requirement file-1 rev=1 {
    title "Host reads and writes files"
    text "NFCP shall let a host read, write, rename and remove the files of each storage that permits it."
    allocated "nffwd-des-21@1"
    test "Each operation on a writable and on a read-only storage." on=computer
}
requirement file-2 rev=2 {
    title "Interrupted transfer"
    text "A transfer that ends early shall leave the former application file unchanged. If it ends by a loss of power while the new file replaces the former one, the new file shall be complete under its temporary name, and a host shall be able to finish the transfer."
    derived "nffwd-des-21@1" {
        reason "The device would otherwise have no application until the next successful transfer. FAT has no rename that replaces a file, so a short gap remains, in which a host is connected."
    }
    test "End of the connection after each request of a transfer, and end of the power at each sector that it writes. It does not show what a real card does when it loses power during its own write, such as damage to data that was written before." on=computer
}
requirement file-3 rev=1 {
    title "File in use is protected"
    text "While a file is loaded, written or recorded, Management shall refuse each request that changes it."
    derived "nffwd-des-21@1" {
        reason "Two writers damage the file, and the loader would read parts of two versions."
    }
    test "Each changing request during the load, a recording and the transfer of another host." on=computer
}
requirement file-4 rev=1 {
    title "One owner of a storage"
    text "While a computer uses a storage as a USB disk, the device shall not access it, and the change of the owner shall be refused while a file is open."
    derived "nffwd-des-21@1" {
        reason "Each side keeps parts of the file system in its own memory, so two of them at once destroy it."
    }
    test "Requests of both sides before, during and after the use as a disk." on=computer
}
```

The host sends the new file under another name and replaces the former one at the end. A loss of power in the short moment of the replacement can leave no file with the right name. The device then stays reachable in its first stage.

## Control and state

```kdl {nfreq}
requirement ctl-1 rev=1 {
    title "Restart by a host"
    text "NFCP shall restart the device when a host requests it."
    allocated "nffwd-des-21@1"
    test "The device loads the changed file after the request." on=board
}
requirement ctl-2 rev=2 {
    title "Update of the firmware"
    text "NFCP shall start the boot loader of the chip when a host requests it, on each supported chip whose boot loader accepts a firmware over USB."
    allocated "nffwd-des-29@1"
    test "A host updates the firmware without a button on the board." on=board
}
requirement ctl-3 rev=2 {
    title "Protection in operation"
    text "While an input of its node is true, or a permit that the application gives it is valid, NFCP shall refuse the change of a parameter, the restart and the boot loader."
    derived "nffwd-des-21@1" {
        reason "Each of them can cause an accident in operation. Only the product knows when it is in operation."
    }
    test "Each of the requests with the input true, false, and not yet available, and with a valid, an ended and a missing permit, on two ports." on=computer
}
requirement ctl-4 rev=1 {
    title "Parameters"
    text "NFCP shall let a host list, read and change the parameters of the application."
    allocated "nffwd-des-21@1"
    test "A host changes a parameter, and reads the new value." on=computer
}
requirement ctl-5 rev=1 {
    title "Identity for a host"
    text "NFCP shall give a host the identity of the firmware and that of the configuration."
    allocated "nffwd-des-27@1"
    test "Both identities equal those that the Platform provides." on=computer
}
requirement ctl-6 rev=1 {
    title "State of the load"
    text "NFCP shall tell a host whether the load is complete, or the file and the line where it ended."
    derived "nffwd-des-21@1" {
        reason "The host has replaced the application, and needs to know whether it runs."
    }
    test "A complete load and one with an error." on=computer
}
```

## Live values and recordings

A host selects live values while the application runs. The configuration selects the values of a recording, which needs no host.

```kdl {nfreq}
requirement val-1 rev=1 {
    title "Values of one run"
    text "Each sample shall contain the values after the last node of one run of the observed schedule."
    allocated "nffwd-des-28@1"
    test "A chain of nodes that counts the runs. All values of a sample are equal." on=computer
}
requirement val-2 rev=1 {
    title "Lost samples are visible"
    text "When samples are lost, the host or the recording shall show how many and where."
    derived "nffwd-des-28@1" {
        reason "A gap that is not visible looks like a jump of the signal."
    }
    test "Buffer that overflows once and twice, with samples after each gap." on=computer
}
requirement val-3 rev=1 {
    title "Selection in operation"
    text "NFCP shall let a host select the schedule and the values while the application runs."
    allocated "nffwd-des-28@1"
    test "Two selections one after the other without a restart." on=computer
}
requirement rec-1 rev=1 {
    title "Recording without a host"
    text "The recorder shall record while its condition in the configuration is true, or always without one."
    allocated "nffwd-des-28@1"
    test "The condition changes twice. Two recordings contain exactly the runs in which it was true." on=computer
}
requirement rec-2 rev=1 {
    title "No recording is overwritten"
    text "The recorder shall write each recording to a new file."
    derived "nffwd-des-28@1" {
        reason "The recording of a fault can be the only one, and the device often restarts after it."
    }
    test "Several starts and restarts of the device, and numbers with gaps." on=computer
}
requirement rec-3 rev=1 {
    title "Loss of power"
    text "After a loss of power, a recording shall be readable up to 2 s before it."
    derived "nffwd-des-28@1" {
        reason "A recording ends without a warning when the power fails, and its last part shows the cause."
    }
    test "End of the power at each of the first sectors that a recording writes, for about 3 s. It does not show what a real card does when it loses power during its own write, such as damage to data that was written before." on=computer
}
requirement rec-4 rev=1 {
    title "File with the reported faults"
    text "The fault report shall write the reported faults of each start to a new file, which begins with the cause of the restart, both identities and the result of the load. A start without a fault shall have a file too."
    allocated "nffwd-des-31@1"
    test "A storage with files of earlier starts, which is missing at the start and later in use by a host. The file has the lines about the start and all faults." on=computer
}
```

Another task can change a value between two nodes of a run. Such a value is the one at the moment of the copy.

## USB

```kdl {nfreq}
requirement usb-1 rev=2 {
    title "Functions are independent"
    text "The USB functions of a device shall work at the same time on one connector, and none shall stop another one. The log may wait for another function, and lose lines whose number it reports."
    derived "nffwd-des-20@1" {
        reason "The log and the disk use the same connector as NFCP, which must stay reachable."
    }
    proposal "The USB functions of a device shall work at the same time on one connector, and none shall stop another one. The log may wait for another function, and lose lines whose number it reports." from="nodeflight-fw#ew8w"
    test "File transfer over NFCP while the host does not read the log. Log while the host does not read NFCP: missing lines are reported." on=board
}
```
