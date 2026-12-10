# Bench log · capacitor-energy controller · 2026-12-09

Running record of bench readings and findings, written by Claude from the camera view (Zoom) and the serial CSV (VS Code). Times are local (EST). The wiring is in [[261209 capacitor controller wiring plan]].

## Setup for this session

- Firmware: `261209_TEG/firmware/bringup` with averaging (40 samples over 33.3 ms), no I²C. Port `/dev/cu.usbmodem1101` (nRF); `/dev/cu.usbmodem2101` is the ESP32 precharge supply. nRF booted about 21:39.
- Meter on g22 (capacitor +), DC V. Input resistance not yet recorded.
- Thermocouple on the two TEG faces. TEG connected to the LTC3108 at about 21:59, hot plate on.
- Capacitor precharged to 4.4 V at 21:17 (stopped by pulling the jumper), installed about 21:33 at 4.23 V.

## Findings so far

- **I²C backfeed confirmed and removed.** With the old firmware, g12 sat at 3.17 V with no TEG and no capacitor; pulling i56/i58 dropped it to 0. With the bring-up firmware (no I²C) and the bus reconnected, g12 reads 29.2 mV.
- **Meter leads on a divider midpoint inject mains hum.** With the probe on g54, D1 read 1.7–6.2 V on a 4.2 V capacitor. Off the midpoint, about ±50 mV; with 40-sample averaging, about ±4 mV.
- **ADC offsets before calibration:** D0 reads about 3% high (3.43 V vs 3.33 V meter), D1 about 2.3% low (3.879 V vs 3.97 V meter).
- **Fast-charged supercap sags while charge soaks in:** 4.40 → 4.30 V in the first minute after charging, then about 6 mV/min after 5 minutes, 2 mV/min after 12 minutes, when standing alone.

- **About 240 µW drain traced to the sensor branch (22:17).** With the TEG out and sensors powered, the capacitor fell about 35 mV/min. Pulling h12 → i32 (VOUT feed to the ADS1115 and SHT40) stopped it: flat within ±2 mV for 95 s. Dividers, LTC3108, meter and capacitor leakage together are below about 10 µW. Next: find which sensor board draws it.

- **The 240 µW drain was a stuck sensor state, cleared by the 22:17 power cycle (22:29).** With both sensors powered and the SHT40 back on the bus, the capacitor falls about 5.6 mV/min (≈33 µW), not 35 mV/min. Which chip was stuck is unknown; both lost power at 22:17. The logger firmware should reset both at startup (ADS1115 general-call reset, SHT40 soft reset) and set the ADS1115 to single-shot explicitly.
- **Possible ~20 µW extra when the SHT40 is on the bus.** Off the bus: ~2 mV/min (≈12 µW); on the bus: ~5.6 mV/min (≈33 µW). Each window is only ~90 s (±8 µW), and the first one may still include recovery from the earlier load, so this needs a longer comparison before it counts. A likely path is the SHT40 board's VIN-side pull-ups, fed from the bus while VIN floats.

- **First harvest readings are not yet trustworthy (23:05).** With the TEG in and sensors idle, the capacitor rose ~7 mV/min (22:48–22:51), ~5.5 mV/min (22:51–22:58), then ~0.9 mV/min (22:58–23:05) at a steady ΔT ≈ 21–24 °C. A falling slope at constant ΔT points to the capacitor recovering from the 21:59–22:17 drain (charge flowing back out of its inner layers), which adds a rise unrelated to harvest. The 23:05 and 23:12 windows agree at ≈ 1 mV/min (≈ 6–7 µW net), i.e. a harvest of roughly 25 µW at ΔT ≈ 24 °C if idle is ≈ 20 µW, but even that may still include recovery. Harvest numbers need a conditioned capacitor and a longer window.

- **Session result (23:54): harvest ≈ 30 µW against ≈ 20 µW idle at ΔT ≈ 24 °C (hot plate level 2).** Over 49 minutes (23:05–23:54) the capacitor rose 79 mV with the sensors idle, ≈ 1.6 mV/min ≈ 10 µW net. 10–15-minute windows swung 0.9–2.6 mV/min at constant ΔT, so use the long average. Provisional until C is calibrated on a conditioned capacitor.

## Readings

