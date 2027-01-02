# Daikin P1/P2 protocol - verified reference (ETVH16S18DA9W)

Deep-reference file for the Daikin P1/P2 protocol - **lives in `doc/` since 2026-12-31** (moved out of `memory-bank/`, which is gitignored, so this file can be committed). Read it on demand before touching the driver. Owner of the code: `drivers/driverDaikin.cpp` + `drivers/include/p1p2protocol.h`.

## Trust levels used in this file
- **VERIFIED** - decoded in `DriverDaikin` with a `_pDatas->setByKey(...)` call and confirmed experimentally on the heat pump (Daikin ETVH16S18DA9W, Homebus P1/P2). Those offsets/bit positions are ground truth.
- **DECLARED** - constant / offset / bitfield struct exists in `p1p2protocol.h` but no `setByKey` uses it yet. Do not treat as confirmed.
- **OBSERVED** - only seen in the raw captures (`doc/logs Daikin/`), no decode in the driver.
- Sources of truth: `driverDaikin.cpp` (decoding), `p1p2protocol.h` (constants), `doc/logs Daikin/*` (captured bus frames), `doc/logs Daikin/logs analysis.xlsx` (the user's spreadsheet: annotated frames for packets 10/11/12/13, image reviewed 2026-12-31 - field labels are mirrored in each packet section of this file), `doc/re Daikin protocol.md` (the user's own notes - **READ-ONLY, never edit**).

## 1. Frame format

```
| 0 | 1 | 2 | 3 ............ N-2 | N-1 |
| Direction | Address | PacketType | payload | CRC |
```
- Cyclic protocol of short packets, **4..24 bytes**; observed on this system: 16 / 18 / 20 / 24 bytes. `P1P2::HEADER_SIZE = 3`.
- `frame size = 3 + payloadLen + 1` (24-byte frames -> 20 payload bytes, abs idx 3..22, CRC at 23).
- **Cycle structure** (user notes, confirmed by §8): the master sends a set of **~6 request/response pairs to the heat pump**, then **one poll of an auxiliary controller** (`00 Fx 30`); if an aux controller answers, additional request/response pairs follow. One or two auxiliary controllers are supported (this bus: `0xF0` and `0xF1` both answer) - the whole package repeats about once per second.
- Not a HBS/Homebus packet format: header (direction / address / packet type), then payload, then the CRC byte.

### Header composition (3 bytes)
| Abs idx | Field | Values |
| :--- | :--- | :--- |
| 0 | Direction (`namespace Direction`) | `0x00` REQUEST (main controller -> peripheral) · `0x40` RESPONSE (peripheral -> main controller) · `0x80` INIT (seen at boot only) |
| 1 | Address (`namespace Address`) | `0x00` `MAIN_CONTROLLER` = heat pump indoor unit · `0xFF` `DEVICE_ADDRESS` = **our address** (the broadcast frame `00 FF 3x`, answered `40 FF 3x`, §7) · `0xF0..0xFE` = the real controllers' slots (`0xF0` **and** `0xF1` answer on this bus; no constant any more - `AUX_FIRST`/`AUX_LAST` removed 2026-12-31) · `ESP32_CONTROLLER` removed earlier |
| 2 | Packet type (`namespace PacketType`) | `0x10..0x16` = basic heat-pump traffic, `0x3x` = auxiliary/external controller channel - see §3. Per the user notes other Daikin products also use `0x0X`, `0x2X` and `0x60..0xBF` ("various parameter / status communication and settings"): **none of those were seen on this bus** |

Semantics: in `00 Fx yy` the address is the addressee, in `40 Fx yy` it is the responder.

### CRC byte (last byte of the frame)
- 8-bit LFSR, generator `0xD9`, feed `0x00` (table-driven: `DriverDaikin::CRC_TABLE[256]`).
- `computeCRC(data)`: `crc = 0`; for `i = 0 .. size-2`: `crc = CRC_TABLE[(crc ^ data[i]) & 0xFF]` -> **covers header + payload, excludes the CRC byte itself**.
- `onDataReceived()` rejects the frame (error log + hexdump) when `buffer.back() != computeCRC(buffer)`.
- The user notes describe the same check as "polynomial `0x9B`, initial value `0x00`, input and results reflected" - the bit-reflected view of the same LFSR (generator `0xD9`); they warn it **may differ for other Daikin products** (only ETVH16S18DA9W traffic is verified here).

### Routing in `DriverDaikin::onDataReceived()`
- `crc check` -> optional `printPacket()` (`CONFIG_PRINT_DAIKIN_PACKETS`, **no address filter**: the `if(data[1] != 0x00) return;` guard in `printPacket()` is commented out, so everything incl. our own `40 FF 3x` echo is printed; `CONFIG_PRINT_DAIKIN_PACKETS` **off in `sdkconfig` since 2027-01-02**; the AHD20 print `CONFIG_PRINT_AHD20_PACKETS` is **on** again) -> `direction = buffer[0]`, `address = buffer[1]`, `packetType = buffer[2]`.
- `address == 0x00` -> `0x10` / `0x11` / `0x12` / `0x13` handlers (each gets `isResponse = (direction == Direction::RESPONSE)`).
- `address == Address::DEVICE_ADDRESS` (0xFF) && REQUEST && `0x30..0x3F` -> `detectAvailableAddress()` while `_address == Address::UNKNOWN`, then `onBroadcastRequest()` (answers as `40 FF 3x`, §7).
- else if `_address == Address::UNKNOWN` (discovery still running) -> `detectAvailableAddress()` (catches a `40 FF 30` = FF taken).
- everything else (F0/F1 traffic, our own `40 FF 3x` echo) is dropped once FF is confirmed.

## 2. Reading helpers (`drivers/include/p1p2protocol.h`)
- `fixedPointToFloat(buf, off)` = `buf[off] + buf[off+1] / 256.0f` -> **f8.8** signed-ish fixed point, big-endian byte pair (used by packet `0x11`).
- `integerDecToFloat(buf, off)` = `buf[off] + buf[off+1] / 10.0f` -> **integer + tenths** (0.1 degC step; added 2026-12-31, used by `0x10` `SETPOINT_TEMPERATURE`).
- `uint16FromPosition(buf, pos)` = `(buf[pos] << 8) | buf[pos+1]`, **unsigned big-endian** u16, but returns **0 when the pair is `FF FE`** (invalid marker, added 2026-12-31) - used by `0x13` flow rate.
- `byteFromPosition(buf, off)` = raw byte; `getBit(byte, bitPos)` = `(byte >> bitPos) & 1` -> **bit 0 is the LSB**.
- Offsets in `namespace OperatingPacket` / `TemperaturePacket` / `SoftTargetFlowPacket` are **payload offsets**; the real buffer index is `offset + P1P2::HEADER_SIZE` (the driver adds 3 everywhere).

### Value / temperature formats on the P1/P2 bus (user notes: "Daikin uses multiple formats")
- **Q8.8 (f8.8)**: 2 bytes big-endian, value / 256 -> packet `0x11` (all temperatures), helper `fixedPointToFloat()`. Notes' example `0x1580` = 5504 / 256 = 21.5 degC.
- **f8/8 (Daikin BCD-like)**: 1st byte = integer part, 2nd byte = decimal digit (0.1 step) -> `0x10` setpoint (`15 05` = 21.5), helper `integerDecToFloat()` (also used for the `0x13` DHW setpoint). The notes attribute this format to older Altherma/split models; on this ETVH it is what `0x10` payload 8-9 uses.
- **integer x 10 (`u16div10` / `s16div10`)**: 16-bit little-endian value in 0.1 units -> the `0x36` write parameters (`D7 00` = 215 = 21.5 degC, verified) and, per the notes, packet `0x14` (target LWT); notes' example `0x01B6` = 438 / 10 = 43.8 degC. Our `0x14` payload 15-18 values (`31 00` / `2C 00`) read better as f8/8 (49.0 / 44.0 degC) - see §6.1.
- **sfp7 (7-bit signed float)**: 1 sign bit, 4 mantissa bits, 2 exponent bits -> field-settings packets (`0x60..0x8F`, not present on this bus).

## 3. Packet types (`namespace PacketType`)

| Value | Name | Status | Driver handling |
| :--- | :--- | :--- | :--- |
| `0x10` | `OPERATING_STATUS` | **VERIFIED** | `onOperatingPacketReceived()` - heating/DHW state + ambient setpoint + actuators, **response `40 00 10` only** (§4) |
| `0x11` | `TEMPERATURES` | **VERIFIED** | `onTemperaturePacketReceived()` - 5 temperatures f8.8, **response `40 00 11` only** (§5) |
| `0x12` | `TIME_AND_STATUS` | **VERIFIED** | `onTimeAndStatusPacketReceived()` - 3-way valve position -> `valve3way`, **response `40 00 12` only** (§5.1) |
| `0x13` | `SOFT_TARGET_FLOW` | partly **VERIFIED** | `onSoftTargetFlowPacketReceived()` - water pressure + flow rate, **response `40 00 13` only** (§6) |
| `0x30` | `POLL_AUX` | OBSERVED | poll of the auxiliary controller (addr `Fx` / broadcast `0xFF`); `ESP_LOGV("Poll auxiliary controller")` for slot `0xF0`, `sendAcknowledge()` exists but is commented out; feeds the **auxiliary address discovery** (§7) |
| `0x31` | `AUX_CONTROLLER_ID_DATE_TIME` | **VERIFIED** (clock bytes, §5.2) | aux controller identity + **the master's date/time**; only the `00 FF 31` answer is built (`buildAuxAnswer()`: identity + echo of the 6 clock bytes, logged at INFO 2027-01-02); the real `F0` / `F1` frames are dropped |
| `0x32` | `UNKNOWN_32` | OBSERVED | default warn "Message sent to our device type %d - not registered" |
| `0x35` | `OUTDOOR_UNIT_NAME` | DECLARED | not implemented (per user notes: ON/OFF switch settings) |
| `0x36` | `INDOOR_UNIT_NAME` | OBSERVED | not implemented (per user notes: parameter/value pairs, 0.1 degC little-endian) |
| `0x38` | `OPERATION_CONTROL` | DECLARED | `onDedicatedPacketReceived()` -> `ESP_LOGV("OPERATION_CONTROL")` only; the 0x38 response layout (20 payload bytes: 3 power_status, 4 operating_mode, 5/9 cooling/heating setpoint, 7/11 fan speed, 16 status_flags `0x20` = power on, 20 crc) is documented here only - `struct ControlResponse` was removed from `p1p2protocol.h` 2026-12-31 (unused) |
| `0x39` | `COUNTER_ALARM` | DECLARED | not decoded |
| `0x3A` | `UNKNOWN_3A` | DECLARED | not decoded |
| `0x14` `0x15` `0x16` | (not in `PacketType`) | OBSERVED | frames on the bus (`40 00 14/15/16`, 24 B) but **no constant, no decode** - notes' field maps in §6.1 |
| `0xB8` | (not in `PacketType`) | notes only | energy counters / operating hours / compressor starts, **sent only on request** (`00 00 B8`, counter type `00..05`) - never seen on this bus (§6.1) |

