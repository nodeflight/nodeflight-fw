# Example: motors off

> **Example of the [format](format.md), not a set of requirements.** It is removed when the real requirements cover this chain. In the real structure, each heading below is a file of its own. The blocks have no tag `{nfreq}`, so a tool skips them.

The example follows one need down to the motor output `dshot`:

```mermaid
flowchart LR
  h["Need of the<br/>maintainer"] --> r["System<br/>permit needed"] --> d["Design<br/>output checks<br/>the permit"]
  d --> a["dshot<br/>stop without permit"] --> t["Test"]
  d --> b["Permit<br/>expires"]
  d --> c["Permit<br/>zeroed memory"]
  classDef spec fill:#fff3c4,stroke:#b8962e
  classDef des fill:#eaf1fa,stroke:#7a9cc6
  classDef ver fill:#eaf6ec,stroke:#7fb08a
  class h,r,a,b,c spec
  class d des
  class t ver
```

*Chain of the example, from the source to the test*

## System: requirements

The needs are quoted from the maintainer.

```kdl
part nodeflight prefix=nffw

requirement safe-1 rev=2 {
    title "Hazardous output needs a permit"
    text "A hazardous output shall be active only while its permit is valid."
    need "All hazardous drivers and outputs should be controlled by a validated permit to run." from="nodeflight-fw#4ezf"
    test "An output runs with a permit, and stops when the permit ends." on=board
}
requirement safe-4 rev=3 {
    title "Driver has a safe state"
    text "When its schedule has stopped, its permit is missing, or a fault has halted the firmware, an output driver shall enter the safe state that its design defines for this failure."
    need "All drivers should in case of failures enter a predefined safe state." from="nodeflight-fw#4ezf"
    test "Each output driver, after each of the three failures." on=board
}
```

## System: design

A permit is a link of its own type. The arming gate issues it, and the output checks it.

```kdl
part nodeflight prefix=nffwd

design des-1 rev=1 {
    title "Output checks the permit"
    text "The output checks the permit in each run. The issuer renews the permit in each run, so a stopped issuer also ends it."
    meets "nffw-safe-1@2"
}
design des-2 rev=1 {
    title "Safe state per driver"
    text "Each driver defines its own safe state, since it depends on the connected device."
    meets "nffw-safe-4@3"
}
```

A motor controller continues for a short time when the frames end. NodeFlight cannot stop it, so the product has to:

```kdl
assumption asm-1 rev=1 {
    title "Timeout of the motor controller"
    text "The motor controller stops the motor by itself when the frames end."
    owner "Product"
    derived "nffwd-des-2@1" {
        reason "After a fault halt, the driver sends no frames."
    }
}
```

## Library: arming permit

The outputs rely on these properties, and need no evidence of their own for them.

```kdl
part arming-permit in=libraries prefix=nffwarm

requirement time-1 rev=1 {
    title "Permit expires"
    text "A permit shall be invalid from 200 ms after its last renewal."
    allocated "nffwd-des-1@1"
    test on=computer
}
requirement data-1 rev=1 {
    title "Permit rejects zeroed memory"
    text "A permit whose memory is zero shall be invalid at any time."
    derived "nffwd-des-1@1" {
        reason "The permit is a value in memory, and a fault in another module can clear it."
    }
    test on=computer
}
```

## Motor output `dshot`

```kdl
part dshot in=common-targets prefix=nffwdshot

requirement safe-1 rev=1 {
    title "Stop without a permit"
    text "In each run without a valid permit, dshot shall send the stop command."
    allocated "nffwd-des-1@1"
    test on=computer
}
```

The existing test case `dshot_test_armed` covers this requirement, and gets the mark:

```
/* @verifies nffwdshot-safe-1@1 */
TEST dshot_test_armed(
```

## Servo output `servo`

The design decision `nffwd-des-2` asks the servo driver for a safe state. In this example, the design of the driver does not name it yet, so the requirement has a gap in the design:

```kdl
part servo in=common-targets prefix=nffwservo

requirement safe-1 rev=1 {
    title "Safe state of the servo"
    text "When its schedule stops, servo shall enter its safe state."
    allocated "nffwd-des-2@1"
    test on=board
    open "The safe state is not defined."
}
```

## Report

The report for this example, when the test of `dshot` has its mark and no other evidence exists:

| Requirement | Title | State | Reason | Gap in the design |
| ----------- | ----- | ----- | ------ | ----------------- |
| `nffw-safe-1` | Hazardous output needs a permit | Open | No board test | |
| `nffw-safe-4` | Driver has a safe state | Open | No board test | **`nffwservo-safe-1` has a gap** |
| `nffwarm-time-1` | Permit expires | Open | No marked test | |
| `nffwarm-data-1` | Permit rejects zeroed memory | Open | No marked test | |
| `nffwdshot-safe-1` | Stop without a permit | Verified | `dshot_test_armed` passed | |
| `nffwservo-safe-1` | Safe state of the servo | Open | No board test | **The safe state is not defined** |

If the lifetime of a permit changes, `nffwarm-time-1` gets revision 2. Its test is then outdated until the author has checked it.
