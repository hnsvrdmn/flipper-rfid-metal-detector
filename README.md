# Flipper Zero RFID Metal Detector

A Flipper Zero application that repurposes the 125kHz RFID antenna to act as a makeshift metal detector.

## Features
- **Auto-calibration**: at startup (and on demand) the app measures the empty-field reference value instead of using a fixed one.
- **Adaptive baseline**: the reference slowly follows temperature/position drift while nothing is detected.
- **Bidirectional detection**: the signed delta is shown (`-` = pulse shrinks, `+` = grows), as different metals shift the signal in different directions.
- **Hysteresis**: alarm turns on at the sensitivity threshold and off at 80% of it, avoiding flicker.
- **Visual & Audio Feedback**: bar graph with threshold marker and peak-hold marker, Geiger-style beeps (faster and higher-pitched as metal gets closer), vibration and LED.
- **"No signal" detection**: distinguishes a disconnected/silent coil from real metal.
- **Persistent settings**: sensitivity and alert mode are saved to `apps_data/rfid_metal_detector/settings.bin` on the SD card.

## Controls
- **Left / Right**: decrease / increase sensitivity (hold to repeat).
- **OK**: cycle alert modes (Sound+Vibro, Sound, Vibro, None).
- **Hold OK**: recalibrate (keep the Flipper away from metal).
- **Up / Down**: open/close help.
- **Back**: exit (saves settings).

## Usage and calibration
1. Hold the Flipper in the air, away from metal, and start the app: "Calibrating..." takes about 2 seconds.
2. Bring the back/top of the Flipper (where the antenna is) close to the object.
3. Read the value: `Metal -N` is the deviation from the reference, `Pk` the recent peak, `Ref` the reference.
4. If you get false alarms, raise the sensitivity threshold (Right); if you miss small objects, lower it (Left). Recalibrate with a long OK press when you change environment.

## Troubleshooting
- **NO SIGNAL**: the comparator produces no pulses; reboot the Flipper and make sure no other RFID app is running.
- **Constant alarm**: recalibrate away from metal, or raise sensitivity.
- **No sound**: the speaker may be in use by another app, or the mode is set to Vibro/None.

## How It Works

Instead of reading RFID tags, the app repurposes the 125kHz antenna as a raw induction coil. By keeping the field active, it measures the duration of the positive half-waves via timer captures. Metal in the field creates eddy currents that change the coil's amplitude, altering the comparator output and thus the measured pulse width. The app compares a moving average of these values with the calibrated baseline.

## Limitations

Range and accuracy are limited (a few cm at most). This tool is educational and experimental, not a replacement for a dedicated metal detector.

## Installation

Download the pre-compiled `.fap` from the Releases page (or the CI artifacts) and copy it to `apps/Tools/` on the SD card.

### Build from Source
1. Clone this repository into your firmware (`applications_user/rfid_metal_detector`) or an empty directory for `ufbt`.
2. Compile with `ufbt` or `./fbt fap_rfid_metal_detector`.
3. Copy the `.fap` to `apps/Tools/`.

### Tests
The detection logic lives in `src/detector_logic.h` (no Flipper dependencies):
`gcc -Wall -Wextra -o test_detector tests/test_detector_logic.c && ./test_detector`

## Credits & License
Created by AI (with Tommy's assistance). Licensed under the MIT License (see `LICENSE`).