## 4. Packet `0x10` OPERATING_STATUS - **VERIFIED**

- **Decoded on response only** (`40 00 10`): control mode, DHW power status, ambient setpoint and actuators are all read inside `if (isResponse)` (user change 2026-12-31). The request `00 00 10` branch is an explicit no-op ("Nothing to do, we already read what is interesting on response packet").
- **The request is a poll, not state**: `00 00 10` has `DHW_POWER_STATUS` (abs 6) = `00` while the response `40 00 10` carries `01`. Decoding both directions made `dhwOn` flip-flop and `HeatPump/dhw_mode/state` was republished on every 2 s loop tick with the unchanged payload `heat` (observed on hardware 2026-12-31). Never decode a field from the request frame.
- Length guard (response only): `buffer.size() >= OperatingPacket::DHW_MODE + 1` = **23 bytes** (real frames are 24 B).

| Field (`namespace OperatingPacket`) | Abs idx | Bits | Verified meaning | `DataKey` |
| :--- | :--- | :--- | :--- | :--- |
| `CONTROL_MODE` (payload 0) | 3 | bit 0 | 1 = heating active, 0 = off (`getBit(byteFromPosition(buffer, CONTROL_MODE), 0)`; `ControlMode` struct removed - bit1 coolingMode, bits2-7 unknown) | `heatingOn` = `"heat"` / `"off"` |
| `ZONES_STATUS` (payload 2) | 5 | not decoded (layout from the removed `ZonesMode` struct: bit0 heating, bit1 cooling, bits2-4 unknown, bit5 main, bit6 additional, bit7 dhwTank) | not decoded | - |
| `DHW_POWER_STATUS` (payload 3) | 6 | bit 0 | 1 = DHW active, 0 = off (`getBit(byteFromPosition(buffer, DHW_POWER_STATUS), 0)`; `DhwMode` struct removed - bits1-7 unknown). **Not** the 3-way valve position - see §5.1 | `dhwOn` = `"heat"` / `"off"` |
| `DHW_SETPOINT_TEMPERATURE` (payload 4) | 7-8 | - | **VERIFIED 2027-01-01**: `integerDecToFloat()` (integer + tenths) = the **user** DHW setpoint (`37 00` = 55.0) | `dhwSetpointTemperature` = `dhw_setpoint/state` (source moved here from `0x13` 2027-01-01) |
| `SETPOINT_TEMPERATURE` (payload 8) | 11-12 | - | `integerDecToFloat()` (integer + tenths) | `setpointTemperature` = `setpoint/state`; captured `14 05` -> 20.5 degC |
| `DEFROST_OP` (payload 10) | 13 | - | DECLARED, not decoded | - |
| (payload 11) | 14 | - | **OBSERVED only, not decoded**: DHW disinfection candidate - `00` in every 12-30 capture, `01` in **both** 2027-01-01 captures; unused in `p1p2protocol.h` (see the open note below) | - |
| `ERROR_CODE` (payload 12..14) | 15..17 | 3 bytes | DECLARED, not decoded | `errorCode` (never written) |
| `ACTUATORS` (payload 18) | 21 | bit0 compressor, bit1 backup1, bit2 unknown1, bit3 circulator, bit4 unknown2, bit5 backup2, bits6-7 unknown3 | response only; byte `std::bit_cast` into `struct ActuatorsStatus` | `compressor`, `backupHeater1`, `circulator`, `backupHeater2` |
| `DHW_MODE` (payload 19) | 22 | - | DECLARED, not decoded; drives the length guard | - |

Captured frame (24 B):
```
40 00 10 01 80 81 01 37 00 14 00 14 05 1A 00 00 00 00 00 00 40 00 00 D8
abs 3 = 0x01 -> bit0 = 1 -> heating on
abs 6 = 0x01 -> bit0 = 1 -> DHW on
abs 11-12 = 14 05 -> 20 + 5/10 = 20.5 degC (setpoint, integerDecToFloat)
abs 21 = 0x00 -> compressor/circulator/backup1/backup2 all off
```
(DHW off shows `00` at payload 3 -> abs 6; the request `00 00 10` has the same layout but is not decoded.)

- `ActuatorsStatus` bit-fields are `uint8_t`: they must be `static_cast<bool>()` before `setByKey()` - a raw bit-field promotes to `int` and hits the empty `IData::setValue(const int&)` stub, so the actuators silently stayed OFF until 2026-12-31. Byte 21 = `0x09` = bit0 compressor + bit3 circulator ON.

### `0x10` - spreadsheet annotations (`doc/logs Daikin/logs analysis.xlsx`, image 2026-12-31)
| Spreadsheet label | Payload byte(s) | Cross-check |
| :--- | :--- | :--- |
| "Mode heat" | 0 | `CONTROL_MODE` bit 0 (`01` = heating on) - matches |
| "Mode DHW" | 2 | this is our `ZONES_STATUS` byte: `21` = main zone (bit5) + heating (bit0), `81` = dhwTank (bit7) + heating - label kept as-is, the bits above are the verified meaning |
| "set point (1st byte integer)" / "2n byte Decimal one digit" | 8-9 | `SETPOINT_TEMPERATURE` - `15 00` = 21.0, `15 05` = 21.5 (`integerDecToFloat`) - matches |
| "17 defrost" (also the user notes: **bit 1**) | **17** | **conflicts with the declared `DEFROST_OP` = payload 10** (abs 13): the spreadsheet / notes point at payload 17 bit 1 -> test this one first for `operationMode` |
| "18 compressor / circ pump" + "Byte 18: 0 Compressor, 1 Backup 1, 3 Circ pump, 5 Backup 2" (bits 2/4/6/7 unnamed) | 18 | `ACTUATORS` / `ActuatorsStatus` - matches exactly |
- The request `00 00 10` row in the spreadsheet places the same "set point (1st byte integer / 2nd byte decimal)" on payload **7-8** (`15 00` = 21) - the request layout differs from the response (as per the user notes: request setpoint bytes 7-8) and is not decoded by the driver.

### `0x10` - merged from the user notes (`doc/re Daikin protocol.md`, translated)
- Notes' example ("Exemple B", hybrid model): `40 00 10 01 00 A1 01 30 00 0F 00 15 00 1A 00 00 00 00 00 00 09 04 [CRC]`
  - payload 0 `01` -> bit0 = 1 heating active -> our `CONTROL_MODE` bit 0 - matches
  - payload 2 `A1` -> DHW tank enabled (bit7), main zone active (bit5), heating mode (bit0) -> our `ZONES_STATUS` (bit7 = dhwTank, bit5 = main zone, bit0 = heating) - matches
  - payload 4 `30` -> DHW setpoint `0x30` = 48 degC -> our `DHW_SETPOINT_TEMPERATURE` (payload 4-5, `integerDecToFloat`; `37 00` = 55.0 in our captures)
  - payload 8 `15` -> ambient setpoint `0x15` = 21 degC -> our `SETPOINT_TEMPERATURE` payload 8-9 (`15 00` = 21.0) - matches
  - payload 12-14 `00 00 00` -> active error code (`00` = none) -> our `ERROR_CODE` - matches
  - **payload 17 bit 1 = defrost in progress** -> same hint as the spreadsheet annotation "17 defrost"; our declared `DEFROST_OP` (payload 10) is constant `1A` in every capture
  - payload 18 `09` = `0000 1001` -> bit3 circulator on, bit1 backup heater off, bit0 compressor on -> our `ACTUATORS` - matches
  - payload 19 `04` -> not explained by the notes (our captures carry `00`; `DHW_MODE` is declared there)
- Request layout per the notes (their numbering is **1-based** in this row): room setpoint f8/8 at "octets 7-8" = **payload 6-7** (`15 00` = 21.0 in our captures) and DHW setpoint at "octet 18" = **payload 17** (`37` = 55 in our captures, read as a single byte). The response numbering in the notes is 0-based.
- Notes' remark: "sometimes a packet from the heat pump is a response, other times a request (`40 00 10` or `00 00 10`), no clue why the direction changes" -> resolved here: `00 00 10` is the master's **poll** and its payload is not the state (§4 above); only `40 00 10` carries the state.
- Notes: "switching DHW off gives `40 00 10 | XX XX XX 00 ...`, on gives `... 01 ...`" -> that is payload 3 bit 0 (`DHW_POWER_STATUS` -> `dhwOn`), confirmed on hardware 2026-12-31.

### `0x10` payload 11 (abs 14) - DHW disinfection: **observed, open, not implemented**

The pump display has a "disinfection running" field, but no byte/bit could be confirmed on the bus yet - the only candidate is `0x10` payload 11 (abs 14) bit 0. Raw observations (every frame CRC-checked against `CRC_TABLE`):

| Field | 12-30 captures | 2027-01-01 01:03 (pump heating the tank) | 2027-01-01 01:55 (tank at 60.6 degC, back to heating) |
| :--- | :--- | :--- | :--- |
| `0x10` abs 14 / p11 bit 0 | `00` | `01` | `01` |
| `0x10` abs 21 / p18 `ACTUATORS` | `00` | `09` compressor + circulator | `08` circulator only |
| `0x10` abs 7-8 / p4-5 (user DHW setpoint) | `37 00` = 55.0 | `37 00` = 55.0 | `37 00` = 55.0 |
| `0x13` abs 3-4 / p0-1 (applied DHW target) | `37 00` = 55.0 | `3C 00` = 60.0 | `3C 00` = 60.0 |
| `0x12` abs 12 / p9 (valve) | `00` HEAT | `80` DHW | `00` HEAT |
| `0x12` abs 15 / p12 bit 7 (DHW heating) | `00` | `01` | `00` |
| `0x11` abs 5-6 (DHW tank) | ~44.8 | 44.69 | `3C 9C` = 60.61 |

- The disinfection is **timer-scheduled on the pump** (no setpoint was changed by hand) and pump-internal: the 01:55 capture (which also logs the `F0` / `F1` / `FF` traffic) has **no `0x35` write dialog** and no `0x36` entry for `0x0003` / `0x0004`.
- `0x13` p0-1 went 55.0 -> 60.0 by itself and stays there: it is the DHW target the pump **currently applies** (boosted above the user setpoint in `0x10` p4-5, which stays 55.0) -> `dhwTargetTemperature` shows the boost, `dhwSetpointTemperature` keeps the user value.
- An exhaustive bitwise diff of the 01:03 log against the 01:55 log and against all 136 cycles on disk leaves **no other candidate**: every other difference is a DHW-production consequence (compressor, valve, pressure/flow, temperatures, `0x16` current/power). `0x12` p12 bit 7 is **not** disinfection: `logs analysis.xlsx` shows it set as soon as the DHW is heating.
- **Open**: abs 14 = `01` in *both* 01-01 captures. Either it marks the disinfection being **active** (the 01:55 capture was still inside the operation: the tank was held at 60 degC and the valve had only returned to heating because the tank had reached temperature) or it marks the function being **enabled / scheduled**. Decisive capture: any moment the pump display shows disinfection **not** running - then abs 14 should be `00` and `0x13` p0-1 back to `37 00` (55.0); if abs 14 stays `01`, the only usable marker is `0x13` p0-1 != `0x10` p4-5.
- **Not implemented** (removed 2027-01-01): no `DataKey`, no HA entity, and `OperatingPacket::DISINFECTION_MODE` was dropped from `p1p2protocol.h`.

