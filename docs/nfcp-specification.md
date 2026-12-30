# NFCP specification

NodeFlight Control Protocol (NFCP) connects a host, such as a configuration tool or a monitor, to a NodeFlight device. The host reads what the device is built with, transfers files, reads and writes parameters, receives the log, and streams values of the running configuration. Protocol version 1.

> Draft: version 1 may change before the first stable release of NodeFlight. Sections marked *later* are outlines, not yet specified for implementation.

Every implementation follows this specification alone. All byte layouts are given here; no NodeFlight source file, C struct or packet definition file is needed to implement a client or a device. The [example packets](#10-example-packets) are the reference that the firmware and the host crate test against.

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

| Layer | Name        | Contents                                                                 |
| ----- | ----------- | ------------------------------------------------------------------------ |
| 4     | Application | Classes: management, capabilities, files, state, parameters, monitoring  |
| 3     | Transport   | Packet header, requests and responses, sequence numbers, sessions        |
| 2     | Framing     | Byte streams only: CRC and HDLC-like byte stuffing                       |
| 1     | Physical    | UART, USB CDC ACM; later UDP and radio links                             |

Byte streams (UART, USB CDC) carry each packet in a frame (section 4). Packet media (UDP, radio links; later) carry one packet per datagram, without framing and without the frame CRC.

Every packet is addressed to a class, the functional area it belongs to. Packets of different classes interleave on one link.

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

All are byte streams and use the framing of section 4. The CRC of the framing replaces parity. The bytes 0x17 and 0x19 (XON, XOFF) never appear unescaped in a frame, so a link with software flow control can carry NFCP.

A USB CDC port of the device may hold bytes sent before the host opened it. The host discards bytes up to the first frame boundary or abort sequence (section 4.3).

## 4. Framing

Framing applies to byte streams only.

To send a packet:

1. Append the CRC (section 4.1), 2 bytes, most significant byte first.
2. Byte stuff the packet and its CRC (section 4.2).
3. Append the frame boundary 0x7e.

A frame has no start boundary: the boundary of the previous frame, or the abort sequence, starts it.

### 4.1 CRC

CRC-16/XMODEM, also known as CRC-16-CCITT with initial value 0:

| Parameter     | Value                     |
| ------------- | ------------------------- |
| Width         | 16 bits                   |
| Polynomial    | 0x1021                    |
| Initial value | 0x0000                    |
| Reflection    | None (MSB first)          |
| Final XOR     | 0x0000                    |
| Check value   | 0x31c3 over ASCII `123456789` |

Computed over the unstuffed packet: header and payload.

```
uint16_t crc = 0;
for each byte b:
    crc ^= b << 8;
    repeat 8 times:
        crc = (crc & 0x8000) ? (crc << 1) ^ 0x1021 : (crc << 1);   /* 16 bits */
```

Worked example, packet `04 7d 7e 03 17 19 08`:

| Byte | CRC after the byte |
| ---- | ------------------ |
| 04   | 0x4084             |
| 7d   | 0x63fe             |
| 7e   | 0x3d9c             |
| 03   | 0x4b9d             |
| 17   | 0x0679             |
| 19   | 0x9ade             |
| 08   | 0x7dfb             |

```
Packet:           04 7d 7e 03 17 19 08
Packet with CRC:  04 7d 7e 03 17 19 08 7d fb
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
Packet with CRC:  04 7d    7e    03 17    19    08 7d    fb
Frame:            04 7d 5d 7d 5e 03 7d 37 7d 39 08 7d 5d fb 7e
```

### 4.3 Abort sequence

The two bytes `7d 7e` end the current frame as invalid. A receiver drops the bytes received since the last frame boundary and waits for a new frame.

- A host sends an abort sequence before the first request after it opens a link, so that bytes received by the device before, such as noise of a connector, cannot corrupt the request.
- A device sends one before the first reply of a session (section 5.5) and when a session ends.
- Either side may send one at any time between frames. A receiver drops it silently.

### 4.4 Receiving

A receiver collects bytes up to a frame boundary, then:

1. Drops the frame if it ends with the abort sequence, or holds `0x7e` elsewhere.
2. Unstuffs it.
3. Drops it if shorter than 2 bytes (an empty frame, `7e 7e`, is no packet), or if its last 2 bytes differ from the CRC of the bytes before.
4. Passes the bytes before the CRC on as a packet.

A receiver drops a frame longer than its buffer. Dropped frames get no reply; the sender of a request detects the loss by its timeout (section 5.6).

## 5. Transport

### 5.1 Header

Byte 0 holds the class and the packet type. Requests and responses carry a sequence number in byte 2; information packets have none.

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

An operation number has one meaning per class, for requests, responses and information packets alike. The payload follows the header.

### 5.2 Requests and responses

The device sends no requests in version 1. Each request gets exactly one reply:

- a response of the same class, op and seq; or
- a MGMT `INVALID_CLASS` or `INVALID_OPERATION` information packet that repeats the header of the request (section 5.8).

The device handles requests one at a time, in the order they arrive, and replies in that order. A host keeps at most one request outstanding: it sends the next request after the reply to the previous one, or after it gave that request up.

The host chooses the sequence numbers. Each new request takes the previous number plus 1, modulo 256; a repeated request keeps its number (section 5.7). A host that sends requests outside a session starts at a random number.

### 5.3 Packet size

The maximum packet size counts header and payload, without CRC and framing.

- Every device and every link carries packets of at least 128 bytes. A transport whose own frames are smaller fragments and reassembles in its driver.
- The device reports its maximum in the first `SESSION_ID` reply (section 7.1). Before that, a host assumes 128.
- A host sends no packet larger than the maximum of the device; the device drops larger packets without a reply, as if they had not arrived.
- The device sends no packet larger than its maximum. A host accepts packets up to 65535 bytes.
- File chunks (`FILE READ`, `FILE WRITE`) and monitor frames take their size from the maximum.

### 5.4 Requests without a session

The device answers requests also outside a session. Operations that keep state on the device between requests need a session and answer `NO_SESSION` without one: `FILE OPEN`, every operation of `MONITOR` except `LIST`, and `SIM RUN_UNTIL`. `MGMT RESET` and `MGMT BOOTLOADER` need a session too, so that a stray request cannot restart a device; they answer with a result code of their own (section 7.1). The device sends information packets of its own (log messages, monitor frames, `SIM REACHED`) only within a session.

### 5.5 Sessions

A session ties device state to one host: the open file of `FILE`, the monitors it opened with `MONITOR OPEN`, the run it started with `SIM RUN_UNTIL`, the stored reply of section 5.7, and the stream of log messages. One host at a time uses a link.

The host opens a session:

| Host                                                   | Device                                                                    |
| ------------------------------------------------------ | ------------------------------------------------------------------------- |
| 1. Chooses a random session ID, not 0                  |                                                                           |
| 2. Sends the abort sequence `7d 7e`                    |                                                                           |
| 3. Sends `MGMT SESSION_ID` with the ID                 |                                                                           |
|                                                        | 4. Ends its current session, if any (below)                               |
|                                                        | 5. Sends the abort sequence                                               |
|                                                        | 6. Replies with the session information: version, maximum packet size, identity |
| 7. Takes the session as open                           | Starts sending log messages                                               |
| 8. Sends `SESSION_ID` with the same ID every 1 s       |                                                                           |
|                                                        | 9. Replies with an empty response                                         |

The device handles `SESSION_ID` by the ID in the request:

| ID in the request             | Device                                                              | Reply                  |
| ----------------------------- | ------------------------------------------------------------------- | ---------------------- |
| Equal to the open session     | Restarts the session timeout                                        | Empty; the stored reply for a repeated request (section 5.7) |
| Not 0, other than the session | Ends the open session, if any; opens the new one; sends an abort    | Session information    |
| 0                             | Ends the open session, if any                                       | Empty                  |

The device ends a session when:

- no `SESSION_ID` with its ID arrives for 5 s;
- a `SESSION_ID` with another ID arrives, 0 included;
- the device restarts, also after `MGMT RESET` and `MGMT BOOTLOADER`.

When a session ends, the device closes the open file, stops and frees the monitors of the session, clears the stored reply, stops the log messages and sends the abort sequence. A reply to a request of the old session that has not been sent is not sent.

The host takes the link as lost when 3 consecutive `SESSION_ID` requests get no reply. A refresh is a new request, with a new sequence number. A non-empty reply to it means that the device has opened the session anew, after a restart or a timeout: the state of the old session is gone. Between other requests, the host keeps sending `SESSION_ID` at least every 1 s.

Session ID 0 lets a host end a session at once when it exits: the log stream stops, and the next host need not wait 5 s. The device replies, so the host knows the close arrived; a repeated close is harmless.

The device timeout (5 s) is longer than the loss detection of the host (3 refreshes, about 3 s). The host detects a lost link first, and a pause of the host of up to 4 s does not end the session.

### 5.6 Timeouts and retries

A host waits 1 s for a reply; a write to an SD card can take several hundred milliseconds. Without a reply, it sends the request again with the same bytes, the sequence number included, up to 3 times in all, then gives it up. A reply that arrives after the host gave the request up is dropped.

### 5.7 Repeated requests

A request sent again after a lost reply must not act twice. Two rules cover it:

1. **The device stores its last reply.** A request equal to the previous request, byte for byte from header to the end of the payload, gets the stored reply again, and the device does not execute it again. Opening or ending a session clears the stored reply; the `SESSION_ID` request that does so then stores its own reply.
2. **Requests name the result, not a change.** `FILE WRITE` names its offset, `PARAM SET` names the value, `FILE OPEN` first closes any open file, `MONITOR START` leaves a monitor that streams as it is, `SIM RUN_UNTIL` names the time to reach. Executing such a request twice gives the same state as once.

Details of the stored reply:

- The previous request is the last one that arrived, also when the device rejected it. Information packets are no requests: they neither replace nor clear the stored reply. A rejected request has no stored reply, and is rejected again.
- A request sent anew, with a new sequence number, is executed.
- A repeated `SESSION_ID` restarts the session timeout. The repeated request that opened the session gets the session information again, without an abort sequence before it; a repeated end gets its empty reply.
- Without an open session, the device can clear the stored reply at any time. A host that changes files opens a session first.

The stored reply covers the requests that rule 2 cannot: `FILE RENAME`, `FILE REMOVE` and `FILE MKDIR` would report `NOT_FOUND` or `EXISTS` when executed twice.

`MGMT RESET` needs neither rule: the restart ends the session, so a repeated `RESET` that reaches the restarted device gets result 1 (no session) and does not restart it again. After a `BOOTLOADER` with a lost reply, the device does not answer at all, since the boot loader runs (section 7.1).

### 5.8 Rejected packets

The device rejects a packet of an unknown class, or of an unknown operation of a known class, with an information packet of class MGMT: `INVALID_CLASS` (op 2) or `INVALID_OPERATION` (op 3). Its payload repeats the header of the rejected packet (section 7.1). A host fails the outstanding request whose class, op and seq it names.

An operation that exists only as a request (call) or only as information is unknown for the other packet type: a `CAP GET_INFO` information packet gets `INVALID_OPERATION`.

### 5.9 Lossy links and packet media (later)

Radio and network links lose, duplicate and reorder packets. Their transport drivers handle it; the protocol above stays the same:

- Retries (section 5.6) and the stored reply (section 5.7) make every request safe to repeat.
- File chunks and monitor frames take their size from the link (section 5.3).
- Monitor frames carry the number of their first sample and the time of each sample, and are not retried (section 7.4).
- Requests that write (`FILE`, `PARAM`, `SIM`) over a radio or network link need authentication, which version 1 does not specify. Until it is specified, a device serves those classes on wired links only.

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
| 14   | `BLOCKED`    | Refused while the prohibit-write input of the device is true                                  |

Codes 15 to 255 are reserved. A host treats an unknown code as a failure.

`BLOCKED` belongs to the prohibit-write input. The NFCP module of the device has a required link input `prohibit_write` (bool), driven by the configuration of the device, for example by the armed state. It keeps the control loops deterministic in flight: while it reads true, the device refuses the requests that change what the loops run with.

| Request           | While `prohibit_write` is true             |
| ----------------- | ------------------------------------------ |
| `PARAM SET`       | Status `BLOCKED`, the value is not written |
| `MGMT RESET`      | Result 2, the device does not restart      |
| `MGMT BOOTLOADER` | Result 2, the device does not restart      |

The device reads the input at each request. A link to a module output resolves only at the end of the load; until it resolves, and after a load that stops before it resolves, the input reads as true.

No other request is blocked, and the set is fixed: a configuration cannot change it. Reads stay open. `FILE` stays open, as a volume such as the SD card serves external sensors and logging in flight. `SIM` is not blocked: it exists on the native target only, which does not fly.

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
| 3      | 107  | identity    | identity   | The identity block (section 8.5)                         |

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

| Offset | Size | Type | Field  | Meaning                                                                          |
| ------ | ---- | ---- | ------ | -------------------------------------------------------------------------------- |
| 0      | 1    | `u8` | result | 0: the device restarts. 1: no session, nothing done. 2: blocked by the prohibit-write input (section 6), nothing done |

Results 3 to 255 are reserved; a host treats them as a failure.

After result 0, the device ends the session (section 5.5), waits until the response has left its transmitter, and restarts as after power-on: it loads its configuration again. A USB CDC port of the device disappears during the restart; the host opens it again and opens a new session.

Examples: E31 to E33.

#### BOOTLOADER

Restarts the device in the boot loader of its chip, which writes a new firmware. NFCP does not run there.

Request: empty. The device ignores a payload, so that a later version can add fields. Needs a session (section 5.4).

Response:

| Offset | Size | Type | Field  | Meaning                                                                          |
| ------ | ---- | ---- | ------ | -------------------------------------------------------------------------------- |
| 0      | 1    | `u8` | result | 0: the device restarts in the boot loader. 1: no session. 2: blocked by the prohibit-write input (section 6). 3: not supported, the device has no way into a boot loader. After 1 to 3, nothing is done |

Results 4 to 255 are reserved; a host treats them as a failure. The device checks in the order 1, 3, 2: a host that gets result 2 knows that the request works once the input is false.

After result 0, the device ends the session (section 5.5), waits until the response has left its transmitter, and restarts. The ports of the device disappear, and the boot loader appears on its own interface:

| Chip                    | Boot loader                                                                                  |
| ----------------------- | -------------------------------------------------------------------------------------------- |
| STM32F4, STM32F7        | In ROM: DFU on the USB port of the chip, USB ID `0483:df11` (ST AN2606, AN3156). It also listens on other ports, and stays with the first one that a host uses |

The boot loader runs until the host starts the firmware, or until a reset or a power cycle, which starts the firmware again. `BOOTLOADER` writes nothing to the flash.

Rules for a host:

- A device older than this operation rejects it with `INVALID_OPERATION` (section 5.8). Its boot loader starts only by hand, such as with the boot button of the board.
- The boot loader does not name the device. A host that finds a boot loader before it sends the request cannot tell the two apart afterwards, so it stops there.
- The host sends the request once. Without a reply, it looks for the boot loader: the reply can be lost, not the restart. A request that is sent again can get result 1, from a device that has restarted, although the first one took effect.
- If the device answers on NFCP again in place of the boot loader, the request has failed.
- On a link other than the USB port of the chip, the boot loader needs that port to be connected as well.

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

- Absolute, `/<volume>/<name>/...`, separated by `/`. No `.` or `..` component, no empty component, no `/` at the end, no `\`.
- 1 to 60 bytes of UTF-8, no 0x00. A longer path gets `INVALID`.
- `/` alone is the root: `LIST` of `/` gives the volumes as directories. No other operation takes `/`.
- Volumes: `int`, the internal volume of the firmware image, always present and read-only; other volumes have the names their disks get in the configuration, such as `ext` for an SD card.
- Volume names compare bytewise. The FAT and exFAT file systems of the device compare the names in a volume without case.

60 bytes let a `RENAME` with two paths fit the minimum packet size of 128 bytes.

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

`READ` and `WRITE` carry a CRC-32 of the chunk data, so that a chunk is checked end to end, independent of the link: packet media carry no frame CRC, and a link that frames again computes a new frame CRC. 32 bits keep undetected errors unlikely over the thousands of chunks of a file. The CRC-32 is the one of zlib, Ethernet and PNG (CRC-32/ISO-HDLC), available in the standard library of most host languages:

| Parameter     | Value                                          |
| ------------- | ---------------------------------------------- |
| Polynomial    | 0x04c11db7, reflected (0xedb88320)             |
| Initial value | 0xffffffff                                     |
| Reflection    | Input and output                               |
| Final XOR     | 0xffffffff                                     |
| Check value   | 0xcbf43926 over ASCII `123456789`              |

It covers the data bytes only. The CRC-32 of 0 bytes is 0.

#### Rules for all operations

- `OPEN` for writing, `RENAME`, `REMOVE` and `MKDIR` on `/int`, or on another read-only volume, get `READ_ONLY`. A file of such a volume opens in mode 0 only, so a `WRITE` to it gets `DENIED`.
- While the device loads its configuration (load state 0, section 8.4), `OPEN` for writing, `WRITE`, `RENAME`, `REMOVE`, `MKDIR` and `EXPORT` get `BUSY`: the loader may have the files open.
- A file open for writing, in any session or by a `recorder` module, gets `BUSY` for `OPEN` for writing, `RENAME` (as `from`, or as a `to` that bit 0 would replace) and `REMOVE`, and stays as it is. `OPEN` closes the open file of its own session first, so a session can open its own file again. The rule holds for every name of the file: in another case, and its 8.3 short name. `OPEN` for reading, `STAT`, `LIST`, `READ` and `CHECKSUM` stay allowed. A file open only for reading is not protected from other sessions.
- While the USB host has a volume (`EXPORT`), every operation on a path of the volume gets `BUSY`. `LIST` of `/` still gives the volume.
- A storage error gets `IO`.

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

The host reads index 0, 1, 2, ... until an entry of type 0. The index makes a repeated request safe and needs no state on the device. The order is the order of the directory on the volume; it stays the same while the directory does not change. A name longer than fits the packet is cut at a UTF-8 character boundary, with flag bit 1 set.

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

Mode 1 can be repeated safely: the host sends no `WRITE` before the reply to `OPEN`, so the file is still empty. Mode 1 allows `READ`, so a host can read the written data back before `CLOSE`.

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

The chunk is as long as the smallest of `length`, the bytes from `offset` to the end of the file, and the maximum packet size minus 8. A chunk shorter than `length` ends at the end of the file, or at the packet size; an offset at or after the end gives 0 bytes. With the minimum packet size, a chunk is up to 120 bytes.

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

The device checks the CRC-32 first and writes nothing on a mismatch. `offset` is at most the current size of the file: a write continues the file or overwrites a part of it, and never leaves a gap. With the minimum packet size, a chunk is up to 117 bytes.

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

`from` and `to` are on the same volume. Without bit 0, an existing `to` gets `EXISTS`. With bit 0, the device removes the file `to` and then renames: not atomic. A reset between the two steps leaves `from` and no `to`. The device then finds no file under the name it loads, stops loading and stays reachable for a new deployment. Replacement is not atomic because FAT and exFAT have no atomic replace.

Errors: `NOT_FOUND` (no `from`, or no directory of `to`), `EXISTS` (`to` exists without bit 0, or is a directory), `DENIED` (two volumes), `BUSY` (the session has a file open, or `from` or the `to` to replace is open for writing elsewhere), `READ_ONLY`, `INVALID`.

Example: E24.

#### REMOVE

Request: path, tail `str`. Response: status. Removes a file or an empty directory.

Errors: `NOT_FOUND`, `DENIED` (a directory that is not empty), `BUSY` (the session has a file open, or the file is open for writing elsewhere), `READ_ONLY`.

#### MKDIR

Request: path, tail `str`. Response: status. Creates one directory; its parent exists.

Errors: `EXISTS`, `NOT_FOUND` (no parent), `READ_ONLY`.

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

An offset at or after the end of the file gives covered 0 and crc32 0. A host checks a file range by range: offset 0 first, then the offset after each covered range, until a range ends at the end of its own file or covered is 0. It compares each crc32 with the CRC-32 of the same range of its own file, and each covered with the length that range has there. A range of at most 64 KiB keeps a request within the timeout of the host (section 5.6) on a slow volume.

`CHECKSUM` needs no session and reads the file as it is stored on the volume, also on `/int`. It leaves the open file of the session as it is; data written to the open file counts from its `CLOSE` on.

Errors: `NOT_FOUND`, `DENIED` (a directory), `INVALID`, `IO`.

Examples: E34, E35.

#### EXPORT

Request:

| Offset | Size | Type  | Field  | Meaning                                 |
| ------ | ---- | ----- | ------ | --------------------------------------- |
| 0      | tail | `str` | volume | Volume name without `/`, such as `ext`  |

Response: status.

Hands the volume to the USB host of the device, as a USB mass storage disk, for troubleshooting with the tools of the host. Only a volume that the device exports as a USB disk can be handed over. Until then, the disk reports no medium, so the host shows the USB device and mounts nothing. The device flushes the volume and drops what it cached of it, then the disk reports a medium change (SCSI UNIT ATTENTION), and the host reads the volume fresh. From then on, the host alone reads and writes the volume; `FILE` operations on it get `BUSY`.

The volume returns to the device, and the disk reports no medium again, when:

- the host ejects the disk (SCSI START STOP UNIT with eject);
- the host unconfigures or suspends the USB device, or the cable is unplugged;
- the device restarts.

The device then reads the volume as the host left it. After an eject, the host has written all its data; after an unplug or a suspend, the volume holds what the host had written by then.

`EXPORT` of a volume that the host already has gives `OK` and changes nothing, so a repeated request is safe (section 5.7). The device refuses it while any session has a file of the volume open, or a `recorder` module records on the volume, so no open file loses its data.

Errors: `NOT_FOUND` (no such volume, or no USB disk of it), `BUSY` (a file of the volume is open or recorded, the configuration is loading), `NO_SESSION`, `INVALID` (a name empty, longer than 59 bytes, or with `/` or 0x00).

Examples: E36, E37.

#### Deployment

A host deploys `/ext/nf/main.nfnet`:

1. `MKDIR /ext/nf`; `EXISTS` is fine.
2. `OPEN` mode 1 `/ext/nf/main.tmp`.
3. `WRITE` the chunks, at offsets 0, n, 2n, ...
4. Optionally `READ` the file back and compare.
5. `CLOSE`.
6. `RENAME` with bit 0, `/ext/nf/main.tmp` to `/ext/nf/main.nfnet`.
7. Optionally `CHECKSUM` `/ext/nf/main.nfnet` and compare with the local file.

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

A host streams in this order:

1. `OPEN` names the monitor, the schedule and the decimation.
2. `SET_CHANNEL`, once per value, for the channels from 0 on without a gap, in any order.
3. `START` with the number of channels. The device sends `FRAME` packets.
4. `STOP`.

Each monitor is in one of three states:

| State | Name      | Meaning                                                  | Entered by                              |
| ----- | --------- | -------------------------------------------------------- | --------------------------------------- |
| 0     | free      | No link has the monitor                                  | Start of the device, `STOP`, end of the session |
| 1     | open      | A link has the monitor, and sets its channels            | `OPEN`                                  |
| 2     | streaming | The device samples, and sends `FRAME` packets to the link | `START`                                |

A monitor belongs to the session that opened it. The end of the session (section 5.5) stops and frees it.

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

`OPEN` leaves the monitor open and stopped, without channels, also when the session already has it: a stream ends, and samples not sent yet are dropped.

The period is what the module that drives the schedule states. The times in the frames are measured.

A schedule of a stage that did not start never runs: a monitor on it streams nothing. A host that gets no frame reads the runs with `STATE GET_SCHEDULE`.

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

The sample numbers start at 0. `START` on a monitor that streams the same number of channels gives `OK` and changes nothing: the stream and its numbers go on, so a repeated request is safe (section 5.7). To start anew, the host sends `OPEN` or `STOP` first.

The first `FRAME` can arrive before the response to `START`.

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

The host computes the number of samples from the length of the packet: (length of the payload − 5) / (4 + 4 × n). With a maximum packet size of 128 bytes, a frame holds up to 15 samples of 1 channel, 10 of 2, 6 of 4, and 1 of 15 or more channels. 29 channels are the most that fit.

- The device samples after the last module of the schedule has run, so the values of one sample belong to one run. A value that another task writes is the one current at that time.
- The time is measured between the starts of the sampled runs. It wraps for a distance of 2^32 µs (about 71 minutes) or more.
- The number counts every sample due, also one that found the buffer full and was dropped. The samples of a frame have consecutive numbers: a gap starts a new frame. The time of the first sample after a gap in the buffer covers the dropped samples.
- Frames are not retried. A frame lost on the link leaves a gap too, and its times are lost with it. The host tells the two causes apart by the time: after a full buffer, the first time covers the gap.
- The device sends a frame once it is full. A frame that does not fill is sent about 50 ms after the last one, so a slow schedule reaches the host with little delay.
- The frames of several monitors interleave on the link, each with its own numbers.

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
| 1      | 107  | identity | identity | The identity block (section 8.5) |

#### GET_LOAD

Request: empty.

Response:

| Offset | Size | Type  | Field  | Meaning                                                                      |
| ------ | ---- | ----- | ------ | ---------------------------------------------------------------------------- |
| 0      | 1    | `u8`  | status | Section 6                                                                    |
| 1      | 1    | `u8`  | state  | Load state (section 8.4)                                                     |
| 2      | 4    | `u32` | line   | Line of the stop, from 1; 0 when the file could not be opened, or in states 0, 1, 3, 4 |
| 6      | tail | `str` | text   | States 2 to 4: path, 0x00, reason. States 0 and 1: empty                     |

The path is the file of the rejected line, empty in states 3 and 4. The reason is the text of the error, at most 47 bytes, as listed in the NodeFlight configuration documentation. The device cuts the path at its end when path and reason do not fit the packet. State, line and text belong to one load state: a load that ends after the device read the state is reported by the next request.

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

A host shows a value that it does not know as unknown. What each chip can tell is in the NodeFlight identity documentation.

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

The periods hold a value from 2 runs on, the execution times from 1 run on; before that they are 0. The maxima are never reset. Durations of 2^32 µs (about 71 minutes) or more wrap. The order of the schedules stays the same once the load has ended (load state other than 0); while loading, a new schedule can move the others. An index at or after `count` gets `NOT_FOUND`; with no schedules, index 0 does too. The device cuts a name that does not fit the packet at its end.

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

While the configuration loads (load state 0, section 8.4), every operation gets `BUSY`: the set of parameters is final only at the end of the netlists. In every other load state the set and the indexes of `LIST` stay the same while the device runs. A request of `GET_DIGEST` or `LIST` whose payload has another length than its operation defines, and a `SET` shorter than 5 bytes, get `INVALID`. A name that no parameter has, the empty name included, gets `NOT_FOUND`.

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

The device replaces the value in one store; the modules that read it see the old or the new value, never a mix. A set names the value, so a repeated `SET` leaves the same state. Each accepted `SET` adds 1 to `changes` and updates the parameter digest, also when it writes the current value; a repeated request that gets the stored reply (section 5.7) adds nothing.

Errors: `NOT_FOUND`, `TYPE`, `RANGE` (outside the range, or a float NaN), `INVALID` (a bool other than 0 or 1).

Examples: E27 to E30.

### 7.7 SIM, class 6

`SIM` controls a configuration in simulated time: the host sets the inputs of the simulation, lets it run to a time, and reads the results as a stream (`MONITOR`). The class exists on the native target only, where the firmware is a process on the build machine; every other device rejects it with `INVALID_CLASS`. A simulation has schedules of the module `sch_sim`; its time starts at 0 and passes only during a run.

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

The response precedes every packet of the run. The simulation runs as fast as the device computes and the host reads: a host that does not read the monitor frames makes the simulation wait, so that no frame is lost.

A repeated request, with the same bytes, gets the stored `OK` (section 5.7), during its run and after it: it runs nothing and gives no second `REACHED`. The request names the time to reach, so it is also safe to send anew, with a new sequence number. During the run, it then gets `BUSY` and changes nothing. After the run, it gets `OK` and a `REACHED` again, and runs nothing, as the time is the current one.

The device does not send a lost `REACHED` again by itself. A host that misses it sends `RUN_UNTIL` with the same time and a new sequence number: after `BUSY` it goes on waiting, after `OK` the `REACHED` follows.

A run belongs to the session that started it. The end of the session stops the run after the current instant, without a `REACHED`. During a run, as at any other time, the host repeats `SESSION_ID` to keep the session open.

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

The identity tells which firmware and configuration the device runs, 107 bytes:

| Offset | Size | Type        | Field         | Meaning                                                                 |
| ------ | ---- | ----------- | ------------- | ----------------------------------------------------------------------- |
| 0      | 1    | `u8`        | load_state    | Load state (section 8.4)                                                |
| 1      | 1    | `u8`        | flags         | Bit 0: `commit` holds the commit. Bit 1: the work tree of the build differed from the commit. Bit 2: `param_digest` holds the digest. Other bits 0 |
| 2      | 1    | `u8`        | build_id_len  | Bytes of the build ID, 0 to 20                                          |
| 3      | 20   | `bytes[20]` | build_id      | Build ID of the firmware image, padded with 0x00                        |
| 23     | 20   | `bytes[20]` | commit        | Git commit (SHA-1) of the firmware source; 0x00 without bit 0           |
| 43     | 32   | `bytes[32]` | config_digest | SHA-256 of the loaded configuration; 0x00 in load state 0              |
| 75     | 32   | `bytes[32]` | param_digest  | Parameter digest (section 7.6); 0x00 without bit 2                      |

- The build ID is a hash of the linked firmware image, written by the linker (`--build-id`): two images have equal IDs only if they are equal.
- In load state 0 both digests are 0x00 and bit 2 is clear: the configuration and the set of parameters are not final. In every other load state the device sets bit 2.
- The config digest covers the executed configuration lines in a canonical form. Its definition, and a host script that computes it, are in [Device identity and load status](identity.md).
- A host that compiled a configuration compares its digest with `config_digest`, and the parameter values it expects with `param_digest`.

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

`tools/nfcp_examples.py` generates the examples from this text alone, without the firmware sources; `--c` prints them as C arrays for `src/module/nfcp/test/nfcp_test.c`.

#### E1. MGMT SESSION_ID request, seq 1, session 0x1234abcd

The CRC `ec 7d` contains `7d`, stuffed as `7d 5d`.

```
Packet:
02 00 01 12 34 ab cd
CRC: ec 7d
Frame:
02 00 01 12 34 ab cd ec 7d 5d 7e
```

#### E2. MGMT SESSION_ID response, first reply of the session

Version 1, maximum packet size 128 (`00 80`), then the identity block: load state 1, flags 0x05, build ID length 20 (`14`). The bytes 0x17 and 0x19 of the build ID are stuffed.

```
Packet:
03 00 01 01 00 80 01 05 14 10 11 12 13 14 15 16
17 18 19 1a 1b 1c 1d 1e 1f 20 21 22 23 e9 b8 b8
85 3e 57 8b bf 59 37 cb 75 c4 83 d0 57 89 c3 15
a1 6b b4 0b ca 02 25 c9 a3 8b a6 ab c1 9e 3a be
1b f9 94 36 1b f2 de a0 45 f8 af 24 c9 cd 62 1a
0f e3 b0 c4 42 98 fc 1c 14 9a fb f4 c8 99 6f b9
24 27 ae 41 e4 64 9b 93 4c a4 95 99 1b 78 52 b8
55
CRC: 86 02
Frame:
03 00 01 01 00 80 01 05 14 10 11 12 13 14 15 16
7d 37 18 7d 39 1a 1b 1c 1d 1e 1f 20 21 22 23 e9
b8 b8 85 3e 57 8b bf 59 37 cb 75 c4 83 d0 57 89
c3 15 a1 6b b4 0b ca 02 25 c9 a3 8b a6 ab c1 9e
3a be 1b f9 94 36 1b f2 de a0 45 f8 af 24 c9 cd
62 1a 0f e3 b0 c4 42 98 fc 1c 14 9a fb f4 c8 99
6f b9 24 27 ae 41 e4 64 9b 93 4c a4 95 99 1b 78
52 b8 55 86 02 7e
```

A device sends the abort sequence `7d 7e` before this frame.

#### E3. MGMT SESSION_ID request, seq 2, same session

```
Packet:
02 00 02 12 34 ab cd
CRC: 02 af
Frame:
02 00 02 12 34 ab cd 02 af 7e
```

#### E4. MGMT SESSION_ID response, refresh

```
Packet:
03 00 02
CRC: 79 12
Frame:
03 00 02 79 12 7e
```

#### E5. MGMT SESSION_ID request, seq 3, session 0 (end)

```
Packet:
02 00 03 00 00 00 00
CRC: 8e 31
Frame:
02 00 03 00 00 00 00 8e 31 7e
```

#### E6. MGMT SESSION_ID response, end

```
Packet:
03 00 03
CRC: 69 33
Frame:
03 00 03 69 33 7e
```

#### E7. MGMT LOG_MESSAGE information packet

Context 0, text `main`, tab, `load: complete`.

```
Packet:
00 01 00 6d 61 69 6e 09 6c 6f 61 64 3a 20 63 6f
6d 70 6c 65 74 65
CRC: a4 b1
Frame:
00 01 00 6d 61 69 6e 09 6c 6f 61 64 3a 20 63 6f
6d 70 6c 65 74 65 a4 b1 7e
```

#### E8. Request of class 63, op 0, seq 4

```
Packet:
fe 00 04
CRC: b8 d7
Frame:
fe 00 04 b8 d7 7e
```

#### E9. MGMT INVALID_CLASS information packet, the reply to E8

```
Packet:
00 02 fe 00 04
CRC: 55 bf
Frame:
00 02 fe 00 04 55 bf 7e
```

#### E10. CAP GET_INFO request, seq 5

```
Packet:
06 00 05
CRC: e2 05
Frame:
06 00 05 e2 05 7e
```

#### E11. CAP GET_INFO response

162 resources, 191 peripherals, 15 module types, 216 MHz, target `nodeflight-stm32f722xe`.

```
Packet:
07 00 05 00 a2 00 bf 00 0f 00 d8 6e 6f 64 65 66
6c 69 67 68 74 2d 73 74 6d 33 32 66 37 32 32 78
65
CRC: 4a a5
Frame:
07 00 05 00 a2 00 bf 00 0f 00 d8 6e 6f 64 65 66
6c 69 67 68 74 2d 73 74 6d 33 32 66 37 32 32 78
65 4a a5 7e
```

#### E12. CAP GET_MODULE request, seq 6, module 2, field 1 (argument), index 0

```
Packet:
06 03 06 00 02 01 00 00
CRC: 0f f0
Frame:
06 03 06 00 02 01 00 00 0f f0 7e
```

#### E13. CAP GET_MODULE response: argument `serial`, required, peripheral of type serial

Module 2 is `fport` on this device.

```
Packet:
07 03 06 00 02 01 00 00 00 00 02 73 65 72 69 61
6c
CRC: 2b f9
Frame:
07 03 06 00 02 01 00 00 00 00 02 73 65 72 69 61
6c 2b f9 7e
```

#### E14. STATE GET_LOAD request, seq 7

```
Packet:
12 01 07
CRC: 6e d5
Frame:
12 01 07 6e d5 7e
```

#### E15. STATE GET_LOAD response: stopped at /ext/nf/main.nfnet line 12

Status `OK`, state 2, line 12, `/ext/nf/main.nfnet`, 0x00, `Unknown type foo`.

```
Packet:
13 01 07 00 02 00 00 00 0c 2f 65 78 74 2f 6e 66
2f 6d 61 69 6e 2e 6e 66 6e 65 74 00 55 6e 6b 6e
6f 77 6e 20 74 79 70 65 20 66 6f 6f
CRC: e4 0e
Frame:
13 01 07 00 02 00 00 00 0c 2f 65 78 74 2f 6e 66
2f 6d 61 69 6e 2e 6e 66 6e 65 74 00 55 6e 6b 6e
6f 77 6e 20 74 79 70 65 20 66 6f 6f e4 0e 7e
```

#### E16. STATE GET_SCHEDULE request, seq 8, index 0

```
Packet:
12 03 08 00 00
CRC: 72 a4
Frame:
12 03 08 00 00 72 a4 7e
```

#### E17. STATE GET_SCHEDULE response: schedule `ctrl`

1 schedule, 4000 runs, period last 1000 µs and maximum 1012 µs, execution last 37 µs and maximum 52 µs.

```
Packet:
13 03 08 00 00 01 00 00 0f a0 00 00 03 e8 00 00
03 f4 00 00 00 25 00 00 00 34 63 74 72 6c
CRC: b1 f3
Frame:
13 03 08 00 00 01 00 00 0f a0 00 00 03 e8 00 00
03 f4 00 00 00 25 00 00 00 34 63 74 72 6c b1 f3
7e
```

#### E18. FILE OPEN request, seq 9, read /int/boot.nfnet

```
Packet:
0a 02 09 00 2f 69 6e 74 2f 62 6f 6f 74 2e 6e 66
6e 65 74
CRC: 57 8b
Frame:
0a 02 09 00 2f 69 6e 74 2f 62 6f 6f 74 2e 6e 66
6e 65 74 57 8b 7e
```

#### E19. FILE OPEN response: 75 bytes

```
Packet:
0b 02 09 00 00 00 00 4b
CRC: 07 01
Frame:
0b 02 09 00 00 00 00 4b 07 01 7e
```

#### E20. FILE READ request, seq 10, offset 0, length 112

```
Packet:
0a 03 0a 00 00 00 00 00 70
CRC: aa 34
Frame:
0a 03 0a 00 00 00 00 00 70 aa 34 7e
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
CRC: 76 3b
Frame:
0b 03 0a 00 92 ff 92 33 70 65 72 20 73 65 72 5f
75 73 62 20 75 73 62 5f 76 63 70 0a 76 61 72 20
6e 66 63 70 5f 6c 6f 63 6b 20 62 6f 6f 6c 20 66
61 6c 73 65 0a 6d 6f 64 20 2d 20 6e 66 63 70 20
73 65 72 5f 75 73 62 20 40 6e 66 63 70 5f 6c 6f
63 6b 0a 76 3b 7e
```

#### E22. FILE WRITE request, seq 11, offset 0, data `sch ctrl 1\n`

```
Packet:
0a 04 0b 00 00 00 00 ee 90 31 70 73 63 68 20 63
74 72 6c 20 31 0a
CRC: 9d 09
Frame:
0a 04 0b 00 00 00 00 ee 90 31 70 73 63 68 20 63
74 72 6c 20 31 0a 9d 09 7e
```

#### E23. FILE WRITE response

```
Packet:
0b 04 0b 00
CRC: 1e 25
Frame:
0b 04 0b 00 1e 25 7e
```

#### E24. FILE RENAME request, seq 12, /ext/nf/main.tmp to /ext/nf/main.nfnet, replacing it

```
Packet:
0a 06 0c 01 2f 65 78 74 2f 6e 66 2f 6d 61 69 6e
2e 74 6d 70 00 2f 65 78 74 2f 6e 66 2f 6d 61 69
6e 2e 6e 66 6e 65 74
CRC: cf 37
Frame:
0a 06 0c 01 2f 65 78 74 2f 6e 66 2f 6d 61 69 6e
2e 74 6d 70 00 2f 65 78 74 2f 6e 66 2f 6d 61 69
6e 2e 6e 66 6e 65 74 cf 37 7e
```

#### E25. FILE OPEN request, seq 13, write /int/boot.nfnet

```
Packet:
0a 02 0d 01 2f 69 6e 74 2f 62 6f 6f 74 2e 6e 66
6e 65 74
CRC: bc 27
Frame:
0a 02 0d 01 2f 69 6e 74 2f 62 6f 6f 74 2e 6e 66
6e 65 74 bc 27 7e
```

#### E26. FILE OPEN response: READ_ONLY

```
Packet:
0b 02 0d 04
CRC: 46 a7
Frame:
0b 02 0d 04 46 a7 7e
```

#### E27. PARAM SET request, seq 14, `kp` float 1.5

```
Packet:
16 03 0e 01 3f c0 00 00 6b 70
CRC: 9c 6d
Frame:
16 03 0e 01 3f c0 00 00 6b 70 9c 6d 7e
```

#### E28. PARAM SET response: `kp` is 1.5

Byte 0 of a `PARAM` response is 0x17, stuffed as `7d 37`.

```
Packet:
17 03 0e 00 01 3f c0 00 00
CRC: 6c 09
Frame:
7d 37 03 0e 00 01 3f c0 00 00 6c 09 7e
```

#### E29. PARAM SET request, seq 15, `count` int −7

```
Packet:
16 03 0f 03 ff ff ff f9 63 6f 75 6e 74
CRC: 9d 1d
Frame:
16 03 0f 03 ff ff ff f9 63 6f 75 6e 74 9d 1d 7e
```

#### E30. PARAM SET response: RANGE

```
Packet:
17 03 0f 08
CRC: 82 ec
Frame:
7d 37 03 0f 08 82 ec 7e
```

#### E31. MGMT RESET request, seq 16

```
Packet:
02 04 10
CRC: b0 95
Frame:
02 04 10 b0 95 7e
```

#### E32. MGMT RESET response: the device restarts

```
Packet:
03 04 10 00
CRC: 44 6f
Frame:
03 04 10 00 44 6f 7e
```

#### E33. MGMT RESET response: no session

The reply to E31 outside a session.

```
Packet:
03 04 10 01
CRC: 54 4e
Frame:
03 04 10 01 54 4e 7e
```

#### E34. FILE CHECKSUM request, seq 17, offset 0, length 65536, /int/boot.nfnet

```
Packet:
0a 09 11 00 00 00 00 00 01 00 00 2f 69 6e 74 2f
62 6f 6f 74 2e 6e 66 6e 65 74
CRC: b8 62
Frame:
0a 09 11 00 00 00 00 00 01 00 00 2f 69 6e 74 2f
62 6f 6f 74 2e 6e 66 6e 65 74 b8 62 7e
```

#### E35. FILE CHECKSUM response: 75 bytes covered, the whole file

The file of E21: CRC-32 `92ff9233` of its 75 bytes.

```
Packet:
0b 09 11 00 00 00 00 4b 92 ff 92 33
CRC: fe 99
Frame:
0b 09 11 00 00 00 00 4b 92 ff 92 33 fe 99 7e
```

#### E36. FILE EXPORT request, seq 18, volume ext

```
Packet:
0a 0a 12 65 78 74
CRC: f9 1b
Frame:
0a 0a 12 65 78 74 f9 1b 7e
```

#### E37. FILE EXPORT response

```
Packet:
0b 0a 12 00
CRC: bc cf
Frame:
0b 0a 12 00 bc cf 7e
```

#### E38. MONITOR LIST request, seq 19, index 0

```
Packet:
0e 00 13 00
CRC: f4 7a
Frame:
0e 00 13 00 f4 7a 7e
```

#### E39. MONITOR LIST response: `mon_fast`, free

Monitor 0 of 2: 16 channels, 8192 bytes.

```
Packet:
0f 00 13 00 02 10 00 00 20 00 00 6d 6f 6e 5f 66
61 73 74
CRC: 58 04
Frame:
0f 00 13 00 02 10 00 00 20 00 00 6d 6f 6e 5f 66
61 73 74 58 04 7e
```

#### E40. MONITOR OPEN request, seq 20, monitor 0, every 2nd run of `fast`

```
Packet:
0e 01 14 00 00 02 66 61 73 74
CRC: 15 84
Frame:
0e 01 14 00 00 02 66 61 73 74 15 84 7e
```

#### E41. MONITOR OPEN response: 8 kHz

The nominal period is 0.000125 s, before the decimation of 2.

```
Packet:
0f 01 14 00 39 03 12 6f
CRC: 03 10
Frame:
0f 01 14 00 39 03 12 6f 03 10 7e
```

#### E42. MONITOR SET_CHANNEL request, seq 21, monitor 0, channel 0, `gyro.gyro_x`

```
Packet:
0e 02 15 00 00 67 79 72 6f 2e 67 79 72 6f 5f 78
CRC: 5f 0b
Frame:
0e 02 15 00 00 67 79 72 6f 2e 67 79 72 6f 5f 78
5f 0b 7e
```

#### E43. MONITOR SET_CHANNEL response: float

```
Packet:
0f 02 15 00 01
CRC: 30 23
Frame:
0f 02 15 00 01 30 23 7e
```

#### E44. MONITOR START request, seq 23, monitor 0, 2 channels

```
Packet:
0e 03 17 00 02
CRC: b2 c5
Frame:
0e 03 7d 37 00 02 b2 c5 7e
```

#### E45. MONITOR START response

```
Packet:
0f 03 17 00
CRC: 17 5a
Frame:
0f 03 7d 37 00 7d 37 5a 7e
```

#### E46. MONITOR FRAME information packet: samples 1000 and 1001 of monitor 0

Two channels, a float and a bool. Sample 1000: 250 µs after the one before, 1.5 and true. Sample 1001: 251 µs, −0.5 and false.

```
Packet:
0c 05 00 00 00 03 e8 00 00 00 fa 3f c0 00 00 00
00 00 01 00 00 00 fb bf 00 00 00 00 00 00 00
CRC: 5d 00
Frame:
0c 05 00 00 00 03 e8 00 00 00 fa 3f c0 00 00 00
00 00 01 00 00 00 fb bf 00 00 00 00 00 00 00 5d
00 7e
```

#### E47. MONITOR STOP request, seq 24, monitor 0

```
Packet:
0e 04 18 00
CRC: f4 40
Frame:
0e 04 18 00 f4 40 7e
```

#### E48. MONITOR STOP response

```
Packet:
0f 04 18 00
CRC: 82 f4
Frame:
0f 04 18 00 82 f4 7e
```

#### E49. SIM SET_INPUT request, seq 25, `setpoint` 1.0

```
Packet:
1a 02 19 3f 80 00 00 73 65 74 70 6f 69 6e 74
CRC: 3b 6f
Frame:
1a 02 7d 39 3f 80 00 00 73 65 74 70 6f 69 6e 74
3b 6f 7e
```

#### E50. SIM SET_INPUT response

```
Packet:
1b 02 19 00
CRC: d2 33
Frame:
1b 02 7d 39 00 d2 33 7e
```

#### E51. SIM RUN_UNTIL request, seq 26, to 2.5 s

```
Packet:
1a 01 1a 00 00 00 00 00 26 25 a0
CRC: fc bc
Frame:
1a 01 1a 00 00 00 00 00 26 25 a0 fc bc 7e
```

#### E52. SIM RUN_UNTIL response: the simulation runs

```
Packet:
1b 01 1a 00
CRC: de 30
Frame:
1b 01 1a 00 de 30 7e
```

#### E53. SIM REACHED information packet: 2.5 s

```
Packet:
18 03 00 00 00 00 00 26 25 a0
CRC: 8b 06
Frame:
18 03 00 00 00 00 00 26 25 a0 8b 06 7e
```

#### E54. SIM GET_STATE request, seq 27

```
Packet:
1a 00 1b
CRC: 27 f8
Frame:
1a 00 1b 27 f8 7e
```

#### E55. SIM GET_STATE response: 2.5 s, not running

```
Packet:
1b 00 1b 00 00 00 00 00 00 26 25 a0 00
CRC: 3d 9d
Frame:
1b 00 1b 00 00 00 00 00 00 26 25 a0 00 3d 9d 7e
```

#### E56. MGMT BOOTLOADER request, seq 28

```
Packet:
02 05 1c
CRC: 42 28
Frame:
02 05 1c 42 28 7e
```

#### E57. MGMT BOOTLOADER response: the boot loader starts

```
Packet:
03 05 1c 00
CRC: 36 32
Frame:
03 05 1c 00 36 32 7e
```

#### E58. MGMT BOOTLOADER response: not supported

The reply to E56 of a device without a way into a boot loader.

```
Packet:
03 05 1c 03
CRC: 06 51
Frame:
03 05 1c 03 06 51 7e
```

#### E59. MGMT INVALID_OPERATION information packet, the reply of an older firmware to E56

```
Packet:
00 03 02 05 1c
CRC: d9 f4
Frame:
00 03 02 05 1c d9 f4 7e
```

#### E60. SIM SET_INPUT_BOOL request, seq 29, `arm` true

```
Packet:
1a 04 1d 00 00 00 01 61 72 6d
CRC: fe b7
Frame:
1a 04 1d 00 00 00 01 61 72 6d fe b7 7e
```

#### E61. SIM SET_INPUT_BOOL response

```
Packet:
1b 04 1d 00
CRC: ac 57
Frame:
1b 04 1d 00 ac 57 7e
```

## 11. Status in the firmware

The NodeFlight firmware (`src/module/nfcp/`) implements, as of this version of the specification:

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
| `BLOCKED`                    | Implemented: `PARAM SET`, `MGMT RESET` and `MGMT BOOTLOADER` (prohibit-write input) |

Behaviour of the firmware within the specification: the device sends the abort sequence at start, and every 5 s while no session is open. Each time, it clears the stored reply.

The unit test `src/module/nfcp/test/nfcp_test.c` checks the examples E1 to E61 against the packet codecs and the framing of the firmware. It runs the `STATE` handlers on E14 and E16 and on further requests, on the identity, scheduler and heap of the firmware, the `FILE` handlers on E18 to E26, E34, E36 and further requests, on two disks in RAM that stand for `/int` and `/ext`, the `PARAM` handlers on E27, E29 and further requests, on parameters that the configuration loader of the firmware reads from `var` lines, with the digest of the example of section 7.6, `MGMT RESET` on E31 with and without a session, up to the restart, and `MGMT BOOTLOADER` on E56 with every result. It sets the prohibit-write input true, false and unresolved, and checks `BLOCKED` of `PARAM SET`, result 2 of `RESET`, and that `FILE` and the reads of `PARAM` stay open. It checks the stored reply with whole packets: repeated `MKDIR`, `RENAME`, `REMOVE` and `SESSION_ID` requests, what clears the stored reply, and what does not. `src/module/nfcp/test/nfcp_monitor_test.c` runs the `MONITOR` handlers on two links with every status of section 7.4, and checks the frames of schedules that it triggers: values, times, gaps, a repeated `START`, and that no frame follows `STOP` or the end of a session. `src/module/nfcp/test/nfcp_sim_test.c` runs the `SIM` handlers with every status of section 7.7 and a repeated `RUN_UNTIL`, and `tools/sim_tests.py` a client on the socket of a process.

Notes for the firmware implementation of the classes: the codecs of the packets are generated from TOML files by `structpack` (`builddef/lib/structpack/`, syntax in the docstring of `structpack.py`). It supports unsigned and signed integers (`i32`), floats (`f32`), fixed strings, byte arrays (copied with `memcpy()`), padding, and a tail (`str`, `data`) as a pointer and a length. The identity block is written by `nfcp_identity.c`, for `MGMT SESSION_ID` and `STATE GET_IDENTITY` alike.
