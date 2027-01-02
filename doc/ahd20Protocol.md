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
- **Third variant, seen 8 times in the 2027-01-02 `logs cmts/` captures**: the pointer answer
  `03 03 06 00 03 00 A0 00 14 3D` announces a **read of 20 registers at `0x00A0`** (count `0x14`).
  The master then asks `03 03 00 A0 00 14 46` and gets a 44-byte answer
  (`03 03 28` + 40 data bytes + LRC). That block is the room unit's **settings block**
  (§6, registers `0x00A0`..`0x00B3`). The count in the pointer answer is therefore a
  per-exchange choice of the slave, not a fixed value.

### Example: the master's 30-register write, byte by byte

A complete `write 0x00C8 x30` as the master sends it, captured 2027-01-02 14:37 and addressed to the device at `0x0A` (the same 30 registers are written to the room unit, §5 frame 7):

```
0A 10 00 C8 00 1E 3C 00 DE 00 65 AE 25 08 02 00 00 08 02 00 00 00 00 00 00 08 02 00 00 06 A4 00 00 17 17 00 00 00 00 04 B0 00 00 03 85 00 00 00 08 EC 78 EC 78 00 01 20 00 00 01 02 58 00 00 01 02 00 1B 12
```

68 bytes = 139 ASCII characters between `:` and `CR LF` on the wire (~145 ms at 9600 baud). Registers are big-endian: register `0x00C8 + n` = byte `7 + 2n` (high) and `8 + 2n` (low); the LRC is the last byte. One row per register, its two bytes stacked in the Value cell (high byte first), and the low byte index in the Byte cell. UNKNOWN = no meaning established yet.

| Byte | Value | Register | Description |
| ---: | :---: | :---: | :--- |
| 0 | `0A` | - | **slave address**: device the block is written to (here `0x0A`) |
| 1 | `10` | - | **function**: `0x10` = write multiple registers (§3) |
| 2<br>3 | `00`<br>`C8` | - | **start address**: register `0x00C8` |
| 4<br>5 | `00`<br>`1E` | - | **register count**: 30 registers |
| 6 | `3C` | - | **byte count**: 60 = 2 x 30 data bytes (a `0x10` request only) |
| 7<br>8 | `00`<br>`DE` | `0x00C8` | UNKNOWN (constant in every capture) |
| 9<br>10 | `00`<br>`65` | `0x00C9` | UNKNOWN (constant in every capture) |
| 11<br>12 | `AE`<br>`25` | `0x00CA` | **clock** = `(weekday << 13) \| (hour << 8) \| minute`: weekday **5**, **14:37** |
| 13<br>14 | `08`<br>`02` | `0x00CB` | **requested DAY temperature** = **20.50 degC** (0.01 degC units) |
| 15<br>16 | `00`<br>`00` | `0x00CC` | UNKNOWN (`0x0000` in every capture) |
| 17<br>18 | `08`<br>`02` | `0x00CD` | **requested NIGHT temperature** = **20.50 degC** |
| 19<br>20 | `00`<br>`00` | `0x00CE` | UNKNOWN (`0x0000` in every capture) |
| 21<br>22 | `00`<br>`00` | `0x00CF` | **operating mode** = **Scheduled** (`0x0100` requested day / `0x0200` requested night / `0x0300` off) |
| 23<br>24 | `00`<br>`00` | `0x00D0` | UNKNOWN (`0x0000` in every capture) |
| 25<br>26 | `08`<br>`02` | `0x00D1` | UNKNOWN (`0x0802` = **20.50 degC** in every capture; candidate: requested PARTY temperature) |
| 27<br>28 | `00`<br>`00` | `0x00D2` | UNKNOWN (`0x0000` in every capture) |
| 29<br>30 | `06`<br>`A4` | `0x00D3` | **ECO requested temperature** = **17.00 degC** |
| 31<br>32 | `00`<br>`00` | `0x00D4` | UNKNOWN (`0x0000` in every capture) |
| 33<br>34 | `17`<br>`17` | `0x00D5` | **end time of the user function**: `[hh][mm]` in hex = **17:17** (encoding OPEN) |
| 35<br>36 | `00`<br>`00` | `0x00D6` | UNKNOWN (`0x0000` in every capture) |
| 37<br>38 | `00`<br>`00` | `0x00D7` | UNKNOWN (`0x0000` in every capture) |
| 39<br>40 | `04`<br>`B0` | `0x00D8` | **HOLIDAY requested temperature** = **12.00 degC** |
| 41<br>42 | `00`<br>`00` | `0x00D9` | UNKNOWN (`0x0000` in every capture) |
| 43<br>44 | `03`<br>`85` | `0x00DA` | **HOLIDAY end date** = **9/01** (`[day][month]` as a decimal number) |
| 45<br>46 | `00`<br>`00` | `0x00DB` | UNKNOWN (`0x0000` in every capture) |
| 47<br>48 | `00`<br>`08` | `0x00DC` | **slot selector** `[flags][slot]` = flags `0x00`, **slot `0x08`** (unused slot) |
| 49<br>50 | `EC`<br>`78` | `0x00DD` | **measured temperature** of the slot = **-50.00 degC** (`0xEC78` = not connected) |
| 51<br>52 | `EC`<br>`78` | `0x00DE` | **requested or calculated temperature** of the slot = **-50.00 degC** |
| 53<br>54 | `00`<br>`01` | `0x00DF` | **active user-function flags** (bit 3 = PARTY, bit 5 = ECO; the `0x0600` base of the night captures is UNKNOWN) |
| 55<br>56 | `20`<br>`00` | `0x00E0` | UNKNOWN (`0x2000`; bit 0 was set once while HOLIDAY was selected) |
| 57<br>58 | `00`<br>`01` | `0x00E1` | UNKNOWN (constant in every capture) |
| 59<br>60 | `02`<br>`58` | `0x00E2` | **frost / heating-off requested temperature** = **6.00 degC** |
| 61<br>62 | `00`<br>`00` | `0x00E3` | UNKNOWN (`0x0000` in every capture) |
| 63<br>64 | `01`<br>`02` | `0x00E4` | UNKNOWN (`0x0101` changed to `0x0102` on 2027-01-02; candidate: settings revision) |
| 65<br>66 | `00`<br>`1B` | `0x00E5` | UNKNOWN (constant in every capture) |
| 67 | `12` | - | **LRC**: two's complement of the 8-bit sum of bytes 0..66 (§2) |

