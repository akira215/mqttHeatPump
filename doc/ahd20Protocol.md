# SELTRON AHD20 bus protocol - reverse engineering reference

Reverse-engineering notes for the **serial bus of the SELTRON AHD20** weather-compensated
heating controller (compact controller for a hydraulic mixing module / underfloor heating zone).

Equipment: <https://www.seltron.eu/en/heating-controllers-seltron/compact-weather-compensated-controller-ahd20/>

**Scope of this file: the bus and the protocol only.** It describes what the AHD20 puts on
the wire and what a Modbus master must send to it. It must **not** describe our own hardware,
our firmware, our data model or our topics - those belong to `memory-bank/` and the driver
sources. Every new protocol finding (byte, scale, address, frame, sequence) is written here.

## Trust levels used in this file

- **OBSERVED** - seen in a capture of the real bus (frame bytes below are LRC-verified).
- **INFERRED** - deduced from an observed value (scale, unit, order of the sequence).
- **OPEN** - hypothesis, not confirmed yet.
- Sources of the knowledge:
  - **`doc/logs ahd20/`** - the reference captures (June 2026, ESP32 UART logger, `Main_app`):
    `10ms.txt` (40 s, 250+ frames, all LRC valid), `5ms.txt` (100 frames), the settings sweep
    (`20ms*`, `parity even/odd`, `parity none 2 stops`, `data bits max`, `After reconfig 10ms no 8N1`),
    the derived `*_processed.txt` / `*_spaced.txt`, `process_hex.py` (raw dump -> one frame per line)
    and `decode/2026-06-04 Decode.ods`. **Only the 8N1 + ~10 ms framing-timeout run decodes cleanly.**
  - `drivers/README.md` (historical notes), `drivers/include/ahd20protocol.h` and the dead decode
    path in `drivers/driverAhd.cpp` (provenance only - the implementation is not described here).

## 1. Physical layer

| Property | Value | Trust |
| :--- | :--- | :--- |
| Topology | 2-wire pair, one **master** polls one **slave** (address `0x03`); single shared half-duplex wire (a node drives the pair low, the pair is pulled up) | OBSERVED |
| Polarity | **Polarity-insensitive**: the two wires may be swapped | OBSERVED (the pair is rectified before the receiver) |
| Idle state | Line **idle high** (mark), start bit = falling edge | OBSERVED |
| Signalling level | about **+12 V** (bus level, not a logic-level UART) | INFERRED |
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

The AHD20 does not use a fixed register map. It keeps a **pointer** that tells the master
what to do next, and the master has to ask for it after every exchange.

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

## 6. Register map

### Pointer and read block (read every cycle)

| Address | Size | Value / unit | Meaning | Trust |
| :--- | :--- | :--- | :--- | :--- |
| `0x0001` | 3 regs (read) | `[func][addr][count]` | **pointer**: the operation the slave wants next (§4) | OBSERVED |
| `0x00A0` | 1 reg | `0x007D` (125) in every captured frame | unknown, constant | OPEN |
| `0x00A1` | 1 reg | `0x091A` = 2330 = **23.30 degC** (June) · `0x07E4` = 2020 = **20.20 degC** (2027-01) · `0x09BA` = 24.90 degC (older) | ambient (room) temperature, **degC x 100** | INFERRED |

### Write block `0x00C8` .. `0x00E5` (30 registers, written every cycle)

Observed over 30 consecutive cycles (`10ms` capture) and 12 cycles (`5ms` capture):

| Address | Value | Note | Trust |
| :--- | :--- | :--- | :--- |
| `0x00C8` | `0x00DE` (222) | static | OBSERVED |
| `0x00C9` | `0x0065` (101) | static | OBSERVED |
| `0x00CA` | `0x7222` / `0x7223` / `0x7220` (June) · `0x922D` (2027-01) | varies | OBSERVED |
| `0x00CB` | `0x0802` (2050) | static, same value as `0x00D1` (20.50 degC ?) | OBSERVED, meaning OPEN |
| `0x00CC` | `0x0000` | static | OBSERVED |
| `0x00CD` | `0x07D0` (2000) | static | OBSERVED |
| `0x00CE` | `0x0000` | static | OBSERVED |
| `0x00CF` | `0x0100` (256) | static | OBSERVED |
| `0x00D0` | `0x0000` | static | OBSERVED |
| `0x00D1` | `0x0802` (2050) | static, same as `0x00CB` | OBSERVED |
| `0x00D2` | `0x0000` | static | OBSERVED |
| `0x00D3` | `0x06A4` (1700) | static | OBSERVED |
| `0x00D4` | `0x0000` | static | OBSERVED |
| `0x00D5` | `0x5C5C` | static (two bytes `5C` `5C`) | OBSERVED |
| `0x00D6` | `0x0000` | static | OBSERVED |
| `0x00D7` | `0x0000` | static | OBSERVED |
| `0x00D8` | `0x04B0` (1200) | static | OBSERVED |
| `0x00D9` | `0x0000` | static | OBSERVED |
| `0x00DA` | `0x0000` | static | OBSERVED |
| `0x00DB` | `0x0000` | static | OBSERVED |
| `0x00DC` | `000F 0401 0302 0B03 0604 0005 0006 ...` (June) · `000A … 000F 0401 0302 0B03 0604 0005` (2027-01) | **counter + flags**: low byte counts `01..0F` (wraps `0F -> 01`), high byte changes with the wrap (`04 03 0B 06 00 01`) - same pattern in both captures | OBSERVED |
| `0x00DD` | June: `0000 0640 0884 088E 091A 0BC2 EC78` (`5ms` also `064A`) · 2027-01: `07E4 0AE6 0B4C 0302 0FE6 0A28 EC78` | signed **degC x 100**: 23.30 / 27.90 / 28.92 / 7.70 / 40.70 / 26.00, `0xEC78` = -50.00 degC sentinel (most cycles) | INFERRED scale, meaning OPEN |
| `0x00DE` | June: `0000 0190 0640 0802 EC78` · 2027-01: `0802 0B4C 029E 0D40 EC78` | signed **degC x 100**: 4.00 / 20.50 / 28.92 / 6.70 / 33.92, `0xEC78` = -50.00 sentinel | INFERRED scale, meaning OPEN |
| `0x00DF` | `0x0601` (1537) | static | OBSERVED |
| `0x00E0` | `0x2000` (8192) | static | OBSERVED |
| `0x00E1` | `0x0001` | static | OBSERVED |
| `0x00E2` | `0x0258` (600) | static | OBSERVED |
| `0x00E3` | `0x0000` | static | OBSERVED |
| `0x00E4` | `0x0604` (1540) in June · `0x0101` in 2027-01 | static per capture, changed between them | OBSERVED |
| `0x00E5` | `0x001A` (26) in June · `0x001B` in 2027-01 | static per capture, changed between them | OBSERVED |

