# NFCP specification

NodeFlight Control Protocol (NFCP) connects a host, such as a configuration tool or a monitor, to a NodeFlight device. Protocol version 1.

> Draft: version 1 may change before the first stable release of NodeFlight. Sections marked *later* are outlines, not yet specified for implementation.

This specification is enough to implement a client or a device: no source file of NodeFlight is needed. The [example packets](#10-example-packets) are the reference that the firmware and the host crate test against.

## Contents

1. [Overview](#1-overview)
2. [Conventions](#2-conventions)
3. [Physical layer](#3-physical-layer)
4. [Framing](#4-framing)
5. [Transport](#5-transport)
6. [Status codes](#6-status-codes)
7. [Classes](#7-classes)
   1. [MGMT, class 0](#71-mgmt-class-0)
   2. [CAP, class 1](#72-cap-class-1)
   3. [FILE, class 2](#73-file-class-2)
   4. [MONITOR, class 3](#74-monitor-class-3)
   5. [STATE, class 4](#75-state-class-4)
   6. [PARAM, class 5](#76-param-class-5)
   7. [SIM, class 6](#77-sim-class-6)
8. [Common tables](#8-common-tables)
9. [Implementing a part of the protocol](#9-implementing-a-part-of-the-protocol)
10. [Example packets](#10-example-packets)
11. [Status in the firmware](#11-status-in-the-firmware)

## 1. Overview

NFCP is packet based. A packet is independent of the link that carries it:

```mermaid
flowchart LR
  subgraph FR["Frame"]
    direction LR
    subgraph PK["Packet"]
      direction LR
      H["Header<br>class, type, op, seq"] --- P["Payload<br>fixed fields, then a tail"]
    end
    PK --- CR["CRC"] --- E["7e"]
  end
  classDef host fill:#eeeeee,stroke:#555555
  classDef dev fill:#eaf1fa,stroke:#7a9cc6
  classDef data fill:#fff3c4,stroke:#b8962e
  classDef bad fill:#fbe3e3,stroke:#c06060
  class H,P data
  class CR,E dev
  style PK fill:#ffffff,stroke:#b8962e
  style FR fill:#ffffff,stroke:#7a9cc6
```

*Byte streams carry a packet in a frame. Packet media carry the packet alone.*

| Layer | Name        | Contents                                                                 |
| ----- | ----------- | ------------------------------------------------------------------------ |
| 4     | Application | Classes: management, capabilities, files, state, parameters, monitoring  |
| 3     | Transport   | Packet header, requests and responses, sequence numbers, sessions        |
| 2     | Framing     | Byte streams only: CRC and HDLC-like byte stuffing                       |
| 1     | Physical    | UART, USB CDC ACM; later UDP and radio links                             |

Packets of different classes interleave on one link. Packet media, such as UDP and radio links, come later (section 5.9).

### Terms

| Term        | Meaning                                                                       |
| ----------- | ----------------------------------------------------------------------------- |
| Host        | The side that opens sessions and sends requests: a tool on a computer         |
| Device      | The NodeFlight firmware                                                       |
| Packet      | Header and payload, the unit of layers 3 and 4. Excludes CRC and framing      |
| Frame       | A packet with its CRC, byte stuffed and ended by a frame boundary (layer 2)   |
| Request     | A packet that expects exactly one reply                                       |
| Response    | The reply to a request, with the request's sequence number                    |
| Information | A packet without reply: log messages, notifications, monitor frames           |
| Session     | The state between a host and a device, opened and kept alive by the host      |

## 2. Conventions

- Multi-byte fields are big-endian (most significant byte first).
- Offsets and sizes are in bytes. Offsets of a payload count from the first byte after the header.
- A *tail* is the last field of a payload. It has no length field and runs to the end of the packet. Every packet has fixed-size fields first and at most one tail.
- A string is UTF-8 without a terminator. A tail that holds two strings separates them with one 0x00 byte; neither string contains 0x00.

| Type        | Size | Meaning                                                        |
| ----------- | ---- | -------------------------------------------------------------- |
| `u8`        | 1    | Unsigned integer                                               |
| `u16`       | 2    | Unsigned integer                                               |
| `u32`       | 4    | Unsigned integer                                               |
| `u64`       | 8    | Unsigned integer                                               |
| `i32`       | 4    | Signed integer, two's complement                               |
| `f32`       | 4    | IEEE 754 binary32, bit pattern as `u32`                        |
| `bytes[n]`  | n    | Byte array                                                     |
| `value`     | 4    | A parameter value, encoded by its value type (section 8.1)     |
| `str`       | tail | String                                                         |
| `data`      | tail | Bytes                                                          |

The device knows structural types only (float, integer, bool, permit to arm, heartbeat). Quantities and units belong to the host.

## 3. Physical layer

| Link         | Settings                                                                                       |
| ------------ | ---------------------------------------------------------------------------------------------- |
| UART         | 230400 baud, 8 data bits, no parity, 1 stop bit, no flow control, full duplex, not inverted     |
| USB CDC ACM  | Baud rate and line settings have no effect                                                     |
| Unix socket  | Stream socket, native target only: the device listens, for one host at a time                  |

- All are byte streams with the framing of section 4. Its CRC replaces parity.
- A link with software flow control can carry NFCP: XON and XOFF, 0x17 and 0x19, never appear unescaped in a frame.
- A USB CDC port can hold bytes from before the host opened it. The host discards bytes up to the first frame boundary or abort sequence (section 4.3).

## 4. Framing

Framing applies to byte streams only.

To send a packet:

1. Append the CRC (section 4.1), 2 bytes, most significant byte first.
2. Byte stuff the packet and its CRC (section 4.2).
3. Append the frame boundary 0x7e.

A frame has no start boundary: the boundary of the previous frame, or the abort sequence, starts it.

### 4.1 CRC

CRC-16/IBM-3740, also known as CRC-16-CCITT with initial value 0xffff:

| Parameter     | Value                     |
| ------------- | ------------------------- |
| Width         | 16 bits                   |
| Polynomial    | 0x1021                    |
| Initial value | 0xffff                    |
| Reflection    | None (MSB first)          |
| Final XOR     | 0x0000                    |
| Check value   | 0x29b1 over ASCII `123456789` |

Computed over the unstuffed packet: header and payload.

```
uint16_t crc = 0xffff;
for each byte b:
    crc ^= b << 8;
    repeat 8 times:
        crc = (crc & 0x8000) ? (crc << 1) ^ 0x1021 : (crc << 1);   /* 16 bits */
```

The CRC over a packet and its own CRC is 0. With an initial value of 0, a frame without the boundary before the next one, and `0x00` bytes before a frame, would pass the check. The initial value 0xffff detects both.

Worked example, packet `04 7d 7e 03 17 19 08`:

| Byte | CRC after the byte |
| ---- | ------------------ |
| 04   | 0xa174             |
| 7d   | 0x7ef1             |
| 7e   | 0xf100             |
| 03   | 0xcf5d             |
| 17   | 0x1775             |
| 19   | 0x94ce             |
| 08   | 0x8c35             |

```
Packet:           04 7d 7e 03 17 19 08
Packet with CRC:  04 7d 7e 03 17 19 08 8c 35
```

### 4.2 Byte stuffing

| Byte   | Role                                              |
| ------ | ------------------------------------------------- |
| `0x7e` | Frame boundary: ends a frame                      |
| `0x7d` | Escape: the next byte is escaped                  |
| `0x17` | XON, reserved for the link                        |
| `0x19` | XOFF, reserved for the link                       |

A sender replaces each of these four bytes, in the packet and in the CRC, by `0x7d` followed by the byte XOR `0x20`. A sender escapes no other byte. A receiver replaces `0x7d` and the byte after it by that byte XOR `0x20`, for any byte after `0x7d` but `0x7e`.

```
Packet with CRC:  04 7d    7e    03 17    19    08 8c 35
Frame:            04 7d 5d 7d 5e 03 7d 37 7d 39 08 8c 35 7e
```

### 4.3 Abort sequence

The two bytes `7d 7e` end the current frame as invalid. A receiver drops the bytes since the last frame boundary, without a reply, and waits for a new frame.

| Sender | Sends it                                                                                           |
| ------ | -------------------------------------------------------------------------------------------------- |
| Host   | Before the first request after it opens a link, so that noise received before cannot corrupt the request |
| Device | Before the first reply of a session (section 5.5), and when a session ends                         |
| Either | At any time between frames                                                                         |

### 4.4 Receiving

A receiver collects bytes up to a frame boundary, then:

1. Drops the frame if it ends with the abort sequence, or holds `0x7e` elsewhere.
2. Unstuffs it.
3. Drops it if shorter than 2 bytes (an empty frame, `7e 7e`, is no packet), or if its last 2 bytes differ from the CRC of the bytes before.
4. Passes the bytes before the CRC on as a packet.

A receiver drops a frame longer than its buffer. Dropped frames get no reply; the sender of a request detects the loss by its timeout (section 5.6).

## 5. Transport

### 5.1 Header

```mermaid
packet-beta
0-5: "class"
6: "call"
7: "resp"
8-15: "op"
16-23: "seq"
24-31: "payload ..."
```

*Header of a request or a response, most significant bit first. An information packet has no `seq`: its payload starts at byte 2.*

| Offset | Size | Field   | Meaning                                                            |
| ------ | ---- | ------- | ------------------------------------------------------------------ |
| 0      | 1    | byte 0  | Bits 7 to 2: class (0 to 63). Bit 1: `call`. Bit 0: `resp`         |
| 1      | 1    | op      | Operation within the class                                         |
| 2      | 1    | seq     | Sequence number; requests and responses only                       |

| `call` | `resp` | Packet type  | Header | Direction        |
| ------ | ------ | ------------ | ------ | ---------------- |
| 1      | 0      | Request      | 3 B    | Host to device   |
| 1      | 1      | Response     | 3 B    | Device to host   |
| 0      | 0      | Information  | 2 B    | Either direction |
| 0      | 1      | Reserved     | –      | Never sent       |

Byte 0 is `class << 2 | call << 1 | resp`. For example, a request of class 1 starts with `06`, its response with `07`, an information packet of class 0 with `00`.

An operation number has one meaning per class, for requests, responses and information packets alike.

### 5.2 Requests and responses

```mermaid
sequenceDiagram
  participant H as Host
  participant D as Device
  H->>D: request, seq 7
  D-->>H: response, same class, op and seq
  D-)H: information: log line, monitor frame
  H->>D: request of an unknown class, seq 8
  D-)H: information: INVALID_CLASS, with the header of the request
```

*Each request gets exactly one reply. Information packets come in between at any time.*

| Rule              | Content                                                                                                   |
| ----------------- | --------------------------------------------------------------------------------------------------------- |
| Direction         | The device sends no requests in version 1                                                                 |
| Reply             | A response with the class, op and seq of the request, or a rejection (section 5.8)                        |
| Order             | The device handles requests one at a time and replies in the order they arrive                            |
| Outstanding       | At most one request of a host: the next follows the reply, or the end of the retries                      |
| Sequence number   | Chosen by the host: the previous number plus 1, modulo 256. A repeated request keeps its number (section 5.7). Outside a session, a host starts at a random number |

### 5.3 Packet size

The maximum packet size counts header and payload, without CRC and framing.

| Subject                     | Rule                                                                                                  |
| --------------------------- | ----------------------------------------------------------------------------------------------------- |
| Every device and link       | Carries packets of at least 128 bytes. A transport with smaller frames fragments and reassembles in its driver |
| Maximum of the device       | In the first `SESSION_ID` reply (section 7.1). A host assumes 128 before                              |
| Packet to the device        | Not larger than its maximum. It drops a larger one without a reply                                    |
| Packet from the device      | Not larger than its maximum. A host accepts up to 65535 bytes                                         |
| File chunks, monitor frames | Take their size from the maximum                                                                      |

### 5.4 Requests without a session

The device answers requests also outside a session, except those that keep state or restart it:

| Needs a session                                                      | Reply without one                         |
| -------------------------------------------------------------------- | ----------------------------------------- |
| `FILE OPEN`, `FILE EXPORT`, `MONITOR` except `LIST`, `SIM RUN_UNTIL` | `NO_SESSION`                              |
| `MGMT RESET`, `MGMT BOOTLOADER`: a stray request cannot restart a device | Result code 1 (section 7.1)           |

The device sends information packets of its own, such as log messages, monitor frames and `SIM REACHED`, only within a session.

### 5.5 Sessions

A session ties device state to one host: the open file, the monitors, the run of a simulation, the stored reply of section 5.7 and the stream of log messages. One host at a time uses a link.

```mermaid
sequenceDiagram
  participant H as Host
  participant D as Device
  Note over H: random ID, not 0
  H->>D: abort sequence
  H->>D: SESSION_ID, ID
  Note over D: ends its current session
  D-->>H: abort sequence
  D-->>H: version, maximum packet size, identity
  D-)H: log messages, from now on
  loop every 1 s
    H->>D: SESSION_ID, same ID
    D-->>H: empty response
  end
  H->>D: SESSION_ID, 0
  D-->>H: empty response
  Note over D: session ended
```

*Life of a session*

| ID in the request             | Device                                                              | Reply                  |
| ----------------------------- | ------------------------------------------------------------------- | ---------------------- |
| Equal to the open session     | Restarts the session timeout                                        | Empty; the stored reply for a repeated request (section 5.7) |
| Not 0, other than the session | Ends the open session, if any; opens the new one; sends an abort    | Session information    |
| 0                             | Ends the open session, if any                                       | Empty                  |

**End of a session.** The device ends the session when:

- no `SESSION_ID` with its ID arrives for 5 s;
- a `SESSION_ID` with another ID arrives, 0 included;
- it restarts, also after `MGMT RESET` and `MGMT BOOTLOADER`.

| State of the session     | At the end                                        |
| ------------------------ | ------------------------------------------------- |
| Open file                | Closed                                            |
| Monitors                 | Stopped and freed                                 |
| Run of a simulation      | Stopped                                           |
| Stored reply             | Cleared; a reply not sent yet is dropped          |
| Log messages             | Stopped, then the device sends the abort sequence |

**Rules for the host**

- It sends `SESSION_ID` at least every 1 s, also between other requests. Each refresh has a new sequence number.
- A reply to a refresh that is not empty means that the device has opened the session anew, after a restart or a timeout: the state of the old session is gone.
- After 3 consecutive `SESSION_ID` requests without a reply, about 3 s, the link is lost. The device waits longer, so the host detects the loss first, and a pause of the host of up to 4 s does not end the session.
- ID 0 ends the session at once when the host exits, and the next host need not wait 5 s. A repeated end is harmless.

### 5.6 Timeouts and retries

| Step                             | Host                                                                                     |
| -------------------------------- | ---------------------------------------------------------------------------------------- |
| Waits for a reply                | 1 s: a write to an SD card can take several hundred milliseconds                         |
| No reply                         | Sends the same bytes again, the sequence number included, up to 3 times in all           |
| No reply to the last one         | Gives the request up, and drops a reply that arrives later                               |

### 5.7 Repeated requests

A request sent again after a lost reply must not act twice:

```mermaid
sequenceDiagram
  participant H as Host
  participant D as Device
  H->>D: RENAME, seq 12
  Note over D: renames, stores the reply
  D--xH: OK, lost
  Note over H: 1 s without a reply
  H->>D: RENAME, seq 12, same bytes
  Note over D: equal to the previous request: not executed
  D-->>H: stored reply, OK
```

*Without the stored reply, the second `RENAME` would report `NOT_FOUND`.*

| Protection                                 | Rule                                                                                                 | Covers                  |
| ---------------------------------------------- | ---------------------------------------------------------------------------------------------------- | ----------------------- |
| The device stores its last reply           | A request equal to the previous one, byte for byte from the header to the end, gets the stored reply and is not executed | Every request |
| A request names the result, not a change   | `FILE WRITE` names its offset, `PARAM SET` the value, `SIM RUN_UNTIL` the time. `FILE OPEN` first closes an open file, `MONITOR START` leaves a stream as it is. Executed twice, the state is as after once | All except `FILE RENAME`, `REMOVE` and `MKDIR` |

| Case                                        | Stored reply                                                                                   |
| ------------------------------------------- | ---------------------------------------------------------------------------------------------- |
| New sequence number                         | Not used: the request is executed                                                              |
| Rejected request                            | Counts as the previous request and has no stored reply: a repeat is rejected again             |
| Information packet                          | Neither replaces nor clears it                                                                 |
| Session opened or ended                     | Cleared; the `SESSION_ID` that does so then stores its own reply                               |
| `SESSION_ID` repeated                       | Restarts the session timeout. The one that opened the session gets the session information again, without an abort sequence before it; an end gets its empty reply |
| No open session                             | The device can clear it at any time: a host that changes files opens a session first           |
| `MGMT RESET`                                | Not needed: a repeat that reaches the restarted device gets result 1, no session               |
| `MGMT BOOTLOADER`                           | After a lost reply the device does not answer at all, since the boot loader runs (section 7.1) |

### 5.8 Rejected packets

The device rejects a packet with an information packet of class `MGMT` that repeats the header of the packet (section 7.1). A host fails the outstanding request whose class, op and seq it names.

| Packet                                                                        | Rejection                   |
| ----------------------------------------------------------------------------- | --------------------------- |
| Unknown class                                                                 | `INVALID_CLASS` (op 2)      |
| Unknown operation of a known class                                            | `INVALID_OPERATION` (op 3)  |
| Known operation as another packet type, such as a `CAP GET_INFO` information packet | `INVALID_OPERATION` (op 3) |

### 5.9 Lossy links and packet media (later)

Radio and network links lose, duplicate and reorder packets. Their transport drivers handle it, and the protocol above stays the same:

| Property of the link  | Handled by                                                                                    |
| --------------------- | --------------------------------------------------------------------------------------------- |
| Lost packets          | Retries (section 5.6) and the stored reply (section 5.7) make every request safe to repeat    |
| Lost monitor frames   | Not retried: a frame carries the number of its first sample and the time of each (section 7.4) |
| Small packets         | File chunks and monitor frames take their size from the link (section 5.3)                    |
| Foreign senders       | Requests that write (`FILE`, `PARAM`, `SIM`) need authentication, which version 1 does not specify. Until then, a device serves those classes on wired links only |

## 6. Status codes

Every response of the classes `FILE`, `MONITOR`, `STATE`, `PARAM` and `SIM` starts with a status byte. On a status other than `OK`, the payload ends after the status byte. `MGMT` and `CAP` responses have no status byte.

| Code | Name         | Meaning                                                                                       |
| ---- | ------------ | --------------------------------------------------------------------------------------------- |
| 0    | `OK`         | Done                                                                                          |
| 1    | `INVALID`    | Malformed request: payload too short or too long, a field value out of its defined set        |
| 2    | `NOT_FOUND`  | No such file, directory, parameter, schedule, module output, simulation input or index; no simulation |
| 3    | `EXISTS`     | The target exists                                                                             |
| 4    | `READ_ONLY`  | The volume or file cannot be written: `/int`, a read-only file                                |
| 5    | `DENIED`     | Not allowed for this object: a directory where a file is needed, a non-empty directory, two volumes |
| 6    | `BUSY`       | In use: a file is open, the configuration is loading, the USB host has the volume, another link has the monitor, the monitor streams, the simulation runs |
| 7    | `NOT_OPEN`   | No file is open; the monitor is not open                                                      |
| 8    | `RANGE`      | Offset, value, channel, count or time outside its range                                       |
| 9    | `TYPE`       | Value type differs from that of the parameter or input, or cannot be monitored                               |
| 10   | `CHECKSUM`   | The CRC-32 of a chunk does not match its data                                                 |
| 11   | `IO`         | Storage error                                                                                 |
| 12   | `FULL`       | Storage full                                                                                  |
| 13   | `NO_SESSION` | The operation needs a session                                                                 |
| 14   | `BLOCKED`    | Refused by the write protection below                                                         |

Codes 15 to 255 are reserved. A host treats an unknown code as a failure.

**Write protection.** Control loops must stay deterministic in flight. Two sources block the requests that change what the loops run with, and one of them is enough:

| Source                                  | Blocks while                                | Applies to |
| --------------------------------------- | ------------------------------------------- | ---------- |
| Required input `prohibit_write` of `nfcp`, bool | It reads true. Until its link resolves at the end of the load, and after a load that stops before, it reads as true | This NFCP port |
| Node `nfcp_armed`, with the permit of an arming gate | The permit is valid. Not before the link of the node resolves, and not if its stage does not load | All NFCP ports |

The permit ends 200 ms after its source stops, so a stopped gate does not keep the host out. [Arming](system/arming.md#permit) describes permits.

| Request           | While blocked                              |
| ----------------- | ------------------------------------------ |
| `PARAM SET`       | Status `BLOCKED`, the value is not written |
| `MGMT RESET`      | Result 2, the device does not restart      |
| `MGMT BOOTLOADER` | Result 2, the device does not restart      |
| `FILE`            | Not blocked: a volume such as the SD card serves external sensors and logging in flight |
| `SIM`             | Not blocked: it exists on the native target only, which does not fly |
| Reads             | Not blocked                                |

The set is fixed: a configuration cannot change it. The device checks both sources at each request.

## 7. Classes

| Class | Name      | Contents                                               | Status        |
| ----- | --------- | ------------------------------------------------------ | ------------- |
| 0     | `MGMT`    | Sessions, log messages, rejected packets               | Specified     |
| 1     | `CAP`     | What the firmware is built with                        | Specified     |
| 2     | `FILE`    | Files on the volumes of the device                     | Specified     |
| 3     | `MONITOR` | Streams of module outputs and parameters               | Specified     |
| 4     | `STATE`   | Identity, load status, health, schedule timing         | Specified     |
| 5     | `PARAM`   | `var` parameters                                       | Specified     |
| 6     | `SIM`     | Simulation control, native target only                 | Specified     |

Classes 7 to 63 are reserved.

In the tables below, *request* and *response* name the payload after the header. A response mirrors the class, op and seq of its request.

### 7.1 MGMT, class 0

| Op | Name                | Request | Response | Information | Meaning                               |
| -- | ------------------- | ------- | -------- | ----------- | ------------------------------------- |
| 0  | `SESSION_ID`        | yes     | yes      | –           | Open, refresh or end a session        |
| 1  | `LOG_MESSAGE`       | –       | –        | yes         | A line of the device log              |
| 2  | `INVALID_CLASS`     | –       | –        | yes         | A packet of an unknown class          |
| 3  | `INVALID_OPERATION` | –       | –        | yes         | A packet of an unknown operation      |
| 4  | `RESET`             | yes     | yes      | –           | Restart the device                    |
| 5  | `BOOTLOADER`        | yes     | yes      | –           | Restart the device in its boot loader |

A device ignores information packets of ops 1 to 3 from the host.

#### SESSION_ID

Request:

| Offset | Size | Type  | Field      | Meaning                                    |
| ------ | ---- | ----- | ---------- | ------------------------------------------ |
| 0      | 4    | `u32` | session_id | Chosen by the host; 0 ends the session     |

Response to a request that opens a session, the session information:

| Offset | Size | Type        | Field      | Meaning                                                  |
| ------ | ---- | ----------- | ---------- | -------------------------------------------------------- |
| 0      | 1    | `u8`        | version    | Protocol version: 1                                      |
| 1      | 2    | `u16`       | max_packet | Maximum packet size of the device, 128 or more (section 5.3) |
| 3      | 109  | identity    | identity   | The identity block (section 8.5)                         |

The same request repeated, byte for byte, gets the session information again (section 5.7).

Response to a refresh or an end: empty.

A later version may append fields after the identity block; a host of version 1 ignores them. A host checks `version` before it decodes the rest.

Examples: E1 to E6.

#### LOG_MESSAGE

| Offset | Size | Type  | Field   | Meaning                                                  |
| ------ | ---- | ----- | ------- | -------------------------------------------------------- |
| 0      | 1    | `u8`  | context | 0. A host shows a message of another context as unknown  |
| 1      | tail | `str` | text    | The task name, a tab (0x09), then the log line           |

The text is printable ASCII and tabs, without a line end. The device cuts a line that does not fit its maximum packet size.

Example: E7.

#### INVALID_CLASS, INVALID_OPERATION

| Offset | Size | Type | Field  | Meaning                                                   |
| ------ | ---- | ---- | ------ | --------------------------------------------------------- |
| 0      | 1    | `u8` | byte 0 | Byte 0 of the rejected packet: class, `call`, `resp`      |
| 1      | 1    | `u8` | op     | Op of the rejected packet                                 |
| 2      | 1    | `u8` | seq    | Seq of the rejected packet; 0 for an information packet   |

Examples: E8, E9.

#### RESET

Request: empty. The device ignores a payload, so that a later version can add fields. Needs a session (section 5.4).

Response:

| Offset | Size | Type | Field  | Meaning             |
| ------ | ---- | ---- | ------ | ------------------- |
| 0      | 1    | `u8` | result | As below            |

| Result   | Meaning                                                        |
| -------- | -------------------------------------------------------------- |
| 0        | The device restarts                                            |
| 1        | No session, nothing done                                       |
| 2        | Blocked by the write protection (section 6), nothing done      |
| 3 to 255 | Reserved; a host treats them as a failure                      |

After result 0, the device ends the session (section 5.5), waits until the response has left its transmitter, and restarts as after power-on: it loads its configuration again. A USB CDC port disappears during the restart; the host opens it again and opens a new session.

Examples: E31 to E33.

#### BOOTLOADER

Restarts the device in the boot loader of its chip, which writes a new firmware. NFCP does not run there.

Request: empty. The device ignores a payload, so that a later version can add fields. Needs a session (section 5.4).

Response:

| Offset | Size | Type | Field  | Meaning             |
| ------ | ---- | ---- | ------ | ------------------- |
| 0      | 1    | `u8` | result | As below            |

| Result   | Meaning                                                                     | Checked |
| -------- | --------------------------------------------------------------------------- | ------- |
| 0        | The device restarts in the boot loader                                      |         |
| 1        | No session, nothing done                                                    | First   |
| 2        | Blocked by the write protection (section 6), nothing done. The request works once the block ends | Third |
| 3        | Not supported: the device has no way into a boot loader, nothing done       | Second  |
| 4 to 255 | Reserved; a host treats them as a failure                                   |         |

```mermaid
stateDiagram-v2
  Firmware --> Restart: BOOTLOADER, result 0
  Restart --> BootLoader: ports of the device disappear
  BootLoader --> Firmware: started by the host, reset or power cycle
  BootLoader: Boot loader
```

*The device ends the session (section 5.5) and waits until the response has left its transmitter before it restarts. The flash is not written by `BOOTLOADER`.*

| Chip             | Boot loader                                                                                          |
| ---------------- | ---------------------------------------------------------------------------------------------------- |
| STM32F4, STM32F7 | In ROM: DFU on the USB port of the chip, USB ID `0483:df11` (ST AN2606, AN3156). It also listens on other ports, and stays with the first one that a host uses |

| Case                                                | Host                                                                                     |
| --------------------------------------------------- | ---------------------------------------------------------------------------------------- |
| A boot loader is present before the request         | Stops: a boot loader does not name its device, so the two cannot be told apart afterwards |
| Link other than the USB port of the chip            | Needs that port connected as well                                                        |
| No reply                                            | Does not send again, and looks for the boot loader: the reply can be lost, not the restart. A second request can get result 1 from a restarted device, although the first took effect |
| `INVALID_OPERATION` (section 5.8)                   | The device is older than this operation. Its boot loader starts only by hand, such as with the boot button of the board |
| The device answers on NFCP again                    | The request has failed                                                                   |

Examples: E56 to E59.

### 7.2 CAP, class 1

`CAP` reports what the firmware is built with: resources, peripherals and module types. It does not depend on the configuration. All operations are requests.

| Op | Name             | Meaning                                       |
| -- | ---------------- | --------------------------------------------- |
| 0  | `GET_INFO`       | Counts, CPU clock, target name                |
| 1  | `GET_RESOURCE`   | A field of a resource (pin, DMA stream)       |
| 2  | `GET_PERIPHERAL` | A field of a peripheral (UART, SPI, GPIO)     |
| 3  | `GET_MODULE`     | A field of a module type                      |

#### GET_INFO

Request: empty.

Response:

| Offset | Size | Type  | Field    | Meaning                                  |
| ------ | ---- | ----- | -------- | ---------------------------------------- |
| 0      | 2    | `u16` | rs_count | Number of resources                      |
| 2      | 2    | `u16` | pp_count | Number of peripherals                    |
| 4      | 2    | `u16` | md_count | Number of module types                   |
| 6      | 2    | `u16` | cpu_mhz  | CPU clock in MHz                         |
| 8      | tail | `str` | target   | Firmware target, such as `nodeflight-stm32f722xe` |

Examples: E10, E11.

#### GET_RESOURCE, GET_PERIPHERAL, GET_MODULE

Objects are numbered from 0 to the count of `GET_INFO` minus 1. Each object has fields, some of them indexed.

Request, the object reference:

| Offset | Size | Type  | Field  | Meaning                                  |
| ------ | ---- | ----- | ------ | ---------------------------------------- |
| 0      | 2    | `u16` | obj_id | Object number                            |
| 2      | 1    | `u8`  | field  | Field of the object (tables below)       |
| 3      | 2    | `u16` | index  | Index within the field; 0 if not indexed |

Response: the object reference, 5 bytes, then the field from offset 5. For an unknown object, field or index, the response holds the object reference only.

`GET_RESOURCE`, field 0, the resource:

| Offset | Size | Type  | Field | Meaning                                        |
| ------ | ---- | ----- | ----- | ---------------------------------------------- |
| 5      | 2    | `u16` | type  | Resource type; its values depend on the chip   |
| 7      | 2    | `u16` | count | Number of peripherals that can use it at once  |
| 9      | tail | `str` | name  | Resource name, such as `pin_c10`               |

`GET_PERIPHERAL`, field 0, the peripheral:

| Offset | Size | Type  | Field     | Meaning                                                     |
| ------ | ---- | ----- | --------- | ----------------------------------------------------------- |
| 5      | 1    | `u8`  | type      | Peripheral type (section 8.2)                               |
| 6      | 2    | `u16` | slots     | Number of resource slots of the peripheral                  |
| 8      | 2    | `u16` | options   | Number of resource options, the indexes of field 1          |
| 10     | tail | `str` | name      | Peripheral name, such as `uart3`                            |

`GET_PERIPHERAL`, field 1, index 0 to `options` − 1, a resource option:

| Offset | Size | Type  | Field    | Meaning                                       |
| ------ | ---- | ----- | -------- | --------------------------------------------- |
| 5      | 2    | `u16` | slot     | The slot the option fills, from 0             |
| 7      | tail | `str` | resource | Name of a resource that can fill the slot     |

`GET_MODULE`, field 0, the module type:

| Offset | Size | Type  | Field   | Meaning                                   |
| ------ | ---- | ----- | ------- | ----------------------------------------- |
| 5      | 2    | `u16` | args    | Number of arguments, the indexes of field 1 |
| 7      | 2    | `u16` | outputs | Number of outputs, the indexes of field 2 |
| 9      | tail | `str` | name    | Module type, such as `add_f`              |

`GET_MODULE`, field 1, index 0 to `args` − 1, an argument:

| Offset | Size | Type  | Field   | Meaning                                     |
| ------ | ---- | ----- | ------- | ------------------------------------------- |
| 5      | 1    | `u8`  | mode    | Argument mode (section 8.3)                 |
| 6      | 1    | `u8`  | type    | Argument type (section 8.3)                 |
| 7      | 1    | `u8`  | subtype | By the argument type (section 8.3)          |
| 8      | tail | `str` | name    | Argument name                               |

`GET_MODULE`, field 2, index 0 to `outputs` − 1, an output:

| Offset | Size | Type  | Field | Meaning                       |
| ------ | ---- | ----- | ----- | ----------------------------- |
| 5      | 1    | `u8`  | type  | Value type (section 8.1)      |
| 6      | tail | `str` | name  | Output name                   |

Examples: E12, E13.

### 7.3 FILE, class 2

`FILE` reads and writes the files on the volumes of the device. A deployment writes each file under a temporary name and renames it at the end, so a broken transfer never leaves a half-written file under the name the device loads.

| Op | Name       | Session | Meaning                                        |
| -- | ---------- | ------- | ---------------------------------------------- |
| 0  | `STAT`     | –       | Type, flags and size of a path                 |
| 1  | `LIST`     | –       | One entry of a directory, by index             |
| 2  | `OPEN`     | needed  | Open a file for reading or writing             |
| 3  | `READ`     | –       | Read a chunk of the open file                  |
| 4  | `WRITE`    | –       | Write a chunk of the open file                 |
| 5  | `CLOSE`    | –       | Close the open file                            |
| 6  | `RENAME`   | –       | Rename a file, optionally replacing the target |
| 7  | `REMOVE`   | –       | Remove a file or an empty directory            |
| 8  | `MKDIR`    | –       | Create a directory                             |
| 9  | `CHECKSUM` | –       | CRC-32 of a range of a file                    |
| 10 | `EXPORT`   | needed  | Hand a volume to the USB host                  |

#### Paths

| Subject  | Rule                                                                                                      |
| -------- | --------------------------------------------------------------------------------------------------------- |
| Form     | Absolute, `/<volume>/<name>/...`. No `.`, `..` or empty component, no `/` at the end, no `\`              |
| Length   | 1 to 60 bytes of UTF-8, no 0x00. A longer path gets `INVALID`. Two paths of a `RENAME` then fit a packet of 128 bytes |
| Root     | `/` alone, for `LIST` only: gives the volumes as directories                                              |
| Volumes  | `int`, the internal volume of the firmware image, always present and read-only. Others have the names of their disks in the configuration, such as `ext` for an SD card |
| Case     | Volume names compare bytewise. FAT and exFAT compare the names in a volume without case                   |

#### Entry

`STAT` and `LIST` describe a file or directory by an entry, 6 bytes:

| Offset | Size | Type  | Field | Meaning                                                          |
| ------ | ---- | ----- | ----- | ---------------------------------------------------------------- |
| 0      | 1    | `u8`  | type  | 0: none (end of a directory), 1: file, 2: directory             |
| 1      | 1    | `u8`  | flags | Bit 0: read-only, the file or its volume. Bit 1: name cut (`LIST` only). Other bits 0 |
| 2      | 4    | `u32` | size  | Size of a file in bytes; 0 for a directory                       |

#### Open file

A session has at most one open file. `OPEN` closes the open file first, then opens the new one. The end of the session closes it. Closing writes all data to the volume.

#### Chunk checksum

`READ` and `WRITE` carry a CRC-32 of the chunk data, which checks a chunk end to end, independent of the link. It is that of zlib, Ethernet and PNG (CRC-32/ISO-HDLC):

| Parameter     | Value                                          |
| ------------- | ---------------------------------------------- |
| Polynomial    | 0x04c11db7, reflected (0xedb88320)             |
| Initial value | 0xffffffff                                     |
| Reflection    | Input and output                               |
| Final XOR     | 0xffffffff                                     |
| Check value   | 0xcbf43926 over ASCII `123456789`              |

It covers the data bytes only. The CRC-32 of 0 bytes is 0.

#### Rules for all operations

The device protects a file that something else uses:

| Condition                                       | Refused                                                                                     | Status      |
| ----------------------------------------------- | ------------------------------------------------------------------------------------------- | ----------- |
| Read-only volume, as `/int`                     | `OPEN` for writing, `RENAME`, `REMOVE`, `MKDIR`                                             | `READ_ONLY` |
| The configuration loads (load state 0, section 8.4) | `OPEN` for writing, `WRITE`, `RENAME`, `REMOVE`, `MKDIR`, `EXPORT`                      | `BUSY`      |
| The file is open for writing, in any session or by a `recorder` module | `OPEN` for writing, `REMOVE`, `RENAME` as `from` or as a `to` to replace | `BUSY`      |
| The USB host has the volume (`EXPORT`)          | Every operation on a path of the volume. `LIST` of `/` still gives the volume               | `BUSY`      |
| Storage error                                   | The operation                                                                               | `IO`        |

- A file of a read-only volume opens in mode 0 only, so a `WRITE` to it gets `DENIED`.
- `OPEN` closes the open file of its own session first, so a session can open its own file again.
- The protection holds for every name of a file: in another case, and its 8.3 short name.
- `OPEN` for reading, `STAT`, `LIST`, `READ` and `CHECKSUM` of a file open for writing are allowed. A file open only for reading is not protected from other sessions.

#### STAT

Request:

| Offset | Size | Type  | Field | Meaning |
| ------ | ---- | ----- | ----- | ------- |
| 0      | tail | `str` | path  | Path    |

Response:

| Offset | Size | Type  | Field  | Meaning                       |
| ------ | ---- | ----- | ------ | ----------------------------- |
| 0      | 1    | `u8`  | status | Section 6                     |
| 1      | 6    | entry | entry  | Type 1 or 2                   |

A volume, such as `/int`, is a directory.

Errors: `NOT_FOUND`, `INVALID`.

#### LIST

Request:

| Offset | Size | Type  | Field | Meaning                      |
| ------ | ---- | ----- | ----- | ---------------------------- |
| 0      | 2    | `u16` | index | Entry number, from 0         |
| 2      | tail | `str` | path  | Directory                    |

Response:

| Offset | Size | Type  | Field  | Meaning                                                       |
| ------ | ---- | ----- | ------ | ------------------------------------------------------------- |
| 0      | 1    | `u8`  | status | Section 6                                                     |
| 1      | 6    | entry | entry  | The entry; type 0 after the last entry                        |
| 7      | tail | `str` | name   | Name of the entry without its directory; empty for type 0     |

- The host reads index 0, 1, 2, ... until an entry of type 0. The device keeps no state for it.
- The order is that of the directory on the volume, and stays the same while the directory does not change.
- A name that does not fit the packet is cut at a UTF-8 character boundary, with flag bit 1 set.

Errors: `NOT_FOUND` (no such directory), `DENIED` (a file), `INVALID`.

#### OPEN

Request:

| Offset | Size | Type  | Field | Meaning                                                                 |
| ------ | ---- | ----- | ----- | ----------------------------------------------------------------------- |
| 0      | 1    | `u8`  | mode  | 0: read. 1: write: create the file, or empty an existing one; reads are allowed too |
| 1      | tail | `str` | path  | File                                                                    |

Response:

| Offset | Size | Type  | Field  | Meaning                                 |
| ------ | ---- | ----- | ------ | --------------------------------------- |
| 0      | 1    | `u8`  | status | Section 6                               |
| 1      | 4    | `u32` | size   | Size of the file; 0 in mode 1           |

Errors: `NO_SESSION`, `NOT_FOUND` (no such file in mode 0, no such directory in mode 1), `DENIED` (a directory), `READ_ONLY`, `BUSY` (mode 1: the file is open for writing elsewhere), `FULL`, `INVALID` (another mode).

A host sends no `WRITE` before the reply to `OPEN`: mode 1 can then be repeated safely, as the file is still empty.

Examples: E18, E19, E25, E26.

#### READ

Request:

| Offset | Size | Type  | Field  | Meaning                             |
| ------ | ---- | ----- | ------ | ----------------------------------- |
| 0      | 4    | `u32` | offset | Position in the file                |
| 4      | 2    | `u16` | length | Bytes to read at most               |

Response:

| Offset | Size | Type   | Field  | Meaning                         |
| ------ | ---- | ------ | ------ | ------------------------------- |
| 0      | 1    | `u8`   | status | Section 6                       |
| 1      | 4    | `u32`  | crc32  | CRC-32 of `data`                |
| 5      | tail | `data` | data   | The chunk                       |

The chunk is as long as the smallest of `length`, the bytes from `offset` to the end of the file, and the maximum packet size minus 8: up to 120 bytes with the minimum packet size. An offset at or after the end gives 0 bytes.

Errors: `NOT_OPEN`.

Examples: E20, E21.

#### WRITE

Request:

| Offset | Size | Type   | Field  | Meaning                                    |
| ------ | ---- | ------ | ------ | ------------------------------------------ |
| 0      | 4    | `u32`  | offset | Position in the file                       |
| 4      | 4    | `u32`  | crc32  | CRC-32 of `data`                           |
| 8      | tail | `data` | data   | The chunk, 1 to maximum packet size − 11 bytes |

Response:

| Offset | Size | Type | Field  | Meaning   |
| ------ | ---- | ---- | ------ | --------- |
| 0      | 1    | `u8` | status | Section 6 |

- The device checks the CRC-32 first and writes nothing on a mismatch.
- `offset` is at most the current size of the file: a write never leaves a gap.
- With the minimum packet size, a chunk is up to 117 bytes.

Errors: `NOT_OPEN`, `DENIED` (opened in mode 0), `CHECKSUM`, `RANGE` (offset after the end of the file), `FULL`, `INVALID` (no data).

Examples: E22, E23.

#### CLOSE

Request: empty. Response: status. Closing without an open file gives `OK`.

#### RENAME

Request:

| Offset | Size | Type  | Field | Meaning                                                         |
| ------ | ---- | ----- | ----- | --------------------------------------------------------------- |
| 0      | 1    | `u8`  | flags | Bit 0: replace an existing file `to`. Other bits 0              |
| 1      | tail | `str` | paths | `from`, 0x00, `to`                                              |

Response: status.

`from` and `to` are on the same volume.

**A replacement is not atomic,** since FAT and exFAT have none: the device removes `to` and then renames. A reset between the two leaves `from` and no `to`. The device then finds no file under the name it loads, stops loading and stays reachable for a new deployment.

Errors: `NOT_FOUND` (no `from`, or no directory of `to`), `EXISTS` (`to` exists without bit 0, or is a directory), `DENIED` (two volumes), `FULL`, `BUSY` (the session has a file open, or `from` or the `to` to replace is open for writing elsewhere), `READ_ONLY`, `INVALID`.

Example: E24.

#### REMOVE

Request: path, tail `str`. Response: status. Removes a file or an empty directory.

Errors: `NOT_FOUND`, `DENIED` (a directory that is not empty), `BUSY` (the session has a file open, or the file is open for writing elsewhere), `READ_ONLY`.

#### MKDIR

Request: path, tail `str`. Response: status. Creates one directory; its parent exists.

Errors: `EXISTS`, `NOT_FOUND` (no parent), `FULL`, `READ_ONLY`.

#### CHECKSUM

Request:

| Offset | Size | Type  | Field  | Meaning                          |
| ------ | ---- | ----- | ------ | -------------------------------- |
| 0      | 4    | `u32` | offset | First byte of the range          |
| 4      | 4    | `u32` | length | Bytes of the range at most       |
| 8      | tail | `str` | path   | File                             |

Response:

| Offset | Size | Type  | Field   | Meaning                                                                                   |
| ------ | ---- | ----- | ------- | ----------------------------------------------------------------------------------------- |
| 0      | 1    | `u8`  | status  | Section 6                                                                                 |
| 1      | 4    | `u32` | covered | Bytes covered: the smallest of `length`, 65536 and the bytes from `offset` to the end of the file |
| 5      | 4    | `u32` | crc32   | CRC-32 of the covered bytes, as the chunk checksum                                        |

An offset at or after the end of the file gives covered 0 and crc32 0. The limit of 64 KiB keeps a request within the timeout of the host (section 5.6) on a slow volume.

A host checks a file range by range:

1. It starts at offset 0, and goes on at the end of each covered range.
2. It compares `crc32` and `covered` with the same range of its own file.
3. It stops at the end of its own file, or when `covered` is 0.

`CHECKSUM` needs no session, and works on `/int` too. It reads the file as stored on the volume: data written to an open file counts from its `CLOSE` on.

Errors: `NOT_FOUND`, `DENIED` (a directory), `INVALID`, `IO`.

Examples: E34, E35.

#### EXPORT

Request:

| Offset | Size | Type  | Field  | Meaning                                 |
| ------ | ---- | ----- | ------ | --------------------------------------- |
| 0      | tail | `str` | volume | Volume name without `/`, such as `ext`  |

Response: status.

Hands the volume to the USB host of the device, as a USB mass storage disk, for troubleshooting with the tools of the host. One side at a time has the volume:

```mermaid
stateDiagram-v2
  direction LR
  [*] --> Device
  Device --> USB: EXPORT
  USB --> Device: eject, unplug, suspend, restart
  Device: Device has the volume
  Device: USB disk reports no medium
  USB: USB host has the volume
  USB: FILE operations get BUSY
```

*Owner of a volume that the device exports as a USB disk*

| Step       | Effect                                                                                                          |
| ---------- | --------------------------------------------------------------------------------------------------------------- |
| `EXPORT`   | The device flushes the volume and drops what it cached. The disk reports a medium change (SCSI UNIT ATTENTION), and the host reads the volume fresh |
| Return     | On an eject (SCSI START STOP UNIT), when the host unconfigures or suspends the USB device, on an unplug, or on a restart of the device. A host that had the disk mounted at a suspend gets I/O errors after it, until a new `EXPORT` |
| After it   | The device reads the volume as the host left it. Only an eject guarantees that the host has written all its data |
| Repeated `EXPORT` | `OK`. The device looks for a medium if the disk has none, such as for a card inserted after the first `EXPORT`; else it changes nothing |

The device refuses `EXPORT` while any session has a file of the volume open, or a `recorder` module records on it.

Errors: `NOT_FOUND` (no such volume, or no USB disk of it), `BUSY` (a file of the volume is open or recorded, the configuration is loading), `NO_SESSION`, `INVALID` (a name empty, longer than 59 bytes, or with `/` or 0x00).

Examples: E36, E37.

#### Deployment

A host deploys `/ext/nf/main.nfnet` under a temporary name, so that a broken transfer leaves the old file:

```mermaid
flowchart LR
  A["MKDIR<br>/ext/nf<br><i>EXISTS is fine</i>"] --> B["OPEN, mode 1<br>main.tmp"] --> C["WRITE<br>offsets 0, n, 2n, ..."] --> D["READ back<br><i>optional</i>"] --> E["CLOSE"] --> F["RENAME, bit 0<br>to main.nfnet"] --> G["CHECKSUM<br><i>optional</i>"]
  classDef host fill:#eeeeee,stroke:#555555
  classDef dev fill:#eaf1fa,stroke:#7a9cc6
  classDef data fill:#fff3c4,stroke:#b8962e
  classDef bad fill:#fbe3e3,stroke:#c06060
  class A,B,C,E,F dev
  class D,G host
```

*Requests of a deployment*

### 7.4 MONITOR, class 3

`MONITOR` streams the values of module outputs and `var` parameters, sampled in the task of a schedule. A *monitor* is a `mod <name> monitor <channels> <buffer>` line of the configuration: the line reserves the memory, and the host chooses the schedule and the values at run time. The host samples several schedules at a time with one monitor each.

| Op | Name          | Packet type                 | Meaning                                                  |
| -- | ------------- | --------------------------- | -------------------------------------------------------- |
| 0  | `LIST`        | Request                     | One monitor with size and state, by index                |
| 1  | `OPEN`        | Request                     | Take a monitor, set its schedule and decimation          |
| 2  | `SET_CHANNEL` | Request                     | Set the source of one channel                            |
| 3  | `START`       | Request                     | Start the stream                                         |
| 4  | `STOP`        | Request                     | Stop the stream and free the monitor                     |
| 5  | `FRAME`       | Information, device to host | Consecutive samples                                      |

```mermaid
stateDiagram-v2
  direction LR
  [*] --> free
  free --> open: OPEN
  open --> streaming: START
  streaming --> open: OPEN
  open --> free: STOP
  streaming --> free: STOP
  free: 0 free
  open: 1 open
  streaming: 2 streaming
```

*States of a monitor. `SET_CHANNEL` and a further `OPEN` leave it open. The end of the session (section 5.5) stops and frees it.*

| Step             | Host                                                                                     |
| ---------------- | ---------------------------------------------------------------------------------------- |
| 1. `OPEN`        | Names the monitor, the schedule and the decimation                                       |
| 2. `SET_CHANNEL` | Once per value, for the channels from 0 on without a gap, in any order                   |
| 3. `START`       | Gives the number of channels. The device sends `FRAME` packets                           |
| 4. `STOP`        | Ends the stream                                                                          |

A monitor belongs to the session that opened it.

The device checks a request in this order and answers with the first status that applies. A request with a status other than `OK` changes nothing.

| Status       | Operations                       | Condition                                                                             |
| ------------ | -------------------------------- | ------------------------------------------------------------------------------------- |
| `BUSY`       | All                              | The configuration is loading                                                          |
| `INVALID`    | All                              | A payload shorter or longer than the operation defines                                |
| `NO_SESSION` | All except `LIST`                | No session is open                                                                    |
| `NOT_FOUND`  | All                              | No monitor with the index                                                             |
| `NOT_FOUND`  | `OPEN`, `SET_CHANNEL`            | No schedule, or no output or parameter, with the name                                 |
| `BUSY`       | All except `LIST`                | Another link has the monitor                                                          |
| `NOT_OPEN`   | `SET_CHANNEL`, `START`           | The monitor is free                                                                   |
| `BUSY`       | `SET_CHANNEL`                    | The monitor streams                                                                   |
| `BUSY`       | `START`                          | The monitor streams another number of channels                                        |
| `RANGE`      | `OPEN`, `SET_CHANNEL`, `START`   | Decimation 0; channel at or after the channels of the monitor; number of channels 0, or a channel below it not set |
| `TYPE`       | `SET_CHANNEL`                    | The output has the value type `arming` or `heartbeat`, or is a vector: none of them has a value (section 8.1) |

#### LIST

Needs no session. The host asks for index 0, 1, 2, ... up to `count`.

Request:

| Offset | Size | Type | Field | Meaning                                                           |
| ------ | ---- | ---- | ----- | ----------------------------------------------------------------- |
| 0      | 1    | `u8` | index | Monitor number, from 0, in the order of the `mod` lines           |

Response:

| Offset | Size | Type  | Field    | Meaning                                     |
| ------ | ---- | ----- | -------- | ------------------------------------------- |
| 0      | 1    | `u8`  | status   | Section 6                                   |
| 1      | 1    | `u8`  | count    | Number of monitors                          |
| 2      | 1    | `u8`  | channels | Most channels of a stream, 1 to 29          |
| 3      | 4    | `u32` | buffer   | Bytes of the buffer                         |
| 7      | 1    | `u8`  | state    | State of the monitor, 0 to 2                |
| 8      | tail | `str` | name     | Instance name; empty for an unnamed instance |

The device cuts a name that does not fit the packet at its end. An index at or after `count` gets `NOT_FOUND`; without monitors, index 0 does too.

A buffer holds `buffer` / (8 + 4 × number of channels of the stream) samples, rounded down, minus 1.

Examples: E38, E39.

#### OPEN

Request:

| Offset | Size | Type  | Field      | Meaning                                              |
| ------ | ---- | ----- | ---------- | ---------------------------------------------------- |
| 0      | 1    | `u8`  | index      | Monitor number                                       |
| 1      | 2    | `u16` | decimation | Sample every n-th run of the schedule, 1 to 65535    |
| 3      | tail | `str` | schedule   | Schedule name                                        |

Response:

| Offset | Size | Type  | Field  | Meaning                                                                       |
| ------ | ---- | ----- | ------ | ----------------------------------------------------------------------------- |
| 0      | 1    | `u8`  | status | Section 6                                                                     |
| 1      | 4    | `f32` | period | Nominal period of the schedule in s, before decimation; 0 for a schedule without a period source |

- `OPEN` leaves the monitor without channels, also when the session already has it: a stream ends, and samples not sent yet are dropped.
- The period is what the module that drives the schedule states. The times in the frames are measured.
- A schedule of a stage that did not start never runs, and a monitor on it streams nothing. A host that gets no frame reads the runs with `STATE GET_SCHEDULE`.

Examples: E40, E41.

#### SET_CHANNEL

Request:

| Offset | Size | Type  | Field   | Meaning                                                                |
| ------ | ---- | ----- | ------- | ---------------------------------------------------------------------- |
| 0      | 1    | `u8`  | index   | Monitor number                                                         |
| 1      | 1    | `u8`  | channel | Channel, from 0                                                        |
| 2      | tail | `str` | output  | `<instance>.<output>` of a module output, or `@<name>` of a parameter  |

Response:

| Offset | Size | Type | Field  | Meaning                                |
| ------ | ---- | ---- | ------ | -------------------------------------- |
| 0      | 1    | `u8` | status | Section 6                              |
| 1      | 1    | `u8` | type   | Value type of the channel (section 8.1) |

A channel set again takes the new source. One source can serve several channels.

Examples: E42, E43.

#### START

Request:

| Offset | Size | Type | Field    | Meaning                                       |
| ------ | ---- | ---- | -------- | --------------------------------------------- |
| 0      | 1    | `u8` | index    | Monitor number                                |
| 1      | 1    | `u8` | channels | Number of channels: 0 to channels − 1 stream  |

Response: status.

- The sample numbers start at 0.
- The first `FRAME` can arrive before the response to `START`.
- `START` on a monitor that streams the same number of channels gives `OK` and changes nothing: the stream and its numbers go on. To start anew, the host sends `OPEN` or `STOP` first.

Examples: E44, E45.

#### STOP

Request:

| Offset | Size | Type | Field | Meaning        |
| ------ | ---- | ---- | ----- | -------------- |
| 0      | 1    | `u8` | index | Monitor number |

Response: status.

Stops the stream, drops the samples not sent yet, and frees the monitor. No `FRAME` of the monitor follows the response. `STOP` on a free monitor gives `OK`.

Examples: E47, E48.

#### FRAME

Information, device to host.

| Offset | Size | Type   | Field   | Meaning                                         |
| ------ | ---- | ------ | ------- | ----------------------------------------------- |
| 0      | 1    | `u8`   | index   | Monitor number                                  |
| 1      | 4    | `u32`  | number  | Number of the first sample; wraps after 2^32 − 1 |
| 5      | tail | `data` | samples | Consecutive samples, at least one               |

Each sample, with n channels:

| Offset | Size  | Type       | Field   | Meaning                                                           |
| ------ | ----- | ---------- | ------- | ----------------------------------------------------------------- |
| 0      | 4     | `u32`      | time_us | Time since the previous sample that the device stored, µs; 0 for the first |
| 4      | 4 × n | `value[n]` | values  | The channels 0 to n − 1, each encoded by its type (section 8.1)   |

Samples in a frame: (length of the payload − 5) / (4 + 4 × n). A packet of 128 bytes holds:

| Channels         | 1  | 2  | 4 | 15 to 29 |
| ---------------- | -- | -- | - | -------- |
| Samples, at most | 15 | 10 | 6 | 1        |

| Subject       | Rule                                                                                                       |
| ------------- | ---------------------------------------------------------------------------------------------------------- |
| Values        | Sampled after the last module of the schedule has run: the values of one sample belong to one run. A value that another task writes is the one current at that time |
| Time          | Measured between the starts of the sampled runs. Wraps for a distance of 2^32 µs (about 71 minutes) or more |
| Number        | Counts every sample due, also one dropped at a full buffer. The samples of a frame have consecutive numbers: a gap starts a new frame |
| Sending       | Once the frame is full, or about 50 ms after the last one, so that a slow schedule has little delay       |
| Several monitors | Their frames interleave on the link, each with its own numbers                                          |

Frames are not retried. The time tells the two causes of a gap apart:

| Cause of the gap          | Time of the first sample after it |
| ------------------------- | --------------------------------- |
| Full buffer in the device | Covers the gap                    |
| Frame lost on the link    | Does not: its times are lost too  |

A `FRAME` that a host sends gets `INVALID_OPERATION` (section 5.8).

Example: E46.

### 7.5 STATE, class 4

`STATE` reports what the device runs and how it runs. All operations are requests and read only. A request whose payload has another length than its operation defines gets `INVALID`.

| Op | Name           | Meaning                                              |
| -- | -------------- | ---------------------------------------------------- |
| 0  | `GET_IDENTITY` | Build ID, commit, config digest, parameter digest    |
| 1  | `GET_LOAD`     | Load status of the configuration                     |
| 2  | `GET_HEALTH`   | Uptime, heap use and the cause of the last reset     |
| 3  | `GET_SCHEDULE` | Timing of one schedule, by index                     |
| 4  | `GET_CHIP_ID`  | Unique ID of the chip                                |

#### GET_IDENTITY

Request: empty.

Response:

| Offset | Size | Type     | Field    | Meaning                          |
| ------ | ---- | -------- | -------- | -------------------------------- |
| 0      | 1    | `u8`     | status   | Section 6                        |
| 1      | 109  | identity | identity | The identity block (section 8.5) |

#### GET_LOAD

Request: empty.

Response:

| Offset | Size | Type  | Field  | Meaning                                                                      |
| ------ | ---- | ----- | ------ | ---------------------------------------------------------------------------- |
| 0      | 1    | `u8`  | status | Section 6                                                                    |
| 1      | 1    | `u8`  | state  | Load state (section 8.4)                                                     |
| 2      | 2    | `u16` | stages | Configuration stages that started: so far in state 0, before the end of the load in every other state |
| 4      | 4    | `u32` | line   | Line of the stop, from 1; 0 when the file could not be opened, or in states 0, 1, 3, 4 |
| 8      | tail | `str` | text   | States 2 to 4: path, 0x00, reason. States 0 and 1: empty                     |

- Path: the file of the rejected line, empty in states 3 and 4. The device cuts it at its end when path and reason do not fit the packet.
- Reason: the text of the error, at most 47 bytes, as listed in [Errors](configuration.md#errors).
- Stages: a stage counts once its schedules have started. The stage that failed is not counted. States 2 to 4 with `stages` above 0 are a degraded run: the started stages keep running.
- State, line and text belong to one load state, and so does the number of stages in states 1 to 4. A load that ends meanwhile is reported by the next request.

Examples: E14, E15.

#### GET_HEALTH

Request: empty.

Response:

| Offset | Size | Type  | Field       | Meaning                                         |
| ------ | ---- | ----- | ----------- | ----------------------------------------------- |
| 0      | 1    | `u8`  | status      | Section 6                                       |
| 1      | 4    | `u32` | uptime_ms   | Time since start in ms; wraps after 49.7 days   |
| 5      | 4    | `u32` | heap_size   | Size of the heap in bytes                       |
| 9      | 4    | `u32` | heap_used   | Bytes of the heap in use                        |
| 13     | 1    | `u8`  | reset_cause | Cause of the last reset                         |

| reset_cause | Meaning                                              |
| ----------- | ---------------------------------------------------- |
| 0           | Unknown: none of the others, or the device cannot tell |
| 1           | Power-on                                             |
| 2           | Brown-out                                            |
| 3           | Reset pin                                            |
| 4           | Software, such as MGMT `RESET`                       |
| 5           | Watchdog                                             |

A host shows a value that it does not know as unknown. [Device identity and load status](identity.md) lists what each chip can tell.

#### GET_SCHEDULE

Request:

| Offset | Size | Type  | Field | Meaning                  |
| ------ | ---- | ----- | ----- | ------------------------ |
| 0      | 2    | `u16` | index | Schedule number, from 0  |

Response:

| Offset | Size | Type  | Field          | Meaning                                                  |
| ------ | ---- | ----- | -------------- | -------------------------------------------------------- |
| 0      | 1    | `u8`  | status         | Section 6                                                |
| 1      | 2    | `u16` | count          | Number of schedules                                      |
| 3      | 4    | `u32` | runs           | Runs since the stage of the schedule started             |
| 7      | 4    | `u32` | period_last_us | Time between the starts of the last two runs, µs         |
| 11     | 4    | `u32` | period_max_us  | Largest such time, µs                                    |
| 15     | 4    | `u32` | exec_last_us   | Execution time of the last run, all clients and monitors, µs |
| 19     | 4    | `u32` | exec_max_us    | Largest execution time, µs                               |
| 23     | tail | `str` | name           | Schedule name                                            |

- The periods hold a value from 2 runs on, the execution times from 1 run on; before that they are 0. The maxima are never reset. Durations of 2^32 µs (about 71 minutes) or more wrap.
- `runs` stops at 2^32 − 1 and does not wrap: after 6.2 days at 8 kHz, and after 49.7 days at 1 kHz. The times are still updated.
- The order of the schedules is fixed once the load has ended (load state other than 0). While loading, a new schedule can move the others.
- An index at or after `count` gets `NOT_FOUND`; with no schedules, index 0 does too.
- The device cuts a name that does not fit the packet at its end.

Examples: E16, E17.

#### GET_CHIP_ID

Request: empty.

Response:

| Offset | Size | Type   | Field  | Meaning                                                                |
| ------ | ---- | ------ | ------ | ---------------------------------------------------------------------- |
| 0      | 1    | `u8`   | status | Section 6                                                              |
| 1      | tail | `data` | id     | STM32: the 12 bytes of the 96-bit unique ID, in address order. nRF52: the 8 bytes of the 64-bit device identifier, in address order. Native: empty |

The chip ID identifies the board; the identity block identifies what it runs.

### 7.6 PARAM, class 5

`PARAM` reads and writes the `var` parameters of the loaded configuration. A parameter has a name, a value type and a range. Its quantity and unit are known to the host only.

| Op | Name         | Meaning                                                  |
| -- | ------------ | -------------------------------------------------------- |
| 0  | `GET_DIGEST` | Number of parameters, change count, parameter digest     |
| 1  | `LIST`       | One parameter with type, value and range, by index       |
| 2  | `GET`        | The value of a parameter, by name                        |
| 3  | `SET`        | Write the value of a parameter, by name                  |

Names are 1 to 64 bytes of printable ASCII (0x21 to 0x7e). Values are `value` fields, 4 bytes, encoded by the value type (section 8.1).

| Status      | Condition                                                                                              |
| ----------- | ------------------------------------------------------------------------------------------------------ |
| `BUSY`      | The configuration loads (load state 0, section 8.4), for every operation. Afterwards the set of parameters and the indexes of `LIST` stay the same while the device runs |
| `INVALID`   | `GET_DIGEST` or `LIST` with another length than defined, `SET` shorter than 5 bytes                    |
| `NOT_FOUND` | No parameter has the name, the empty name included                                                     |

#### GET_DIGEST

Request: empty.

Response:

| Offset | Size      | Type  | Field   | Meaning                                                 |
| ------ | --------- | ----- | ------- | ------------------------------------------------------- |
| 0      | 1         | `u8`  | status  | Section 6                                               |
| 1      | 2         | `u16` | count   | Number of parameters, the indexes of `LIST`             |
| 3      | 4         | `u32` | changes | Accepted `SET` requests since start                     |
| 7      | 32        | `bytes[32]` | digest | Parameter digest (below)                       |

The parameter digest is SHA-256 over the parameters sorted by name, bytewise as unsigned bytes, a name before every longer name it starts. Each parameter contributes:

| Size | Contents                       |
| ---- | ------------------------------ |
| n    | Name                           |
| 1    | 0x00                           |
| 1    | Value type (section 8.1)       |
| 4    | Current value, `value` field   |

A host computes the same digest from the values it expects and compares. Without parameters, the digest is SHA-256 of 0 bytes, `e3b0c442 98fc1c14 9afbf4c8 996fb924 27ae41e4 649b934c a495991b 7852b855`.

Example: parameters `kp` float 1.5, `count` int 3 and `armed` bool false give the input

```
61 72 6d 65 64 00 02 00 00 00 00   armed, bool, false
63 6f 75 6e 74 00 03 00 00 00 03   count, int, 3
6b 70 00 01 3f c0 00 00            kp, float, 1.5
```

and the digest `e5e9f8eb ae8be756 3acab214 e4591eb4 8e4381c6 46f82537 64198a82 74f3585b`.

#### LIST

Request:

| Offset | Size | Type  | Field | Meaning                    |
| ------ | ---- | ----- | ----- | -------------------------- |
| 0      | 2    | `u16` | index | Parameter number, from 0   |

Response:

| Offset | Size | Type    | Field | Meaning                                         |
| ------ | ---- | ------- | ----- | ----------------------------------------------- |
| 0      | 1    | `u8`    | status| Section 6                                       |
| 1      | 1    | `u8`    | type  | Value type (section 8.1)                        |
| 2      | 4    | `value` | value | Current value                                   |
| 6      | 4    | `value` | min   | Smallest allowed value; bool: false             |
| 10     | 4    | `value` | max   | Largest allowed value; bool: true               |
| 14     | tail | `str`   | name  | Name                                            |

A parameter without a range in its `var` line has the limits of its type. The order of the indexes stays the same while the device runs. An index at or after `count` gets `NOT_FOUND`.

#### GET

Request: name, tail `str`.

Response:

| Offset | Size | Type    | Field  | Meaning                    |
| ------ | ---- | ------- | ------ | -------------------------- |
| 0      | 1    | `u8`    | status | Section 6                  |
| 1      | 1    | `u8`    | type   | Value type (section 8.1)   |
| 2      | 4    | `value` | value  | Current value              |

Errors: `NOT_FOUND`.

#### SET

Request:

| Offset | Size | Type    | Field | Meaning                                       |
| ------ | ---- | ------- | ----- | --------------------------------------------- |
| 0      | 1    | `u8`    | type  | Value type; equals the parameter's            |
| 1      | 4    | `value` | value | New value                                     |
| 5      | tail | `str`   | name  | Name                                          |

Response: as `GET`, with the value after the write.

- A module that reads the parameter sees the old or the new value, never a mix.
- Each accepted `SET` adds 1 to `changes` and updates the parameter digest, also when it writes the current value. A repeated request that gets the stored reply (section 5.7) adds nothing.

Errors: `NOT_FOUND`, `TYPE`, `RANGE` (outside the range, or a float NaN), `INVALID` (a bool other than 0 or 1).

Examples: E27 to E30.

### 7.7 SIM, class 6

`SIM` controls a configuration in simulated time. The class exists on the native target only, where the firmware is a process on the build machine; every other device rejects it with `INVALID_CLASS`. A simulation has schedules of the module `sch_sim`; its time starts at 0 and passes only during a run.

```mermaid
sequenceDiagram
  participant H as Host
  participant D as Simulation
  H->>D: SET_INPUT, setpoint 1.0
  D-->>H: OK
  H->>D: RUN_UNTIL, 2.5 s
  D-->>H: OK
  D-)H: MONITOR FRAME, ...
  D-)H: REACHED, 2.5 s
  Note over D: time stands still
```

*One step of a simulation, with the results as a stream of `MONITOR`*

| Op | Name        | Meaning                                                      |
| -- | ----------- | ------------------------------------------------------------ |
| 0  | `GET_STATE` | Simulated time, and whether the simulation runs              |
| 1  | `RUN_UNTIL` | Run to a simulated time                                      |
| 2  | `SET_INPUT` | Set the value of a float input, by name                      |
| 3  | `REACHED`   | Information, device to host: the end of a run                |
| 4  | `SET_INPUT_BOOL` | Set the value of a bool input, by name                  |

At time T of the simulation, every run of a schedule that is due before T is done, and none that is due at T or later. The first run of each schedule is due at time 0. An input that is set at time T applies to the runs from T on.

The first of these conditions that holds gives the status:

| Status       | Condition                                                                   | Operations               |
| ------------ | --------------------------------------------------------------------------- | ------------------------ |
| `BUSY`       | The configuration loads (load state 0, section 8.4)                         | All                      |
| `INVALID`    | The payload has another length than the operation defines                   | All                      |
| `INVALID`    | The value is neither 0 nor 1                                                | `SET_INPUT_BOOL`         |
| `NO_SESSION` | No session is open                                                          | `RUN_UNTIL`              |
| `NOT_FOUND`  | The configuration has no simulated schedule                                 | `GET_STATE`, `RUN_UNTIL` |
| `NOT_FOUND`  | No input has the name                                                       | `SET_INPUT`, `SET_INPUT_BOOL` |
| `BUSY`       | The simulation runs                                                         | `RUN_UNTIL`, `SET_INPUT`, `SET_INPUT_BOOL` |
| `TYPE`       | The input has another type                                                  | `SET_INPUT`, `SET_INPUT_BOOL` |
| `RANGE`      | The time is before the current one                                          | `RUN_UNTIL`              |

#### GET_STATE

Request: empty.

Response:

| Offset | Size | Type  | Field   | Meaning                                      |
| ------ | ---- | ----- | ------- | -------------------------------------------- |
| 0      | 1    | `u8`  | status  | Section 6                                    |
| 1      | 8    | `u64` | time    | Simulated time, µs                           |
| 9      | 1    | `u8`  | running | 1 while the simulation runs, 0 otherwise     |

During a run, `time` is that of the current run of a schedule, rounded down to 1 µs.

Examples: E54, E55.

#### RUN_UNTIL

Request:

| Offset | Size | Type  | Field | Meaning                                       |
| ------ | ---- | ----- | ----- | --------------------------------------------- |
| 0      | 8    | `u64` | time  | Simulated time to run to, µs                  |

Response: status. `OK` starts the run; its end follows as `REACHED`.

- The response precedes every packet of the run.
- The simulation runs as fast as the device computes and the host reads. A host that does not read the monitor frames makes it wait, so that no frame is lost.
- A run belongs to the session that started it, and the host repeats `SESSION_ID` during it. The end of the session stops the run after the current instant, without a `REACHED`.

| `RUN_UNTIL` for the same time | During the run              | After the run                                 |
| ----------------------------- | --------------------------- | --------------------------------------------- |
| Same bytes (section 5.7)      | Stored `OK`, no effect      | Stored `OK`, no second `REACHED`              |
| New sequence number           | `BUSY`, no effect           | `OK` and `REACHED` again, runs nothing        |

The device does not send a lost `REACHED` again by itself. A host that misses it sends `RUN_UNTIL` with the same time and a new sequence number: after `BUSY` it goes on waiting, after `OK` the `REACHED` follows.

Examples: E51, E52.

#### SET_INPUT

Request:

| Offset | Size | Type  | Field | Meaning                                       |
| ------ | ---- | ----- | ----- | --------------------------------------------- |
| 0      | 4    | `f32` | value | New value                                     |
| 4      | tail | `str` | name  | Name of a `sim_in_f` line                     |

Response: status.

The input holds the value until the next `SET_INPUT`, also after the end of the session. The value is 0 at the start.

Examples: E49, E50.

#### SET_INPUT_BOOL

Request:

| Offset | Size | Type  | Field | Meaning                                       |
| ------ | ---- | ----- | ----- | --------------------------------------------- |
| 0      | 4    | `u32` | value | New value, 0 or 1                             |
| 4      | tail | `str` | name  | Name of a `sim_in_b` line                     |

Response: status. As `SET_INPUT`, for a bool input. The value is false at the start.

Examples: E60, E61.

#### REACHED

Information, device to host.

| Offset | Size | Type  | Field | Meaning                                       |
| ------ | ---- | ----- | ----- | --------------------------------------------- |
| 0      | 8    | `u64` | time  | Simulated time, µs: that of the `RUN_UNTIL`   |

The simulation stands still when the packet arrives, and accepts the next `RUN_UNTIL`, `SET_INPUT` and `SET_INPUT_BOOL`. The device sends a monitor frame that is not full about 50 ms after the last one, in wall-clock time (section 7.4), so the last samples of a run can follow `REACHED`.

A `REACHED` that a host sends gets `INVALID_OPERATION` (section 5.8).

Example: E53.

## 8. Common tables

### 8.1 Value types

| Type | Name    | `value` encoding, 4 bytes                                |
| ---- | ------- | -------------------------------------------------------- |
| 0    | none    | Marks the end of a list; no value                        |
| 1    | `float` | `f32`: IEEE 754 binary32, big-endian bit pattern         |
| 2    | `bool`  | `u32`: 0 is false, 1 is true                             |
| 3    | `int`   | `i32`: two's complement, big-endian                      |
| 4    | `arming` | A permit to arm. No value: not a type of `PARAM` or `MONITOR` |
| 5    | `heartbeat` | A sign that a schedule runs. No value: not a type of `PARAM` or `MONITOR` |
| 0x82 to 0x90 | vector | 0x80 plus the size: 2 to 16 `float` numbers on one link. No value: not a type of `PARAM` or `MONITOR` |

A `value` field has 4 bytes for every type, so each packet keeps one layout. For example, 1.5 is `3f c0 00 00`, −7 is `ff ff ff f9`, true is `00 00 00 01`.

### 8.2 Peripheral types

| Type | Name     |
| ---- | -------- |
| 0    | none     |
| 1    | `gpio`   |
| 2    | `serial` |
| 3    | `pwm`    |
| 4    | `spi`    |

### 8.3 Module arguments

Argument mode:

| Mode | Meaning                                       |
| ---- | --------------------------------------------- |
| 0    | Required                                      |
| 1    | Optional; `-` in the configuration leaves it out |
| 2    | List, only of the last argument and a link: takes the remaining words of the line, zero or more |
| 3    | List as mode 2, one or more                   |

Argument type and subtype:

| Type | Name       | Subtype                                                  |
| ---- | ---------- | -------------------------------------------------------- |
| 0    | Peripheral | Peripheral type (section 8.2)                            |
| 1    | Schedule   | 0: input, the schedule runs the module. 1: output, the module triggers the schedule |
| 2    | Link       | Value type (section 8.1)                                 |
| 3    | String     | 0                                                        |
| 4    | Constant   | Value type (section 8.1)                                 |

### 8.4 Load states

| State | Name                | Meaning                                                                |
| ----- | ------------------- | ---------------------------------------------------------------------- |
| 0     | running             | The configuration is loading; the config digest is not final          |
| 1     | complete            | Loaded; the schedules run                                              |
| 2     | stopped at a line   | A line of a netlist was rejected: path, line, reason                   |
| 3     | stopped at a link   | At the end of a stage, a link of the stage does not resolve: reason    |
| 4     | stopped at schedule | At the end of a stage, a schedule of the stage has no period source: reason |

In states 2 to 4 only the schedules of started stages run; the device stays reachable over NFCP.

### 8.5 Identity block

The identity tells which firmware and configuration the device runs, 109 bytes:

| Offset | Size | Type        | Field         | Meaning                                                                 |
| ------ | ---- | ----------- | ------------- | ----------------------------------------------------------------------- |
| 0      | 1    | `u8`        | load_state    | Load state (section 8.4)                                                |
| 1      | 1    | `u8`        | flags         | Bit 0: `commit` holds the commit. Bit 1: the work tree of the build differed from the commit. Bit 2: `param_digest` holds the digest. Other bits 0 |
| 2      | 1    | `u8`        | build_id_len  | Bytes of the build ID, 0 to 20                                          |
| 3      | 1    | `u8`        | version_major | Major version of the firmware                                           |
| 4      | 1    | `u8`        | version_minor | Minor version of the firmware                                           |
| 5      | 20   | `bytes[20]` | build_id      | Build ID of the firmware image, padded with 0x00                        |
| 25     | 20   | `bytes[20]` | commit        | Git commit (SHA-1) of the firmware source; 0x00 without bit 0           |
| 45     | 32   | `bytes[32]` | config_digest | SHA-256 of the loaded configuration; 0x00 in load state 0              |
| 77     | 32   | `bytes[32]` | param_digest  | Parameter digest (section 7.6); 0x00 without bit 2                      |

| Field           | Rule                                                                                                     |
| --------------- | -------------------------------------------------------------------------------------------------------- |
| Version         | The version that the `begin` line of a configuration stage has to match ([Stages](configuration.md#stages)). It is not the version of the protocol, which the session information has in its own field |
| `build_id`      | Hash of the linked firmware image, written by the linker (`--build-id`): equal only for equal images     |
| `config_digest` | Covers the executed configuration lines in a canonical form. [Device identity and load status](identity.md) has the definition and a host script |
| Both digests    | 0x00 in load state 0, with bit 2 clear: configuration and parameters are not final. In every other load state, bit 2 is set |

A host compares the digests with those of the configuration that it compiled and of the parameter values that it expects.

## 9. Implementing a part of the protocol

A client implements the framing (byte streams only), the header, and the classes it uses:

| Client                        | Needs                                                          |
| ----------------------------- | -------------------------------------------------------------- |
| Reads what a device is built with | Framing, header, requests: `CAP`                           |
| Log viewer                    | Framing, header, `MGMT SESSION_ID` and `LOG_MESSAGE`           |
| Monitor                       | Framing, header, `MGMT SESSION_ID`, `MONITOR`; `STATE GET_SCHEDULE` and `PARAM LIST` for names |
| Deployment tool               | Framing, header, `MGMT`, `STATE`, `FILE`, `PARAM`              |
| Simulation                    | Framing, header, `MGMT SESSION_ID`, `SIM`; `MONITOR` for the results, `PARAM` for tuning |

A client handles the information packets it does not use by dropping them, and treats `INVALID_CLASS` and `INVALID_OPERATION` as the reply to its outstanding request when they name it.

Minimal start on a serial port:

1. Open the port; on a UART, set 230400 baud, 8N1.
2. Send `7d 7e`, then `MGMT SESSION_ID` with a random ID (E1).
3. Read frames up to `7e`; check the CRC; decode the reply (E2).
4. Send `SESSION_ID` with the same ID every second (E3, E4). Log lines arrive as `LOG_MESSAGE` (E7).
5. Send requests, one at a time, with increasing sequence numbers.
6. On exit, send `SESSION_ID` with ID 0 (E5, E6).

## 10. Example packets

Each example gives the packet, its CRC and the frame, in hexadecimal. They share the session ID `0x1234abcd`. The first reply (E2) has the build ID `10 11 ... 23`, a clean commit, load state 1, the config digest of the single line `per console host_stdio` (`6bb40bca...`), and the parameter digest of a configuration without parameters (`e3b0c442...`). E11 and E13 are replies of a NUCLEO-F722ZE.

`tools/nfcp_examples.py` generates the examples from this text alone, without the firmware sources; `--c` prints them as C arrays for `src/management/nfcp/test/nfcp_test.c`.

#### E1. MGMT SESSION_ID request, seq 1, session 0x1234abcd

```
Packet:
02 00 01 12 34 ab cd
CRC: 1d b3
Frame:
02 00 01 12 34 ab cd 1d b3 7e
```

#### E2. MGMT SESSION_ID response, first reply of the session

Version 1, maximum packet size 128 (`00 80`), then the identity block: load state 1, flags 0x05, build ID length 20 (`14`), firmware version 0.1 (`00 01`). The bytes 0x17 and 0x19 of the build ID are stuffed.

```
Packet:
03 00 01 01 00 80 01 05 14 00 01 10 11 12 13 14
15 16 17 18 19 1a 1b 1c 1d 1e 1f 20 21 22 23 e9
b8 b8 85 3e 57 8b bf 59 37 cb 75 c4 83 d0 57 89
c3 15 a1 6b b4 0b ca 02 25 c9 a3 8b a6 ab c1 9e
3a be 1b f9 94 36 1b f2 de a0 45 f8 af 24 c9 cd
62 1a 0f e3 b0 c4 42 98 fc 1c 14 9a fb f4 c8 99
6f b9 24 27 ae 41 e4 64 9b 93 4c a4 95 99 1b 78
52 b8 55
CRC: 38 f3
Frame:
03 00 01 01 00 80 01 05 14 00 01 10 11 12 13 14
15 16 7d 37 18 7d 39 1a 1b 1c 1d 1e 1f 20 21 22
23 e9 b8 b8 85 3e 57 8b bf 59 37 cb 75 c4 83 d0
57 89 c3 15 a1 6b b4 0b ca 02 25 c9 a3 8b a6 ab
c1 9e 3a be 1b f9 94 36 1b f2 de a0 45 f8 af 24
c9 cd 62 1a 0f e3 b0 c4 42 98 fc 1c 14 9a fb f4
c8 99 6f b9 24 27 ae 41 e4 64 9b 93 4c a4 95 99
1b 78 52 b8 55 38 f3 7e
```

A device sends the abort sequence `7d 7e` before this frame.

#### E3. MGMT SESSION_ID request, seq 2, same session

```
Packet:
02 00 02 12 34 ab cd
CRC: f3 61
Frame:
02 00 02 12 34 ab cd f3 61 7e
```

#### E4. MGMT SESSION_ID response, refresh

```
Packet:
03 00 02
CRC: b5 8e
Frame:
03 00 02 b5 8e 7e
```

#### E5. MGMT SESSION_ID request, seq 3, session 0 (end)

```
Packet:
02 00 03 00 00 00 00
CRC: 7f ff
Frame:
02 00 03 00 00 00 00 7f ff 7e
```

#### E6. MGMT SESSION_ID response, end

```
Packet:
03 00 03
CRC: a5 af
Frame:
03 00 03 a5 af 7e
```

#### E7. MGMT LOG_MESSAGE information packet

Context 0, text `main`, tab, `load: complete`.

```
Packet:
00 01 00 6d 61 69 6e 09 6c 6f 61 64 3a 20 63 6f
6d 70 6c 65 74 65
CRC: 3b 05
Frame:
00 01 00 6d 61 69 6e 09 6c 6f 61 64 3a 20 63 6f
6d 70 6c 65 74 65 3b 05 7e
```

#### E8. Request of class 63, op 0, seq 4

```
Packet:
fe 00 04
CRC: 74 4b
Frame:
fe 00 04 74 4b 7e
```

#### E9. MGMT INVALID_CLASS information packet, the reply to E8

```
Packet:
00 02 fe 00 04
CRC: 44 b3
Frame:
00 02 fe 00 04 44 b3 7e
```

#### E10. CAP GET_INFO request, seq 5

```
Packet:
06 00 05
CRC: 2e 99
Frame:
06 00 05 2e 99 7e
```

#### E11. CAP GET_INFO response

162 resources, 191 peripherals, 15 module types, 216 MHz, target `nodeflight-stm32f722xe`.

```
Packet:
07 00 05 00 a2 00 bf 00 0f 00 d8 6e 6f 64 65 66
6c 69 67 68 74 2d 73 74 6d 33 32 66 37 32 32 78
65
CRC: f9 9b
Frame:
07 00 05 00 a2 00 bf 00 0f 00 d8 6e 6f 64 65 66
6c 69 67 68 74 2d 73 74 6d 33 32 66 37 32 32 78
65 f9 9b 7e
```

#### E12. CAP GET_MODULE request, seq 6, module 2, field 1 (argument), index 0

```
Packet:
06 03 06 00 02 01 00 00
CRC: 3e ce
Frame:
06 03 06 00 02 01 00 00 3e ce 7e
```

#### E13. CAP GET_MODULE response: argument `serial`, required, peripheral of type serial

Module 2 is `fport` on this device.

```
Packet:
07 03 06 00 02 01 00 00 00 00 02 73 65 72 69 61
6c
CRC: ec 15
Frame:
07 03 06 00 02 01 00 00 00 00 02 73 65 72 69 61
6c ec 15 7e
```

#### E14. STATE GET_LOAD request, seq 7

```
Packet:
12 01 07
CRC: a2 49
Frame:
12 01 07 a2 49 7e
```

#### E15. STATE GET_LOAD response: stopped at /ext/nf/main.nfnet line 12, after one started stage

Status `OK`, state 2, 1 stage, line 12, `/ext/nf/main.nfnet`, 0x00, `Unknown type foo`.

```
Packet:
13 01 07 00 02 00 01 00 00 00 0c 2f 65 78 74 2f
6e 66 2f 6d 61 69 6e 2e 6e 66 6e 65 74 00 55 6e
6b 6e 6f 77 6e 20 74 79 70 65 20 66 6f 6f
CRC: 6a 0c
Frame:
13 01 07 00 02 00 01 00 00 00 0c 2f 65 78 74 2f
6e 66 2f 6d 61 69 6e 2e 6e 66 6e 65 74 00 55 6e
6b 6e 6f 77 6e 20 74 79 70 65 20 66 6f 6f 6a 0c
7e
```

#### E16. STATE GET_SCHEDULE request, seq 8, index 0

```
Packet:
12 03 08 00 00
CRC: 63 a8
Frame:
12 03 08 00 00 63 a8 7e
```

#### E17. STATE GET_SCHEDULE response: schedule `ctrl`

1 schedule, 4000 runs, period last 1000 µs and maximum 1012 µs, execution last 37 µs and maximum 52 µs.

```
Packet:
13 03 08 00 00 01 00 00 0f a0 00 00 03 e8 00 00
03 f4 00 00 00 25 00 00 00 34 63 74 72 6c
CRC: 9b b6
Frame:
13 03 08 00 00 01 00 00 0f a0 00 00 03 e8 00 00
03 f4 00 00 00 25 00 00 00 34 63 74 72 6c 9b b6
7e
```

#### E18. FILE OPEN request, seq 9, read /int/boot.nfnet

```
Packet:
0a 02 09 00 2f 69 6e 74 2f 62 6f 6f 74 2e 6e 66
6e 65 74
CRC: e4 ea
Frame:
0a 02 09 00 2f 69 6e 74 2f 62 6f 6f 74 2e 6e 66
6e 65 74 e4 ea 7e
```

#### E19. FILE OPEN response: 75 bytes

```
Packet:
0b 02 09 00 00 00 00 4b
CRC: 36 3f
Frame:
0b 02 09 00 00 00 00 4b 36 3f 7e
```

#### E20. FILE READ request, seq 10, offset 0, length 112

```
Packet:
0a 03 0a 00 00 00 00 00 70
CRC: b2 46
Frame:
0a 03 0a 00 00 00 00 00 70 b2 46 7e
```

#### E21. FILE READ response: 75 bytes, the end of the file

CRC-32 `92ff9233` of the data `per ser_usb usb_vcp\nvar nfcp_lock bool false\nmod - nfcp ser_usb @nfcp_lock\n`.

```
Packet:
0b 03 0a 00 92 ff 92 33 70 65 72 20 73 65 72 5f
75 73 62 20 75 73 62 5f 76 63 70 0a 76 61 72 20
6e 66 63 70 5f 6c 6f 63 6b 20 62 6f 6f 6c 20 66
61 6c 73 65 0a 6d 6f 64 20 2d 20 6e 66 63 70 20
73 65 72 5f 75 73 62 20 40 6e 66 63 70 5f 6c 6f
63 6b 0a
CRC: 1e 88
Frame:
0b 03 0a 00 92 ff 92 33 70 65 72 20 73 65 72 5f
75 73 62 20 75 73 62 5f 76 63 70 0a 76 61 72 20
6e 66 63 70 5f 6c 6f 63 6b 20 62 6f 6f 6c 20 66
61 6c 73 65 0a 6d 6f 64 20 2d 20 6e 66 63 70 20
73 65 72 5f 75 73 62 20 40 6e 66 63 70 5f 6c 6f
63 6b 0a 1e 88 7e
```

#### E22. FILE WRITE request, seq 11, offset 0, data `sch ctrl 1\n`

```
Packet:
0a 04 0b 00 00 00 00 ee 90 31 70 73 63 68 20 63
74 72 6c 20 31 0a
CRC: 02 bd
Frame:
0a 04 0b 00 00 00 00 ee 90 31 70 73 63 68 20 63
74 72 6c 20 31 0a 02 bd 7e
```

#### E23. FILE WRITE response

```
Packet:
0b 04 0b 00
CRC: 9a e5
Frame:
0b 04 0b 00 9a e5 7e
```

#### E24. FILE RENAME request, seq 12, /ext/nf/main.tmp to /ext/nf/main.nfnet, replacing it

```
Packet:
0a 06 0c 01 2f 65 78 74 2f 6e 66 2f 6d 61 69 6e
2e 74 6d 70 00 2f 65 78 74 2f 6e 66 2f 6d 61 69
6e 2e 6e 66 6e 65 74
CRC: 39 3d
Frame:
0a 06 0c 01 2f 65 78 74 2f 6e 66 2f 6d 61 69 6e
2e 74 6d 70 00 2f 65 78 74 2f 6e 66 2f 6d 61 69
6e 2e 6e 66 6e 65 74 39 3d 7e
```

#### E25. FILE OPEN request, seq 13, write /int/boot.nfnet

```
Packet:
0a 02 0d 01 2f 69 6e 74 2f 62 6f 6f 74 2e 6e 66
6e 65 74
CRC: 0f 46
Frame:
0a 02 0d 01 2f 69 6e 74 2f 62 6f 6f 74 2e 6e 66
6e 65 74 0f 46 7e
```

#### E26. FILE OPEN response: READ_ONLY

```
Packet:
0b 02 0d 04
CRC: c2 67
Frame:
0b 02 0d 04 c2 67 7e
```

#### E27. PARAM SET request, seq 14, `kp` float 1.5

```
Packet:
16 03 0e 01 3f c0 00 00 6b 70
CRC: 7d 54
Frame:
16 03 0e 01 3f c0 00 00 6b 70 7d 5d 54 7e
```

#### E28. PARAM SET response: `kp` is 1.5

Byte 0 of a `PARAM` response is 0x17, stuffed as `7d 37`.

```
Packet:
17 03 0e 00 01 3f c0 00 00
CRC: 74 7b
Frame:
7d 37 03 0e 00 01 3f c0 00 00 74 7b 7e
```

#### E29. PARAM SET request, seq 15, `count` int −7

```
Packet:
16 03 0f 03 ff ff ff f9 63 6f 75 6e 74
CRC: b5 11
Frame:
16 03 0f 03 ff ff ff f9 63 6f 75 6e 74 b5 11 7e
```

#### E30. PARAM SET response: RANGE

```
Packet:
17 03 0f 08
CRC: 06 2c
Frame:
7d 37 03 0f 08 06 2c 7e
```

#### E31. MGMT RESET request, seq 16

```
Packet:
02 04 10
CRC: 7c 09
Frame:
02 04 10 7c 09 7e
```

#### E32. MGMT RESET response: the device restarts

```
Packet:
03 04 10 00
CRC: c0 af
Frame:
03 04 10 00 c0 af 7e
```

#### E33. MGMT RESET response: no session

The reply to E31 outside a session.

```
Packet:
03 04 10 01
CRC: d0 8e
Frame:
03 04 10 01 d0 8e 7e
```

#### E34. FILE CHECKSUM request, seq 17, offset 0, length 65536, /int/boot.nfnet

```
Packet:
0a 09 11 00 00 00 00 00 01 00 00 2f 69 6e 74 2f
62 6f 6f 74 2e 6e 66 6e 65 74
CRC: 88 2c
Frame:
0a 09 11 00 00 00 00 00 01 00 00 2f 69 6e 74 2f
62 6f 6f 74 2e 6e 66 6e 65 74 88 2c 7e
```

#### E35. FILE CHECKSUM response: 75 bytes covered, the whole file

The file of E21: CRC-32 `92ff9233` of its 75 bytes.

```
Packet:
0b 09 11 00 00 00 00 4b 92 ff 92 33
CRC: 7a 60
Frame:
0b 09 11 00 00 00 00 4b 92 ff 92 33 7a 60 7e
```

#### E36. FILE EXPORT request, seq 18, volume ext

```
Packet:
0a 0a 12 65 78 74
CRC: f7 0b
Frame:
0a 0a 12 65 78 74 f7 0b 7e
```

#### E37. FILE EXPORT response

```
Packet:
0b 0a 12 00
CRC: 38 0f
Frame:
0b 0a 12 00 38 0f 7e
```

#### E38. MONITOR LIST request, seq 19, index 0

```
Packet:
0e 00 13 00
CRC: 70 ba
Frame:
0e 00 13 00 70 ba 7e
```

#### E39. MONITOR LIST response: `mon_fast`, free

Monitor 0 of 2: 16 channels, 8192 bytes.

```
Packet:
0f 00 13 00 02 10 00 00 20 00 00 6d 6f 6e 5f 66
61 73 74
CRC: eb 65
Frame:
0f 00 13 00 02 10 00 00 20 00 00 6d 6f 6e 5f 66
61 73 74 eb 65 7e
```

#### E40. MONITOR OPEN request, seq 20, monitor 0, every 2nd run of `fast`

```
Packet:
0e 01 14 00 00 02 66 61 73 74
CRC: f4 bd
Frame:
0e 01 14 00 00 02 66 61 73 74 f4 bd 7e
```

#### E41. MONITOR OPEN response: 8 kHz

The nominal period is 0.000125 s, before the decimation of 2.

```
Packet:
0f 01 14 00 39 03 12 6f
CRC: 32 2e
Frame:
0f 01 14 00 39 03 12 6f 32 2e 7e
```

#### E42. MONITOR SET_CHANNEL request, seq 21, monitor 0, channel 0, `gyro.gyro_x`

```
Packet:
0e 02 15 00 00 67 79 72 6f 2e 67 79 72 6f 5f 78
CRC: 35 01
Frame:
0e 02 15 00 00 67 79 72 6f 2e 67 79 72 6f 5f 78
35 01 7e
```

#### E43. MONITOR SET_CHANNEL response: float

```
Packet:
0f 02 15 00 01
CRC: 21 2f
Frame:
0f 02 15 00 01 21 2f 7e
```

#### E44. MONITOR START request, seq 23, monitor 0, 2 channels

```
Packet:
0e 03 17 00 02
CRC: a3 c9
Frame:
0e 03 7d 37 00 02 a3 c9 7e
```

#### E45. MONITOR START response

```
Packet:
0f 03 17 00
CRC: 93 9a
Frame:
0f 03 7d 37 00 93 9a 7e
```

#### E46. MONITOR FRAME information packet: samples 1000 and 1001 of monitor 0

Two channels, a float and a bool. Sample 1000: 250 µs after the one before, 1.5 and true. Sample 1001: 251 µs, −0.5 and false.

```
Packet:
0c 05 00 00 00 03 e8 00 00 00 fa 3f c0 00 00 00
00 00 01 00 00 00 fb bf 00 00 00 00 00 00 00
CRC: 9d 28
Frame:
0c 05 00 00 00 03 e8 00 00 00 fa 3f c0 00 00 00
00 00 01 00 00 00 fb bf 00 00 00 00 00 00 00 9d
28 7e
```

#### E47. MONITOR STOP request, seq 24, monitor 0

```
Packet:
0e 04 18 00
CRC: 70 80
Frame:
0e 04 18 00 70 80 7e
```

#### E48. MONITOR STOP response

```
Packet:
0f 04 18 00
CRC: 06 34
Frame:
0f 04 18 00 06 34 7e
```

#### E49. SIM SET_INPUT request, seq 25, `setpoint` 1.0

```
Packet:
1a 02 19 3f 80 00 00 73 65 74 70 6f 69 6e 74
CRC: 75 ac
Frame:
1a 02 7d 39 3f 80 00 00 73 65 74 70 6f 69 6e 74
75 ac 7e
```

#### E50. SIM SET_INPUT response

```
Packet:
1b 02 19 00
CRC: 56 f3
Frame:
1b 02 7d 39 00 56 f3 7e
```

#### E51. SIM RUN_UNTIL request, seq 26, to 2.5 s

```
Packet:
1a 01 1a 00 00 00 00 00 26 25 a0
CRC: 28 b3
Frame:
1a 01 1a 00 00 00 00 00 26 25 a0 28 b3 7e
```

#### E52. SIM RUN_UNTIL response: the simulation runs

```
Packet:
1b 01 1a 00
CRC: 5a f0
Frame:
1b 01 1a 00 5a f0 7e
```

#### E53. SIM REACHED information packet: 2.5 s

```
Packet:
18 03 00 00 00 00 00 26 25 a0
CRC: 6a 3f
Frame:
18 03 00 00 00 00 00 26 25 a0 6a 3f 7e
```

#### E54. SIM GET_STATE request, seq 27

```
Packet:
1a 00 1b
CRC: eb 64
Frame:
1a 00 1b eb 64 7e
```

#### E55. SIM GET_STATE response: 2.5 s, not running

```
Packet:
1b 00 1b 00 00 00 00 00 00 26 25 a0 00
CRC: 15 91
Frame:
1b 00 1b 00 00 00 00 00 00 26 25 a0 00 15 91 7e
```

#### E56. MGMT BOOTLOADER request, seq 28

```
Packet:
02 05 1c
CRC: 8e b4
Frame:
02 05 1c 8e b4 7e
```

#### E57. MGMT BOOTLOADER response: the boot loader starts

```
Packet:
03 05 1c 00
CRC: b2 f2
Frame:
03 05 1c 00 b2 f2 7e
```

#### E58. MGMT BOOTLOADER response: not supported

The reply to E56 of a device without a way into a boot loader.

```
Packet:
03 05 1c 03
CRC: 82 91
Frame:
03 05 1c 03 82 91 7e
```

#### E59. MGMT INVALID_OPERATION information packet, the reply of an older firmware to E56

```
Packet:
00 03 02 05 1c
CRC: c8 f8
Frame:
00 03 02 05 1c c8 f8 7e
```

#### E60. SIM SET_INPUT_BOOL request, seq 29, `arm` true

```
Packet:
1a 04 1d 00 00 00 01 61 72 6d
CRC: 1f 8e
Frame:
1a 04 1d 00 00 00 01 61 72 6d 1f 8e 7e
```

#### E61. SIM SET_INPUT_BOOL response

```
Packet:
1b 04 1d 00
CRC: 28 97
Frame:
1b 04 1d 00 28 97 7e
```

## 11. Status in the firmware

The NodeFlight firmware (`src/management/nfcp/`) implements, as of this version of the specification:

| Part                         | Status                                                                 |
| ---------------------------- | ---------------------------------------------------------------------- |
| Physical layer               | UART at 230400 baud; USB CDC ACM (`usb_vcp`); Unix stream socket on the native target (`host_socket`) |
| Framing                      | Implemented                                                            |
| Header, requests, rejections | Implemented                                                            |
| Maximum packet size          | 128 bytes                                                              |
| Stored reply (section 5.7)   | Implemented                                                            |
| `MGMT`                       | All ops; `BOOTLOADER` on the STM32, result 3 on the other targets and on an STM32F76x with a dual bank option |
| `CAP`                        | All ops                                                                |
| `STATE`                      | All ops                                                                |
| `FILE`                       | All ops, on the volumes of the device (`/int`, `/ext`); `EXPORT` on the disks of `usb_msc` lines |
| `PARAM`                      | All ops                                                                |
| `MONITOR`                    | All ops, on the `monitor` lines of the configuration                   |
| `SIM`                        | All ops, on the native target only                                     |
| `BLOCKED`                    | Implemented: `PARAM SET`, `MGMT RESET` and `MGMT BOOTLOADER` (write protection) |

The device sends the abort sequence at start, and every 5 s while no session is open. Each time, it clears the stored reply.

| Test                                           | Checks                                                                                     |
| ---------------------------------------------- | ------------------------------------------------------------------------------------------ |
| `src/management/nfcp/test/nfcp_test.c`         | Examples E1 to E61 against codecs and framing. Handlers of `STATE`, `FILE`, `PARAM`, `RESET` and `BOOTLOADER`, the write protection, and the stored reply |
| `src/management/nfcp/test/nfcp_monitor_test.c` | `MONITOR` on two links: every status of section 7.4, values, times, gaps, the end of a stream |
| `src/management/nfcp/test/nfcp_sim_test.c`     | `SIM`: every status of section 7.7, and a repeated `RUN_UNTIL`                             |
| `tools/sim_tests.py`                           | A client on the socket of a process                                                        |

`structpack` (`builddef/lib/structpack/`) generates the codecs of the packets from TOML files. The docstring of `structpack.py` has the syntax.
