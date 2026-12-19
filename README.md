# WTS – WSPR Transmitter System

A small WSPR beacon for station PU2TKN (HI03): an **Arduino Nano** drives an **AD9850** DDS module and takes UTC time
from a **NEO-6M** GPS (no PPS pin). It transmits the standard WSPR message (callsign, 4-character locator, power) at the
start of even UTC minutes, in a random share of the 2-minute slots. Band: **40 m** (7.0401 MHz).

Companion projects: [WSM](https://github.com/jitirana/wsm) receives WSPR (useful to see this beacon's own spots and
calibrate it); SSM monitors VLF/SID.

## Hardware

| Nano pin | Connects to |
|---|---|
| D8  | AD9850 W_CLK |
| D9  | AD9850 FQ_UD |
| D10 | AD9850 DATA (D7) |
| D11 | AD9850 RESET |
| D4  | GPS TX |
| D12 | amplifier enable (optional, HIGH only while transmitting) |
| 5V, GND | AD9850 VCC/GND, GPS VCC/GND |

AD9850 (HC-SR08 module) outputs:

| Pin | Signal | Use |
|---|---|---|
| **Sine Wave Out 2** | sine after the module's 70 MHz filter | antenna (no amplifier), through a 100 nF series capacitor and the band low-pass filter |
| Sine Wave Out 1 | sine before that filter | not used |
| **Sq Wave Out 1** | square wave (comparator; blue trimmer sets the duty cycle) | drives a 2N7000 (or BS170) amplifier |

Signal chain:

```
AD9850 (Sine Out 2 or Sq Out 1) -> [amplifier] -> band LOW-PASS FILTER -> BNC/SO-239 -> 50 ohm coax -> antenna
```

The low-pass filter is required before any real antenna: the DDS (and even more a square-wave amplifier) puts out
harmonics outside the band. The 40/30/20 m kit with both switches on **40** does this. Home-made alternative for 40 m,
5-pole Chebyshev (0.1 dB ripple, 50 ohm, edge 7.5 MHz): C 470 pF + 22 pF – L 1.45 uH – C 390 + 330 + 120 pF (or
470 + 390 pF) – L 1.5 uH – C 470 pF + 22 pF (NP0/C0G capacitors; L = ready-made 1.5 uH shielded inductors, or 19
turns of 0.5 mm wire on a T37-2 toroid = 1.45 uH). Calculated with the ready-made inductors: 0.5–0.8 dB loss and SWR
1.1 at 7.040 MHz, 2nd harmonic -33 dB, 3rd -52 dB (toroids: 0.2 dB loss); check the harmonics (14.08 and 21.12 MHz)
with a receiver. (The earlier Butterworth version with an 8 MHz corner had an input SWR near 3 at 7.04 MHz.)

![WTS 40 m low-pass filter](docs/lpf-40m.png)

Built on copper-clad board with three cut islands, or on a 5-lug terminal strip:

![WTS 40 m low-pass filter, build](docs/lpf-40m-build.png)

Keep the transmit antenna away from the receive antennas of the station (the RSP2 longwire); never share one antenna.

### Wiring diagrams

Complete station: Nano, GPS, AD9850, 100 nF capacitor, short coax, low-pass filter, choke and 40 m dipole.

![WTS wiring](docs/wiring.png)

1. Wire the Nano to the GPS and the AD9850 as in the tables above (5 V and GND shared by all three).
2. Solder the 100 nF capacitor to **Sine Wave Out 2**; its other leg goes to the core of a short RG-58 (10–30 cm).
3. Solder the coax shield (braid) to the AD9850 **GND** pin of the same row.
4. BNC male on the other end of the short coax, into the filter **IN** (kit: both switches on **40**).
5. Filter **OUT** → 50 ohm coax → choke at the feed point → dipole (2 × 10.1 m, trimmed for the lowest SWR at 7.040 MHz).

Optional amplifier (2N7000 or BS170, about 50–200 mW), fed from **Sq Wave Out 1** instead of Sine Wave Out 2:

![WTS amplifier](docs/amplifier.png)

Q1 is a 2N7000 or a BS170 (both N-channel, 60 V, TO-92; the 2N7000 is rated 200 mA, enough for this
stage). The pinout is reversed: seen from the flat face the 2N7000 reads S-G-D and the BS170 D-G-S, so the
layouts below show the 2N7000 and the BS170 goes in the same holes turned 180 degrees.