### Example: the 15 slots of one round (2027-01-02, `logs cmts/2027-01-02-15h47.txt`)

One complete round of the display block as written to the device at `0x0A` (a round = 32 writes, each
slot twice, §7 "A second device answering"). First occurrence of every slot:

| Slot | `flags` (`0x00DC` high) | `0x00DD` measured | `0x00DE` requested / calculated | First seen | Reading |
| :---: | :---: | :---: | :---: | :---: | :--- |
| `0x01` | `0x04` | `0x0B2C` = **28.60** | `0x0AC9` = 27.61 | 15:44:52 | **T1** stand-pipe / leaving water |
| `0x02` | `0x03` | `0x029E` = **6.70** | `0x02E8` = 7.44 | 15:44:54 | **T2** outdoor |
| `0x03` | `0x0B` | `0x116C` = **44.60** | `0x0CBD` = 32.61 | 15:44:57 | **T3** heat source |
| `0x04` | `0x06` | `0x0A46` = **26.30** | `0xEC78` = -50.00 | 15:45:01 | **T4** return water (no calculated value) |
| `0x05` | `0x00` | `0xEC78` = -50.00 | `0xEC78` = -50.00 | 15:45:03 | empty |
| `0x06` | `0x00` | `0xEC78` = -50.00 | `0xEC78` = -50.00 | 15:45:06 | empty |
| `0x07` | `0x00` | `0xEC78` = -50.00 | `0xEC78` = -50.00 | 15:45:08 | empty |
| `0x08` | `0x00` | `0xEC78` = -50.00 | `0xEC78` = -50.00 | 15:45:11 | empty |
| `0x09` | `0x00` | `0xEC78` = -50.00 | `0xEC78` = -50.00 | 15:45:13 | empty |
| `0x0A` | `0x00` | `0xEC78` = -50.00 | `0xEC78` = -50.00 | 15:45:16 | empty |
| `0x0B` | `0x00` | `0xEC78` = -50.00 | `0xEC78` = -50.00 | 15:45:18 | empty |
| `0x0C` | `0x00` | `0xEC78` = -50.00 | `0xEC78` = -50.00 | 15:45:21 | empty |
| `0x0D` | `0x01` | `0x080C` = **20.60** | `0x0802` = 20.50 | 15:45:23 | **TR** room temperature / requested in force |
| `0x0E` | `0x00` | `0xEC78` = -50.00 | `0xEC78` = -50.00 | 15:45:26 | empty |
| `0x0F` | `0x00` | `0x0000` = 0.00 | `0x0000` = 0.00 | 15:44:51 | empty, but **0.00** instead of the sentinel |

- Order and cadence of the round: `0x0F` 15:44:51, `0x01` 15:44:52, `0x02` 15:44:54, `0x03` 15:44:57,
  `0x04` 15:45:01, `0x05` 15:45:03 ... `0x0D` 15:45:23, `0x0E` 15:45:26 -> **16 slots in ~40 s**
  (each slot written twice, ~1.25 s per write, 2.5 s per slot).
- `flags` (high byte of `0x00DC`) is **non-zero only on the populated slots** (`0x04`, `0x03`,
  `0x0B`, `0x06`, `0x01`), so it is a per-item type code, not a valid bit. The RCD20 display-item
  list (`P1.10`/`P1.11` in the RCD20 manual: 1 room temperature, 2 time, 3 date, 4 year, 5 humidity,
  6 air quality, 7 auxiliary sensor, 8 outdoor temperature, 11..22 T1..T22 controller sensor) only
  matches for TR (`0x01`); the four sensor codes do not (`0x04`, `0x03`, `0x0B`, `0x06`) -> the code
  table is AHD20-side, OPEN.

