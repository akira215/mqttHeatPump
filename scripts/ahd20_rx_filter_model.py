"""AHD20 RX line RC filter model.

Reproduces what an 8N1 UART sees after a first order RC low pass on the RX node
(zHeat PCB: R25 8.2k from the bridge rectified bus, R26 3.9k to GND,
C12 = 100 nF to GND -> tau = (R25||R26) * C12 = 264 us, bit time at 9600 = 104 us).

Run:  python ahd20_rx_filter_model.py
"""

BAUD = 9600
BIT = 1.0 / BAUD
VDD = 3.3


def char_bits(ch: str) -> list[int]:
    """8N1 frame: start bit, 8 data bits LSB first, stop bit."""
    v = ord(ch)
    return [0] + [(v >> i) & 1 for i in range(8)] + [1]


def line_levels(frame: str, idle_bits: float = 4.0) -> list[tuple[float, float]]:
    """Return (t_start, level) segments for the whole frame with idle around it."""
    segs: list[tuple[float, float]] = [(0.0, 1.0)]
    t = idle_bits * BIT
    segs.append((t, 1.0))
    for ch in frame:
        for b in char_bits(ch):
            t += BIT
            segs.append((t, float(b)))
    t += idle_bits * BIT
    segs.append((t, 1.0))
    return segs


def ideal(t: float, segs: list[tuple[float, float]]) -> float:
    level = segs[0][1]
    for ts, lv in segs:
        if ts > t:
            break
        level = lv
    return level


def rc_filter(segs, tau: float, dt: float) -> tuple[list[float], float]:
    """First order RC: returns sampled voltages and the end time."""
    t_end = segs[-1][0]
    v = 1.0
    out = []
    t = 0.0
    n = int(t_end / dt)
    idx = 0
    for _ in range(n):
        while idx + 1 < len(segs) and segs[idx + 1][0] <= t:
            idx += 1
        target = segs[idx][1]
        v = target if tau <= 0.0 else v + (target - v) * (dt / tau)
        out.append(v)
        t += dt
    return out, t_end


def uart_decode(voltages: list[float], dt: float, thr: float = 0.5) -> list[int]:
    """8N1 receiver model, as close as the ESP32 UART behaves.

    * falling edge starts a frame, the 8 data bits are sampled at 1.5 + k bit times
    * the byte is delivered **even with a bad stop bit** (the IDF driver does not
      enable the framing error interrupt, so a frame error is invisible)
    * the receiver re-syncs on the next falling edge

    Levels are normalised 0..1 (0 = low, 1 = high level of the bus), so the
    threshold is the 50 % point of the swing.
    """
    bits = [1 if v > thr else 0 for v in voltages]
    n_bit = int(round(BIT / dt))
    out: list[int] = []
    i = 1
    while i < len(bits):
        if bits[i - 1] == 1 and bits[i] == 0:          # falling edge = start bit
            pos = i + n_bit + n_bit // 2               # middle of bit 0
            val = 0
            for k in range(8):
                idx = pos + k * n_bit
                if idx >= len(bits):
                    break
                if bits[idx]:
                    val |= 1 << k
            out.append(val)
            i = pos + 8 * n_bit                         # stop bit centre = resync point
        else:
            i += 1
    return out


def model(frame: str, tau_us: float) -> list[int]:
    dt = 2e-6
    segs = line_levels(frame)
    v, _ = rc_filter(segs, tau_us * 1e-6, dt)
    return uart_decode(v, dt)


def model_baud(frame: str, baud_sender: int, invert: bool = False,
               dt: float = 2e-6) -> list[int]:
    """Sender transmits `frame` at baud_sender, our UART stays at BAUD (9600)."""
    bit = 1.0 / baud_sender
    segs = [(0.0, 1.0)]
    t = 4 * bit
    segs.append((t, 1.0))
    for ch in frame:
        for b in char_bits(ch):
            t += bit
            segs.append((t, float(1 - b) if invert else float(b)))
    segs.append((t + 4 * bit, 0.0 if invert else 1.0))
    v, _ = rc_filter(segs, 0.0, dt)
    return uart_decode(v, dt)


def score(observed: list[int], got: list[int]) -> int:
    return sum(1 for a, b in zip(observed, got) if a == b)


