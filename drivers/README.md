# AHD20 driver

> Protocol reference (bus + protocol only, kept up to date): [`doc/ahd20Protocol.md`](../doc/ahd20Protocol.md).
> Anything learned about how the AHD20 bus works is written there.

## AHD20 messages

AHD20 messages seems to be +12V level, serial at 9600 baud 8N1.
The received frame looks like (hex)

```
3a	30	33	30	33	30	30	30	31	30	30	30	33	46	36	0d	0a						
3a	30	33	30	33	30	36	30	30	30	33	30	30	41	30	30	30	30	32	34	46	0d	0a
3a	30	33	30	33	30	30	41	30	30	30	30	32	35	38	0d	0a						
3a	30	33	30	33	30	34	30	30	37	44	30	39	42	41	42	36	0d	0a				
3a	30	33	30	33	30	30	30	31	30	30	30	33	46	36	0d	0a						
3a	30	33	30	33	30	36	30	30	31	30	30	30	43	38	30	30	31	45	46	45	0d	0a
```

This data are like MODBUS ASCII, considering

 * `3a` in ASCII is `:`, which is the typical start byte
 * Stops byte are `0d` `0a` represented by `CR` `LF` in ASCII

So data are first to be converted in ASCII:

```
    :   03  03  00  01  00  03  F6  \CR \LF
    :   03  03  06	00	03	00	A0	00	02	4F  \CR \LF
    :   03  03  00	A0	00	02	58  \CR \LF
    :   03  03  04	00	7D	09	BA	B6  \CR \LF
    :   03  03  00	01	00	03	F6  \CR \LF
    :   03  03  06	00	10	00	C8	00	1E	FE  \CR \LF   
```

Last Byte is LRC checksum (to be performed on the ASCII converted frame):
 * Sum all the bytes except start `0x03 + 0x03 + 0x00 + 0x01 + 0x00 + 0x03` = `0x0a`
 * Two's complement the byte `0x100 - 0x0a` = `0xF6`


Frame could then be decoded using Modbus standard format:

### Query message - Function code 0x03

| Start | Slave address | Function code | Data (Starting address) | Data (Number of registers) | Error check | End |
| :---: | :---: | :---: | :---: | :---: | :---: | :---: |
| Start | XX | 03 | Hi \| Lo | Hi \| Lo | XX | Stop |

---

### Response message - Function code 0x03

| Start | Slave address | Function code | Data (Number of bytes) | Data (First register) | Data (Second register) | Data (Third register) | Error check | End |
| :---: | :---: | :---: | :---: | :---: | :---: | :---: | :---: | :---: |
| Start | XX | 03 | Number of bytes | Hi \| Lo | Hi \| Lo | Hi \| Lo | XX | Stop |


### Query message - Function code 0x10

| Start | Slave address | Function code | Data (Starting address) | Data (Number of registers) | Data (Number of bytes) | Data (Preset data 1st register) | Data (Preset data 2nd register) | Error check | End |
| :---: | :---: | :---: | :---: | :---: | :---: | :---: | :---: | :---: | :---: |
| Start | XX | 10 | Hi \| Lo | Hi \| Lo | Number of bytes | Hi \| Lo | Hi \| Lo | XX | Stop |

---

### Response message - Function code 0x10

| Start | Slave address | Function code | Data (Starting address) | Data (Number of registers) | Error check | End |
| :---: | :---: | :---: | :---: | :---: | :---: | :---: |
| Start | XX | 10 | Hi \| Lo | Hi \| Lo | XX | Stop |


When the master asking the slave (ID:0x03) on register `0x0001` for `0x0003` registers, slave answer by a pointer to the next register master should ask for:
 * Slave first answer `0x0003`(next function)`0x00a0` (next start register) and `0x0002` (number of register)
 * Master ask then from register `0x00a0` for `0x0002` registers
 * After Slave answering this query, Master ask again register `0x0001` for `0x0003` registers
 * Slave answer `0x0010`(next function) `0x00c8`(next start register) and `0x001e`(number of register)
 * Master then send the function `0x0010` (write register), starting at address `0x00c8` and for `0x001e` registers

### Current decoding address

| Address | Description | Comments |
| :---: | :---: | :---: |
| 0xA0  | Unknown | - |
| 0xA1  | Ambiant T° | °C x 100 |
| 0xCB  | Target T° ?? | °C x 100 |
| 0xD1  | Target T° ?? | °C x 100 |
| 0xDC  | Counter | Incremental at each write cmd |


### To be developped


## Diagnostics

The ESP is a **parallel listener** on the AHD20 <-> RCD20 bus (the AHD20 is the Modbus master
and keeps polling the RCD20 room unit, `DriverAhd` never transmits) - so the frames show up
on their own.

`DriverAhd` logs (tag `DriverAhd`, level INFO):

