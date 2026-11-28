# GADIGARAM OS

Retrofuturistic, Teenage Engineering-inspired hybrid watch OS for the **Waveshare ESP32-S3-Touch-AMOLED-2.06** (`410 × 502` QSPI AMOLED, CO5300, FT3168 touch, AXP2101 PMIC, PCF85063 RTC, ES8311 audio codec + NS4150B amp, 32 GB microSD card).

## Key Features
- **Pure Touch Navigation (No Swipes):** Crisp tactile buttons everywhere (`LOCK`, `MUSIC`, `GEMINI`, `CALC`, `< HOME`).
- **Touch-to-Wake & 5-Second Autosleep:** After 5 seconds of inactivity, Gadigaram powers down audio/Wi-Fi, drops CPU to 80 MHz, dims the AMOLED, and displays **only the time** on pure black (`#000000`) with minute-level OLED burn-in shift. Tap anywhere to wake.
- **Hybrid Watch Face (`GADIGARAM`):** Top status bar (SD status, `GADIGARAM` header, 5-segment AXP2101 battery meter), dot-matrix digital clock, RTC date, and lower precision analog chronometer with 3 horological sub-dials.
- **Password Lock Screen:** Salted SHA-256 PIN stored in ESP32 NVS (default PIN: `1234`), mechanical `3 × 4` keypad, shake + terracotta error feedback, and brute-force lockout.
- **SD Card Music Player (`GADIGARAM AUDIO`):** Plays `.mp3` and `.wav` files from `/` or `/music` on the 32 GB microSD card through ES8311 + NS4150B speaker, with spinning pixel-art vinyl, tonearm, live level meter, scrubber, volume, shuffle, and repeat (plus a built-in synth demo track if no files are present).
- **Gemini Live AI (`GEMINI INTERFACE`):** Wireframe retrofuturistic face with blinking/glancing animated eyes and RMS-modulated animated mouth. Configure Wi-Fi and Gemini API key via `/gadigaram.cfg` on the microSD card (works in local interactive mode offline).
- **Retrofuturistic Calculator:** Recessed amber LED display well and `4 × 5` tactile Braun/TE key matrix.

## Build & Flash

```bash
~/.local/bin/arduino-cli compile \
  --fqbn "esp32:esp32:esp32s3:PSRAM=opi,FlashSize=32M,FlashMode=qio,PartitionScheme=app3M_fat9M_16MB,USBMode=hwcdc,CDCOnBoot=cdc" \
  --libraries ./libraries \
  --output-dir ./build \
  ./gadigaram

~/.local/bin/arduino-cli upload \
  --fqbn "esp32:esp32:esp32s3:PSRAM=opi,FlashSize=32M,FlashMode=qio,PartitionScheme=app3M_fat9M_16MB,USBMode=hwcdc,CDCOnBoot=cdc" \
  --port /dev/ttyACM0 \
  --input-dir ./build
```

> On Arch Linux, if `/dev/ttyACM0` reports permission denied, add your user to the `uucp` group (`sudo usermod -aG uucp $USER` and re-login) or run the upload command with `sudo`.
