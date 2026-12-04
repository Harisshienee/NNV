# NNV Inventors – Build Prompts (Wokwi Simulation)

Project: **A Hands-Free Wearable and Street-Pole Network for Redundant Women's Safety Alerting**
Team: NNV Inventors – Kapalanayakam Kaviraj, Bt/Bw/Navatkadu Namagal Vidyalayam

Run these prompts **one by one, in order**. Each prompt builds on the result of the one before it.
When Prompt 8 is done, the product is ready to run in the **Wokwi for VS Code** extension.

---

## Prompt 1 – Project scaffold and shared radio protocol

> Create a PlatformIO workspace with two firmware projects, `node1_shoe/` (wearable shoe unit) and
> `node2_pole/` (street-pole unit), plus a `common/` folder shared by both.
> In `common/alert_packet.h` define the ESP-NOW payload `AlertPacket` (packed struct): magic number,
> protocol version, packet type (ALERT / CANCEL), trigger source (BUTTON / STOMP / FALL / TEST),
> GPS source (NONE / LIVE / LAST_KNOWN / SIMULATED), device id, alert id, sequence number, latitude,
> longitude, uptime and a CRC-16. Add helpers to seal a packet (compute CRC), validate a received
> buffer, and turn enum values into readable names. Both projects target `esp32dev`, Arduino
> framework, `espressif32@6.9.0`, and have two environments: `wokwi` (`NNV_SIMULATION=1`) and
> `hardware` (`NNV_SIMULATION=0`).

## Prompt 2 – Node 1 (shoe) Wokwi circuit

> Create `node1_shoe/diagram.json` and `node1_shoe/wokwi.toml` for Wokwi. Parts: ESP32 DevKit-C v4,
> MPU6050 accelerometer (I2C SDA 21 / SCL 22), SSD1306 128x64 OLED on the same I2C bus (0x3C),
> red PANIC push-button on GPIO 4 (to GND, internal pull-up), red status LED on GPIO 2 through a
> 220 Ω resistor, and a small buzzer on GPIO 25. Connect the serial monitor to TX/RX.
> The NEO-8M GPS (UART2, RX 16 / TX 17) and SIM800L GSM modem (UART1, RX 14 / TX 27) have no
> Wokwi part, so document that they are emulated in firmware when `NNV_SIMULATION=1`.
> `wokwi.toml` must point at `.pio/build/wokwi/firmware.bin` and `firmware.elf`.

## Prompt 3 – Node 1 distress detection

> In `node1_shoe/src/main.cpp`, read the MPU6050 at 50 Hz and compute total acceleration in g.
> Detect: (a) **stomp pattern** – 3 impacts above the impact threshold within 2.5 s (impacts are
> debounced and use hysteresis); (b) **fall** – free-fall (< 0.4 g for ≥ 80 ms) followed by an
> impact within 1 s; (c) **manual** – PANIC button held for 1 s. Put every threshold in
> `node1_shoe/src/config.h`. Automatic triggers enter a 5 s **COUNTDOWN** (beeping, OLED shows
> “press to cancel”) so a false trigger from walking/running can be cancelled; manual triggers go
> straight to ALERT. Holding the button 3 s during ALERT cancels it.

## Prompt 4 – Node 1 location, SMS and ESP-NOW alert paths

> Add GPS handling with TinyGPSPlus on UART2: use a live fix if fresh, else the last known fix, else
> (simulation only) the configured simulated coordinates. Add a SIM800L SMS driver on UART1
> (AT, AT+CMGF=1, AT+CMGS, Ctrl-Z, wait for +CMGS) with up to 3 retries 20 s apart; in simulation
> print the AT transcript to the serial monitor instead. The SMS contains the trigger, device id
> and a Google Maps link. In parallel, broadcast `AlertPacket` over ESP-NOW (channel 1, broadcast
> MAC) every 1 s while ALERT is active, and send CANCEL packets when cancelled. Show state, live
> g-force, GPS source, packets sent and SMS status on the OLED. Add serial commands for testing:
> `panic`, `stomp`, `fall`, `cancel`, `gps <lat> <lon>`, `status`, `help`.

## Prompt 5 – Node 2 (street pole) Wokwi circuit

> Create `node2_pole/diagram.json` and `node2_pole/wokwi.toml`. Parts: ESP32 DevKit-C v4, SSD1306
> OLED (I2C 21/22), buzzer (siren) on GPIO 25, two red strobe LEDs on GPIO 26 and GPIO 33,
> a green “listening” LED on GPIO 27 (each with a 220 Ω resistor), and a TEST/SILENCE push-button
> on GPIO 4. Same GSM modem emulation note as Node 1.

## Prompt 6 – Node 2 firmware: listen, deter, back-up alert

> In `node2_pole/src/main.cpp`, start ESP-NOW on channel 1 and receive packets in a callback that
> only copies them into a small lock-protected queue. In the main loop, validate magic, version and
> CRC. On a new ALERT (device id + alert id not seen before) start the siren (two-tone wail on the
> buzzer + alternating red strobes) and send a **second, independent backup SMS** with the pole id,
> pole location and the wearer's GPS link. Keep the siren on while packets keep arriving and for
> 60 s after the last one; stop it on a matching CANCEL. Green LED blinks as a heartbeat while
> listening. Button: short press = silence siren, 2 s hold = inject a self-test alert. Serial
> commands: `inject`, `cancel`, `silence`, `status`, `help`. Show everything on the OLED.

## Prompt 7 – Build and run in Wokwi

> Compile both projects with PlatformIO (`pio run -e wokwi` inside each folder) and fix any errors.
> Add a root `README.md` explaining how to open each node in VS Code, use
> “Wokwi: Select Config File” to pick `node1_shoe/wokwi.toml` or `node2_pole/wokwi.toml`,
> start the simulation, and drive it (MPU6050 sliders, button, serial commands).

## Prompt 8 – Test plan and validation checklist

> Add `TEST_PLAN.md` covering the open questions from the abstract: distress threshold and
> false-trigger rate during walking / running / daily wear, GPS time-to-fix, SMS delivery
> reliability, inter-node ESP-NOW range, and behaviour when no pole is in range. For each, give the
> procedure in Wokwi (where possible) and on real hardware, and what to record. Note the limitation
> that each Wokwi simulation runs one ESP32, so Node 1 → Node 2 radio delivery is tested with the
> pole's `inject` command in simulation and with two real boards on hardware.
