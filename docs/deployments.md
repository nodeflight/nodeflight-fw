# Deployments

A deployment adapts the firmware to one board. It selects the chip target and holds the board configuration: pins, host connection, log and storage. The application stays separate, so one board serves several applications.

```mermaid
flowchart LR
  fw["Firmware<br/>per chip target"] --> img["Flash image"]
  dep["Deployment<br/>board configuration"] --> img
  img --> dev["Device"]
  app["Application<br/>configuration on a card"] --> dev
  classDef a fill:#eaf1fa,stroke:#7a9cc6
  classDef b fill:#fdf0e3,stroke:#d09a6a
  classDef c fill:#eeeeee,stroke:#555555
  class fw,img a
  class dep,app b
  class dev c
```

*Deployment parts. The application can also be part of the deployment*

The directory `deployments/` contains examples. [Deployment build](install.md#deployments) describes their files and outputs. [Target platforms](index.md#target-platforms) lists the test status for each chip.

| Example | CPU family | Purpose | Status |
| ------- | ---------- | ------- | ------ |
| `kakute-f7-hdv` | STM32F7 | Flight controller, see [Holybro Kakute F7 HDV](kakute-f7-hdv.md) | Runs on hardware |
| `openfc-lite` | RP2350 | Flight controller with SD card | Builds, not run on hardware |
| `nucleo-f722ze` | STM32F7 | Development board with SD card | Runs on hardware |
| `nucleo-f746zg` | STM32F7 | Development board with SD card | Runs on hardware |
| `nrf52840-dk` | nRF52 | Development board without SD card, with a complete example control loop | Runs on hardware |
| `pico2` | RP2350 | Development board, see [Raspberry Pi Pico 2](pico2.md) | Builds, not run on hardware |
| `native` | Computer | Minimal program, prints the log | Runs |
| `native-sim` | Computer | Control loop in [simulated time](simulation.md) | Runs |