def model_levels(frame: str, v_low: float, v_high: float, tau_us: float,
                 thr_v: float, dt: float = 1e-6) -> list[int]:
    """RX node with absolute levels.

    zHeat PCB RX node (GPIO17): the bus drives it through R25 8.2k, R26 3.9k to
    GND, C12 to GND and the D7 LED branch (3V3 -> LED 1.8V -> R21).

    The D7 branch only *sources* current (it conducts while the node is below
    3.3 - 1.8 = 1.5 V), so the high level is the bare divider
    (0.322 x (Vbus - bridge drop): ~3.25 V for the measured 11.2 V p-p bus) and
    only the low level is lifted: V_low = (3.3 - Vf) / (1 + R21 * (1/R26+1/R25)).
    With the original R21 750R that is ~1.17 V (above V_IL max 0.825 V); with
    R21 3.3k it is ~0.67 V.

    Bring-up result (2027-01-01): the failure was C12 = 100 nF -> tau =
    (R25||R26) * C12 = 264 us = 2.5 bit times at 9600. With C12 = 1 nF
    (tau = 2.6 us) and R21 = 3.3k the link decodes cleanly (0 LRC errors).
    """
    bit = BIT
    segs = [(0.0, 1.0)]
    t = 4 * bit
    segs.append((t, 1.0))
    for ch in frame:
        for b in char_bits(ch):
            t += bit
            segs.append((t, float(b)))
    segs.append((t + 4 * bit, 1.0))

    # RC towards v_low / v_high
    v = v_high
    out: list[float] = []
    tt = 0.0
    idx = 0
    for _ in range(int(segs[-1][0] / dt)):
        while idx + 1 < len(segs) and segs[idx + 1][0] <= tt:
            idx += 1
        target = v_high if segs[idx][1] else v_low
        if tau_us <= 0:
            v = target
        else:
            v += (target - v) * (dt / (tau_us * 1e-6))
        out.append(v)
        tt += dt
    return uart_decode(out, dt, thr_v)


def search_levels(observed: list[int], frames: list[str]) -> None:
    print("\n--- absolute level / threshold search (marginal RX swing) ---")
    best: list[tuple[int, float, float, float, float, str, list[int]]] = []
    for frame in frames:
        for v_high in (1.75, 1.85, 1.95, 2.05, 2.2):
            for tau in (20, 40, 60, 80, 110):
                for thr in [1.35 + 0.05 * i for i in range(12)]:
                    got = model_levels(frame, 1.17, v_high, tau, thr)
                    if len(got) < 15:
                        continue
                    best.append((score(observed, got), v_high, float(tau), thr, 1.17, frame, got))
    best.sort(key=lambda x: (x[0], -abs(len(x[6]) - len(observed))), reverse=True)
    for sc, vh, tau, thr, vl, frame, got in best[:10]:
        print(f"  score={sc:2d} n={len(got):2d} vhigh={vh:.2f} vlow={vl:.2f} tau={tau:4.0f}us "
              f"thr={thr:.2f}V frame={frame!r}")
        print("       ", " ".join(f"{b:02x}" for b in got))


def search_tau_threshold(observed: list[int], frames: list[str]) -> None:
    """RC low pass + receiver threshold anywhere in the swing (marginal levels)."""
    print("\n--- tau / threshold search ---")
    dt = 2e-6
    best: list[tuple[int, float, float, str, list[int]]] = []
    for frame in frames:
        segs = line_levels(frame)
        for tau in (30, 60, 90, 120, 150, 180, 210, 240, 264, 300):
            v, _ = rc_filter(segs, tau * 1e-6, dt)
            for thr in [0.30 + 0.025 * i for i in range(27)]:
                got = uart_decode(v, dt, thr)
                if len(got) < 14:
                    continue
                best.append((score(observed, got), float(tau), thr, frame, got))
    best.sort(key=lambda x: (x[0], -abs(len(x[4]) - len(observed))), reverse=True)
    for sc, tau, thr, frame, got in best[:10]:
        print(f"  score={sc:2d} n={len(got):2d} tau={tau:5.0f}us thr={thr:.3f} frame={frame!r}")
        print("       ", " ".join(f"{b:02x}" for b in got))


def search_baud(observed: list[int], frames: list[str]) -> None:
    print("\n--- sender baud / polarity search (receiver fixed at 9600) ---")
    best: list[tuple[int, int, int, str, bool, list[int]]] = []
    for frame in frames:
        for baud in range(1200, 38401, 100):
            for inv in (False, True):
                got = model_baud(frame, baud, inv)
                if not got:
                    continue
                best.append((score(observed, got), len(got), baud, frame, inv, got))
    best.sort(key=lambda x: (x[0], -abs(x[1] - len(observed))), reverse=True)
    for sc, n, baud, frame, inv, got in best[:8]:
        print(f"  score={sc:2d} n={n:2d} baud={baud:5d} invert={inv} frame={frame!r}")
        print("       ", " ".join(f"{b:02x}" for b in got))


if __name__ == "__main__":
    observed = [0xc1, 0x77, 0x70, 0x77, 0x70, 0x74, 0x70, 0x70, 0x7f, 0x44,
                0x70, 0x7f, 0x45, 0x45, 0x78, 0x74, 0x1d, 0x0a]
    candidates = [":030300010003F6\r\n", ":030300A0000258\r\n", ":030300010003F6\r\r\n"]

    print("observed:", " ".join(f"{b:02x}" for b in observed))
    for frame in candidates:
        print(f"\nframe {frame!r} ({len(frame)} chars)")
        for tau in (0, 20, 50, 80, 100, 150, 200, 264, 400):
            got = model(frame, tau)
            line = " ".join(f"{b:02x}" for b in got)
            same = sum(1 for a, b in zip(observed, got) if a == b)
            print(f"  tau={tau:4d} us -> {len(got):2d} bytes, {same:2d} match: {line}")

    search_baud(observed, [":030300010003F6\r\n", ":030300A0000258\r\n"])

    search_tau_threshold(observed, [":030300010003F6\r\n", ":030300A0000258\r\n"])

    search_levels(observed, [":030300010003F6\r\n", ":030300A0000258\r\n"])

