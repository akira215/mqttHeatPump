# SELTRON AHD20 / RCD20 bus protocol - reverse engineering reference

Reverse-engineering notes for the **serial bus between the SELTRON AHD20** weather-compensated
heating controller (compact controller for a hydraulic mixing module / underfloor heating zone)
and the **SELTRON RCD20** digital room unit.

Equipment:
- AHD20: <https://www.seltron.eu/en/heating-controllers-seltron/compact-weather-compensated-controller-ahd20/>
- RCD20: <https://www.seltron.eu/en/heating-controllers-seltron/digital-room-unit-rcd20/>

**Roles on this bus: the AHD20 is the Modbus MASTER, the RCD20 is the SLAVE at address `0x03`.**
The AHD20 writes its display dataset into the RCD20 and reads the room unit's measurements back
(§4, §6).

**Scope of this file: the bus and the protocol only.** It describes what the two devices put on
the wire. It must **not** describe our own hardware, our firmware, our data model or our topics -
those belong to `memory-bank/` and the driver sources. Every new protocol finding (byte, scale,
address, frame, sequence) is written here.

## Trust levels used in this file

- **VERIFIED** - the decoded value matches an independent reference (the AHD20/RCD20 display or
  the RCD20 header of a `logs cmts/` capture). Those registers/fields are ground truth.
- **OBSERVED** - seen in a capture of the real bus (frame bytes below are LRC-verified), meaning
  not confirmed.
- **INFERRED** - deduced from an observed value (scale, unit, order of the sequence).
- **OPEN** - hypothesis, not confirmed yet.
- Sources of the knowledge:
  - **`doc/docs SELTRON/`** - the manufacturer documentation: `01MC060633_AHD20_Seltron_EN_Book.pdf`
    (AHD20 manual), `01MC0608XX_Sobna-enota-RCD20-EN-Dolgo-navodilo.pdf` (RCD20 manual),
    `Tehnicni_list_AHD_EN.pdf` and `Technical_Data_Sheet_RCD20_EN.pdf` (data sheets).
    The RCD20 data sheet states "**Connection: Modbus, wire connection**" and "**Power supply:
    12 V DC, bus line**"; "Max. number of room units on AHD = **1**".
  - **`doc/logs ahd20/`** - the reference captures (June 2026, ESP32 UART logger, `Main_app`):
    `10ms.txt` (40 s, 250+ frames, all LRC valid), `5ms.txt` (100 frames), the settings sweep
    (`20ms*`, `parity even/odd`, `parity none 2 stops`, `data bits max`, `After reconfig 10ms no 8N1`),
    the derived `*_processed.txt` / `*_spaced.txt`, `process_hex.py` (raw dump -> one frame per line)
    and `decode/2026-06-04 Decode.ods`. **Only the 8N1 + ~10 ms framing-timeout run decodes cleanly.**
  - **`doc/logs ahd20/logs cmts/`** - captures with a **header** written by the installer describing
    the state at the time of the capture (see `memory-bank/systemPatterns.md`): `Tr` (room
    temperature read from the RCD20), `setpoint`, French date/time, `T4` (return water), `T3`
    (heat source / boiler), `T2` (outdoor), `T1` (leaving water of the underfloor circuit),
    `Pump` (on/off) and `3-way` (valve position 0..8, 0 = closed, 8 = fully open = hot water
    straight to the underfloor, return not mixed). Those headers are what makes a decode VERIFIED.
  - `drivers/README.md` (historical notes), `drivers/include/ahd20protocol.h` and the dead decode
    path in `drivers/driverAhd.cpp` (provenance only - the implementation is not described here).

## 1. Physical layer