## 5. Packet `0x11` TEMPERATURES - **VERIFIED**

Encoding = **f8.8** (`fixedPointToFloat`, 2 bytes: integer part + second byte / 256), e.g. `14 E6` = 20 + 230/256 = **20.898 degC**.

### Response `40 00 11` (24 B, payload abs 3..22) - length guard `>= ROOM_TEMP_OFFSET + 2` = 17 B
| Field (`namespace TemperaturePacket`) | Abs idx | `DataKey` | Sample (`40 00 11 16 20 2C D0 07 D8 16 80 15 F0 0E 00 14 E6 07 D9 ...`) |
| :--- | :--- | :--- | :--- |
| `LWT_TEMP_OFFSET` (payload 0) | 3-4 | `leavingTemperature` | `16 20` -> 22.125 degC |
| `DWT_TEMP_OFFSET` (payload 2) | 5-6 | `dhwCurrentTemperature` | `2C D0` -> 44.8125 degC |
| `OUTDOOR_TEMP_OFFSET` (payload 4) | 7-8 | `outdoorTemperature` | `07 D8` -> 7.84 degC |
| `RWT_TEMP_OFFSET` (payload 6) | 9-10 | `returnTemperature` | `16 80` -> 22.5 degC |
| refrigerant temp (payload 8-9) | 11-12 | OBSERVED only, not decoded | `15 F0` -> 21.94 degC (also `29 E4` -> 41.89, `29 64` -> 41.39) |
| (unknown, payload 10) | 13 | OBSERVED only | `0E` / `1C` (= 28) / `23` (= 35, the spreadsheet prints "35" next to it) |
| (unknown, payload 11) | 14 | OBSERVED only | `00` / `80` / `15` |
| `ROOM_TEMP_OFFSET` (payload 12) | 15-16 | `roomTemperature` | `14 E6` -> 20.898 degC |
| outside stabilized temp (payload 14-15) | 17-18 | OBSERVED only, not decoded | `07 D9` -> 7.848 degC (also `07 4F` = 7.309, `07 35` = 7.207, `05 1F` = 5.121) |
| padding (payload 16..19) | 19-22 | - | `00 00 00 00` |

### `0x11` - spreadsheet annotations (`doc/logs Daikin/logs analysis.xlsx`, image 2026-12-31)

| Spreadsheet label | Payload byte(s) | Values shown (must all be f8.8) |
| :--- | :--- | :--- |
| "Leaving water temp" | 0-1 | `1E F8` = 30.9688 (row 2: `29 64` = 41.3906) |
| "DHW tank temp" | 2-3 | `2A 90` = 42.5625 (row 2: `34 30` = 52.1875) |
| "Outside sensor temp" | 4-5 | `07 5E` = 7.36719 (row 2: `07 34` = 7.2031) |
| "Return water temp" | 6-7 | `16 80` = 22.5 (row 2: `24 00` = 36.0) |
| "Output backup heater" | 8 | `01` in row 1 - see the offset warning below |
| "Refrigerant temp" | 9-10 | `1F 38` = 31.2188 in row 1; row 2 (`29 64` = 41.3906) only fits **8-9** |
| "Room Temp" | 12-13 | `14 98` = 20.5938 (row 2: `16 4C` = 22.2969) |
| "Outside stabilized Temp" | 14-15 | `07 4F` = 7.30859 (row 2: `07 35` = 7.20703) |

- **Offset warning**: the two spreadsheet rows disagree by one byte on the backup-heater / refrigerant pair. Row 1 has `01` at payload 8 and 31.2188 at 9-10; row 2 and all our own captures put a plausible f8.8 refrigerant value at **8-9** (`29 E4` = 41.89 in the 22:49 frames, `29 64` = 41.39 in row 2) and an integer at 10 (`1C` = 28, `23` = 35). Treat refrigerant = payload 8-9 (row 1 is shifted by one byte) and keep payload 10 as an unknown small int.
- Row 2 sample (CRC-verified): `40 00 11 29 64 34 30 07 34 24 00 29 64 23 00 16 4C 07 35 00 00 00 00 8D`.
- Spreadsheet row 1 labels `1E F8 2A 90 07 5E 16 80 01 1F 38 15 14 98 07 4F` - all 7 annotated temperatures check out as f8.8; the trailing bytes + CRC of that row could not be reproduced exactly (transcription), the field mapping is unaffected.

### `0x11` - merged from the user notes (`doc/re Daikin protocol.md`, translated)
- Notes' example ("Exemple A"): `40 00 11 23 80 30 00 08 40 1E 00 00 00 1A 80 15 00 08 40 00 00 00 00 [CRC]` -> LWT `23 80` = 35.5 degC, DHW tank `30 00` = 48.0, outdoor `08 40` = 8.25, RWT `1E 00` = 30.0, "refrigerant" `1A 80` = 26.5 (the notes place it at **payload 10-11**), room `15 00` = 21.0 (payload 12-13) - all agree with this table except the refrigerant offset (their payload 8-9 is `00 00`).
- So the notes put the refrigerant at payload 10-11, the spreadsheet row 2 and our captures at payload **8-9** -> keep 8-9 (see the offset warning above); the 8-9 / 10-11 pair stays an open point (§10 item 11).
- Request `00 00 11`: the notes say it carries **only the room temperature** (f8.8, payload 0-1) followed by zeros -> our captures `00 00 11 15 66 00 00 00 04 00 ...` = `15 66` = 21.4 degC at payload 0-1 ✓. That is exactly `REQ_ROOM_TEMP_OFFSET`, which the driver decoded until 2026-12-31 (removed: the response carries the same value). The `04` at payload 4 in the 23:02-03 DHW capture is unexplained.
- Notes: the response holds "8 temperature probes f8.8 over 16 bytes + 4 zero bytes" -> payload 0-15 + `00 00 00 00` padding (payload 16-19) ✓.

### Request `00 00 11`
- **Ignored** (no-op branch): the former `REQ_ROOM_TEMP_OFFSET` decode (room temperature at abs 3-4, f8.8, guard `>= 5 B`) was removed on 2026-12-31 - all temperatures now come from the `40 00 11` response.
- `TemperaturePacket::REQ_ROOM_TEMP_OFFSET` is still declared in `p1p2protocol.h` but **no longer used**.

## 5.1 Packet `0x12` TIME_AND_STATUS - **VERIFIED** (3-way valve position)

- Added 2026-12-31 (user, commit `2b6fab8` "3-way valve operational"): `PacketType::TIME_AND_STATUS = 0x12`, `namespace TimeAndStatusPacket { VALVE_3_WAY = 9 + P1P2::HEADER_SIZE }` = **abs 12**; handler `onTimeAndStatusPacketReceived()` - **response `40 00 12` only** (the `00 00 12` request is an explicit no-op), length guard `buffer.size() >= VALVE_3_WAY + 2` = 14 B (real frames 24 B).
- Decode: `getBit(byteFromPosition(buffer, VALVE_3_WAY), 7) ? "DHW" : "HEAT"` -> `DataKey::valve3way` = topic `valve/state` (`Data<std::string>`, min interval 0, seeded `"HEAT"` in `defaultState()`); HA `sensor` `3_way_valve` (`heat_pump_01_3way_valve`, `device_class: enum`, `options: ["DHW","HEAT"]`, `mdi:call-split`).

| Field | Abs idx (payload) | Meaning | `DataKey` |
| :--- | :--- | :--- | :--- |
| `VALVE_3_WAY` | 12 (payload 9) bit 7 (`0x80`) | **1 = 3-way valve on the DHW tank, 0 = on the heating circuit** | `valve3way` (`"DHW"` / `"HEAT"`) |
| (not decoded) | 13 (payload 10) bit 0 (`0x01`) | **not a valve bit** - "space-heating circuit circulating" = circulator (`0x10` payload 18 / abs 21 bit 3) **AND** valve on HEAT: `01` with the circulator running and the valve at `00`, `00` whenever the valve is at `80` (DHW) even with the circulator running (2027-01-01 captures, see table) | - |

Evidence (every frame CRC-checked against `CRC_TABLE`):

| Capture | `0x10` p18 (abs 21) | `0x12` p9 | `0x12` p10 |
| :--- | :--- | :--- | :--- |
| 23:01 heating (pump stopped) | `08` circulator | `00` | `01` |
| 23:02-03 DHW (pump stopped) | `00` | **`80`** | `00` |
| 22:49 valve forced to DHW 19.289 -> 29.775, back to heating 31.913 | `00` during the window (was `08`) | **`80`** -> `00` | `00` -> `01` |
| `doc/logs Daikin/2026-12-30 *` + `doc/logs Daikin/restartLog.txt` (136 cycles on disk) | `00` | `00` | `00` |
| 2027-01-01 01:03 (pump producing DHW: compressor + circulator) | `09` compressor + circulator | `80` | `00` |
| 2027-01-01 01:55 back to heating (compressor stopped) | `08` circulator | `00` | `01` |

