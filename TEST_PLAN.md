# NNV Test Plan and Validation Checklist

The abstract leaves these open: the distress detection rule (threshold and false-trigger rate), GPS fix
time, SMS delivery reliability, inter-node radio range, and what happens when no pole is in range.
Wokwi checks the **logic**. The **numbers** have to be measured on real hardware (`pio run -e hardware`).

> **Wokwi limitation:** each simulation runs one ESP32. Node 1 → Node 2 radio delivery is checked in
> simulation with Node 2's `inject` command (it builds a real packet and pushes it through the same
> CRC-checked receive path). Delivery between real boards is tested on hardware.

## 1. Distress detection rule

**Current rule** (`node1_shoe/src/config.h`):
- STOMP = 3 impacts > `IMPACT_G` (2.5 g on hardware, 1.8 g in Wokwi) within 2.5 s. An impact only counts after acceleration drops below 1.3 g, and impacts closer than 150 ms are ignored.
- FALL = < 0.4 g for ≥ 80 ms, followed by an impact within 1 s.
- Automatic triggers have a 5 s countdown that the wearer can cancel.

| # | Test | Wokwi | Hardware | Record |
|---|---|---|---|---|
| 1.1 | Stomp detected | accelZ 1→2→1 g ×3 within 2.5 s | 10 deliberate stomp sequences × 5 wearers | detection rate (%) |
| 1.2 | Two stomps do not trigger | ×2 only | – | no countdown |
| 1.3 | Slow stomps don't trigger | 3 impacts spread over > 2.5 s | – | no countdown |
| 1.4 | Fall detected | all axes 0 g, then accelZ 2 g | drop shoe onto a mat 20× | detection rate |
| 1.5 | **False trigger: walking** | – | 30 min normal walking, log `[DETECT] impact` lines | impacts/min, triggers/hour |
| 1.6 | **False trigger: running** | – | 15 min jogging | triggers/hour |
| 1.7 | **False trigger: daily wear** | – | 1 full day: stairs, sitting, bus | triggers/day, how many were cancelled |
| 1.8 | Countdown cancel works | press PANIC during countdown | same | `cancelled ... (false trigger)` |

**Tuning:** if running causes triggers, raise `IMPACT_G` in 0.25 g steps or shorten `STOMP_WINDOW_MS`.
Repeat 1.1 after every change, because detection rate and false-trigger rate trade off against each other.
Target: ≥ 95 % detection and ≤ 1 un-cancelled false alert per week.

## 2. GPS time-to-fix (NEO-8M)

| # | Test | Record |
|---|---|---|
| 2.1 | Cold start outdoors (power off > 4 h) | seconds until `status` shows `gps=LIVE` |
| 2.2 | Warm start (power off 10 min) | seconds to fix |
| 2.3 | Under trees / between buildings | fix time, satellites, position error vs. phone GPS |
| 2.4 | Alert before first fix | SMS says "No GPS fix yet". The pole SMS still gives the pole location. |
| 2.5 | Wokwi | `status` shows `gps=SIM`; `gps 7.73 81.69` changes the SMS link |

## 3. SMS delivery reliability (SIM800L)

| # | Test | Record |
|---|---|---|
| 3.1 | 50 alerts, good signal | delivered count, median send-to-receive seconds |
| 3.2 | Weak signal (indoors / basement) | failures, retries used (max 3, 20 s apart) |
| 3.3 | No SIM / no network | retries are logged and ESP-NOW broadcast continues |
| 3.4 | Pole backup SMS | arrives even with the shoe modem disconnected (proves the redundant path) |
| 3.5 | Wokwi | `[GSM-SIM]` transcript appears once per alert on each node |

Note: the SIM800L draws current peaks of up to 2 A, so use a proper supply or capacitor. Most "random" failures come from power.

## 4. Inter-node ESP-NOW range

| # | Test | Record |
|---|---|---|
| 4.1 | Line of sight, shoe at ground level, pole board at 3 m height | max distance where `pk` on the pole OLED keeps increasing |
| 4.2 | Packet loss at 25 / 50 / 100 m | packets received ÷ packets sent (shoe `tx`, pole `pk`) |
| 4.3 | Body blocking (foot behind leg) | loss at 25 m |
| 4.4 | Wokwi | `inject` → siren, `cancel` → off, 60 s timeout → off |

## 5. No pole in range

| # | Test | Expected |
|---|---|---|
| 5.1 | Trigger alert with pole switched off | Guardian SMS still sent, shoe keeps broadcasting every 1 s |
| 5.2 | Walk into pole range while alert is active | Pole starts siren within 1–2 s |
| 5.3 | Walk out of range | Siren keeps going for 60 s after last packet, then stops |
| 5.4 | Come back into range (same alert) | Siren restarts (`back in range`) with no duplicate backup SMS |
| 5.5 | Cancel while out of range | Shoe stops broadcasting, so the pole siren stops within 60 s. A late ALERT packet from a cancelled alert is ignored. |

## 6. Results log

| Date | Test # | Setup | Result | Notes |
|---|---|---|---|---|
| | | | | |