PNG copies for viewing; the SVG files (`docs/*.svg`) are the sources.

Amplifier assembly on a 3 x 7 cm double-sided perfboard (2.54 mm plated holes, top view, with the hole map and the bridges on the bottom side). L1 can be a ready-made 10 uH inductor:

![WTS amplifier on a perfboard](docs/amplifier-perfboard.png)

Or on a terminal strip (ponte de terminais), 7 lugs:

![WTS amplifier on a terminal strip](docs/amplifier-strip.png)

Amplifier and 40 m filter together, schematic and build on one copper-clad board with islands:

![WTS amplifier with the 40 m filter](docs/amp-lpf-40m.png)

It needs no enable pin: when the DDS idles at 0 Hz, C1 + R1 pull the gate to 0 V. After adding it, measure the
output power and set `POWER_DBM` (20 = 100 mW, 23 = 200 mW).

### Power supply

For a station that stays on: a 12 V 3 A wall adapter (XTRAD XT-6012, switching) through a P4 female jack with screw
terminals, and a 7805 linear regulator feeding the 5 V of the Nano, the AD9850, the GPS and the amplifier. The adapter
has almost no 120 Hz ripple and the 7805 cleans the rest; a phone charger alone added mains ripple to the carrier (a copy
120 Hz below it). A 12 V battery (on a float charger) is still a valid alternative. Never a switching DC-DC module after
the adapter; if a self-spot shows noise, add a clip-on ferrite on the adapter cable.

![WTS power supply](docs/power-supply.png)

Parts: 12 V 3 A adapter + P4 female jack with screw terminals, 7805 (TO-220) + small heatsink, 1N4007, 2 × 100 nF (104), 1000 uF 50 V (C2), 100 uF 16 V (C4), in-line fuse holder + 1 A
slow-blow fuse, on/off switch, red/black wire; at the AD9850 pins 100–470 uF 16 V +
100 nF (104).

On a terminal strip (4 lugs):

![WTS power supply on a terminal strip](docs/power-strip.png)

On the 3 x 7 cm perfboard (columns A–K; the amplifier fits in columns L–X):

![WTS power supply on a perfboard](docs/power-perfboard.png)

## Configuration (top of `WTS/WTS.ino`)

| Setting | Meaning |
|---|---|
| `CALLSIGN`, `LOCATOR` | station |
| `POWER_DBM` | real output power; WSPR accepts 0, 3, 7, 10, 13 ... (checked at compile time) |
| `WSPR_TX_HZ` | centre of the 200 Hz WSPR window: 80 m 3570100, 40 m 7040100, 30 m 10140200, 20 m 14097100 |
| `REF_CLOCK_HZ` | calibration of the AD9850 125 MHz oscillator |
| `TX_PERCENT` | share of slots used (WSPR custom 20–33 %) |
| `NMEA_LATENCY_MS` | delay of the NMEA time behind the real second |
| `PA_ENABLE_PIN` | amplifier enable pin, or -1 |
| `GPS_WARMUP_MS` | no transmission this long after the first fix (default 15 min): a cold NEO-6M reports UTC with an old leap-second count, about 3 s off, until it receives the UTC parameters |

### Calibration

1. Let the board warm up about 15 minutes, then let it transmit next to a WSPR receiver (WSJT-X in WSPR mode, dial
   7.038600 MHz USB, or WSM).
2. Frequency: read the frequency of the PU2TKN spot and set
   `REF_CLOCK_HZ = REF_CLOCK_HZ × received_Hz / WSPR_TX_HZ`.
   Example: 125000000 × 7040175 / 7040100 ≈ 125001332.
3. Time: read the **DT** column. DT > 0 (late) → increase `NMEA_LATENCY_MS`; DT < 0 → decrease it. Aim for |DT| < 0.5 s.

## Building

Arduino IDE (Windows): open `WTS/WTS.ino`, board **Arduino Nano**, library **JTEncode** (Etherkit), then Upload.
Serial monitor at 115200 baud shows the GPS state, the next slot and each transmission.

Host test (Linux, no Arduino needed):

```bash
sh tests/run.sh
```

It must end with `all tests passed`.

## Licence and legal

Transmitting needs an amateur radio licence that allows the band and power in use. PU2TKN is class C: 40 m
7.000–7.047 MHz is allowed (the WSPR window 7.0400–7.0402 MHz is inside it); 20 m is class A only
(Anatel Ato 926/2024). Receiving is free on any band.