## 6. Register map (RCD20 registers, slave `0x03`)

**Every address below is a register of the RCD20** (the slave). The AHD20 (master) **reads**
`0x0001`, `0x00A0`/`0x00A1` (usually) or `0x00A0`..`0x00B3` (when announced, §5), and **writes**
the 30-register display block `0x00C8`..`0x00E5`.
Modbus framing: big-endian u16 per register, `0x03` read / `0x10` write (§2, §3).

| Register | Block | Description of content | Value format | Certainty |
| :--- | :--- | :--- | :--- | :--- |
| `0x0001` | pointer (read 3) | **Pointer**: read 3 regs by the AHD20 → the RCD20 answers the next operation (`[next function][next start address][next count]`) | 3 × u16: func `0x03`/`0x10`, address, count | **VERIFIED** |
| `0x00A0` | read 2 / read 20 | Constant `0x007D` (125) in every capture — status/flag? | u16 | OBSERVED, meaning OPEN |
| `0x00A1` | read 2 / read 20 | **Tr** = room temperature measured by the RCD20 | u16, **0.01 degC** (`0x0802` = 20.50, `0x07E4` = 20.20) | **VERIFIED** (header + slot `0x0D` echo) |
| `0x00A2` | read 20 | **requested DAY temperature** (mirror of `0x00CB`) | u16, 0.01 degC (`0708` = 18.00, `0802` = 20.50) | **VERIFIED** (follows the day setpoint) |
| `0x00A3` | read 20 | HOLIDAY requested temperature (mirror of `0x00D8`) | u16, 0.01 degC (`04B0` = 12.00) | INFERRED |
| `0x00A4` | read 20 | **requested NIGHT temperature** (mirror of `0x00CD`) | u16, 0.01 degC (`0708` = 18.00, `0802` = 20.50) | **VERIFIED** |
| `0x00A5` | read 20 | HOLIDAY end date (mirror of `0x00DA`) | `[day][month]` (`0000` → `0385` = 9/01) | **VERIFIED** |
| `0x00A6` | read 20 | `0x0802` = 20.50, constant (mirror of `0x00D1`) | u16, 0.01 degC | OBSERVED (party-temperature candidate) |
| `0x00A7` | read 20 | frost / heating-off requested temperature (mirror of `0x00E2`) | u16, 0.01 degC (`0258` = 6.00) | INFERRED |
| `0x00A8` | read 20 | **ECO requested temperature** (mirror of `0x00D3`) | u16, 0.01 degC (`06A4` = 17.00) | **VERIFIED** |
| `0x00A9` | read 20 | **end time of the user function** (mirror of `0x00D5`) | 2 x u8 (`5C5C` = none → `1515` after the PARTY) | **VERIFIED** |
| `0x00AA` | read 20 | `0x0000` | u16 | OBSERVED |
| `0x00AB` | read 20 | **operating mode**: high byte = mode (`00` Scheduled, `01` Requested day, `02` Requested night, `03` Off), low byte `0x02` (mirror of `0x00CF`) | `[mode u8][02]` | **VERIFIED** (`0302` while off, `0002` = Scheduled, `0102` = Requested day) |
| `0x00AC` | read 20 | `0x1E00`, constant | 2 x u8 | OBSERVED / OPEN |
| `0x00AD`..`0x00AF` | read 20 | `0x0000` | u16 | OBSERVED |
| `0x00B0` | read 20 | **clock image** `[hour u8][minute u8]` (`0114` = 01:20, `020A` = 02:10) - the same instant as `0x00CA`'s hour/minute in 7 of 8 samples | 2 x u8 | INFERRED (strong) |
| `0x00B1` | read 20 | `0x0102`, constant (mirror of `0x00E4`) | 2 x u8 | OBSERVED |
| `0x00B2` | read 20 | `0x001B`, constant (mirror of `0x00E5`) | u16 | OBSERVED |
| `0x00B3` | read 20 | `0x0000` | u16 | OBSERVED |
| `0x00C8` | write 30 | `0x00DE` (222), constant in all captures | u16 | OBSERVED / OPEN |
| `0x00C9` | write 30 | `0x0065` (101), constant | u16 | OBSERVED / OPEN |
| `0x00CA` | write 30 | **Clock**: `value = (day << 13) \| (hour << 8) \| minute` — minutes in the low byte, **hour 0-23 in bits 8-12**, day counter in bits 13-15 (`960F` = day 4 22:15, `970F` = day 4 23:15, `A10E` = day 5 01:14, `A201` = day 5 02:01, `A13B` = day 5 01:59) | packed time u16 | **VERIFIED** against the `logs cmts/` header times (the AHD20 clock runs ≈ 14 min behind the logger; day counter 4 = Jan 1, 5 = Jan 2) |
| `0x00CB` | write 30 | **Requested DAY temperature** | u16, 0.01 degC (`0x0802` = 20.50, `0x0708` = 18.00, `0x0866` = 21.50) | **VERIFIED** (follows the day-setpoint changes from the RCD20 **and** from the AHD20; `0x00CD` does not) |
| `0x00CC` | write 30 | `0x0000` | u16 | OBSERVED |
| `0x00CD` | write 30 | **Requested NIGHT temperature** | u16, 0.01 degC (`0x07D0` = 20.00, `0x0708` = 18.00, `0x0802` = 20.50) | **VERIFIED** (follows the night-setpoint changes, `0x00CB` does not) |
| `0x00CE` | write 30 | `0x0000` | u16 | OBSERVED |
| `0x00CF` | write 30 | **Operating mode**: `0x0000` = **Scheduled**, `0x0100` = **Requested day**, `0x0200` = **Requested night**, `0x0300` = **Off** ("defrost only") | `[mode u8][00]` | **VERIFIED** by the mode sweep (one capture per mode) |
| `0x00D0` | write 30 | `0x0000` | u16 | OBSERVED |
| `0x00D1` | write 30 | `0x0802` = 20.50 degC — **constant in every capture**, even when day/night were 18.00, heating off, or the day setpoint changed to 21.50 from the AHD20 | u16, 0.01 degC | OBSERVED / OPEN — candidate: the **requested PARTY temperature** (manual lists one; the party was set to 20.5) |
| `0x00D2` | write 30 | `0x0000` | u16 | OBSERVED |
| `0x00D3` | write 30 | **ECO requested temperature** = 17.00 | u16, 0.01 degC (`0x06A4`) | **VERIFIED** (during ECO the "requested in force" of slot `0x0D` became 17.00) |
| `0x00D4` | write 30 | `0x0000` | u16 | OBSERVED |
| `0x00D5` | write 30 | **End time of the active user function** (party/eco): `0x5C5C` = none → **`0x1515`** for "5:15" (kept while the eco used the same end time); **`0x1717`** in the 2027-01-02 12:43 captures with **no** user function active (`0x00DF` = `0x0001`) - so the value is kept after the function ends | 2 × u8 | OBSERVED / OPEN (both readings fit `[hh][mm]` in hex: 15:15 / 17:17) |
| `0x00D6`, `0x00D7` | write 30 | `0x0000` | u16 | OBSERVED |
| `0x00D8` | write 30 | **HOLIDAY requested temperature** = 12.00 | u16, 0.01 degC (`0x04B0`) | INFERRED (the holiday was set to 12) |
| `0x00D9` | write 30 | `0x0000` | u16 | OBSERVED |
| `0x00DA` | write 30 | **HOLIDAY end date**: `0x0000` → **`0x0385`** (= 901 -> 9/01) | `[day][month]` as a decimal number | INFERRED (selected 09/01) |
| `0x00DB` | write 30 | `0x0000` | u16 | OBSERVED |
| `0x00DC` | write 30 | **`[flags u8][slot u8]`** — the slot selector for `0x00DD`/`0x00DE` (see the slot table below) | 2 × u8: flags = per-slot code (`04`/`03`/`0B`/`06`/`01`/`00`), slot = 1..15 | **VERIFIED** (identical in 3 captures) |
| `0x00DD` | write 30 | **Measured temperature** of the selected slot — the "Measured temperature" line of the AHD20 display (manual p. 11) | s16, **0.01 degC** (`0xEC78` = −50.00 = not connected) | **VERIFIED** (T1–T4 + TR match the display) |
| `0x00DE` | write 30 | **Requested or calculated temperature** of the selected slot — the "Requested or calculated temperature" line of the display (manual p. 11) | s16, **0.01 degC** | meaning **VERIFIED** (slot `0x0D` = room setpoint 20.50; slot `0x01` = 27.88 = the calculated stand-pipe temperature); which computed value for slots `0x02`/`0x03` OPEN |
| `0x00DF` | write 30 | **Active user-function flags**: **bit 3 (`0x0008`) = PARTY**, **bit 5 (`0x0020`) = ECO**; base `0x0600` in the June and the 01:27-02:27 captures, **`0x0001`** in the 2027-01-02 12:43 captures (midday, no function active) | u16 bitfield | **VERIFIED** for bits 3 and 5 (party: `0600→0608`, eco: `0608→0600→0620`); the `0x0600` base is **not** constant - OPEN (bits 9/10 may follow the time-program interval: night there, day here) |
| `0x00E0` | write 30 | `0x2000` → **`0x2001`** (**bit 0**) when HOLIDAY is selected | u16 bitfield | OBSERVED (holiday flag?) |
| `0x00E1` | write 30 | `0x0001` | u16 | OBSERVED / OPEN |
| `0x00E2` | write 30 | `0x0258` = 600 = **6.00 degC** — the frost / "heating off" requested temperature (equals slot `0x0D`'s `0xDE` while the heating was off) | u16, 0.01 degC | INFERRED (strong) |
| `0x00E3` | write 30 | `0x0000` | u16 | OBSERVED |
| `0x00E4` | write 30 | `0x0604` (June) · `0x0101` → **`0x0102`** between 23:28 and 01:28 (same window as the first setpoint change), stable afterwards | 2 × u8 | OBSERVED / OPEN (settings revision?) |
| `0x00E5` | write 30 | `0x001A` (June) · `0x001B` (Jan) | u16 | OBSERVED / OPEN |

### Slot map (`0x00DC` low byte → what `0x00DD` / `0x00DE` hold)

The AHD20 refreshes **one slot per write** (one write every ~1.14 s, 16 slots per sequence) →
every temperature is refreshed every **~18 s**.

| Slot | Description of content | Value format | Certainty |
| :---: | :--- | :--- | :--- |
| `0x01` | **T1** — supply / stand-pipe (leaving water), after pump R1 | `0xDD` measured / `0xDE` requested-calculated, s16 0.01 degC (flags `0x04`) | **VERIFIED** (`0xDE` = the calculated stand-pipe temperature; drops to its floor **4.00 degC** (`0x0190`) when the requested room temperature is below the room temperature) |
| `0x02` | **T2** — outdoor | `0xDD` / `0xDE`, s16 0.01 degC (flags `0x03`) | **VERIFIED** (7.60…7.90 = header T2 7.6/8); which calculated value in `0xDE` (7.20…7.40) OPEN |
| `0x03` | **T3** — heat source (boiler / heat pump) | `0xDD` / `0xDE`, s16 0.01 degC (flags `0x0B`) | **VERIFIED** (36.80…43.60 = header T3); `0xDE` also falls to the **4.00 degC** floor; which calculated value OPEN |
| `0x04` | **T4** — return pipe (optional sensor) | `0xDD` / `0xDE`, s16 0.01 degC (flags `0x06`) | **VERIFIED** (24.90…27.40 = header T4), `0xDE` = −50.00 (no calculated value) |
| `0x0D` | **TR** — room temperature (the AHD20 echoes the value it read from the RCD20, `0x00A1`) + in `0xDE` the **requested room temperature in force** | `0xDD` / `0xDE`, s16 0.01 degC (flags `0x01`) | **VERIFIED** — `0xDE`: day 20.50 / **ECO 17.00** (= `0x00D3`) / **off 6.00** (= `0x00E2`) / **party 20.50** (= the day setpoint) / 18.00 when both setpoints were 18 |
| `0x05`–`0x0C`, `0x0E` | unused | `0xEC78` = −50.00 (flags `0x00`) | OBSERVED |
| `0x0F` | always `0.00 / 0.00` (not `0xEC78`) | s16, 0.01 degC (flags `0x00`) | OBSERVED / OPEN |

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

### The slots that stay empty (`0x05`..`0x0C`, `0x0E`, `0x0F`)

All 21 `logs cmts/` captures (2027-01-01 + 2027-01-02, ~2.5 h) agree: slots `0x05`..`0x0C` and
`0x0E` always read `-50.00 / -50.00` and slot `0x0F` always `0.00 / 0.00`, all with `flags` =
`0x00` - **including `2027-01-02-01h31` ("pump off"), which did cover all 15 slots**. Nothing in
the block moved when the pump stopped, so neither the **pump state** nor the **3-way valve
position** is carried by these slots. What is left, from the manuals:

- **TA** - outdoor temperature *obtained through the bus connection* (AHD20 manual p. 11): scheme 360
  has no BUS device, so such a slot would show the `-50.00` "not connected" sentinel.
- **TQ** - heat source temperature *obtained through the bus connection* (same page), same reason.
- **RCD20 auxiliary sensor** (display code 7) and the RCD20 options **humidity** (5) and
  **air quality** (6): they only exist on the RCD20 models that have them -> `-50.00` with a plain
  RCD20.
- **T5..T22 "controller sensor"** (RCD20 display codes 12..22): this controller only has T1..T4.
- `0x0F` is the odd one: `0.00 / 0.00` instead of the `-50.00` sentinel, i.e. its "nothing" is 0 -
  candidate: a numeric status / counter / error item (OPEN).

How to tell them apart: give one of those sources a value and watch which slot starts carrying it -
a BUS device (scheme 360b) for TA/TQ, an RCD20 AUX sensor, `S1.6`/`S1.7` switched to "room sensor";
or provoke a fault (disconnect a sensor) and watch `0x0F`.

### The announced 20-register read (`0x00A0`..`0x00B3`)

The `read 20` rows of the table above are **only** read when the slave announces the settings block
in its pointer answer (`03 03 06 00 03 00 A0 00 14 3D` → master asks `03 03 00 A0 00 14 46` → 44-byte
answer `03 03 28` + 40 data bytes): right after a **setpoint change** (`01:28:23`, `01:34:31`) and
during **heating on/off switching from the RCD20** (`01:37:12`, `01:37:18`, `01:37:21`, `01:39:17`,
`02:23:54`, `02:26:09`) - i.e. when the room unit has something to convey, not in every cycle. This
block is how the **room unit drives the controller**: the AHD20 adopts the temperatures / mode / end
time / clock it reads there. `0x00A0` / `0x00A1` are also the usual 2-register read of every cycle.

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

**Pump state and 3-way valve position: NOT on the bus.** The `960F` -> `970F` change that
coincided with the valve moving `1 -> 3.9` was in fact the **clock's hour nibble** (22 h -> 23 h,
see `0x00CA`), and the *pump off* capture (`2027-01-02-01h31`) shows **no static register
change** (only the temperatures and the clock keep moving). So neither the valve position nor
the pump on/off is carried by `0x00C8`..`0x00E5` (the RCD20 likely does not display them);
no register ever holds 3.9 / 39 / 4.