| Property | Value | Trust |
| :--- | :--- | :--- |
| Topology | 2-wire pair, the **AHD20 master** polls the **RCD20 slave** (address `0x03`); single shared half-duplex wire | OBSERVED |
| Bus also carries the supply | The pair powers the room unit ("12 V DC, bus line" in the RCD20 data sheet) | VERIFIED (data sheet) |
| Polarity | **Polarity-insensitive**: the two wires may be swapped | OBSERVED (the pair is rectified before the receiver) |
| Idle state | Line **idle high** (mark), start bit = falling edge | OBSERVED |
| Signalling level | **11.2 V peak-to-peak measured** on the bus pair (12 V bus line) | OBSERVED |
| Bit rate | **9600 baud** - 1 bit = 104.2 us, **1 character (8N1) = 1042 us** | OBSERVED (captures decode cleanly AND the character cell was measured on the wire) |
| Character format | **8N1** (8 data bits, no parity, 1 stop) | OBSERVED (the `parity even/odd`, `2 stops`, `data bits max` runs do not decode) |
| Direction | Half duplex: a request is followed by one answer, never overlapping | OBSERVED |

## 2. Character / frame format (Modbus ASCII)

The bus carries **Modbus ASCII**: every byte of the Modbus PDU is sent as **two ASCII
hexadecimal characters** (uppercase `0-9A-F`).

```
:  <ASCII hex of the Modbus frame>  <LRC>  CR LF
3A                                   2 chars   0D 0A
```

| Element | Value | Note |
| :--- | :--- | :--- |
| Start of frame | `0x3A` = `':'` | first byte on the wire |
| Payload | ASCII hex, 2 characters per byte, **uppercase** | the only bytes between `:` and the LRC |
| LRC | 2 ASCII hex characters | see below |
| Start/end of frame | `0x0D` `0x0A` = `CR LF` | (wire order: CR then LF) |
| Frame length | 1 (`:`) + 2·N + 2 (LRC) + 2 (CRLF) characters | N = number of Modbus bytes |

### LRC (checksum)

- LRC is computed over the **binary** bytes (after the ASCII hex decoding), **including the
  slave address and the function code**, excluding the start byte and the CR LF.
- **LRC = two's complement of the 8-bit sum**: `lrc = (uint8_t)(-sum) & 0xFF`, i.e. sum all
  bytes into an 8-bit accumulator and negate it. Sending `sum + lrc` yields `0x00`.
- Worked example (query `:030300010003F6`): `03 + 03 + 00 + 01 + 00 + 03 = 0x0A` ->
  `0x100 - 0x0A = 0xF6`.

### Byte order

Register addresses and register values are **big-endian** (high byte first):
`00 A0` = address `0x00A0`, `09 BA` = value `0x09BA`.

## 3. Modbus function codes seen on the bus

| Code | Name | Use on this bus | Trust |
| :--- | :--- | :--- | :--- |
| `0x03` | Read Holding Registers | master reads a block of 16-bit registers | OBSERVED |
| `0x10` | Write Multiple Registers | master writes a block of 16-bit registers | OBSERVED (announced by the slave in its pointer answer, §4) |

- `0x10` request: `[slave] [10] [start hi lo] [count hi lo] [byte count] [data 2*count] [LRC]`.
- `0x10` answer: **echo of the 6 header bytes**, `[slave] [10] [start hi lo] [count hi lo] [LRC]`
  (7 bytes, no data) - e.g. `03 10 00 C8 00 1E 07` for the `0x00C8` × 30 write (§5).

## 4. The register-pointer mechanism (the core of the dialog)

The **RCD20 (slave `0x03`)** does not use a fixed register map. It keeps a **pointer** that
tells the **AHD20 (master)** what to do next, and the master has to ask for it after every
exchange. (Below: "master" = AHD20, "slave" = RCD20.)

**Pointer register = `0x0001`, requested with a count of 3 registers.**

1. Master reads 3 registers at `0x0001`:
   `: 03 03 00 01 00 03 F6`
2. Slave answers with a **6-byte payload = 3 words**:
   `[next function code] [next start address] [number of registers]`
   e.g. `: 03 03 06 00 03 00 A0 00 02 4F` -> next: function `0x0003` (read),
   start `0x00A0`, count `0x0002`.