| Clock | Meter g22 (V) | Hot face (°C) | Cold face (°C) | ΔT (°C) | t_ms | d0_raw | d1_raw | vout_mv | vstore_mv | Note |
|---|---|---|---|---|---|---|---|---|---|---|
| 22:05 | 3.97 | 46.5 | 23.9 | 22.6 | 1526838 | 8796 | 9968 | 3423 | 3879 | First logged pair |
| 22:08 | 3.84 | 46.1 | 23.9 | 22.2 | 1736216 | 8796 | 9653 | 3423 | 3756 | Draining ~35 mV/min (≈240 µW) with TEG connected, sensors idle (no I²C) |
| 22:10 | 3.78 | 46.2 | 23.9 | 22.3 | 1829938 | 8791 | 9518 | 3421 | 3704 | Still ~33 mV/min after the TEG+ lead was to be pulled at j2 |
| 22:13 | 3.66 | 46.1 | 23.9 | 22.2 | 2040313 | 8819 | 9205 | 3432 | 3582 | TEG out. An orange row-12 jumper pulled; vout_mv fell to ~30 mV at t≈2041 s |
| 22:15 | 3.60 | 46.0 | 23.9 | 22.1 | 2141008 | 79 | 9058 | 30 | 3525 | Still ~37 mV/min. D0 reads 0, so the pulled jumper looks like i12 → j20 (D0 divider), not h12 → i32 |
| 22:17 | 3.55 | 46.0 | 24.0 | 22.0 | 2267628 | 8818 | 8921 | 3431 | 3471 | i12 → j20 restored; h12 → i32 pulled (ADS and SHT unpowered) at t≈2257 s; recovered 3454 → 3471 within 10 s |
| 22:19 | 3.55 | — | — | — | 2362347 | 8809 | 8921 | 3428 | 3471 | Flat for 95 s: with the sensors off, the rest of the harvested side draws < ~10 µW |
| 22:22 | 3.53 | — | — | — | 2561755 | 8821 | 8888 | 3433 | 3459 | h12 → i32 restored, h32 → i40 pulled (ADS powered, SHT off): 3466 → 3459 in 96 s, ~4 mV/min (≈25 µW, partly recovery) |
| 22:26 | 3.52 | 45.4 | 23.9 | 21.5 | 2742219 | 8831 | 8860 | 3436 | 3448 | h32 → i40 restored at ~22:24, then the SHT SDA/SCL leads (j44, j46) pulled about 15 s later: 3451 → 3448 in 86 s, ~2 mV/min (≈12 µW). SHT powered but off the bus |
| 22:29 | 3.50 | 45.9 | 23.9 | 22.0 | 2980511 | 8799 | 8808 | 3424 | 3427 | j44/j46 plugged back in at ~22:27 (SHT powered and on the bus): 3436 → 3427 in 97 s, ~5.6 mV/min (≈33 µW). The 240 µW drain did not return |
| 22:48 | 3.43 | 44.7 | 23.7 | 21.0 | 4096194 | 8870 | 8623 | 3452 | 3355 | All jumpers restored, meter back on g22, TEG+ in j2 at ~22:47 |
| 22:51 | 3.44 | 45.0 | 23.6 | 21.4 | 4249738 | 8831 | 8668 | 3436 | 3373 | Rising +18 mV in 154 s ≈ 7 mV/min ≈ 41 µW net into the capacitor (nominal 0.1 F) |
| 22:58 | 3.49 | 47.0 | 23.6 | 23.4 | 4698405 | 8908 | 8773 | 3466 | 3414 | +41 mV in 449 s since 22:51 ≈ 5.5 mV/min ≈ 33 µW net; harvest ≈ 53 µW. Hot plate level 2. ESP32 5 V pin measured 5.17 V |
| 23:05 | 3.50 | 47.4 | 23.7 | 23.7 | 5146076 | 8883 | 8792 | 3457 | 3421 | +7 mV in 448 s since 22:58 ≈ 0.9 mV/min ≈ 6 µW net. Slope fell sharply at constant ΔT |
| 23:12 | 3.50 | 47.1 | 23.6 | 23.5 | 5547882 | 8916 | 8806 | 3470 | 3427 | +7 mV in 402 s since 23:05 ≈ 1.0 mV/min ≈ 7 µW net. Same as the previous window, so the rebound looks mostly over |
| 23:17 | 3.51 | 47.1 | 23.6 | 23.5 | 5841012 | 8893 | 8824 | 3461 | 3436 | +9 mV in 293 s since 23:12 ≈ 1.8 mV/min. Since 23:05: +15 mV in 695 s ≈ 1.3 mV/min ≈ 8 µW net |
| 23:30 | 3.54 | 47.7 | 23.5 | 24.2 | 6651605 | 8885 | 8896 | 3457 | 3462 | +27 mV in 811 s since 23:17 ≈ 2.0 mV/min ≈ 12 µW net, harvest ≈ 32 µW. Since 23:05: +42 mV in 25 min ≈ 1.7 mV/min. Slope creeping up as the hot face warms |
| 23:45 | 3.55 | 47.7 | 23.5 | 24.2 | 7560905 | 8850 | 8935 | 3444 | 3477 | +14 mV in 909 s since 23:30 ≈ 0.9 mV/min ≈ 6 µW net. Window slopes since 23:05 swing 0.9–2.0 mV/min at constant ΔT; the 40-min average 23:05–23:45 is +56 mV ≈ 1.4 mV/min ≈ 8 µW net, harvest ≈ 28 µW at ΔT ≈ 24 °C |
| 23:54 | 3.57 | 47.7 | 23.4 | 24.3 | 8083352 | 8864 | 8996 | 3449 | 3501 | +23 mV in 522 s since 23:45 ≈ 2.6 mV/min. Last reading of the night. 23:05–23:54: +79 mV in 49 min ≈ 1.6 mV/min ≈ 10 µW net, harvest ≈ 30 µW at ΔT ≈ 24 °C |

## Direct current readings (meter in series, 2 mA range, 1 µA resolution)

| Clock | Meter in place of | Reading | Meaning |
|---|---|---|---|
| 22:38 | h32 → i40 (SHT40 supply) | 0.000 mA | SHT40 idle < ~0.5 µA (< ~2 µW) |
| 22:43 | i12 → j20 (VOUT divider feed, red f12, black i20) | 0.001 mA | Check of a known load: 3.33 V / 2.71 MΩ = 1.23 µA, so the setup works |
| 22:45 | h12 → i32 (ADS1115 + SHT40 supply, red h12, black i32) | 0.003 mA | Sensors together ≈ 3 µA ≈ 10 µW at 3.33 V; with SHT40 < 0.5 µA, the ADS1115 board is ≈ 2.5–3 µA (datasheet power-down 0.5 µA typ, 2 µA max). Possibly includes bus pull-up current into the SHT40 board's floating VIN side |

**Idle budget on the harvested side (22:45):** sensors ≈ 10 µW + two dividers ≈ 9 µW (VOUT ≈ 4 µW, VSTORE ≈ 4.5 µW at 3.5 V) + meter on g22 ≈ 1 µW ≈ 20 µW total, consistent with the ≈ 12–33 µW capacitor slopes and the SOP's "about 20 µW idle".
