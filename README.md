# 261209_TEG

Capacitor-energy controller bench for the TEG body–room sensor. The wiring plan lives in `agent/261209 capacitor controller wiring plan.md` (research folder).

## firmware/bringup

Bring-up firmware for the XIAO nRF52840. Once per second it prints one CSV line over USB serial with the D0 (VOUT) and D1 (VSTORE) divider readings and blinks the LED. It has no I²C, so the nRF cannot power the sensors through SDA/SCL.

- SDK: nRF Connect SDK 3.3.4, board `xiao_ble/nrf52840`, sysbuild on.
- Build in VS Code: nRF Connect panel → Open an existing application → `firmware/bringup` → Add build configuration → board `xiao_ble/nrf52840` → Build.
- Flash: double-press RESET on the XIAO, then drag `build/bringup/zephyr/zephyr.uf2` onto the XIAO-SENSE drive.
- Read: `ls /dev/cu.usbmodem*`, then `screen /dev/cu.usbmodemXXXX 115200` (quit with Ctrl-A then K).

Each reading averages 40 samples over 33.3 ms (two 60 Hz cycles) to cancel mains hum. Columns: `t_ms,d0_raw,d1_raw,d0_span,d1_span,d0_uv,d1_uv,vout_mv,vstore_mv`; the span columns are max − min of the 40 samples. The mV columns use the nominal 2.2 MΩ / 510 kΩ ratio until the ADC calibration replaces it.

## firmware/logger

Logger firmware for the bench runs (2026-12-10). It keeps the bring-up ADC settings and averaging unchanged, so the bring-up calibration pairs stay valid. It adds the ADS1115 (A0 = TEG voltage, ±0.256 V) and the SHT40 on I²C, typed serial commands, and the closed-loop event-rate controller. Full column and command list: top of `src/main.c`, or type `help`.

- Starts in **log-only mode**: one CSV line per second and no I²C at all, so it behaves like bringup until you switch modes.
- I²C guardrails: no internal pull-ups on D4/D5, I²C suspended (pins disconnected) between events, and no I²C while VOUT < `vmin` (3100 mV). Both sensors are reset before the first event and after any skipped or failed one.
- Build: nRF Connect panel → `firmware/logger` → Add build configuration → board `xiao_ble/nrf52840` → Build. Flash `build/logger/zephyr/zephyr.uf2` the same way as bringup.
- Log and send commands: `python tools/serial_logger.py --port /dev/cu.usbmodemXXXX --note "..."`, then type commands (`mode fixed`, `interval 5000`, `probe`, `status`...) into the same terminal and press Enter.