3. Master performs exactly that request:
   `: 03 03 00 A0 00 02 58` -> slave answers the register block (§5).
4. Master goes back to step 1 (asks the pointer again) - the slave then hands out the next
   block, possibly a different function and a different size:
   `: 03 03 06 00 10 00 C8 00 1E FE` -> next: function `0x0010` (write),
   start `0x00C8`, count `0x001E` (30 registers).
5. When the slave hands out a **write** (`0x10`), the master writes the announced block and
   returns to the pointer question; when it hands out a **read** (`0x03`) the master reads it.

So the whole traffic is a repeating loop of
`read pointer (0x0001 / 3 regs) -> read or write the announced block -> read pointer again`.

The slave therefore controls the order and the cadence of everything; the master only
executes the announced operation and polls the pointer again.

## 5. Captured dialog (all frames LRC-verified)

Reference captures: `doc/logs ahd20/10ms_spaced.txt` (31 complete cycles, 251 frames, **all LRC
valid**) and `5ms_spaced.txt` (12 cycles). One cycle = **8 frames**, period **~1.16 s**.

A second capture (2027-01-01, 108 frames, 0 LRC errors) shows the same 8-frame cycle with a
**1.20 s** period and the same frame sizes (17 / 19 / 23 / **139** characters); its
register values are in §6.

| # | Direction | Frame (bytes, LRC removed) | Meaning |
| :-: | :--- | :--- | :--- |
| 1 | master -> slave | `03 03 00 01 00 03` LRC `F6` | read 3 registers at `0x0001` (the pointer) |
| 2 | slave -> master | `03 03 06 00 03 00 A0 00 02` LRC `4F` | 6 bytes: next = read `0x00A0`, 2 registers |
| 3 | master -> slave | `03 03 00 A0 00 02` LRC `58` | read 2 registers at `0x00A0` |
| 4 | slave -> master | `03 03 04 00 7D 09 1A` LRC `56` | `0x00A0 = 0x007D` (125), `0x00A1 = 0x091A` (2330 -> 23.30 degC); 2027-01 capture: `03 03 04 00 7D 07 E4` (20.20 degC) |
| 5 | master -> slave | `03 03 00 01 00 03` LRC `F6` | ask the pointer again |
| 6 | slave -> master | `03 03 06 00 10 00 C8 00 1E` LRC `FE` | 6 bytes: next = **write** 30 registers at `0x00C8` |
| 7 | master -> slave | `03 10 00 C8 00 1E 3C` + 60 data bytes + LRC | the 30-register write, **68 bytes = 139 characters** on the wire |
| 8 | slave -> master | `03 10 00 C8 00 1E 07` LRC `07` | write acknowledged (header echo, §3) |

Same cycle in the `*_spaced.txt` notation (frame 7 shortened):

```
: 03 03 00 01 00 03 F6 [0D] [0A]
: 03 03 06 00 03 00 A0 00 02 4F [0D] [0A]
: 03 03 00 A0 00 02 58 [0D] [0A]
: 03 03 04 00 7D 09 1A 56 [0D] [0A]
: 03 03 00 01 00 03 F6 [0D] [0A]
: 03 03 06 00 10 00 C8 00 1E FE [0D] [0A]
: 03 10 00 C8 00 1E 3C 00 DE 00 65 72 22 08 02 00 00 07 D0 ... 06 04 00 1A 3D [0D] [0A]
: 03 10 00 C8 00 1E 07 [0D] [0A]
```

Timing (from the timestamps in `10ms.txt`):

| Transition | Gap |
| :--- | :--- |
| request -> slave answer | 20 - 40 ms |
| after the `0x00A0` read block -> next pointer poll | ~110 ms |
| after the `0x10` write ack -> next pointer poll | 210 - 360 ms |
| full 8-frame cycle | ~1.16 s (some cycles 0.84 - 0.86 s) |
| the `0x10` write frame alone | 139 characters -> ~145 ms on the wire at 9600 |