### Manipulation captures (2027-01-02, `doc/logs ahd20/logs cmts/`)

Seven captures with a one-line comment describing what was done; the effect in the block:

| Capture | What was done (comment) | Effect in the block |
| :--- | :--- | :--- |
| `01h27` | *setpoint day and night 20.5 → 18* | `0x00CB` 20.50 → **18.00**, `0x00CD` 20.00 → **18.00**; slot `0x0D` `0xDE` → 18.00; `0x01`/`0x03` `0xDE` → **4.00** (floor) |
| `01h31` | *pump off* | **no static register changed** (only the temperatures and the clock keep moving) -> pump state not on the bus |
| `01h33` | *setpoint day and night 18 → 20.5* | `0x00CB` 18.00 → 20.50, `0x00CD` 18.00 → **20.50** |
| `01h36` | *day 20.5 → 18 → 20.5, **night unchanged 20.5*** | `0x00CB` 18.00 → 20.50, **`0x00CD` stays 20.50** -> `0x00CB` = day, `0x00CD` = night |
| `01h38` | *switch heating on/off from the RCD20, ends switched off* | `0x00CF`: `0100` → **`0300`** (01:37:12) → **`0000`** (01:37:19) → **`0300`** (01:37:22) |
| `01h40` | *heating off → on from the RCD20* | `0x00CF` `0300` → **`0000`** (01:39:18); slot `0x0D` `0xDE` = **6.00** (= `0x00E2` frost) while heating is off |
| `01h50` | *AHD20: Scheduled → requested day* | `0x00CF` `0000` → **`0100`** (01:48:14) |
| `02h09` | *operating mode **requested day*** | `0x00CF` = `0100` |
| `02h10` | *requested day → **Scheduled*** (AHD20) | `0x00CF` `0100` → **`0000`** |
| `02h12` | *Scheduled → **requested night*** (AHD20) | `0x00CF` `0000` → **`0200`** |
| `02h13` | *requested night → **off** (defrost only)* | `0x00CF` `0200` → **`0300`**; slot `0x0D` `0xDE` → **6.00** |
| `02h15` | *off → requested day* | `0x00CF` `0300` → **`0100`** |
| `02h16` | ***PARTY** on, end 5:15, temp 20.5* | `0x00DF` `0600` → **`0608`**; `0x00D5` `5C5C` → **`1515`**; slot `0x0D` `0xDE` = 20.50 |
| `02h17` | ***ECO**, temp 17, end 5:15* | `0x00DF` `0608` → `0600` → **`0620`**; slot `0x0D` `0xDE` → **17.00** (= `0x00D3`) |
| `02h19` | ***HOLIDAY**, temp 12, end 09/01* | `0x00DF` `0620` → `0600`; `0x00DA` `0000` → **`0385`** (9/01); `0x00E0` `2000` → **`2001`** |
| `02h21` | *day setpoint 20.5 → 21.5 **from the AHD20*** | `0x00CB` `0802` → **`0866`** (21.50); `0x00D1` stays 20.50 |
| `02h24` | *switch OFF from the RCD20 (AHD20 in requested day)* | `0x00CF` `0100` → **`0300`** |
| `02h27` | *switch ON from the RCD20* | `0x00CF` `0300` → **`0000`** (Scheduled) |

