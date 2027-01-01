# Host access

A computer has to configure, observe and update a device over one cable. The NodeFlight Control Protocol (NFCP) combines these functions on a serial connection.

```mermaid
flowchart LR
  subgraph host["Host"]
    t["Configuration tool,<br/>monitor, scripts"]
  end
  subgraph dev["Device"]
    direction LR
    n["Protocol task"] --> f["Files"]
    n --> p["Parameters"]
    n --> m["Live values"]
    n --> s["State and identity"]
  end
  t <-- "USB, serial port" --> n
  classDef a fill:#eaf1fa,stroke:#7a9cc6
  classDef b fill:#fff3c4,stroke:#b8962e
  class t,f,p,m,s a
  class n b
  style host fill:#ffffff,stroke:#555555
  style dev fill:#ffffff,stroke:#555555
```

*Host access over NFCP*

The protocol task runs below all schedules, so host requests cannot delay control functions.

## Protocol layers

| Layer | Function | Reason |
| ----- | -------- | ------ |
| Application | Operation classes | Separate functions, each optional for a host |
| Transport | Requests, responses, sessions | One reply for each request |
| Framing | Packet limits and checksum in a byte stream | A serial port has no packets and can lose bytes |
| Physical | USB, serial port, or a socket in the simulation | The packets do not depend on the connection |

A frame ends with a fixed byte that never occurs inside a packet. After an error, the receiver finds the next packet at the next end byte. A 16-bit checksum rejects damaged packets.

## Sessions and repeated requests

A cable can be unplugged at any moment, and a reply can be lost. The device must not keep an open file for a host that is gone, and it must not execute a request twice:

```mermaid
sequenceDiagram
  participant H as Host
  participant D as Device
  H->>D: open session
  D->>H: identity, packet size
  H->>D: request 1
  D--xH: reply lost
  Note over H: 1 s timeout
  H->>D: request 1, repeated
  D->>H: stored reply, no second execution
  H->>D: session refresh, every 1 s
  Note over D: 5 s without refresh:<br/>session ends
```

*Lost reply and session timeout*

- **Session.** It ties an open file and running streams to one host. When it ends, the device closes the file and stops the streams.
- **Repetition.** The host sends an unanswered request again with the same number. The device recognizes it and returns the stored reply.
- **Order.** The host waits for each reply before the next request.

## Operation classes

| Class | Function |
| ----- | -------- |
| Management | Sessions, log lines, restart, boot loader start |
| Capabilities | Modules, peripherals and resources in this firmware |
| Files | Read, write and rename files, checksums, volume export |
| Monitoring | Live values from a schedule |
| State | Identity, load state, reset cause, schedule timing |
| Parameters | Read and write parameters |
| Simulation | Simulated time and inputs, in the simulation only |

## Write protection

A gain change or a restart in flight can cause a crash. The device therefore refuses these requests while it is armed, if the configuration says so:

| Request | While blocked |
| ------- | ------------- |
| Parameter write, restart, boot loader start | Refused |
| File access and all reads | Allowed |

Two sources block, and one of them is enough:

| Source | Use | Applies to |
| ------ | --- | ---------- |
| `nfcp_armed`, which takes the [permit](arming.md#permit) of the arming gate | Armed state | All connections |
| Input of the protocol module, a bool | Lock by hand, with a parameter | One connection |

The block by a permit ends with the permit, also when the gate stops. The host then has access again, and the motors have stopped. An output without a permit input can still move in this case. A configuration without one of the two sources accepts all requests at any time.

The protocol has no authentication: everyone with access to the connection has full access. The boot button, the reset pin and a debugger are outside of this protection.

[NFCP specification](../nfcp-specification.md) defines all packets.