Notes on the answer of a read:
- Function `0x03` answer: `[slave] [03] [byte count] [data ...] [LRC]` - the byte count is
  `2 x number of registers` (`06` for the 3 registers of the pointer answer, `04` for the 2
  registers of `0x00A0`).
- The pointer answer itself is an ordinary `0x03` answer of 3 registers (`06` bytes).
- In every captured cycle the slave announced **only** these two operations
  (`03 00 A0 00 02` and `10 00 C8 00 1E`, 31 times each).

## 6. Register map (RCD20 registers, slave `0x03`)

**Every address below is a register of the RCD20** (the slave). The AHD20 (master) **reads**
`0x0001` and `0x00A0`/`0x00A1`, and **writes** the 30-register display block `0x00C8`..`0x00E5`.
Modbus framing: big-endian u16 per register, `0x03` read / `0x10` write (§2, §3).

| Register | Description of content | Value format | Certainty |
| :--- | :--- | :--- | :--- |
| `0x0001` | **Pointer**: read 3 regs by the AHD20 → the RCD20 answers the next operation (`[next function][next start address][next count]`) | 3 × u16: func `0x03`/`0x10`, address, count | **VERIFIED** |
| `0x00A0` | Constant `0x007D` (125) in every capture — status/flag? | u16 | OBSERVED, meaning OPEN |
| `0x00A1` | **Tr** = room temperature measured by the RCD20 | u16, **0.01 degC** (`0x0802` = 20.50, `0x07E4` = 20.20) | **VERIFIED** (header + slot `0x0D` echo) |
| `0x00C8` | `0x00DE` (222), constant in all captures | u16 | OBSERVED / OPEN |
| `0x00C9` | `0x0065` (101), constant | u16 | OBSERVED / OPEN |
| `0x00CA` | `7222`/`7223`/`7220` (June) · `922D` (17:59) · `960F` (22:28, 3-way 1) · `970F` (23:28, 3-way 3.9) | u16 bitfield | OBSERVED / OPEN (only bit 8 changed when the valve moved - see the verified captures) |
| `0x00CB` | `0x0802` = **20.50 degC** = setpoint | u16, 0.01 degC | value **VERIFIED**, role vs `0x00D1` OPEN |
| `0x00CC` | `0x0000` | u16 | OBSERVED |
| `0x00CD` | `0x07D0` = 2000 (20.00 degC or 20:00) | u16 | OBSERVED / OPEN |
| `0x00CE` | `0x0000` | u16 | OBSERVED |
| `0x00CF` | `0x0100` | u16 or 2 × u8 | OBSERVED / OPEN |
| `0x00D0` | `0x0000` | u16 | OBSERVED |
| `0x00D1` | `0x0802` = 20.50 degC (same value as `0x00CB`) | u16, 0.01 degC | value **VERIFIED**, role OPEN |
| `0x00D2` | `0x0000` | u16 | OBSERVED |
| `0x00D3` | `0x06A4` = 1700 | u16 | OBSERVED / OPEN |
| `0x00D4` | `0x0000` | u16 | OBSERVED |
| `0x00D5` | `0x5C5C` | u16 or 2 × u8 (`5C`,`5C`) | OBSERVED / OPEN |
| `0x00D6`, `0x00D7` | `0x0000` | u16 | OBSERVED |
| `0x00D8` | `0x04B0` = 1200 | u16 | OBSERVED / OPEN |
| `0x00D9`–`0x00DB` | `0x0000` | u16 | OBSERVED |
| `0x00DC` | **`[flags u8][slot u8]`** — the slot selector for `0x00DD`/`0x00DE` (see the slot table below) | 2 × u8: flags = per-slot code (`04`/`03`/`0B`/`06`/`01`/`00`), slot = 1..15 | **VERIFIED** (identical in 3 captures) |
| `0x00DD` | **Measured temperature** of the selected slot — the "Measured temperature" line of the AHD20 display (manual p. 11) | s16, **0.01 degC** (`0xEC78` = −50.00 = not connected) | **VERIFIED** (T1–T4 + TR match the display) |
| `0x00DE` | **Requested or calculated temperature** of the selected slot — the "Requested or calculated temperature" line of the display (manual p. 11) | s16, **0.01 degC** | meaning **VERIFIED** (slot `0x0D` = room setpoint 20.50; slot `0x01` = 27.88 = the calculated stand-pipe temperature); which computed value for slots `0x02`/`0x03` OPEN |
| `0x00DF` | `0x0601` (June, 17:59) · `0x0600` (22:28) — one bit flipped | u16 bitfield | OBSERVED / OPEN |
| `0x00E0` | `0x2000` | u16 | OBSERVED / OPEN |
| `0x00E1` | `0x0001` | u16 | OBSERVED / OPEN |
| `0x00E2` | `0x0258` = 600 | u16 | OBSERVED / OPEN |
| `0x00E3` | `0x0000` | u16 | OBSERVED |
| `0x00E4` | `0x0604` (June) · `0x0101` (Jan) | 2 × u8 | OBSERVED / OPEN |
| `0x00E5` | `0x001A` (June) · `0x001B` (Jan) | u16 | OBSERVED / OPEN |