**`0x00CF` = operating mode** (mode sweep, VERIFIED): `0000` Scheduled · `0100` Requested day ·
`0200` Requested night · `0300` Off. Note: switching the heating ON from the **RCD20** always
lands in **Scheduled** — the room unit has no operating-mode selection (its 1 s ON/OFF press only
cycles heating / cooling / off / DHW; its `P1.10…P1.13` only pick what the display shows), so
*Requested day/night* can only be chosen on the **AHD20**.

- Temperatures are **16-bit signed values in 0.01 degC units** (`0xEC78` = -5000 = **-50.00 degC**
  = "not connected").
- The AHD20 writes the **whole 30-register block every cycle** (~1.14 s), refreshing **one slot
  per write** (`0x00DC`) → each temperature is refreshed every **~18 s**.
- **The block is the RCD20's display dataset.** The room unit can be programmed to display
  different items and the AHD20 hydraulic scheme decides which of T1..T4 exist, so **the content
  of the block may change** between installations/configurations: an unknown slot or an unknown
  static register must be logged, never assumed.
- The AHD20 echoes back what it read: `0x00A1` (Tr) reappears as slot `0x0D`'s value, and slot
  `0x0D`'s `0xDE` is the **requested room temperature currently in force** (it followed `0x00CB`
  day / `0x00CD` night, and dropped to 6.00 = `0x00E2` while the heating was off).