| Log | Meaning |
| :--- | :--- |
| `UART1 initialized at 9600 baud` | driver constructed, UART1 + GPIO 16/17 configured |
| `UART1 RX Task started. Listening on GPIO 17... (idle RX level N)` | RX task alive; `N` = `gpio_get_level(GPIO17)` at start (**1** = idle high; `0` at boot only means a frame was on the wire at that instant) |
| `Checksum error in a frame` | a complete `:` ... CR LF frame with a bad LRC |
| `Non hex character in a frame (n chars) - ignored` | a frame whose payload is not ASCII hex |
| `UART RX timeout: discarding incomplete frame (n bytes)` | bytes arrived but no CR LF within 50 ms |
| `Frame too short (n bytes) - ignored` | a `< 2` byte frame (needs slave + LRC) |
| `<hh:mm:ss> \| 03 03 00 01 00 03 F6` (raw printf) | **a received frame, LRC included** - `CONFIG_PRINT_AHD20_PACKETS`; one buffered `printf` per frame |
| `Complete frame received (n bytes)` (VERBOSE only) | same frame, with its character count |

The 5 s `RX idle: n bytes, n frames, n LRC errors, n incomplete, RX level n` heartbeat was
**removed 2027-01-02** (`_bytesRx` / `_framesOk` / `_lrcErrors` / `_incomplete` are still
counted but no longer logged).

Expected on a healthy bus (verified 2027-01-01): the 8-frame cycle `17 / 19 / 23 / 139` characters,
i.e. `03 03 00 01 00 03 F6` -> `03 03 06 00 03 00 A0 00 02 4F` -> `03 03 00 A0 00 02 58` ->
`03 03 04 00 7D 07 E4 8E` -> `03 03 00 01 00 03 F6` -> `03 03 06 00 10 00 C8 00 1E FE` ->
`03 10 00 C8 00 1E 3C <60 bytes> <LRC>` -> `03 10 00 C8 00 1E 07` every ~1.2 s.

Data path (2027-01-02): `uart_read_bytes` into a `std::array<char, 512>` (`_data`),
ASCII -> bytes into `_bytes` **including the LRC** (`buildFrame`), then
`processFrame(const std::vector<uint8_t>& frame)`: LRC = `checkSum(frame, size-1)` vs
`frame.back()`, print, and `decodeFrame(frame)` later uses `frame[0 .. size-2]`.
The read is bounded (`pdMS_TO_TICKS(20)`) so a short count can never block the RX task.

**Note:** the IDF `uart_driver_install()` does **not** enable the framing-error
interrupt (`UART_INTR_CONFIG_FLAG` in `esp_driver_uart/src/uart.c`), so
`UART_FRAME_ERR` is never reported and a bad stop bit is silent.

Hardware (zHeat PCB), **RX node** at GPIO17: `J2` -> bridge rectifier `IC2` (RMB6S) ->
`R25` 8.2k from the rectified bus, `R26` 3.9k to GND (divider ratio **0.322**), `C12`
to GND, and the yellow LED branch `D7` + `R21` from 3V3.
Lets: the D7 branch only *sources* (it conducts when the node is below 3.3 - 1.8 =
1.5 V), so **the idle level is the bare divider** and the low level is lifted by D7:
`V_high = 0.322 x (Vbus - bridge drop)`, `V_low = (3.3 - Vf) / (1 + G(R21))` with
`G = 1/R26 + 1/R25 = 378 uS`.
TX: GPIO16 -> `R27` 6.8k -> `Q1` BC847BS (2 stages, `R28` 5.6k pull-up) open collector
sink on the same node (idle HIGH = transceiver off the bus) - identical to the working
SELTRON reference board (`GWO.kicad_sch`: 6.8k / 5.6k / BC846S). `D8` + `R24` 330R is
only a TX activity LED (~4.5 mA sink when TX is low). `scripts/ahd20_rx_filter_model.py`
models the RX node.

### Bring-up story (2027-01-01) - what was wrong and what fixed it

Bus measured **11.2 V peak-to-peak**, so the node idles at **~3.25 V** and the divider is
fine (the reference board uses 0.333, we use 0.322). The failure was **`C12` = 100 nF**:
with `R25||R26` = 2.64 k it gives **tau = 264 us = 2.5 bit times** at 9600 baud, so single
bits never reach the logic threshold. The 1 s pad timing capture showed 1042 us character
cells (9600 8N1) with non-integer run widths plus 2-5 us glitches, and an RC + threshold
fit to those cells recovers the ASCII digits (`'4'`/`'3'`) at **tau ~ 280 us** - i.e. the
fitted tau equals the `C12` RC. `D7` (R21 750R) also lifted the low level to ~1.17 V,
above the ESP32-C6 `V_IL` max of 0.825 V.

**Fix applied: `C12` 100 nF -> 1 nF (tau 2.6 us) and `R21` 750R -> 3.3 kOhm**
(`V_low` = 0.67 V, LED ~0.25 mA, still lit). Result: **108 frames, 0 LRC errors,
0 incomplete** - all 8 frame types of `doc/ahd20Protocol.md` decode. The divider was left
untouched and TX needs no change.

## Usage and Examples