- `p10 bit0` is **not** the heating mode, and (2027-01-01) **not** a plain circulator mirror either: 22:49 heating mode off (`0x10` p0 = `00`) but circulator on -> `01`; 12-30 heating mode on (`p0 = 01`) but circulator off -> `00`; **2027-01-01 circulator ON (`0x10` abs 21 = `09`) with the valve at `80` (DHW) -> `00`**; 01:55 circulator ON (`08`) + valve `00` -> `01`. So bit0 = "space-heating circuit circulating" (circulator AND valve on HEAT). Arnold Niessen's `0x12` table calls that flag byte's bit0 "heat pump?", which fits "hydronic circuit in operation". Left undecoded (it duplicates `actuators.circulator` + `valve3way`).
- Frames: heating `40 00 12 40 00 00 C8 00 00 00 00 FE 00 01 7F 01 04 00 00 00 00 00 00 56`; DHW `40 00 12 40 00 00 C8 00 00 00 00 FE 80 00 7F 01 04 00 00 00 00 00 00 4B`. Only bits 7 of p9 and 0 of p10 were ever seen toggling; p0 `40`, p3 `C8`, p8 `FE`, p11 `7F`, p13 `04` are constant in our captures, p12 bit 7 = `01` -> `81` = **DHW heating in progress** (2027-01-01, checked against `logs analysis.xlsx`), no further field identified.
- The `00 00 12` **request** = the clock (spreadsheet labels, image 2026-12-31): payload 0 "pulse" (hour pulse), 1 "dweek" (day of week), 2 "Hour", 3 "min", 4 year (labelled "Y-16-2022" = budulinek's "16 = 2022"; our 2026 captures show `1A`, i.e. year = 2000 + byte), 5 "Month", 6 "Day of the Month"; payload 12-13 = restart-process flags; it never carries the valve state. **Confirmed 2027-01-02** with the 3 request frames in `restartLog.txt`: the clock agrees with the `0x31` frames (§5.2), `dow` 0 = Monday, payload 1..6 only (no seconds).
- **Spreadsheet confirmation**: the image marks the response's "3-way valve" on **Byte 9 / Bit 7** (`80`) - exactly the bit the driver decodes. Its sample `40 00 12 40 00 00 C8 00 00 00 00 FE 80 00 7F 81 04 00 00 00 00 00 00 F2` (CRC OK) also shows payload 12 = `81` where our 22:49 / 23:01 captures have `01` (payload 13 = `04` in both) - payload 12 bit 7 = **DHW heating in progress** (see above).
- User notes (translated): response byte 0-1 = `40 40`, "operating mode" = byte 12, flag `04` = byte 13; request = day of week (1), hour (2), min (3), year (4), month (5), day (6), restart indicator (12). On our unit payload 0-1 = `40 00` (not `40 40`), payload 12 = `01` (spreadsheet sample `81`), payload 13 = `04` ✓ - the notes' model differs on bytes 0-1 and 12.
- **Not** the valve (checked and rejected): `0x10` payload 3 (`DHW_POWER_STATUS`) - bits 4/0 are named "status 3-way valve (SHC/tank)" / "(off/on)" in Arnold Niessen's EHYHB doc, but on this ETVH the byte stays `00` while the valve moves (bit0 only follows the DHW on/off switch); `0x10` payload 17 (`0x40`) follows the DHW switch; `0x10` payload 18 bit 3 = circulator; `0x14` payload 15-18 (target LWT) toggles back while `0x12` stays `80`; `0x13` flow -> `FF FE` and pressure drop are consequences of the stopped pump.
- Consequence: the valve field is a **single boolean** -> only 2 states (`DHW` / `HEAT`); "idle / unknown" cannot be distinguished (`p9 bit7 = 0` just means "not DHW").

## 5.2 Packet `0x31` AUX_CONTROLLER_ID_DATE_TIME - **VERIFIED** (the master's clock)

On the bus **every cycle** as a 16-byte frame on the aux-controller channel (`00 F0 31` / `00 F1 31` request, `40 F0 31` / `40 F1 31` answer) - 12 payload bytes. **Payload 6..11 (abs 9..14) = `YY MM DD HH MM SS`**, one byte per field, plain binary (not BCD), year = `2000 + byte`.

| Field (`namespace DateTimePacket`) | Abs idx (payload) | Sample | Meaning |
| :--- | :--- | :--- | :--- |
| `YEAR` | 9 (6) | `1A` | 20YY -> `1A` = 2026 |
| `MONTH` | 10 (7) | `0C` | 1..12 |
| `DAY` | 11 (8) | `1E` | 1..31 |
| `HOUR` | 12 (9) | `16` | 0..23 |
| `MINUTE` | 13 (10) | `06` | 0..59 |
| `SECOND` | 14 (11) | `2F` | 0..59 |
| — | 3..5 (0..2) | `00 00 00` | constant, **not decoded** (Arnold's table: "?") |
| (payload 3) | 6 (3) | F0 `08` / F1 `01` / master `08`-`09` | **LCD backlight status exchange** (Arnold's label) - not an echo, see below |
| (payload 4) | 7 (4) | master `A0` / F0 `B4` / F1 `00` | **user/installer mode exchange** (Arnold's label) |
| (payload 5) | 8 (5) | F0 `40` / F1 `00` | bit 6 (`0x40`) = **hourly pulse**, bit 2 (`0x04`) = **missing F0 reply** (Arnold's labels), other bits ? |

- Frames: `40 F0 31 00 00 00 08 B4 40 1A 0C 1E 16 06 2F 46` (logged 2026-12-30 22:07:23) and `00 F1 31 00 00 00 01 A0 00 1A 0C 1E 16 26 36 C9` (22:39:31); F1's own answer `40 F1 31 00 00 00 01 00 00 1A 0C 1E 16 06 2D 2E` (22:07:21) carries the same bytes.
- **The request holds the clock and the answer echoes it byte for byte** (`00 Fx 31` == `40 Fx 31`, same second) - the master (`0x00`) is the single clock source on this bus, `F0` / `F1` add no time of their own. Our emulation on `0xFF` does the same: `buildAuxAnswer()` returns `00 00 00 01 00 00` + the 6 request bytes (`buffer[9..14]`), never a clock of its own.
- **Verified over all 276 `0x31` frames in `doc/logs Daikin/`** (2026-12-30 22:07 -> 2026-12-31 16:41): the decoded stamp is always **36.0-37.0 s (median 36.4 s) behind** the logger timestamp. A constant lag is only possible with all 6 fields right, so the **seconds byte (abs 14) is confirmed** and **the pump clock runs ~36 s behind real time** (the ESP SNTP clock is the reference) - not a jitter or a wrong field. Examples: `1A 0C 1E 16 06 2D` = 2026-12-30 22:06:45 at log time 22:07:21; `1A 0C 1F 10 28 1F` = 2026-12-31 16:40:31 at log time 16:41:07.
- Second clock carrier, the `00 00 12` **request** (§5.1): payload 1..6 = day of week, hour, minute, year, month, day - **the same clock without seconds**. `00 00 12 00 03 10 28 1A 0C 1F 19 00 C8 00 00 14 ...` (logged 2026-12-31 16:41:06.586) = dow `03`, 16:40, 2026-12-31 -> agrees with the `0x31` clock read in the same second. `dow 03` on a Thursday -> **0 = Monday ... 6 = Sunday** (INFERRED: a single sample day).
- **Payload 3..5 = the control bytes** (labels from **Arnold Niessen**, `P1P2MQTT` doc `doc/LogicalFormat/Daikin-protocol-EHYHBX08AAV3.md`, "Packet type 31 - auxiliary controller ID, date, time" - his byte numbering is the same as ours, bytes 6..11 = date/time). Observed matrix, all 276 `0x31` frames of `doc/logs Daikin/` (2026-12-30 22:07 -> 2026-12-31 16:41, i.e. hours 22, 23 and 16):

| Frame | byte 3 backlight | byte 4 user/installer | byte 5 |
| :--- | :--- | :--- | :--- |
| `00 F0 31` master -> F0 (3 frames) | `08` (1x), `09` (2x) | `A0` | `40` |
| `40 F0 31` F0 answer (132) | `08` | `B4` | `40` |
| `00 F1 31` master -> F1 (114) | `01` (113x), `00` (1x) | `A0` | `00` (113x), `40` (1x) |
| `40 F1 31` F1 answer (27) | `01` (26x), `00` (1x) | `00` | `00` (always) |
| `00 FF 31` master -> us (§7 trace) | `00` then `01` | `A0` | `00` |
| `40 FF 31` our answer (`buildAuxAnswer`) | `01` | `00` | `00` |

- **They are NOT an echo** (unlike the clock): `00 F0 31 ... 09 A0 40` (16:41:24.938) is answered `40 F0 31 ... 08 B4 40` (same byte is `09` only in the master's request), and `00 F1 31 ... 00 A0 40` (16:41:19.600) is answered `40 F1 31 ... 00 00 00` - the pulse bit is cleared by F1. Each side reports its **own** value.
- **"Exchange" fits the master's behaviour**: after our first `40 FF 31 00 00 00 01 00 00 ...` the master's own `00 FF 31` request changed from `00 00 00 00 A0 00` to `00 00 00 01 A0 00` (§7 hardware chronology) - it copies the controller's byte 3 back. So byte 3 (and probably 4/5) is "here is my state, send me yours".
- **byte 5 bit 6 "hourly pulse" - NOT confirmed**: on this bus it is a *static* per-controller flag, not a pulse - F0 carries `40` in the master's request **and** in F0's answer across all 132 frames spanning ~18 h (hours 16, 22, 23), F1 carries `00` in 113/114 frames. The only exception is that single master->F1 request with `40` at 16:41:19.600, at the **start of the restart dialog** (work-list `00 F1 30 01 01 00 00 0A 03 ...`, no steady `01 00 00 00 00 01 ...`), which F1 does not echo. A "pulse" that lasts less than a frame would need a capture across an hour boundary (none of the captures crosses `:00`).
- **byte 5 bit 2 "missing F0 reply detected" - never set** in any of the 276 frames, which is consistent (F0 always answers in our logs) but therefore not positively verified.
- **byte 4 "user/installer mode exchange"**: the master's value is `A0` in *every* request (F0, F1, FF), the answers differ per controller (F0 `B4`, F1 `00`) and never changed during the captures - nobody entered installer mode on a controller while logging. Meaning of the individual bits unknown.
- **byte 3 "LCD backlight status"**: F0 `08`, F1 `01`, our emulation `01` (F1 flavour, accepted by the master for hours). The master's byte 3 to F0 went `08` -> `09` (bit 0) between 16:41:07 and 16:41:24 and to F1 `01` -> `00` at 16:41:19; the master's own value is not a copy of the answer (F0 answered `08` right after the `09` request). Needs a stimulus on the controller to be pinned down.
- **Open**: which bit of byte 3 is the backlight, the meaning of byte 4's bits/nibbles, whether the hourly pulse ever appears as a real pulse, bytes 0..2.
- Firmware: this clock is the **device time source** (since 2027-01-02 - there is no NTP/SNTP any more): `DriverDaikin::onMasterClock()` stores payload 6..11 (valid as soon as the year is > 2000; a year byte of `00` = no date yet), `Main::syncClockFromDaikin()` converts it with `CONFIG_TIMEZONE` (`mktime`, `tm_isdst = -1`) and calls `settimeofday()` as soon as the clock is valid after boot, then once a day (`PeriodicSoftTask`, 24 h). Each sync logs one INFO line (`Clock synchronized on the Daikin master clock: ...`); **no per-frame log**, nothing on MQTT, no `DataKey`, the 6 bytes are still echoed in our `40 FF 31` answer unchanged. Consequence: every `gettimeofday()`/`time()` stamp in the firmware (e.g. `printPacket()`, `DriverAhd::printVectorInline()`) is **Daikin time**, ~36 s behind real time. Payload 3..5 are **not decoded and not logged**: the real `F0` / `F1` `0x31` frames are dropped by the router as before (a temporary F0/F1 control-byte watch was added 2027-01-02 and **removed the same day**). Our own answer keeps the F1 flavour `01 00 00`.
- **Open**: the 6 identity bytes (payload 0..5); `00 00 12` payload 0 ("pulse", `00`), 7 (`19`), 9 (`C8` = 200) and 12/13 (they change during the boot dialog: `00 14` -> `40 04` -> `40 34`, restart-process flags).
- Not implemented: nothing publishes the clock, and the `00 00 12` request is a no-op in `onTimeAndStatusPacketReceived()` (`isResponse == false`).

## 6. Packet `0x13` SOFT_TARGET_FLOW - partly **VERIFIED**

Response `40 00 13` only (request `00 00 13` decodes nothing). Length guard `>= FLOWRATE_OFFSET + 2` = 13 B.

| Field (`namespace SoftTargetFlowPacket`) | Abs idx | Decoding (VERIFIED in code) | `DataKey` | Sample `40 00 13 37 00 05 50 80 80 0A 80 FF FE 95 D8 31 92 00 00 10 00 20 10 BB` |
| :--- | :--- | :--- | :--- | :--- |
| "DHW setpoint" (payload 0) + "Decimal of DHW setpoint ?" (payload 1) | 3-4 | `integerDecToFloat()` (integer + tenths) - the DHW target the pump **currently applies**: `37 00` = 55.0 normally, `3C 00` = 60.0 when the pump boosts it above the user setpoint (`0x10` p4-5, 2027-01-01) | `dhwTargetTemperature` = `dhw_target/state` (until 2027-01-01 `dhwSetpointTemperature`) | `37 00` -> 55.0 degC |
| `WATER_PRESSURE_OFFSET` (payload 6) - "Water pressure uint8 /10" | 9 | 1 byte, `/ 10.0f` | `waterPressure` | `0A` -> 10 / 10 = **1.0 bar**, `0D` -> 1.3 bar |
| `FLOWRATE_OFFSET` (payload 8) - "Circulator flow" (payload 8) + "Unit16 / 10" (payload 9) | 11-12 | `uint16FromPosition()` (BE) `/ 10.0f` | `flowrate` | `FF FE` = invalid marker -> `uint16FromPosition()` returns 0 -> **0.00** (pump idle, since 2026-12-31); `01 6B` -> 36.3, `01 A1` -> 41.7. Notes: **flow in 0.1 L/min, signed 16-bit** (`s16div10`) - our decode is unsigned (§10 item 1) |
| (unannotated: payload 2-5, payload 7) | 5-8, 10 | OBSERVED only | - | `05 50 80 80`, `80` |
| UI / UE software versions (payload 10-13) | 13-16 | OBSERVED only | - | `95 D8 31 92` |
| EHV (payload 14-15) | 17-18 | OBSERVED only | - | `00 00` |
| (unannotated: payload 16-19) | 19-22 | OBSERVED only | - | `10 00 20 10` |

- Spreadsheet labels (image 2026-12-31): payload 0 "DHW setpoint", 1 "Decimal of DHW setpoint ?", 6 "Water pressure uint8 /10", 8 "Circulator flow", 9 "Unit16 / 10" -> the flow is the u16 at payload 8-9, as decoded. Its sample (CRC OK): `40 00 13 37 00 05 52 80 80 0D 80 01 A1 95 D8 31 92 00 00 10 00 20 10 4C` -> pressure `0D` = 1.3 bar, flow `01 A1` = 417 -> 41.7.

- Notes (translated): request `00 00 13` is 3 payload bytes on their model ("ABS/WD mode at byte 2") -> our request payload 2 = `50`; response `40 00 13`: DHW setpoint (0-1), flow `s16div10` (8-9), UI/UE software versions (10-13) + 2 EHV bytes (14-15).
- Frame sizes are model-dependent: the notes give 7 B request / 20 B response for the hybrid, on our ETVH **both are 24 B** (20 payload bytes) -> the driver's length guards are the reference.

## 6.1 Packets not decoded yet: `0x14` / `0x15` / `0x16` / `0xB8` (user notes merged + our observations)

`0x14`, `0x15`, `0x16` are on the bus every cycle as 24-byte frames (no `PacketType` constant, no decode); `0xB8` was never seen. Payload offsets are 0-based.

| Packet | Notes' layout (translated) | Our captures |
| :--- | :--- | :--- |
| `0x14` "water-law setpoints" | request 15 B: heating/cooling LWT setpoints `f8/8` (0-7), deviations `s-abs4` (8-11); response = **exact echo of the 15 request bytes** (0-14) + computed target LWT zone 1 (15-16) and zone 2 (17-18) in "0.1 degC" | request `00 00 14 19 00 14 00 19 00 14 00 00 ...`: payload 0-7 = `19 00 14 00 19 00 14 00` = 25.0 / 20.0 / 25.0 / 20.0 as f8/8 (heat / cool pair). Response `40 00 14 19 00 14 00 19 00 14 00 00 00 00 00 00 00 00 31 00 2C 00 02 D7`: **echo confirmed** on payload 0-14, then 15-16 = `31 00`, 17-18 = `2C 00`, 19 = `02`. As **f8/8 that is 49.0 degC (zone 1) / 44.0 degC (zone 2)** - plausible target LWTs; as `u16div10` it would be 4.9 / 4.4 (implausible). In the 23:02 DHW capture both drop 1 degC (`30 00 2B 00`); in the 23:01 heating capture they are `31 00 2C 00`. |
| `0x15` | request 6 B: schedule flags (1-2); response 9 B: **refrigerant temperature f8.8 (2-3)** + an EHV parameter/value pair (6-8) | request `00 00 15 00 00 64 00 00 64 00 ...` (payload 2-3 = `64 00` = 100.0, payload 5 = `64`). Response `40 00 15 00 00 06 CC 12 E6 07 00 01 ...` / `... 06 00 1C E6 08 00 33 ...` / `... 06 E6 12 80 00 ...`: payload 2-3 = `06 CC` = 6.80 / `06 00` = 6.0 / `06 E6` = 6.90 as f8.8 -> fits "refrigerant temperature" (suction line). Payload 6-8 (`07 00 01`, `08 00 33`, `00 00 00`) and payload 17-18 (`25 00`, `2B 00`, `24 80` = 37.0 / 43.0 / 36.5 as f8/8 - another temperature?) also move - not identified. |
| `0x16` "power & current" | request 16 B: room temperature f8.8 (2-3); response 9 B: current `0.1 A` (0), absorbed electrical power `0.1 kW` (1), thermal power heating (6) and DHW (7) | request `00 00 16 00 00 7F 28 00 ...`: payload 2-3 = `7F 28` = 127.2 as f8.8 -> **not** a room temperature on our unit (offset / model difference). Response `40 00 16 00 00 00 00 00 00 00 00 E6 00 ...` = all zeros except payload 8 = `E6` (pump idle -> current / power 0; payload 8 is something else). |
| `0xB8` "energy counters" | request 1 B: counter type `00..05`; response 19 B: type (0) + six `u24` counters (1-18) - kWh produced / consumed, operating hours, compressor starts | **never seen** on this bus (sent only on request `00 00 B8`). |

- The notes' "Summary" table also gives per-packet payload sizes for the hybrid (e.g. `0x11` request 8 B, `0x16` response 9 B); on our ETVH every `0x10..0x16` request **and** response is 24 B -> the driver's length guards are the reference.

## 7. Auxiliary controller slots `0xF0..0xFE` / broadcast `0xFF` (`0x3x` packets)

The master polls `00 F0 30` / `00 F1 30` (the real controllers answer `40 F0 30` / `40 F1 30`) and broadcasts `00 FF 30`. Our device is addressed on the **broadcast** only - see "Auxiliary controller emulation" below (`onDedicatedPacketReceived()` and the F2 slot scan were removed 2026-12-31).

TX helper:
- `sendResponse(type, datas)` -> `40 <_address> <type> <datas...> <crc>` - the **only** TX path (`buildAuxAnswer()` + `onBroadcastRequest()`); empty `datas` gives the 4-byte zero-payload frame. Builds `{Direction::RESPONSE, _address, type, ...}`, then `computeCRC()` and `_hbs->sendBytes()`; refuses to send while `_address == 0x00` (`ESP_LOGW`).
- `sendAcknowledge(type)` (4-byte helper) was **removed 2026-12-31** - it had no caller since the 18-byte `sendResponse()` payload replaced it.

Setters: `setSetpointTemperature()` (`0x36` `WriteParam::SETPOINT`), `setMode()` (`0x35` `WriteParam::HEATING_MODE_A` + `HEATING_MODE_B`) and `setDhwMode()` (`0x35` `WriteParam::DHW_MODE`) perform bus writes; only `setDhwSetpointTemperature()` is still a log-only stub.

### Auxiliary controller emulation (2026-12-31, `detectAvailableAddress()` + `onBroadcastRequest()` + `buildAuxAnswer()`)

**Master behaviour** (`doc/logs Daikin/`, `doc/logs Daikin/restartLog.txt` + hardware 2026-12-31): every ~2 s the master polls the auxiliary controllers (`00 F0 30` -> `40 F0 30`, `00 F1 30` -> `40 F1 30`), then broadcasts `00 FF 30`, then runs the `00 00 1x` cycle.
- At boot: INIT `80 80 xx` -> heat-pump (0x00) enumeration -> F0 poll + full enumeration (`31,32,35x14,36x4,39x13,3A,3B,3C,3Ex95`) -> F1 poll + full enumeration (`31,32,35x11,36x4,39x7,3A,3B`) -> **`00 FF 30` x 8, 200 ms apart** (the enrollment window) -> normal cycle.
- `00 FF 30` is a **broadcast** (`Address::DEVICE_ADDRESS`), not a slot: 0 x `40 FF 30` in all captures, F0/F1 never answer it.
- The 14-byte payload of `00 Fx 30` / `00 FF 30` is a **work-list**: byte i (0..13) = what the master wants to exchange in family `0x31+i` (verified: byte0 -> 0x31, byte4 -> 0x35, byte5 -> 0x36, byte8 -> 0x39, byte13 -> 0x3E). Boot `01 01 00 00 0F 05 00 01 0A 01 01 01 00 17`, steady `01 00 00 00 00 01 00 00 00 00 00 00 00 00`.

**Our address is 0xFF** (`detectAvailableAddress()`, FF-only check):
- The master polls the broadcast once per cycle with `00 FF 30`; a controller using FF would answer `40 FF 30`. After `CONFIG_ADDRESS_PROBE_CYCLES` (Kconfig, "Daikin driver configuration", default **2**) complete cycles with no `40 FF 30` -> `_address = Address::DEVICE_ADDRESS`, log `No answer to \`00 FF 30\` for 2 cycles - our address is 0xFF`. A single `40 FF 30` sets `_broadcastTaken` (`ESP_LOGW "Address 0xFF is answered by a device - not taking it"`) and we stay silent.
- Counter: the first `00 FF 30` arms, each following poll closes one cycle -> confirm on the 3rd poll (~4-6 s after RX starts).
- **Confirmed on hardware 2026-12-31 17:43**: `No answer to \`00 FF 30\` for 2 cycles - our address is 0xFF` fires after 2 complete intervals (the 1st poll of the window is left unanswered, by design). `TX 40 ff 30 01 02 00..00 58` is accepted by the master (+43 ms -> `00 FF 31 00 00 00 00 A0 00 ... 9E`), which then re-runs the very same enrollment dialog as with F2: `00 FF 32` -> `00 FF 35` pages x8, work-list byte4 `0F -> 08` (converging to the steady `01 00 00 00 00 01 ...`). Bus CRCs seen: `40 FF 30 ... 58`, `40 FF 32 ... 5C`, `40 FF 35 FFx18 EA`; zero `not registered` / `not answered` warnings, echoes dropped.
- **History**: the first version scanned slots `F0..FE` (answer = occupied, first silent slot = ours -> `0xF2`) and answered `40 F2 3x`; that worked (master enrolled us) but it only ever polled `00 FF 3x`, never `00 F2 30` -> the slot scan (`_polledMask`/`_answeredMask`/`commitAddress()`/`onDedicatedPacketReceived()`) was removed in favour of the FF check (the F2 version is commit `3e6b8ae`).

**Answer frames** (`sendResponse(packetType, payload)` on `_address` = 0xFF, logged `ESP_LOGD("TX %s")`):
| Request | Answer | Check |
| :--- | :--- | :--- |
| `00 FF 30` | `01 <identity> 00x12`, identity = `AuxController::IDENTITY` **0x02** -> `40 FF 30 01 02 00..00 58` | F0 `...01 00..00 EB`, F1 `...01 01..00 DD` (accepted by the master) |
| `00 FF 31` | `00 00 00 01 00 00` + the request's payload 6..11 echoed = **the master's clock** `YY MM DD HH MM SS` (§5.2) -> e.g. `40 FF 31 ... 1A 0C 1F 11 05 2C 6A`; the 6 bytes are logged at INFO (`Master clock (00 FF 31): ...`, 2027-01-02) | same rule on F1's request reproduces F1's real answer CRC `B3` |
| `00 FF 32` | 16 x `00` (F1 style) -> `40 FF 32 00x16 5C` | F0 echoes `00 00 04 05` instead |
| `00 FF 35/36/38/39/3A/3B/3C` | all `0xFF`, same length as the request (`0x36` 20 FF -> `E3`, `0x39` 18 FF -> `BF`) | exactly F0's "no data" answers |
| `00 FF 3E <sub>` | sub-index byte echoed, rest `0xFF` | F0: `40 F0 3E 00 FF FF FF 6C` |

**Hardware chronology** (all with `_address = 0xF2` at the time):
1. 16:50:58 `40 F2 30 01 02 .. 87` accepted -> master replies `00 FF 31` 43 ms later (a frame never seen before).
2. 16:56:18 `00 FF 31` accepted -> `00 FF 32` accepted -> master enumerates us: `00 FF 35` pages, then `0x36`, `0x38`, `0x39` (work-list byte4 counting down `0F -> 0B -> 05 -> 01 -> 00`).
3. 17:02:00 -> 17:06:29 enumeration ends; master switches to the **steady** work-list (`01 00 00 00 00 01 ...`) and polls us every cycle via `00 FF 30/31/32/36` -> **enrolled** (addressed through the broadcast, never `00 F2 30`); its `00 FF 31` request switched to F1's shape (`00 00 00 01 A0 00`).

**`00 FF 36` = parameter push** (`[param u16 LE][value u16 LE]`, values in 0.1 units), decoded against `40 00 11` of the same cycle:
| Param | Meaning | Param | Meaning |
| :--- | :--- | :--- | :--- |
| `0x0005` | DHW tank temperature (55.3 = `37 90`) | `0x0013` | room temperature (21.1 = `15 32`) |
| `0x0011` | outdoor temperature (5.7 = `05 D6`) | `0x0014` | return water temperature (25.5 = `19 80`) |
| `0x0015` | leaving water temperature (36.4) | `0x0016` | leaving water temperature (36.3) - the one F0/F1 get every cycle |

- `0x002B` (106 / 243 / 258) still unidentified; `0x002C` = `0x95D8` (same bytes as the UI/UE version in `40 00 13`).
- Boot-only setpoints written to F0/F1 (semantics to confirm): `0x0000`=21.0, `0x0001`=20.0, `0x0002`=20.0, `0x0003/0x0004`=55.0, `0x0006`=25.0, `0x0007`=20.0, `0x000A`=57.0->47.0, `0x000B`=25.0, `0x000C`=20.0, `0x000F`=52.0->42.0, `0x0008/09/0D/0E`=0.
- F1 reports back `40 F1 36 02 00 D4 00 ..` = param `0x0002` = 21.2 (its room temperature); we answer all-FF ("no data") and the master accepts it.
- **Setpoint write path (implemented 2026-12-31, `DriverDaikin::setSetpointTemperature(float)`)**: F0's mechanism replayed. `WriteParam::SETPOINT` = 0x0000, pending value in `std::atomic<int32_t> _setpointRequest` (0.1 degC, -1 = none). While pending, the `40 FF 30` answer sets **byte 5 = 0x01** (work-list 0x36): `40 FF 30 01 02 00 00 00 01 00 00 00 00 00 00 00 00 F0` (idle = `... 00 00 00 00 00 00 00 00 00 58`); the `00 FF 36` answer then carries `00 00 <val lo> <val hi>` + 0xFF padding (21.5 -> `40 FF 36 00 00 D7 00 FFx16 7C`, 22.0 -> `... DC 00 ... 44`) and the request is cleared (atomic `exchange(-1)`).
- **Confirmed on hardware 2026-12-31 18:14** (our device, MQTT `setpoint/set` 21.0 -> 21.5): `Setpoint 21.5 degC requested (215)` -> `40 FF 30 ... 01 ... F0` -> master `00 FF 36 2B 00 6D 01 FF..` -> `Sending setpoint 0x0000 = 215` + `40 FF 36 00 00 D7 00 FFx16 7C` -> pump `40 00 10` abs 11-12 `15 05` (21.5) -> master mirrors `00 00 D7 00` to F0 (`00 F0 36 00 00 D7 00 11 00 2F 00 16 00 1B 01 ..`) and F1 (`00 F1 36 00 00 D7 00 16 00 1B 01 ..`) -> next `40 FF 30` back to byte 5 = 00 (`... 58`), one shot.
- **`0x35` = ON/OFF switch channel (same request-then-write pattern as 0x36)**. Request bit = payload **byte 4** of the `40 Fx 30` answer (byte 5 = 0x36, byte 4 = 0x35); the master then sends `00 Fx 35`; the answer uses **3-byte entries** `[param u16 LE][value u8]` + 0xFF padding (unlike 0x36 which is a u16 value / 4 bytes). F0 writes **0x0031 then 0x002F** = 1 (heat) / 0 (off): off `40 F0 35 31 00 00 2F 00 00 FFx12 BF` (18:22:20.491), on `40 F0 35 31 00 01 2F 00 01 FFx12 89` (18:24:46.681) - both CRC-verified. The master then redistributes the switch group `0x002E/0x002F/0x0030/0x0031` (F1 acks 0x002E+0x0030, F0 wrote 0x002F+0x0031) to F1, F0 and us (`00 FF 35 2E 00 01 2F 00 01 ..`). Effect: pump `40 00 10` byte 3 `CONTROL_MODE` 01 <-> 00 (`heatingOn`), ~1-3 s after the write (18:22:20.491 -> 21.498 off; 18:24:46.681 -> 49.357 on).
- **`setMode(const std::string& mode)` (implemented 2026-12-31)**: "heat" -> 1, "off" -> 0 (anything else: `ESP_LOGW`, ignored) in `std::atomic<int32_t> _modeRequest` (-1 = none); while pending the `40 FF 30` answer sets byte 4 = 01 (`40 FF 30 01 02 00 00 01 00 00 00 00 00 00 00 00 00 4E`); the `00 FF 35` answer then carries `31 00 <v> 2F 00 <v>` + FFx12 (heat `40 FF 35 31 00 01 2F 00 01 FFx12 08`, off `... 3E`) and clears the request (one shot). `WriteParam::HEATING_MODE_A` = 0x0031, `WriteParam::HEATING_MODE_B` = 0x002F. **Tested OK on our device 18:35** (MQTT `mode/set` off): `Heating mode off requested` -> `40 FF 30 01 02 00 00 01 00 00 00 00 00 00 00 00 00 4E` -> master `00 FF 35 FF..` -> `Sending heating mode off (0) in the 0x35 answer` + `40 FF 35 31 00 00 2F 00 00 FFx12 3E` -> pump `40 00 10` byte 3 `01` -> `00` in the next response (`heatingOn` = off, ~340 ms) -> master re-pushes `2E=0 2F=0 30=0 31=0` to F1/F0/us -> next `40 FF 30` back to `... 58` (one shot).
- **DHW (ECS) ON/OFF = `0x35` param `0x0040`** (F0, 2026-12-31 18:40 off / 18:43 on): F0 sets byte 4 = 01 in its `40 F0 30` answer -> master `00 F0 35 FFx18 2E` -> F0 answers `40 F0 35 40 00 00 FFx15 27` (off) / `40 F0 35 40 00 01 FFx15 FE` (on) - both CRC-verified, 3-byte entry, **only 0x0040 written by F0**. The master then redistributes the group `0x003F` + `0x0040` (same value 0/1; the on-run also carries `0x0041`/`0x0042` = 1) to F1, F0 and us (`00 FF 35 3F 00 01 40 00 01 ..`; F1 acks `0x003F`). Pump `40 00 10`: payload 3 `DHW_POWER_STATUS` 01 <-> 00 (`dhwOn`), payload 17 `0x40` <-> `0x00`, payload 2 `ZONES_STATUS` bit7 (`0x81` <-> `0x01`). OFF applies in ~0.6 s; ON is **staged** - payload 17 at +0.6 s, payload 2 + payload 3 at **+2.7 s** (18:43:40.070 `40 00 10 01 80 81 01 .. 40 08 00 2B`).
- **`setDhwMode(const std::string& mode)` (implemented 2026-12-31)**: "heat" -> 1, "off" -> 0 in `std::atomic<int32_t> _dhwModeRequest` (-1 = none); the `0x35` request bit (payload byte 4 of `40 FF 30`: `40 FF 30 01 02 00 00 01 00 00 00 00 00 00 00 00 00 4E`) is **shared** with `_modeRequest`; the `00 FF 35` answer appends 3-byte entries in order (heating pair `0x0031`/`0x002F`, then `WriteParam::DHW_MODE` = 0x0040) through the `addSwitch()` lambda, each cleared by `exchange(-1)` - both switches can ride one exchange. Our frames: **off `40 FF 35 40 00 00 FFx15 A6`**, **heat `40 FF 35 40 00 01 FFx15 7F`** (= the F0 frames with only the address byte changed). **Tested OK on our device 18:49** (MQTT `dhw_mode/set` off): `DHW mode off requested` -> `40 FF 30 01 02 00 00 01 00 00 00 00 00 00 00 00 00 4E` (+186 ms) -> master `00 FF 35 7C 01 00 .. 50 53` -> `Sending DHW mode off (0) in the 0x35 answer` + `40 FF 35 40 00 00 FFx15 A6` -> pump `40 00 10 01 80 81 00 .. 00 08 00 7E` (+0.34 s: payload 3 + payload 17) and `40 00 10 01 80 01 00 .. 00 08 00 4A` (+2.0 s: payload 2 `81` -> `01`) -> master re-pushes the group `0x003F/0x0040/0x0041/0x0042 = 0` to F1/F0/us -> next `40 FF 30` back to `... 58` (one shot). The group `0x003F..0x0042` toggles as a whole (all 1 on, all 0 off) - only `0x0040` needs to be written by us.
- **F0 trace that validates it** (2026-12-31 17:47 / 17:51): 21.0 (`0x0000`=210 -> `40 00 10` `15 00`) -> 21.5 (`0x00D7` -> `15 05`) -> 22.0 (`0x00DC` -> `16 00`). Each time: F0 sets byte 5 = 01 in its `40 F0 30` answer, the master sends `00 F0 36 FF..`, F0 replies `40 F0 36 00 00 <val> 00 FF..`, and the master mirrors the new value to everybody (`00 FF 36 00 00 DC 00 ...`, `00 F1 36 00 00 DC 00`). F1 never set byte 5 and its `0x0002` stayed 21.2.

### Write parameter ids reported by the user notes (translated, unverified)
The notes describe the master sending `00 Fx 35` / `00 Fx 36` / `00 Fx 3A` with `[param u16 LE][value]` pairs and list these ids. **The notes write them byte-swapped** (`0x4000` = the two bytes `40 00` = value `0x0040`); this file and `WriteParam` use the numeric value:

| Channel | Notes' id | Value | Meaning (notes) | Cross-check on this bus |
| :--- | :--- | :--- | :--- | :--- |
| `0x35` switches | `0x4000` | `0x0040` | DHW on/off | **verified** = `WriteParam::DHW_MODE` (F0 writes it) |
| `0x35` switches | `0x4800` | `0x0048` | DHW boost mode | not seen yet |
| `0x35` switches | `0x0300` | `0x0003` | silent mode | not seen yet (our `0x35` groups: `0x002E..0x0031` heating, `0x003F..0x0042` DHW) |
| `0x36` values | `0x0300` | `0x0003` | **DHW setpoint** (notes' example `D6 01` = 0x01D6 = 470 = 47.0 degC) | **candidate for the open DHW-setpoint write path**: F0 pushes `0x0003` = 55.0 and `0x0004` = 55.0 at boot (see the F0 setpoint list above) |
| `0x36` values | `0x0600` | `0x0006` | fixed LWT setpoint | F0 pushes `0x0006` = 25.0 at boot |
| `0x36` values | `0x0800` | `0x0008` | weather-curve offset | F0 pushes `0x0008` = 0 at boot |

- The notes' example value bytes are little-endian (`D6 01` = 470), as verified for our own `0x36` setpoint push (`D7 00` = 215 = 21.5 degC).
- The notes also state that the `00 Fx 30` request payload bytes 0-13 announce what the master would like to send (our "work-list" above) and that the `40 Fx 30` answer may request one specific packet - both already implemented in `buildAuxAnswer()`.

**Decoded elsewhere**: `40 00 13` payload offset 0-1 (`SoftTargetFlowPacket::DHW_SETPOINT`, `37 00`) = the **DHW target the pump currently applies** -> `DataKey::dhwTargetTemperature` via `integerDecToFloat()` (2027-01-01; it was `dhwSetpointTemperature` until then - the value can be boosted above the user setpoint (`3C 00` = 60.0 vs `37 00` = 55.0 in the 2027-01-01 captures), so the user setpoint comes from `0x10` payload 4-5).

**DHW setpoint is read-only in Home Assistant (revert-by-attributes design, 2026-12-31)**: the DHW setpoint is a pump-scheduled item - no writable 0x36 / 0x35 parameter identified, `setDhwSetpointTemperature()` stays a log-only stub; the target temperature stays on the DHW card, the user can drag it, and the firmware re-submits the pump value.
- **Discovery (`config_json.h`)**: `"dhw"` climate keeps `temperature_state_topic` **and** `temperature_command_topic` (`dhw_setpoint/set`, so the attempt reaches the device) and gains **`json_attributes_topic` = `dhw_setpoint/info`** (this is what forces HA to write a new state). A read-only `sensor` `dhw_setpoint` ("DHW Setpoint", `heat_pump_01_dhw_setpoint`, `dhw_setpoint/state`, device_class temperature, precision 1) also exposes the value. JSON payload = 7723 bytes (`MainApp: Sending 7723 bytes of JSON`).
- **Why a plain republish of `dhw_setpoint/state` is not enough**: HA's MQTT climate is **not** optimistic while a `temperature_state_topic` exists (docs: the internal state is only updated when the device confirms through the state topic) -> after the user drags the slider the entity attribute `temperature` is *still* 55.0, so re-sending `55.00` is an identical state -> **no `state_changed`** -> the card keeps the dragged value. Confirmed on our HA: `supported_features: 385` = TURN_ON(128) + TURN_OFF(256) + TARGET_TEMPERATURE(1), i.e. HA enables TARGET_TEMPERATURE from the state topic alone (removing only `temperature_command_topic` did not remove the slider).
- **Firmware guard (`Main::onMqttData()`, `dhw_setpoint/set`)**: setter commented, `ESP_LOGW "DHW setpoint is read-only (scheduled on the pump) - \"%s\" ignored"`, then two publishes - (1) `dhw_setpoint/state` = real value (`_deviceDatas.getByKey(DataKey::dhwSetpointTemperature)`, from `40 00 13`), (2) `dhw_setpoint/info` = `{"setpoint_locked":true,"rejected_value":"<data>","rejected_count":N}` with a monotonic `static uint32_t` counter (`std::format`) -> the entity attributes change -> HA raises `state_changed` with `temperature: 55.0` -> the card re-renders with the real value. **No bus write**. `DeviceDatas::getByKey()` returns an empty string for an invalid key (missing `return` -> `-Werror=return-type` once instantiated).
- **Fallback if a card keeps the dragged value anyway** (custom cards): drop `temperature_state_topic` from the `dhw` climate (value only on the `dhw_setpoint` sensor), or replace the climate with a `switch` (`dhw_mode/state` / `dhw_mode/set`, payloads `heat`/`off`) + sensors - a switch has no target-temperature field at all.

**Timing / routing / logs**: answer expected within ~20 ms (100 ms max), sent from the rx task (`sendBytes()` non-blocking; measured echo at +26 ms, master's next frame at +43 ms). Router: `address == BROADCAST && REQUEST && 0x30..0x3F` -> `detectAvailableAddress()` while `_address == 0x00`, then `onBroadcastRequest()`; while `_address == 0x00` any other frame -> `detectAvailableAddress()` (to catch a `40 FF 30`). Our own TX is echoed by the MAX22088 (`40 FF 3x`) and dropped by the router (RESPONSE never matches the REQUEST branch).

**Open**: real data in `0x36` for `0x0002` (we answer all-FF except the setpoint push), the families `0x39`/`0x3B`/`0x3E` stay all-FF, `0x002B` / `0x003F` / `0x0041` / `0x0042` meaning, DHW setpoint write path (`setDhwSetpointTemperature()` still a stub - param id unknown). `setMode()` tested OK 18:35; `setDhwMode()` tested OK 18:49 (off, same trace as F0 18:40).

## 8. Observed traffic (`doc/logs Daikin/`, 4 captures, ~1 Hz cycle)

> **Caveat (2026-12-31)**: these 4 captures were taken with the old `DriverHomebus` RX task, which
> polled a single pending slot every 100 ms -> only **7.8-7.9 frames/s** were logged (timestamps
> quantized to exactly 100 ms) while the bus runs ~2x faster. **Every `00 00 1x` request was lost**
> (3 in 4 logs). The RX path is now queue-driven (`memory-bank/systemPatterns.md`), so the counts
> below are a lower bound: re-capture after reflashing to complete the frame inventory.
>
> **Update (2026-12-31, later)**: with the queue-driven RX the `00 00 10` requests are received;
> their abs 6 is `00` (responses: `01`) - see §4. Re-capture the inventory with the fixed RX.

| Header | Len | Count | Routed by the driver |
| :--- | :--- | :--- | :--- |
| `40 00 10 / 11 / 12 / 13 / 14 / 15 / 16` | 24 B | ~71 each | `0x10`, `0x11`, `0x13` decoded (and `0x12` since 2026-12-31, §5.1); `0x14/0x15/0x16` ignored |
| `00 F0 30`, `00 F1 30`, `00 FF 30` | 18 B | 30 / 60 / 70 | addr `0xF0` -> `POLL_AUX` log; `0xF1`/`0xFF` **dropped** |
| `40 F0 30`, `40 F1 30` | 18 B | 41 / 11 | same as above |
| `00 F0 32`, `00 F1 32`, `40 F0 32`, `40 F1 32` | 20 B | ~59 each | `0xF0` -> default warn, `0xF1` dropped |
| `00 F1 31`, `40 F0 31`, `40 F1 31` | 16 B | ~59-66 | `40 F0 31` -> default warn; `F1` dropped |
| `00 F1 36`, `40 F0 36`, `40 F1 36` | 24 B | ~11-59 | `40 F0 36` -> default warn; `F1` dropped |

- Typical 18-byte poll: `40 F0 30 01 00 00 00 00 00 00 00 00 00 00 00 00 00 EB` (payload 0 = `01`, rest `00`).
- Typical 16-byte `0x31`: `40 F0 31 00 00 00 08 B4 40 1A 0C 1E 16 06 2F 46` (abs 9..12 = `1A 0C 1E 16` = 26,12,30,22 -> year 26 / month 12 / day 30 / hour 22, matches the capture date; abs 13-14 = `06 2F` = **minute / second** -> the master's clock, **§5.2**; 276 frames, constant 36-37 s behind the logger). The `F1` flavour (`00 F1 31 00 00 00 01 A0 00 1A 0C 1E 16 26 36 C9`) carries the same `1A 0C 1E 16` and the minute/second pair at abs 13-14 (`26 36`, `26 38`, `26 3A` ...).
- `00 F1 36`/`40 F0 36` carry `[param u16 LE][value u16 LE]` pairs followed by `FF FF` fillers, e.g. `00 F1 36 05 00 B4 01 13 00 CE 00 ... FF` (params `0x0005`, `0x0001`, `0x0013`, `0x00CE`).
- **No `00 00 1x` request frame appears in the 4 captures** - the `isResponse == false` branches (except `0x10`/`0x11` room temp) are therefore not exercised by them.
- There is a real second external controller on this bus: `40 F1 31` / `40 F1 36` / `40 F1 32` are responses from address `F1`.

## 9. `DeviceDatas` mapping (what the Daikin driver fills today)

| `DataKey` | MQTT topic (`deviceDatas.h`) | Source |
| :--- | :--- | :--- |
| `heatingOn` | `mode/state` | `0x10` resp abs 3 bit 0 -> `"heat"` / `"off"` |
| `dhwOn` | `dhw_mode/state` | `0x10` resp abs 6 bit 0 -> `"heat"` / `"off"` |
| `compressor` | `compressor/state` | `0x10` abs 21 bit 0 (response only) |
| `backupHeater1` | `backup_heater1/state` | `0x10` abs 21 bit 1 (response only) |
| `circulator` | `circulator/state` | `0x10` abs 21 bit 3 (response only) |
| `backupHeater2` | `backup_heater2/state` | `0x10` abs 21 bit 5 (response only) |
| `valve3way` | `valve/state` | `0x12` resp abs 12 (payload 9) bit 7 -> `"DHW"` / `"HEAT"` (§5.1) |
| `leavingTemperature` | `leavingwater/temperature` | `0x11` resp abs 3-4 (f8.8) |
| `dhwCurrentTemperature` | `dhw_current/temperature` | `0x11` resp abs 5-6 (f8.8) |
| `outdoorTemperature` | `outdoor/temperature` | `0x11` resp abs 7-8 (f8.8) |
| `returnTemperature` | `returnwater/temperature` | `0x11` resp abs 9-10 (f8.8) |
| `roomTemperature` | `room/temperature` | `0x11` resp abs 15-16 (f8.8) |
| `waterPressure` | `pressure/state` | `0x13` resp abs 9 (`/10`) |
| `flowrate` | `flowrate/flow` | `0x13` resp abs 11-12 (`/10`, `FF FE` -> 0) |
| `setpointTemperature` | `setpoint/state` | `0x10` resp abs 11-12 (`integerDecToFloat`, integer + tenths) |
| `dhwSetpointTemperature` | `dhw_setpoint/state` | `0x10` resp payload 4-5 (abs 7-8, `integerDecToFloat`, `37 00` = 55.0) = the **user** DHW setpoint - **read-only in HA** (see §7); source moved from `0x13` on 2027-01-01 |
| `dhwTargetTemperature` | `dhw_target/state` | `0x13` resp payload 0-1 (abs 3-4, `integerDecToFloat`) = DHW target applied by the pump (boosted above the user setpoint when the pump raises it, e.g. 60.0 vs 55.0) - added 2027-01-01 |
| `operationMode`, `errorCode` | - | **never written by Daikin** (reserved; `heatPumpMode` - duplicate of `mode/state` - and `debug` were removed from `deviceDatas.h` 2026-12-31) |

`DriverDaikin::defaultState()` resets the Daikin-owned keys to `"off"` / `0.0f` / `false` (since 2026-12-31 also `setpointTemperature`). It runs once per boot (first MQTT connect, before `_hbs->start()`); later connects only call `DeviceDatas::forceReportAll()`.

## 10. Open points / to verify

1. **Flow rate sign** - *partly handled 2026-12-31*: `uint16FromPosition()` returns `0` for the `FF FE` invalid marker (was 6553.4); the value stays **unsigned**, so a real negative flow would read as a huge number. The user notes state the flow is a **signed 16-bit value in 0.1 L/min** (`s16div10`), which also explains `FF FE` = -2 as "invalid". Confirm with the pump running (then switch to a signed decode).
2. **Water pressure unit**: byte at abs 9 is divided by 10 -> `0A` = 1.0 (bar). Confirm the unit/scale.
3. **Frames of the other slots are dropped** in `onDataReceived()` (`F1` frames are ~25% of the captured bus load) - *since 2026-12-31*: every non-`0x00` frame feeds `detectAvailableAddress()` while `_address == 0x00` (§7); afterwards only `address == _address` is kept. `00 FF 30` = broadcast (never answered, closes the aux poll group).
4. **0x10 fields not decoded**: zones status (abs 5 - spreadsheet label "Mode DHW"), defrost (abs 13 `DEFROST_OP`, but the spreadsheet and the user notes point at **payload 17 bit 1**), 3-byte error code (abs 15..17), DHW mode (abs 22), the `0x40` byte at abs 20. (Abs 11-12 ambient setpoint -> `setpointTemperature` 2026-12-31; abs 7-8 user DHW setpoint -> 2027-01-01. Abs 14 = disinfection candidate: observed only, **not decoded / not implemented** - see the open note in section 4.)
5. **`0x12` is done** (2026-12-31: `PacketType::TIME_AND_STATUS`, 3-way valve, §5.1) and **`0x31` is `PacketType::AUX_CONTROLLER_ID_DATE_TIME`** (2027-01-02: the master's date/time, §5.2 - echoed + logged at INFO, nothing published). **`0x14` / `0x15` / `0x16` / `0xB8`** are documented from the notes + our captures in **§6.1** but still have no `PacketType` constant and no decode: `0x14` = water-law setpoints + computed target LWT (payload 15-16 / 17-18, `31 00` / `2C 00` = 49.0 / 44.0 degC as f8/8), `0x15` = refrigerant temp (payload 2-3) + EHV pair, `0x16` = current / absorbed power / thermal power (all zero while the pump is idle), `0xB8` = energy counters (request only, never seen).
6. **Write path**: the `00 FF 3x` dialog is answered as **0xFF** (`buildAuxAnswer()`, all-FF "no data" for 0x35/36/39/3A/3B/3C/3E); the controller is **enrolled** (steady `00 FF 30/31/32/36` polls each cycle); `sendResponse()` transmits on `_address` (0xFF) (`sendAcknowledge()` removed 2026-12-31); `setSetpointTemperature()` writes the setpoint (0x36 param `0x0000`, tested OK 18:14), `setMode()` writes the heating switch (0x35 0x0031/0x002F, tested OK 18:35), `setDhwMode()` writes the DHW switch (0x35 param `0x0040`, tested OK 18:49), only `setDhwSetpointTemperature()` is still a stub (**candidate param from the notes: `0x36` `0x0003`** = "DHW setpoint", F0 pushes 55.0 to `0x0003`/`0x0004` at boot - see the §7 write-parameter table); `Main::onMqttData()` wires `setpoint/set` + `mode/set` + `dhw_mode/set`; DHW setpoint is **read-only in HA** (the `dhw` climate keeps `temperature_command_topic` + `json_attributes_topic` = `dhw_setpoint/info`; the guard warns, re-submits `dhw_setpoint/state` and publishes the changing `dhw_setpoint/info` attributes to force `state_changed` - no bus write; read-only `dhw_setpoint` sensor added). **FF addressing confirmed 17:43** (enrollment restarted, converging); the `40 F2 3x` fallback stays in commit `3e6b8ae`.
7. **`00 00 1x` request frames are ignored by design** (since 2026-12-31 every decode of `0x10` / `0x11` / `0x13` sits in the `isResponse` branch; `REQ_ROOM_TEMP_OFFSET` is now unused). They were also missing from the old captures because the RX task dropped them (§8 caveat) - re-capture to confirm no useful field only exists in a request frame. **Confirmed**: `00 00 10` abs 6 = `00` vs `01` in the response, i.e. the request is a poll and its bytes must not be decoded (it caused the every-2 s `dhw_mode/state` republish).
8. Length guards tested against 24-byte frames only; `byteFromPosition()`/`fixedPointToFloat()` do no bounds check themselves (guards are in the handlers).
9. **3-way valve position - RESOLVED 2026-12-31** (§5.1): `0x12` response payload 9 (abs 12) bit 7 = `1` -> DHW tank else heating circuit -> `DataKey::valve3way` = `valve/state` (`"DHW"` / `"HEAT"`), HA `sensor` `3_way_valve`. The former candidates were all rejected: `0x10` `ACTUATORS` (payload 18 / abs 21) unknown bits (`bit2/4/6/7` = `ActuatorsStatus` `unknown1..3`) never moved during a valve move, and payload 17 (`0x40`) only follows the DHW on/off switch. **Still to verify on hardware** after flashing: `valve/state` = `DHW` during a DHW cycle and `HEAT` after. `payload[10] bit0` of `0x12` is not a valve position either: since the 2027-01-01 captures it reads as "space-heating circuit circulating" = circulator AND valve on HEAT (see §5.1).
10. **Heat pump mode (`defrost`, `oil return`, `normal`) - not decoded** (to implement). `DataKey::operationMode` -> `operation/mode` and the HA `operation_mode` sensor (options `normal` / `defrost` / `oil_return`) exist but nothing writes them. Defrost candidates: `OperatingPacket::DEFROST_OP` (payload 10 / abs 13, declared, never read) or **payload 17 bit 1** (per `doc/re Daikin protocol.md` and the spreadsheet annotation "17 defrost" - take this one first). "Oil return" not located yet (check the `0x12` "clock & modes" indicators or a `0x35` switch).
11. **`0x11` extra fields annotated by the spreadsheet but not decoded** (image 2026-12-31, see the `0x11` spreadsheet table in §5): "Output backup heater" (payload 8), "Refrigerant temp" (payload 8-9), "Outside stabilized Temp" (payload 14-15); payload 10 = small int (28 / 35, the spreadsheet prints 35 without unit). **To confirm**: whether payload 8 is a separate byte or the refrigerant starts there (spreadsheet row 1 is shifted by one byte vs row 2 and our captures). The user notes' `0x11` example puts the refrigerant at **payload 10-11** instead (`1A 80` = 26.5, with payload 8-9 = `00 00`) - three sources, three offsets: log payload 8-9 **and** 10-11 while the pump runs to settle it (payload 10 is an int 28/35 in our captures, so 8-9 is the current best guess).
12. **DHW tank disinfection - open, not implemented** (the 2027-01-01 attempt was removed the same day): the function itself is timer-scheduled and pump-internal; the only candidate byte is `0x10` payload 11 / abs 14 bit 0 (`00` in every 12-30 capture, `01` in both 2027-01-01 captures - see the open note in section 4), and `0x13` p0-1 shows the boosted DHW target (60.0 vs the 55.0 user setpoint in `0x10` p4-5) which is exposed as `dhwTargetTemperature` (`dhw_target/state`). `0x12` p12 bit 7 is **DHW heating**, not disinfection. **To do**: capture a moment when the pump display shows disinfection NOT running (abs 14 = `00`? `0x13` p0-1 back to 55.0?) and then decide the field + entities.
