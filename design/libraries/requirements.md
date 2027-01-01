# Requirements on Libraries

Libraries are functions that a node, a driver or the Platform calls: permits, heartbeats, checksums, the hash and framing. They have no schedule and no name in the configuration.

A node relies on these properties and needs no evidence of its own for them.

```kdl {nfreq}
part libraries in=nodeflight prefix=nffwlib
```

| Chapter | Topics |
| ------- | ------ |
| [Permits and heartbeats](#permits-and-heartbeats) | Age, expiry, damaged memory |
| [Checksums, hash and framing](#checksums-hash-and-framing) | Match with other programs |
| [All functions](#all-functions) | Execution time, memory |

```mermaid
flowchart LR
  s["Source,<br/>such as the arming gate"] -->|"renews in<br/>each run"| w["<b>Permit</b><br/>time of the renewal,<br/>in two words"]
  w -->|"checked in<br/>each run"| r["Reader,<br/>such as a motor output"]
  t["Model time"] --> s & r
  classDef ext fill:#fdf0e3,stroke:#d09a6a
  classDef fw fill:#eaf1fa,stroke:#7a9cc6
  classDef base fill:#eaf6ec,stroke:#7fb08a
  class s,r,t base
  class w fw
```

*Blue: the library. A heartbeat works in the same way, and its reader sets the age limit*

## Permits and heartbeats

```kdl {nfreq}
requirement age-1 rev=1 {
    title "Permit expires"
    text "A permit shall be valid only until 200 ms after its last renewal, in model time."
    allocated "nffwd-des-10@1"
    test "Validity directly before and after the limit." on=computer
}
requirement age-2 rev=1 {
    title "Permit ends at once"
    text "A permit that its source ends shall be invalid for each reader from then on, until the source renews it."
    allocated "nffwd-des-10@1"
    test "Check directly after the end, and after a renewal." on=computer
}
requirement age-3 rev=1 {
    title "Age of a heartbeat"
    text "A heartbeat shall be valid only while its age is below the limit that the reader gives, in model time."
    allocated "nffwd-des-17@1"
    test "Validity directly before and after the shortest and the longest limit." on=computer
}
requirement age-4 rev=2 {
    title "Expired stays expired"
    text "A permit or heartbeat that its source does not renew shall stay invalid after its expiry, until the model time repeats."
    allocated "nffwd-des-30@2"
    test "Checks after the expiry up to the end of the model time, and at each repetition of a shorter counter." on=computer
}
requirement data-1 rev=1 {
    title "Damaged memory is not valid"
    text "Memory that contains only zeros shall never be a valid permit or heartbeat. After a random change of one of the two words, it shall be valid with a probability of at most 1 in 70 000."
    allocated "nffwd-des-10@1"
    allocated "nffwd-des-17@1"
    test "Zeros over the whole range of the clock, and random changes of each word." on=computer
}
requirement data-2 rev=1 {
    title "Permit and heartbeat are different"
    text "The memory of a heartbeat shall not be a valid permit, and that of a permit not a valid heartbeat."
    derived "nffwd-des-10@1" {
        reason "A wrong pointer could otherwise turn a running schedule into a permit."
    }
    test "Each one read as the other, over the range of the clock." on=computer
}
requirement data-3 rev=1 {
    title "Reading without a lock"
    text "A reader that interrupts a renewal, or that a renewal interrupts, shall get the state before or after it, without a wait."
    allocated "nffwd-des-18@1"
    test "Reads between all steps of a renewal, and renewals between all steps of a read." on=computer
}
```

## Checksums, hash and framing

```kdl {nfreq}
requirement std-1 rev=1 {
    title "Published definitions"
    text "The checksums, the hash and the framing shall give the results of their published definitions."
    derived "nffwd-des-20@1" {
        reason "A host or a device calculates the same values with another program."
    }
    allocated "nffwd-des-27@1"
    test "Test values from the definitions, and data from an independent program." on=computer
}
```

## All functions

```kdl {nfreq}
requirement fn-1 rev=1 {
    title "Upper limit of the execution time"
    text "The execution time of a function that a node can call in a schedule shall have an upper limit, which the sizes given by the caller determine."
    allocated "nffwd-des-7@1"
    inspection "Loops and calls of each function."
}
requirement fn-2 rev=1 {
    title "No memory of its own"
    text "A library shall change only the memory that its caller gives it."
    derived "nffwd-des-14@1" {
        reason "Common memory would connect two stages, so a fault in one could change the other."
    }
    test "No library has a variable that can change, or allocates memory. Calls with a full buffer leave the bytes before and behind it unchanged." on=computer
}
```