### Slot map (`0x00DC` low byte → what `0x00DD` / `0x00DE` hold)

The AHD20 refreshes **one slot per write** (one write every ~1.14 s, 16 slots per sequence) →
every temperature is refreshed every **~18 s**.

| Slot | Description of content | Value format | Certainty |
| :---: | :--- | :--- | :--- |
| `0x01` | **T1** — supply / stand-pipe (leaving water), after pump R1 | `0xDD` measured / `0xDE` requested-calculated, s16 0.01 degC (flags `0x04`) | **VERIFIED** (28.40 vs header T1 28.4; `0xDE` 27.88 = the calculated stand-pipe temperature) |
| `0x02` | **T2** — outdoor | `0xDD` / `0xDE`, s16 0.01 degC (flags `0x03`) | **VERIFIED** (7.90 vs header T2 8); which calculated value in `0xDE` OPEN |
| `0x03` | **T3** — heat source (boiler / heat pump) | `0xDD` / `0xDE`, s16 0.01 degC (flags `0x0B`) | **VERIFIED** (40.80 vs header T3 41); which calculated value in `0xDE` OPEN |
| `0x04` | **T4** — return pipe (optional sensor) | `0xDD` / `0xDE`, s16 0.01 degC (flags `0x06`) | **VERIFIED** (26.50 vs header T4 26.6, `0xDE` = −50.00 no calculated value) |
| `0x0D` | **TR** — room temperature (the AHD20 echoes the value it read from the RCD20, `0x00A1`) + the **room setpoint** in `0xDE` | `0xDD` / `0xDE`, s16 0.01 degC (flags `0x01`) | **VERIFIED** (equals `0x00A1`; `0xDE` = 20.50 = setpoint) |
| `0x05`–`0x0C`, `0x0E`, `0x0F` | unused | `0xEC78` = −50.00 (flags `0x00`) | OBSERVED |

Per the AHD20 manual (p. 11, "Basic screens") the symbols mean: **T1..T4** = temperature measured
by sensors T1..T4, **TR** = temperature measured by a room sensor or room unit, **TA** = outdoor
temperature obtained through the bus, **TQ** = heat source temperature obtained through the bus;
and every temperature item is displayed as **"Measured temperature"** (`0x00DD`) plus
**"Requested or calculated temperature"** (`0x00DE`).

**This installation runs AHD20 hydraulic scheme 360** ("Heating circuit", manual p. 65; parameter
**S1.1**, setting range `360 ÷ 360b`, default 360):