- Temperatures are **16-bit signed values in 0.01 degC units** (`2330` = 23.30 degC,
  `0xEC78` = -5000 = **-50.00 degC**).
- The master writes the **whole 30-register block every cycle**, even when nothing changed.
- `0x00DD` / `0x00DE` are **temperature measurements** (signed 0.01 degC) that change from
  cycle to cycle; they often carry a value the master has just polled: in the 2027-01 capture
  `0x00DD = 0x07E4` is exactly the `0x00A1` ambient of the same cycle and `0x00DE = 0x0802`
  is the `0x00CB`/`0x00D1` value; when no probe is present they hold the `0xEC78` (-50.00)
  sentinel.
- Each block is read/written **in one Modbus transaction** (no per-register access).

## 7. Frame length / bus behaviour notes

- **Long frames exist**: the `0x10` write is **68 bytes = 139 characters** on the wire
  (~145 ms at 9600 baud) - it asks for a 30-register block, so a receiver must accumulate
  across its FIFO depth (the AHD20 logger needed a >120-byte read for this frame).
- Modbus ASCII has no length field: the frame ends with `CR LF`; between two frames there is
  an idle gap on the line (**>= 20 ms** observed).
- The slave answers every request of the master; there is **no unsolicited traffic** from the
  AHD20 (it never speaks unless polled).
- Slave address `0x03` in every answered frame. A few frames addressed to other slaves appear
  just before a normal pointer poll - `0A 03 00 01 00 03 EF`, `14 03 00 01 00 03 E5` and
  `80 03 10 00 00 03 6A` (3-4 of 251 frames in June, 3 of 108 in 2027-01 - **all with a valid
  LRC**, so they are real bus frames, not a capture artefact); none was ever answered (see §8).
- No retries, no NACK, no exception answer (`func | 0x80`) was ever seen.

## 8. Open points / to confirm

1. ~~Bit rate and character format~~ - **resolved**: **9600 baud, 8N1** (§1); the receiver
   needs ~10 ms of inter-frame silence to split the frames.
2. **Semantics of the `0x00C8` block**: which register is what. Candidates from the values:
   `0x00CB`/`0x00D1` = 20.50 degC setpoints, `0x00D3` 17.00 / `0x00D8` 12.00 / `0x00E2` 6.00 /
   `0x00E4` (15.40 in June, `0x0101` in 2027-01) (setpoints or times?), `0x00C8` 222 /
   `0x00C9` 101 / `0x00CF` 0x0100 / `0x00D5` 0x5C5C / `0x00DF` 0x0601 / `0x00E0` 0x2000 /
   `0x00E1` 1 / `0x00E5` (26 in June, 27 in 2027-01) = bitfields or identifiers. A capture with
   a **changed setting** would identify them.
3. **`0x00DC`**: low byte = sequence counter `01..0F`, high byte = flags - which flags?
4. **`0x00DD` / `0x00DE`**: two signed 0.01 degC measurements (they vary 6.70 .. 40.70 degC and
   hold `0xEC78` = -50.00 when nothing is connected) - which probe is which?
5. **`0x00A0`** = constant 125 (`0x007D`) - status bitfield? firmware version?
6. **Frames to other addresses** (`0x0A`, `0x14`, `0x80`, 3-4 per 251, **valid LRC in both
   captures**) - another slave on the bus being polled? Why is it never answered?
   (`80 03 10 00 00 03` does not even match the `0x0001 / x3` pointer pattern.)
7. **Pointer cadence**: always `read 0x00A0 x2` / `write 0x00C8 x30` in the captures - how does
   the slave react to a master that skips the pointer question, or writes a block it did not
   announce?
8. **Timing tolerances**: the slave answered every request within 20-40 ms; the real minimum
   inter-frame gap and the answer timeout are unknown.
9. Other functions (`0x06` single write, `0x04` input registers, error answers) have never been
   seen - probably not used.

