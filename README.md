# NNV – Hands-Free Wearable and Street-Pole Network for Redundant Women's Safety Alerting

NNV Inventors – Kapalanayakam Kaviraj, Bt/Bw/Navatkadu Namagal Vidyalayam

Two ESP32 nodes give **two independent alert paths**:

| Node | Folder | Role |
|---|---|---|
| 1 – Shoe wearable | `node1_shoe/` | MPU6050 detects a stomp pattern or a fall (or PANIC held 1 s) → 5 s cancel window → SMS with GPS link to guardian **and** ESP-NOW broadcast every 1 s |
| 2 – Street pole | `node2_pole/` | Listens on ESP-NOW → two-tone siren + strobes at the scene **and** a second backup SMS with the pole location and wearer's GPS |

```
 [Shoe: MPU6050 + NEO-8M + SIM800L]                 [Pole: siren + strobes + SIM800L]
        |  SMS #1 (GSM) ---------> Guardian <--------- SMS #2 (GSM, backup)  |
        |                                                                    |
        +------------- ESP-NOW broadcast, 2.4 GHz, channel 1 --------------->+
```

`common/` holds the shared ESP-NOW packet format (`alert_packet.h`, CRC-16 protected) and the SIM800L SMS driver (`sim800_sms.h`).
`PROMPTS.md` lists the build prompts used to create this project, in order.

## Wokwi parts vs. real hardware

| Function | Real hardware | In Wokwi |
|---|---|---|
| Motion | MPU6050 (I2C 21/22) | `wokwi-mpu6050`: drag the acceleration sliders |
| Display | SSD1306 128×64 | `board-ssd1306` |
| GPS | u-blox NEO-8M on UART2 (RX16/TX17) | No Wokwi part: falls back to simulated coordinates (`gps <lat> <lon>` command) |
| SMS | SIM800L on UART1 | No Wokwi part: AT command transcript printed as `[GSM-SIM]` lines |
| ESP-NOW | Real 2.4 GHz radio | Initialises and sends, but each Wokwi simulation runs **one** ESP32, so Node 1 packets can't reach Node 2. Use Node 2's `inject` command instead. |

The `wokwi` PlatformIO environment sets `NNV_SIMULATION=1`. The `hardware` environment turns off all emulation.

## Build

Requires PlatformIO (`pip install platformio`, or the PlatformIO VS Code extension).

```bash
cd node1_shoe && pio run -e wokwi     # -> .pio/build/wokwi/firmware.bin/.elf
cd ../node2_pole && pio run -e wokwi
```

For real boards use `pio run -e hardware -t upload`.

## Run in Wokwi (VS Code)

1. Open `D:\Doc\NNV` in VS Code (the Wokwi extension must be installed and licensed: run **Wokwi: Request a New License** once).
2. `F1` → **Wokwi: Select Config File** → pick `node1_shoe/wokwi.toml` (or `node2_pole/wokwi.toml`).
   You can also open the node folder itself as the workspace.
3. `F1` → **Wokwi: Start Simulator**. Click into the serial monitor to type commands.

### Node 1 – shoe

| Try this | Expected |
|---|---|
| Hold **PANIC** ≥ 1 s | Immediate `ALERT`: `[ESPNOW] ALERT ... sent` every second, `[GSM-SIM]` SMS transcript |
| Click MPU6050, move **accelZ** 1 g → 2 g → 1 g three times within 2.5 s | `STOMP` → 5 s countdown with beeps → ALERT |
| Same, but press PANIC during the countdown | `countdown cancelled ... (false trigger)` |
| Set all accel axes to 0 g briefly, then accelZ to 2 g | `FALL` → countdown |
| Hold PANIC 3 s while ALERT is active | CANCEL packets sent and alert ends |
| Serial: `stomp`, `fall`, `panic`, `cancel`, `gps 7.73 81.69`, `status` | Same paths without the sliders |

### Node 2 – street pole

| Try this | Expected |
|---|---|
| Serial: `inject` (or hold the button 2 s) | `NEW EMERGENCY` → siren wail + alternating red strobes, backup SMS transcript |
| Serial: `cancel` | Matching CANCEL → siren off, "cancelled" SMS |
| Short press the button / `silence` | Siren off. The backup SMS is still sent. |
| Do nothing for 60 s after `inject` | `no packets for 60 s -> siren off` |
| Green LED | Heartbeat blink = ESP-NOW receiver running |

## Configuration

- `node1_shoe/src/config.h`: guardian number, pins, all detection thresholds (`IMPACT_G`, `STOMP_*`, `FREEFALL_*`), countdown, SMS retries.
- `node2_pole/src/config.h`: pole id and fixed location, backup number, siren timing.

See `TEST_PLAN.md` for how to validate thresholds, GPS, SMS and radio range.
