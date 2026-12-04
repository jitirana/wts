# WTS – WSPR Transmitter System

Arduino Nano + AD9850 + NEO-6M WSPR beacon for PU2TKN (HI03). One sketch: `WTS/WTS.ino` (the folder name must match the
sketch name for the Arduino IDE). Overview, wiring and calibration: `README.md`.

## Talking to the user
- Answer in **Brazilian Portuguese**. Code, comments, commit messages and docs stay in English; the messages the sketch
  prints on the serial monitor stay in Portuguese (the user reads them).
- The user builds and uploads with the **Arduino IDE on Windows** and gets the code through **GitHub Desktop**
  (Fetch origin → Pull). Say which file to open and that the sketch must be uploaded again after a pull.

## Workflow
1. New work goes on a **branch**; merge into `main` only when the user asks ("faz o merge"), with `git merge --no-ff`.
2. Run `sh tests/run.sh` (host test with stub Arduino headers in `tests/stubs`); it must end with `all tests passed`.
   New behaviour gets a check in `tests/host_test.cpp`.
3. Push the branch; the user switches branch in GitHub Desktop, uploads and reports the serial monitor output / spots.

## Rules of the code
- AVR (2 KB RAM): no `String`, no dynamic memory, long texts in `F("...")`.
- Never leave RF on outside a transmission: idle is `ddsIdle()` (0 Hz) and the amplifier off.
- Nothing may disturb symbol timing during TX (`loop()` only runs `serviceTransmission()` then).
- `POWER_DBM` must be a valid WSPR value (static_assert).
- Transmitting is the user's licensed activity: keep the low-pass filter, TX_PERCENT and band notes in the docs.