| Sensor | Position in scheme 360 (p. 65) | Terminals | Mandatory | Slot |
| :---: | :--- | :---: | :--- | :---: |
| **T1** | supply / stand-pipe, after the pump `R1` | 1 / 2 | yes | `0x01` |
| **T2** | outdoor wall sensor | 3 / 4 | yes | `0x02` |
| **T3** | on the heat source (boiler / heat pump) | 5 / 6 | yes | `0x03` |
| **T4** | on the return pipe | 7 / 8 | **optional** | `0x04` |
| **TR** | wired room unit (RCD20) | 11 / 12 | — | `0x0D` |

plus pump `R1` (supply), mixing valve `M+`/`M-` (between source and supply/return), 230 VAC.
Scheme 360 shows **no BUS device** (the BUS arrow only appears in 360b) and all four Pt1000
sensors wired - which is why slots `0x01`..`0x04` + `0x0D` are the populated ones.
Manual p. 59: "sensor function depends on the hydraulic diagram and setup"; **T4 can also be an
AUX external-actuation input** (parameter S1.9) - then slot `0x04` is not a temperature any more.

### Verified captures (`doc/logs ahd20/logs cmts/`)

Two captures with an installer header; **all four T values, Tr and the setpoint match**:

| Capture | Tr | setpoint | T1 | T2 | T3 | T4 | Pump | 3-way | `0x00A1` | `0x00CB`/`0x00D1` | `0x00CA` |
| :--- | ---: | ---: | ---: | ---: | ---: | ---: | :---: | ---: | ---: | ---: | :---: |
| `2027-01-01-22h291` | 20.6 | 20.5 | 28.4 | 8 | 41 | 26.6 | on | 1 | 20.50 | 20.50 | `960F` |
| `2027-01-01-23h31` | 20.4 | 20.5 | 27.2 | 7.6 | 37 | 25.4 | on | **3.9** | 20.30 | 20.50 | `970F` |

Slots read in each capture (`0x00DD` measured / `0x00DE` requested-calculated):

| Slot | 22h29 | 23h31 |
| :---: | :--- | :--- |
| `0x01` T1 | 28.40 / 27.88 | **27.20 / 28.67** |
| `0x02` T2 | 7.90 / 7.20 | **7.60 / 7.26** |
| `0x03` T3 | 40.80 / 32.88 | **36.80 / 33.67** |
| `0x04` T4 | 26.50 / −50.00 | **25.40 / −50.00** |
| `0x0D` TR | 20.50 / 20.50 | **20.30 / 20.50** |

Note the `0x00DE` value sits **above** the measurement in the second capture (T1 27.20 measured /
28.67 calculated) and **below** it in the first (28.40 / 27.88) - consistent with a control target
the mixing valve regulates around.

**3-way valve position: not found on the bus (so far).** Between the two captures the valve moved
`1 -> 3.9` and the only register that changed is `0x00CA` (`960F` -> `970F`, i.e. **bit 8 only**);
no value `3.9`, `39` or `4` appears anywhere in the 30-register block. So either the position is
not transmitted, or it is encoded in `0x00CA` as a flag (not as a number). More captures while the
valve moves are needed.

- Temperatures are **16-bit signed values in 0.01 degC units** (`0xEC78` = -5000 = **-50.00 degC**
  = "not connected").
- The AHD20 writes the **whole 30-register block every cycle** (~1.14 s), refreshing **one slot
  per write** (`0x00DC`) → each temperature is refreshed every **~18 s**.
- **The block is the RCD20's display dataset.** The room unit can be programmed to display
  different items and the AHD20 hydraulic scheme decides which of T1..T4 exist, so **the content
  of the block may change** between installations/configurations: an unknown slot or an unknown
  static register must be logged, never assumed.
- The AHD20 echoes back what it read: `0x00A1` (Tr) reappears as slot `0x0D`'s value and the
  setpoint (`0x00CB`/`0x00D1`) as slot `0x0D`'s second value.
- Each block is read/written **in one Modbus transaction** (no per-register access).

## 7. Frame length / bus behaviour notes

- **Long frames exist**: the `0x10` write is **68 bytes = 139 characters** on the wire
  (~145 ms at 9600 baud) - it asks for a 30-register block, so a receiver must accumulate
  across its FIFO depth (a >120-byte read is needed for this frame).