- Each block is read/written **in one Modbus transaction** (no per-register access).

## 7. Frame length / bus behaviour notes

- **Long frames exist**: the `0x10` write is **68 bytes = 139 characters** on the wire
  (~145 ms at 9600 baud) - it asks for a 30-register block, so a receiver must accumulate
  across its FIFO depth (a >120-byte read is needed for this frame).
- Modbus ASCII has no length field: the frame ends with `CR LF`; between two frames there is
  an idle gap on the line (**>= 20 ms** observed).
- **The AHD20 (master) drives the whole dialog**; the RCD20 (slave) only answers - there is no
  unsolicited traffic.
- Slave address `0x03` in every answered frame. Frames addressed to **three other slaves** appear
  just before a normal pointer poll - `0A 03 00 01 00 03 EF`, `14 03 00 01 00 03 E5` and
  `80 03 10 00 00 03 6A` (3-4 of 251 frames in June, 3 of 108 in 2027-01 - **all with a valid
  LRC**, so they are real bus frames, not a capture artefact); none was ever answered (see §8).
  In the 21 `logs cmts/` captures (2027-01-02, ~2.5 h of bus) they recur periodically -
  27 / 28 / 28 times - with a median period of **~62 s (`0x0A`)**, **~32 s (`0x14`)** and
  **~30 s (`0x80`)** (min 29 s, max 95 s): the master **is polling those addresses all the time**.
  `0x0A` and `0x14` get the *same* pointer query as `0x03` (read 3 regs at `0x0001`), `0x80` gets
  a read of 3 regs at `0x1000` (a different register layout).
