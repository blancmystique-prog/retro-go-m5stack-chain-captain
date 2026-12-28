# Retro-Go for M5Stack Chain Captain (SKU C160)

A port of [ducalex/retro-go](https://github.com/ducalex/retro-go) to the **M5Stack Chain Captain (SKU C160)**, an ESP32-S3R8 handheld with a 1.54" 240x240 display, used together with the **M5Stack Chain Joystick (U205)**.

The Chain Captain has **no microSD slot**. ROMs are stored in a 12 MB FAT partition (`vfs`) in the internal 16 MB flash, and you upload them over Wi-Fi through Retro-Go's built-in web file server, which the device serves from its own access point.

> Port by **Olivier Gauthier / le Labo**. Based on retro-go by ducalex and contributors. Licensed under **GPLv2**, same as upstream (see [COPYING](COPYING) and the upstream [README](README.retro-go.md)).

## Supported emulators

The image is built from `launcher`, `retro-core` and `prboom-go` (see `components/retro-go/targets/m5stack-chain-captain/env.py`):

| System | ROM folder (on the device) | Extensions |
| --- | --- | --- |
| Nintendo Entertainment System | `/roms/nes` | `nes fc fds nsf zip` |
| Super Nintendo | `/roms/snes` | `smc sfc zip` |
| Game Boy | `/roms/gb` | `gb gbc zip` |
| Game Boy Color | `/roms/gbc` | `gbc gb zip` |
| Game & Watch | `/roms/gw` | `gw` |
| Sega Master System | `/roms/sms` | `sms sg zip` |
| Sega Game Gear | `/roms/gg` | `gg zip` |
| ColecoVision | `/roms/col` | `col rom zip` |
| PC Engine | `/roms/pce` | `pce zip` |
| Atari Lynx | `/roms/lnx` | `lnx zip` |
| DOOM | `/roms/doom` | `wad zip` |

Game Boy Advance, Mega Drive and MSX are listed by the upstream launcher but are **not** included in this build. Performance of the heavier cores (for example SNES) on this device has not been documented. Total storage for ROMs, saves and config is about 12 MB.

No ROMs are included. Use homebrew or games you own.

## Hardware required

- **M5Stack Chain Captain, SKU C160** (ESP32-S3R8, 16 MB flash, 8 MB octal PSRAM, 240x240 JD9853A LCD, ES8311 audio codec)
- **M5Stack Chain Joystick, SKU U205**, connected to the Captain's `PORT.CHAIN` connector. Plug the Captain into the joystick's **`IN`** port.
- Optional: **M5Stack Chain Angle, SKU U208**, daisy-chained anywhere on the chain, used as a volume knob.
- A USB-C **data** cable.

The firmware turns on the 5 V supply to `PORT.CHAIN` (M5PM1 + M5IOE1) at boot. It talks to the chain over UART1 (TX GPIO18, RX GPIO17, 115200 baud) and enumerates the devices automatically. It re-scans about every 2 seconds while no joystick is found, so hot-plugging works. The joystick and the angle sensor can be in any order.

## Controls

| Retro-Go key | Physical control |
| --- | --- |
| Up / Down / Left / Right | Chain Joystick (dead zone ±45 on the int8 axes) |
| **Select** | Chain Joystick click (press the stick) |
| **A** | **KEYA** (labelled OK), GPIO1 |
| **B** | **KEYB** (labelled PREV), GPIO4 |
| **Start** | **KEYC** (labelled NEXT), GPIO5 |
| Volume (optional) | Chain Angle (U208) knob |

### Combos

| Combo | Action |
| --- | --- |
| **KEYC (Start) + Joystick click (Select)** | In game: opens the Retro-Go game menu (save/load state, reset, quit). In the launcher: opens the About menu. |
| **KEYC (Start) + KEYA (A)** | Opens the Options menu (volume, brightness, scaling, Wi-Fi options, file server, ...) |
| Hold **KEYA (A)** during boot | Recovery mode |

The combos only trigger when exactly those keys are pressed, because the virtual-key mapping requires an exact match.

## Power button, sleep and wake

- The red power button is **not read by the firmware**. The M5PM1 power-management chip handles it in hardware.
- The port hooks Retro-Go's `rg_system_shutdown()` and `rg_system_sleep()` to a clean power-off sequence (`m5_chain_captain_power_off()`). It mutes the speaker amp, turns off the LCD backlight and LCD/codec power, cuts the `PORT.CHAIN` 5 V, then sends the M5PM1 shutdown command (`0xA1` to register `0x0C`).
  - **On battery**, the M5PM1 cuts power. A **single short click on the red power button** powers it back on (cold boot).
  - **On USB-C**, VBUS keeps the board powered. The firmware then falls back to ESP32-S3 deep sleep, and **KEYA (GPIO1)** is set as the wake source. A click on the red power button also resets/wakes it.
- Note: in this codebase nothing calls `rg_system_shutdown()` or `rg_system_sleep()`. There is no "Sleep" or "Power off" menu entry, so this sequence is not reachable from the UI yet. To turn the device off, use the power button as you normally would on the Chain Captain.

## Uploading ROMs over Wi-Fi (SoftAP)

On first boot the internal `vfs` partition is formatted if needed. The firmware then creates `/roms/{nes,gb,gbc,sms,gg,pce,gw,doom}` and writes a default Wi-Fi config to `/retro-go/config/wifi.json` (only if that file does not exist yet):

```json
{
  "ssid0": "RetroGo-Captain",
  "password0": "retrogo123",
  "mode0": 1
}
```

`mode0: 1` means slot 0 is an **access point**. The radio does **not** start by itself, because Wi-Fi is disabled by default. To upload ROMs:

1. In the launcher, press **KEYC + KEYA** to open **Options**.
2. Go to **Wi-Fi options**, then **Wi-Fi enable**, and turn it **On**. The device starts the access point **`RetroGo-Captain`** (WPA2 password **`retrogo123`**).
3. On your computer or phone, join the `RetroGo-Captain` Wi-Fi network.
4. Open **http://192.168.4.1/** in a browser. This is the Retro-Go web file server, which is enabled by default in the launcher. If it is off, turn it on under launcher **Options**, then **File server**.
5. Upload your ROMs into the matching `/roms/<system>` folder, then go back to the launcher and browse the list.

Other notes:
- The launcher **Options** menu also has **Wi-Fi options**, then **Wi-Fi access point**. That is the upstream shortcut, and it always starts an AP with SSID `retro-go` and password `retro-go`, also at http://192.168.4.1/.
- To join your home Wi-Fi instead, edit `/retro-go/config/wifi.json` with the file manager (set `mode0` to `0` for station mode), or use **Wi-Fi options**, then **Manage networks**.
- Once Wi-Fi has been enabled, it stays enabled on the next boot.

## Flashing the prebuilt image

Download `retro-go-m5stack-chain-captain.img` from the [Releases](../../releases) page (v1.0.0).

```bash
pip install esptool
esptool --chip esp32s3 --port /dev/cu.usbmodemXXXX --baud 460800 write_flash 0x0 retro-go-m5stack-chain-captain.img
```

- Replace the port with yours: `/dev/cu.usbmodem*` on macOS, `/dev/ttyACM*` on Linux, `COMx` on Windows.
- If the board is not detected, put it in download mode: hold the power button until the green LED on the side blinks.
- The image is a full 16 MB flash image written at offset `0x0`. It contains the bootloader, the partition table, the launcher, retro-core, prboom-go and an empty `vfs` partition. Writing it erases ROMs already stored on the device.
- Verify the download (v1.0.0):
  - Size: `15597824` bytes
  - SHA-256: `e3fa373073b094f320efcb499ed343138cbca6a97b6ceea4589aa0b901b76c50`

## Building from source

You need ESP-IDF (upstream supports 4.4 to 5.3; this port was built with **ESP-IDF v5.3.2**). See upstream [BUILDING.md](BUILDING.md).

```bash
git clone -b chain-captain https://github.com/blancmystique-prog/retro-go-m5stack-chain-captain.git
cd retro-go-m5stack-chain-captain
. $IDF_PATH/export.sh

# Build all apps for the target and pack a flashable image with a 12 MB FAT partition
python rg_tool.py --target m5stack-chain-captain --fatsize 12M build-img
# -> retro-go_<version>_m5stack-chain-captain.img

# Or build and flash directly
python rg_tool.py --target m5stack-chain-captain --fatsize 12M --port /dev/cu.usbmodemXXXX install
```

You can also build a single app with `idf.py`, for example `cd launcher && idf.py -DRG_BUILD_TARGET=RG_TARGET_M5STACK_CHAIN_CAPTAIN build`. Packing the multi-app image still requires `rg_tool.py`.

## Port changes

- New target `components/retro-go/targets/m5stack-chain-captain/`:
  - `config.h`: pins, JD9853A init, button and combo maps
  - `chain_captain_hw.c/.h`: M5PM1/M5IOE1 power rails, backlight, ES8311/AW8737A audio, battery, first-boot storage and default SoftAP config, M5Chain UART protocol, power-off
  - `env.py`, `sdkconfig`
- Small hooks guarded by `RG_TARGET_M5STACK_CHAIN_CAPTAIN` in `components/retro-go/`: `CMakeLists.txt`, `config.h`, `drivers/audio/i2s.c` (I2S MCLK + codec enable), `drivers/display/ili9341.h` (backlight through M5IOE1), `rg_display.c` (default scaling FULL), `rg_i2c.c` (100 kHz I2C), `rg_input.c` (chain keys, battery), `rg_system.c` (board init, first boot, power-off).

## Credits and license

- Port: **Olivier Gauthier / le Labo**
- Upstream: [ducalex/retro-go](https://github.com/ducalex/retro-go) and its emulator cores and contributors
- Hardware references: M5Stack documentation and libraries for the Chain Captain, M5PM1, M5IOE1 and M5Chain

Licensed under the **GNU General Public License v2.0**, like upstream retro-go. See [COPYING](COPYING). The upstream license notes also apply: the Lynx emulator (handy) is zlib-licensed.