- Modbus ASCII has no length field: the frame ends with `CR LF`; between two frames there is
  an idle gap on the line (**>= 20 ms** observed).
- **The AHD20 (master) drives the whole dialog**; the RCD20 (slave) only answers - there is no
  unsolicited traffic.
- Slave address `0x03` in every answered frame. A few frames addressed to other slaves appear
  just before a normal pointer poll - `0A 03 00 01 00 03 EF`, `14 03 00 01 00 03 E5` and
  `80 03 10 00 00 03 6A` (3-4 of 251 frames in June, 3 of 108 in 2027-01 - **all with a valid
  LRC**, so they are real bus frames, not a capture artefact); none was ever answered (see §8).
- No retries, no NACK, no exception answer (`func | 0x80`) was ever seen.

## 8. Open points / to confirm

1. ~~Bit rate and character format~~ - **resolved**: **9600 baud, 8N1** (§1); the receiver
   needs ~10 ms of inter-frame silence to split the frames.
2. **State registers**: the pump on/off, the **3-way valve position 0..8** and the "global
   state" the RCD20 displays must be in the static registers - candidates `0x00CA`
   (`7222`/`922D`/`960F`/`970F`), `0x00DF` (`0601` -> `0600`), `0x00C8` (222), `0x00C9` (101).
   **The valve position is not found yet**: moving it `1 -> 3.9` changed only `0x00CA` bit 8 and
   no register holds 3.9/39/4 - either it is not transmitted or `0x00CA` carries a flag. Need a
   capture while the valve is **moving** / at 0 / at 8 and one with the **pump off**.
3. **Configuration constants** `0x00CD` 2000, `0x00D3` 1700, `0x00D8` 1200, `0x00E2` 600,
   `0x00E4`/`0x00E5`, `0x00CF` 0x0100, `0x00D5` 0x5C5C, `0x00E0` 0x2000, `0x00E1` 1 - probably
   AHD20 settings (setpoints / time program / P-S-F parameters, per the manual). Need a capture
   after a **setting change**.
4. **`0x00DE` (requested or calculated temperature)**: meaning **VERIFIED** (manual p. 11), and it
   is the room setpoint for slot `0x0D` and the calculated stand-pipe temperature for slot `0x01`.
   Still OPEN: **which** computed value for slot `0x02` (outdoor: damped/filtered?) and slot
   `0x03` (source: 32.88 vs 40.80 measured). Slot `0x04` = `0xEC78` (none). Need a capture where
   T2/T3 move a lot.
5. **`0x00CB` vs `0x00D1`**: both hold the setpoint (20.50 degC) - which is the active setpoint
   (comfort/reduced/time program?) is unknown. Need a capture after a **setpoint change**.
6. **`0x00DC` high byte** = per-slot code (`04` T1, `03` T2, `0B` T3, `06` T4, `01` TR, `00`
   unused) - a "display item" id for the RCD20? Confirmed constant across 3 captures, meaning OPEN.
7. **`0x00A0`** = constant 125 (`0x007D`) - status bitfield? firmware version?
8. **Frames to other addresses** (`0x0A`, `0x14`, `0x80`, 3-4 per 251, **valid LRC in both
   captures**) - the manual's BUS (several AHD/WDC/WXD/KXD controllers) would be a candidate,
   but scheme 360 has no BUS device in this installation, so they stay unexplained; never
   answered (`80 03 10 00 00 03` does not even match the `0x0001 / x3` pointer pattern).
9. **Pointer cadence**: always `read 0x00A0 x2` / `write 0x00C8 x30` in the captures - how does
   the slave react to a master that skips the pointer question, or writes a block it did not
   announce?
10. **Timing tolerances**: the slave answered every request within 20-40 ms; the real minimum
    inter-frame gap and the answer timeout are unknown.
11. Other functions (`0x06` single write, `0x04` input registers, error answers) have never been
    seen - probably not used.