- A **malformed slave answer is silently ignored**: a pointer answer sent one byte short
  (`0A 03 06 10 00 C8 00 1E F7` - byte count 6 but only 5 data bytes, the 'next function' word must be
  16 bit, `00 10`) drew no retry and no exception answer; the master simply went on with its next
  `0x03` poll (observed 2027-01-02).
- No retries, no NACK, no exception answer (`func | 0x80`) was ever seen. In particular an
  **unanswered probe is not retried immediately**: right after a `0x0A`/`0x14`/`0x80` frame the
  master goes on with the next `0x03` pointer poll (observed in the same second) and tries that
  address again at its regular cadence (30-62 s, §7 above).

### A second device answering (2027-01-02)

- An address that answers the pointer query with a **valid pointer answer is taken into the
  master's cycle at once**: from then on the master asks `0x0A` for the pointer in **every** cycle
  (~1.2-1.3 s between two consecutive `0x0A` pointer queries, measured 1.30 s then 1.20 s) instead
  of once every ~62 s. Its probe cadence is what changes: nothing had to be announced to be
  "registered".
- The master **round-robins between the slaves it has**: one announced block per device per turn -
  `0x03` pointer + block, `0x0A` pointer + block, `0x03` pointer + block, ... Both dialogs run side
  by side and stay clean (no LRC error, no missing frame, the room unit's blocks keep coming).
- **One slot per round, shared by the devices that get a write** (answered 2027-01-02): the slot
  only advances when the room unit takes a `write 0x00C8 x30` block - its pointer answers alternate
  `write 0x00C8 x30` / `read 0x00A0 x2`, so the slot moves every second exchange. A device that
  announces a write in **every** turn therefore receives each slot **twice** in a row: once in the
  round where the room unit writes, once in the round where the room unit takes its
  `read 0x00A0 x2`. Measured on `0x0A`: `04, 05, 05, 06, 06, 07, 07, ... 0F, 0F, 01, 01, ...`
  while the room unit gets each slot once. Both devices always carry the **same** slot in the same
  round (T3 in the `0x03` block at 15:30:04 and in the `0x0A` block at 15:30:04 are the same
  bytes `0F 78 / 0C F4`). One round = 16 slots: ~39 s on the room unit, 32 blocks ~40 s on `0x0A`
  (~1.25 s per block) -> every temperature is refreshed every ~40 s on both devices.
- The rest of the block is **identical for both devices** (same static registers, same
  setpoints / mode / clock) - only the slot under refresh differs.
- The master accepted a pointer answer that arrived **~10 ms** after its request (it was still
  waiting); the room unit answers in 20-40 ms, so the tolerated latency is at least 10-40 ms - the
  upper limit is still OPEN.

## 8. Open points / to confirm

1. ~~Bit rate and character format~~ - **resolved**: **9600 baud, 8N1** (§1); the receiver
   needs ~10 ms of inter-frame silence to split the frames.
2. **State / mode / functions - resolved**: `0x00CA` = clock, `0x00CB` = requested day,
   `0x00CD` = requested night, `0x00CF` = operating mode (0000 Scheduled / 0100 Requested day /
   0200 Requested night / 0300 Off), `0x00DF` bits 3/5 = PARTY/ECO, `0x00D3` = ECO temperature,
   `0x00D8` = HOLIDAY temperature (inferred), `0x00DA` = HOLIDAY end date, `0x00D5` = function
   end time, `0x00E2` = frost 6.00. **The pump on/off and the 3-way valve position are NOT in the
   block** (pump-off capture shows no change; the earlier "valve" correlation was the clock's hour
   nibble) - probably not transmitted at all.
   Still OPEN here: the **encoding of `0x00D5`** (`0x1515` then `0x1717`, §6), the **HOLIDAY flag**
   (`0x00E0` bit 0 only seen once) and the holiday temp applied to slot `0x0D` (log ended too
   early), FIREPLACE / DHW function bits, and **`0x00D1`** (20.50 in every capture -> candidate:
   the *requested PARTY temperature*; a party with 22.0 would confirm).
3. **Still unknown static registers**: `0x00C8` (222), `0x00C9` (101), `0x00E1` (1), `0x00E4`
   (0x0101 -> 0x0102), `0x00E5` (0x001B), the `0x00DF` / `0x00E0` base bits (`0x0600` at night vs
   `0x0001` midday, `0x2000`),
   the `0x00DC` slot flags, and the `0x00D5` default `0x5C5C`.
4. **`0x00DE` (requested or calculated temperature)**: meaning **VERIFIED** (manual p. 11) - the
   requested room temperature in force for slot `0x0D` (day 20.50 / ECO 17.00 / off 6.00 / party
   20.50), the calculated stand-pipe for slot `0x01`/`0x03` (floor 4.00 degC). Still OPEN:
   **which** computed value for slot `0x02` (outdoor 7.20…7.40 vs 7.60…7.90) and slot `0x03`.
   Need a capture where T2/T3 move a lot.
5. ~~`0x00CB` vs `0x00D1`~~ - **resolved**: `0x00CB` = requested **day** (follows the RCD20 *and*
   the AHD20 changes), `0x00CD` = requested **night**; `0x00D1` is not a setpoint copy (see 2/3).
6. **`0x00DC` high byte** = per-slot code (`04` T1, `03` T2, `0B` T3, `06` T4, `01` TR, `00`
   unused) - a "display item" id for the RCD20? Constant across all captures, meaning OPEN.
   Slot `0x0F` always carries `0.00 / 0.00` (not `0xEC78`) - OPEN.
7. **`0x00A0`** = constant 125 (`0x007D`) - status bitfield? firmware version?
8. **Frames to other addresses** (`0x0A`, `0x14`, `0x80`): **not artefacts** - valid LRC and a
   steady cadence (~62 s / ~32 s / ~30 s, 27-28 times each in the 2027-01-02 captures, §7). The
   master polls them continuously and never gets an answer. `0x0A`/`0x14` get the *same* pointer
   query as the room unit (`read 3 regs @ 0x0001`) -> they are devices of the same family (i.e.
   that would answer a pointer answer too); `0x80` gets `read 3 regs @ 0x1000`.
   The AHD20 manual's *Devices* menu lists the **COM devices**: room unit, **GWD** (GWD3E-050 WiFi
   module) and a **wireless outdoor temperature sensor** -> very likely the 3 addresses above
   (scheme 360 has no BUS controller, so the "BUS devices" reading is ruled out). **OPEN**: which
   address is which device, and what each would answer. **Answered 2027-01-02: a device that
   answers `0x0A` is accepted into the cycle at once (see §7 "A second device answering")** - the
   master does not need a room unit there. Which COM-device type it is taken for (room unit / GWD
   / wireless outdoor sensor) is still OPEN - not read off the AHD20 display yet.
9. **Pointer cadence**: the slave announces one of **three** operations in the captures -
   `read 0x00A0 x2` (usual), `read 0x00A0 x20` (§6, registers `0x00A0`..`0x00B3`, 8 times) and
   `write 0x00C8 x30` - so the announced count is a free choice of the slave. **Answered
   2027-01-02**: a slave that announces `write 0x00C8 x30` in every cycle gets that block written
   to it every cycle and its 6-byte acknowledge accepted (it never announced a read and the master
   never complained). OPEN: how the master reacts to a slave that announces something else, or to
   a block it did not announce.
10. **Timing tolerances**: the slave answered every request within 20-40 ms, and a pointer answer
    arriving **~10 ms** after the request was accepted (2027-01-02); the real minimum inter-frame
    gap and the upper answer timeout are still unknown.
11. Other functions (`0x06` single write, `0x04` input registers, error answers) have never been
    seen - probably not used.


