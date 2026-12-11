# Re-analysis of the 2026-12-10 bench data · 2026-12-11

Second look at every CSV in `261209_TEG/data/` (4 logger files, 64,623 one-second rows, 10:25–18:09, plus `261210_meter_thermocouple.csv`), done with Claude while making the poster. Voltages calibrated throughout (×1.022 VSTORE, ×0.971 VOUT where the firmware had not applied it). Harvest reconstructed offline from the energy balance in 3-min windows: P0 = dE/dt + E_event·(events/s), C = 0.17 F, E_event = 36 µJ. Companion to [[261210 bench log]].

## 1. VOUT regulation knee (all connected data, binned by capacitor voltage)

| Capacitor V | VOUT median | VSTORE − VOUT |
|---|---|---|
| 3.25–3.30 | 3.22 V | 59 mV |
| 3.35–3.40 | 3.32 V | 61 mV |
| 3.45–3.50 | 3.39 V | 69 mV |
| 3.70–3.75 | 3.38 V | 357 mV |
| 4.15–4.20 | 3.39 V | 796 mV |

With the cap above ≈ 3.5 V, VOUT is regulated at 3.38–3.39 V. Below ≈ 3.45 V, whenever the harvest does not cover the VOUT load, VOUT is fed from the capacitor through the LTC3108 at **VSTORE − 60 mV**. Knee ≈ 3.38 + 0.06 ≈ 3.44 V. With the capacitor out (14:22), the harvest alone held VOUT at 3.378 V.

## 2. The "low-voltage trap" and the "stuck sensor" are better explained by harvester stalls

The harvest timeline shows **two kinds of low-harvest periods with the same signature**: the TEG voltage at the ADS1115 rises (the LTC3108 draws less current from the TEG) and the net power into storage falls to ≈ 0 or below, at unchanged thermocouple ΔT.

| Period | Cap V | TEG (ADS) | P0 | Earlier explanation |
|---|---|---|---|---|
| 12:42–13:12 | 3.44–3.56 | (99.8 at 12:38) | +29 to +51 µW | normal |
| 13:15–13:48 | 3.57 → 3.27 | **113–119 mV** | −27 to +40 µW | trap / E_event |
| 14:03–14:18 | 3.27 | (no events) | −2 to −12 µW; VOUT slid 3.40 → 3.22 V over 60 s from 14:03:00 | trap |
| 14:33–15:18 | 4.2 → 3.85 | **99 mV** | +40 to +60 µW | normal |
| 15:23–15:42 | 3.81–3.78 | 94–97 mV | +18 to +60 µW | normal |
| 15:45–15:51 | 3.78–3.76 | **97 → 110 mV within 1 min**; VOUT up 3.387 → 3.413 V | −22 to −30 µW | stuck sensor |
| 16:24–17:12 | 3.78–3.71 | 89–93 mV | +36 to +72 µW | normal |

- **Stuck sensor: not supported.** A sensor drawing extra current would load VOUT down and make the converter pull harder (TEG voltage down). At 15:45 the TEG voltage went up and VOUT went slightly up: the harvester delivered less, the load did not grow.
- **Low-voltage trap: not established.** The harvest dropped at **13:15 at 3.57 V**, before the 5 Hz drain started, and at 15:45 at 3.78 V. The cap charged fine at 3.43–3.47 V at 12:42–12:51. The −4 µW at 3.27 V was measured inside a stall (VOUT slide at 14:03 = harvest stopped reaching VOUT). What *is* established is the VOUT knee (section 1).
- **What ended each stall:** 14:21–14:25 the capacitor swap and precharge; 15:51–15:53 `reset`/`once` together with meter probing of g6 (VAUX) and g2 (TEG+). Both involved handling the board. The 4× jump in 60 Hz pickup at **13:49:13 happened in the same second VOUT came back into regulation**, also consistent with something physical moving.
- **Leading hypothesis:** an intermittent contact in the TEG → LTC3108 input path (TEG lead in j2, the white jumper to i30, or the LTC module's VIN lead in i2). A poor contact adds series resistance: the LTC3108 draws less current, the TEG's terminal voltage rises, and the harvest drops. To test: measure the TEG voltage at g2 and at the LTC VIN pin at the same time while wiggling each lead; a stall should show as a difference between the two.

## 3. Cost per sensing event

| Method | E_event |
|---|---|
| Open loop at 4.2 V: idle +43 µW, then 5 Hz −137 µW (14:51) | 36 µJ |
| Same run, later windows (3.9 V) | 33 µJ |
| Step-response time constant, P and PI (195, 205 s; Kp 130) | 38–39 µJ |
| Open loop at 3.5 V, 13:18 (assumed P0 = +38) | 38.6 µJ (**contaminated**: stall began 13:15) |
| Regression of dE/dt on rate inside closed-loop runs | 18–29 µJ (biased: P0 moved together with the rate) |

Use **≈ 33–38 µJ**. The closed-loop regressions disagree because the harvest changed on minute timescales during those runs.

## 4. Thermocouples lag the TEG

During the ice run the TEG voltage rose 90 → 126 mV within 2 min and then stayed flat (125–128 mV, harvest est. flat ≈ 210 µW) while the thermocouple ΔT kept climbing 16.8 → 21.3 °C for 12 more minutes. At ice-off the TEG voltage fell back to 95 mV within 2 min while the thermocouples still read ΔT = 19.5 °C. The probes (hot-plate surface, heat-sink base) are slower and further from the junctions than the TEG itself. **The TEG voltage is the better ΔT signal**, which is the project's premise. Fit across the session: TEG = 3.2 mV/°C · ΔT + 57 mV, r = 0.69, poor because of that lag.

## 5. Noise: model validated

- ADC noise in quiet log windows: σ ≈ 1.9–2.0 mV per reading (better than the ±4 mV assumed yesterday).
- Rate jitter, settled stretches: **PI measured 0.039 Hz vs 0.035 predicted; estimator measured 0.019–0.029 Hz vs 0.026 predicted** (model integrated over 0–π rad/s with σ = 2 mV per reading). The noise Bode plot is now checked against data.

## 6. Other

- Self-discharge, cap on its divider only (10:27–11:45, 5.1 V): ≈ −25 to −35 µW (divider ≈ 9.6 µW, meter ≈ 2.6 µW, rest leakage); k₀ fell from 7.5 to 6.3 ×10⁻⁶ s⁻¹ over the hour.
- Meter-probe discharges at 10:48, 11:38 and 15:53 (each a sharp drop with partial rebound).
- 21,006 sensing events 16:19–18:09, zero I²C errors.

## Corrections for the poster

- Replace "low-voltage trap below 3.4 V" with the VOUT knee at ≈ 3.44 V plus "harvester stalls" as an open problem.
- Drop "stuck sensor" (15:40); call it a harvester stall with the TEG-voltage evidence.
- E_event: 33–38 µJ (drop the 38.6 µJ point).
- ΔT 13 → 21 °C: quote the TEG voltage (90 → 126 mV) as the primary signal; thermocouple ΔT lags.
- Add: noise model validated (PI 0.039 vs 0.035 Hz; estimator 0.029 vs 0.026 Hz).
