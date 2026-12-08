# Hardware connection guide

> [!WARNING]
> **Work in progress. Not ready for production use.** Firmware, wiring, and bench validation are unfinished. Do not flash this onto a boat without your own testing. WiFi credentials in this tree are placeholders (`your-ssid` / `your-password`). If those are left as-is, the firmware starts an access point `seatalk-bridge` with password `change-me`, which is also a placeholder.

This is the wiring plan for the Seatalk 1 ↔ NMEA 0183 bridge. It matches the pins and polarity flags in [`include/config.h`](include/config.h). The protocol tables, Knauf notes, and the numbered bench checks stay in [README.md](README.md). Nothing here has been proven on a boat. There is no board in the firmware build: `pio run` compiles, and it does not flash.

Seatalk 1 is a 12 V open-collector bus, 9-bit frames at 4800 baud. It is not a 5 V UART, and it is not RS-422. The yellow DATA wire and Seatalk 12 V never land on an ESP32 pin. The only Seatalk connection is through optocouplers (PC817-class).

NMEA 2000 is not in this build. Leave GPIO4 and GPIO5 empty.

## Parts in this build

| Part | Role |
| --- | --- |
| DevKitC-style ESP32-WROOM-32E (Type-C) board | MCU. 4 MB flash, no PSRAM. Onboard USB-UART console on GPIO1/GPIO3 at 115200. |
| 12 V to 5 V buck | Boat 12 V in, about 5 V out to the board 5 V / VIN pin. This plan uses a supply that can deliver about 3 A. Measure before connecting the ESP32. |
| Fuse, then a series Schottky | On the 12 V positive feed, before the buck. This repo does not specify the fuse rating or the diode part. |
| PC817-class optocouplers | One for Seatalk RX, one for Seatalk TX. Check the datasheet for the package pinout before soldering. |
| Isolated TTL↔RS-422 converter | Between UART2 and the NMEA 0183 chart plotter. TTL side is 3.3 V. |
| 4.7 kΩ, 10 kΩ, 330 Ω | RX LED series resistor, RX pull-up, TX LED series resistor. Values are the ones the README polarity section uses. |

Do not use a module that maps PSRAM onto GPIO16 and GPIO17. That mapping collides with NMEA.

## Overall interconnect

```mermaid
flowchart LR
  boat["Boat 12 V"] --> fuseSk["Fuse then series Schottky"]
  fuseSk --> buck["Buck 12 V to 5 V"]
  buck --> esp["ESP32 board 5V and GND"]
  usb["PC USB Type-C"] --- esp
  bus["Seatalk 1 bus"] --- rx["Optocoupler RX"]
  rx --> g26["GPIO26"]
  g27["GPIO27"] --> tx["Optocoupler TX"]
  tx --- bus
  g17["GPIO17 UART2 TX"] --> ws["Isolated TTL to RS-422"]
  ws --> g16["GPIO16 UART2 RX"]
  ws --- plot["NMEA 0183 plotter"]
  esp --- wifi["WiFi UDP and TCP 10110"]
```

```
Boat 12 V+ -- fuse -- Schottky>| -- buck VIN+
Boat 12 V- -------------------- buck VIN-
                               buck 5 V ---- ESP32 5V / VIN
                               buck GND ---- ESP32 GND
                                             |-- converter TTL side (3.3 V from the ESP32 3V3 pin)
                                             |-- Seatalk opto LED side only

Seatalk +12 V, yellow DATA, Seatalk GND -- optocouplers -- GPIO26 RX, GPIO27 TX
Seatalk GND stays on the bus side of the optos

GPIO17 TX and GPIO16 RX -- isolated converter -- T+/T- and R+/R- -- plotter A/B
GPIO4 and GPIO5 -- not connected
```

## Pin map

Locked in `include/config.h`. Do not move these to free a GPIO.

| Function | GPIO | Connects to |
| --- | --- | --- |
| USB console TX | 1 | Onboard USB-UART. 115200 8N1. Not Seatalk or NMEA. |
| USB console RX | 3 | Onboard USB-UART. |
| NMEA 0183 RX | 16 | UART2 RX, to the converter RXD. |
| NMEA 0183 TX | 17 | UART2 TX, to the converter TXD. |
| Later NMEA 2000 TWAI TX | 4 | Leave free. Nothing in this firmware drives it. |
| Later NMEA 2000 TWAI RX | 5 | Leave free. |
| Seatalk RX | 26 | Optocoupler phototransistor. Not a 5 V or 12 V UART pin. |
| Seatalk TX | 27 | Optocoupler LED. The open-collector onto the bus is the phototransistor, not the GPIO. |
| Do not use | 0, 2 | Strapping pins. |

## Power path

The buck powers the ESP32. It does not power the Seatalk bus. Seatalk +12 V is used only as the current source for the RX opto LED, through 4.7 kΩ.

Order on the positive feed: boat 12 V, fuse, series Schottky, buck input. The fuse is ahead of the diode so a fault in either the diode or the buck opens the 12 V wire. Schottky anode faces the fuse (boat positive). Cathode faces the buck VIN+. A reversed battery then does not feed the buck. A series diode is not a load-dump clamp. It also drops a few tenths of a volt; the buck still has to regulate from whatever remains of the boat voltage while the alternator is charging.

```mermaid
flowchart LR
  pos["Boat 12 V positive"] --> fuse["Fuse"]
  fuse --> anode["Schottky anode"]
  anode --> cathode["Schottky cathode"]
  cathode --> vinp["Buck VIN+"]
  neg["Boat 12 V negative"] --> vinm["Buck VIN-"]
  vinp --> bout["Buck 5 V output"]
  vinm --> bgnd["Buck GND output"]
  bout --> measure["Measure about 5 V here first"]
  measure --> esp5["ESP32 5V / VIN"]
  bgnd --> espg["ESP32 GND"]
```

```
Boat 12 V+ ---- fuse ---- Schottky anode|>|cathode ---- buck VIN+
Boat 12 V- ------------------------------------ buck VIN-

buck 5 V  ---- meter, confirm about 5 V and the right polarity ---- ESP32 5V / VIN
buck GND  ---------------------------------------------------------- ESP32 GND
```

Before the ESP32 is connected:

1. Leave the ESP32 5V pin disconnected.
2. Power the buck from the fused, diode-protected 12 V feed.
3. Measure the buck output. It should be about 5 V, positive on the 5 V wire, and not battery voltage. Cheap bucks are often shipped with the adjust pot in the wrong place.
4. Only then connect buck 5 V to the board 5V / VIN pin, and buck GND to a board GND pin.

Do not feed 12 V, or the buck output, into the 3.3 V pin. Do not feed boat 12 V to any ESP32 pin.

USB and the buck both end up on the board 5 V rail on many of these boards, sometimes through a diode, sometimes not. Use one source at a time until you have checked that board. On the bench, USB alone is enough for the boot log. On the boat, the buck is the supply. Unplug the computer before the buck is the thing powering the board, unless you have confirmed the board will not back-feed USB.

The converter TTL side is powered from the ESP32 3.3 V pin, not from the buck's 5 V output. See the NMEA section.

## Grounds

Join the grounds on the ESP32 side of the isolation. Leave the instrument grounds on the far side.

```mermaid
flowchart TB
  subgraph espSide ["Joined: ESP32 side"]
    bg["Buck output GND"]
    eg["ESP32 GND"]
    led["Seatalk opto LED side"]
    tg["Converter TTL GND"]
  end
  subgraph busSide ["Not joined to ESP32 GND"]
    sg["Seatalk GND"]
    pg["Plotter NMEA, isolated side of the converter"]
  end
  bg --- eg --- led --- tg
```

- Buck input negative goes to boat 12 V negative only.
- Buck output ground, ESP32 GND, the Seatalk opto LED side, and the converter TTL GND are the same ground.
- Seatalk GND connects to the TX opto phototransistor emitter and nowhere else. Do not tie it to ESP32 GND or to boat negative through this box.
- Plotter A/B land only on the converter RS-422 terminals. Do not add a ground wire from the plotter to the ESP32. The module is the isolation.
- A laptop on USB is another ground. That is acceptable for a bench session with the boat buses disconnected. It is a second path once the buck is tied to boat negative.

## Seatalk 1 optocouplers

Bus idle is near 12 V (mark, logic 1). A talker pulls DATA to ground (space, logic 0, the start bit). 4800 baud, 8 data bits LSB first, then the command bit, then a stop bit at 12 V. A command byte has the 9th bit set.

The ESP32 UART cannot carry that 9th bit, so RX and TX are bit-banged on GPIO26 and GPIO27. The firmware expects the polarity below: `SEATALK_RX_INVERT` 0, `SEATALK_RX_PULLUP` 1, `SEATALK_TX_ACTIVE_HIGH` 1.

The 4.7 kΩ resistor is the RX LED series resistor. It is not a pull-up for the Seatalk bus. The instruments already pull DATA up to 12 V.

### RX, GPIO26

DATA at 12 V: LED off, GPIO high (mark). DATA at 0 V: LED on, GPIO low (space). Same sense as a UART idle-high input.

```mermaid
flowchart LR
  st12["Seatalk +12 V"] --> r47["4.7 kohm"]
  r47 --> an["Opto LED anode"]
  an --> ca["LED cathode"]
  ca --> data["Seatalk DATA"]
  v33["ESP32 3.3 V"] --> r10["10 kohm"]
  r10 --> gpio["GPIO26"]
  gpio --> col["Phototransistor collector"]
  col --> em["Phototransistor emitter"]
  em --> gnd["ESP32 GND"]
```

```
Seatalk +12 V --- 4.7 k --- LED anode
LED cathode ----------------- Seatalk DATA

ESP32 3.3 V --- 10 k --- GPIO26 --- phototransistor collector
phototransistor emitter -------- ESP32 GND
```

If the phototransistor is placed up at 3.3 V and a pull-down holds the GPIO, idle is low. That is the other wiring. Set `SEATALK_RX_INVERT` to 1 and `SEATALK_RX_PULLUP` to 0. Do not leave the internal pull-up on in that case.

### TX, GPIO27

GPIO high lights the LED and the phototransistor pulls DATA to Seatalk ground. GPIO low is idle, so the pin rests near 0 V. That is inverted from a normal UART TX pin, on purpose.

```mermaid
flowchart LR
  gpio["GPIO27"] --> r330["330 ohm"]
  r330 --> an["Opto LED anode"]
  an --> ca["LED cathode"]
  ca --> egnd["ESP32 GND"]
  data["Seatalk DATA"] --> col["Phototransistor collector"]
  col --> em["Phototransistor emitter"]
  em --> sgnd["Seatalk GND"]
```

```
GPIO27 --- 330 ohm --- LED anode
LED cathode ---------------- ESP32 GND

phototransistor collector -- Seatalk DATA
phototransistor emitter ---- Seatalk GND
```

About 6 mA of LED current at 330 Ω. If a scope shows DATA not reaching a solid low once the real bus pull-ups are on, 220 Ω is still within the ESP32 pin and a PC817-class optocoupler. That is a resistor change, not a firmware change.

If the LED is instead fed from 3.3 V and the GPIO sinks it, set `SEATALK_TX_ACTIVE_HIGH` to 0. The diagram above is the wiring this tree expects.

Seatalk GND on the phototransistor emitter must not be tied to ESP32 GND.

## NMEA 0183, converter to the plotter

IEC 61162-1 / NMEA 0183: idle (mark, logic 1) is line A negative with respect to line B. A start bit is A positive with respect to B. The isolated TTL↔RS-422 converter in this build is not an NMEA-specific driver. Its T+ terminal is the non-inverting driver output. A TTL high makes T+ positive with respect to T-. Wired T+ to plotter A and T- to plotter B, a normal UART idle (pin high) is an NMEA space, not a mark.

`NMEA_RX_INVERT` and `NMEA_TX_INVERT` therefore default to 1. Logical idle drives GPIO17 low, T+ sits negative of T-, and that is NMEA mark. Swapping both A/B pairs is the same electrical change as clearing both flags. Do one or the other, not both. The wire path does not wait for WiFi.

Default baud is 4800 8N1. For 38400, build with `-DNMEA0183_BAUD=38400`.

Power the module from the ESP32 3.3 V pin. Open both 120 Ω termination jumpers for a short NMEA run.

```mermaid
flowchart LR
  g17["GPIO17 UART2 TX"] --> txd["Module TXD"]
  rxd["Module RXD"] --> g16["GPIO16 UART2 RX"]
  v33["ESP32 3.3 V"] --> vcc["Module VCC"]
  gnd["ESP32 GND"] --> mgnd["Module GND"]
  tp["Module T+"] --> pa["Plotter RX A"]
  tm["Module T-"] --> pb["Plotter RX B"]
  ra["Plotter TX A"] --> rp["Module R+"]
  rb["Plotter TX B"] --> rm["Module R-"]
```

```
GPIO17 -> module TXD
GPIO16 -> module RXD
ESP32 3.3 V -> module VCC
ESP32 GND -> module GND

module T+ -> plotter RX A
module T- -> plotter RX B
module R+ -> plotter TX A
module R- -> plotter TX B
```

The TTL screw terminals and the RS-422 screw terminals are on opposite sides of the isolation. Do not bridge them with a ground wire.

Idle check, after the firmware is running: T+ negative with respect to T-. If the plotter shows garbage, either swap each A/B pair or rebuild with `-DNMEA_RX_INVERT=0 -DNMEA_TX_INVERT=0`.

## Bench, then the boat

Do not rewire a live Seatalk or NMEA bus. Power the instruments down before moving DATA or an A/B pair. A short on Seatalk DATA pulls the whole bus down.

NMEA 2000 is not in this build. Do not fit a CAN transceiver, and do not connect anything to GPIO4 or GPIO5.

Bench, boat buses disconnected:

1. Meter the buck at about 5 V before it touches the ESP32, as in the power section.
2. Power the board from USB only for the first boot. Do not connect 12 V to the ESP32. Confirm the onboard USB-UART at 115200. The log prints the pin map and the invert flags. It must not print bare NMEA sentences; those are only on UART2 and WiFi.
3. GPIO27 rests near 0 V (TX LED off). GPIO26 rests high (pull-up, RX LED off). GPIO17 rests near 0 V (NMEA invert on). GPIO4 and GPIO5 are not driven.
4. With the converter powered and idle, T+ is negative with respect to T-.
5. A USB-RS422 dongle on the plotter side of the module is enough to watch sentences and to feed a known RMC or GGA. The numbered checks for wind, depth, GPS, and WiFi port 10110 are in the README bench section.

On the boat, after those idle levels are right:

- Confirm with a meter that GPIO26 and GPIO27 never see 12 V, and that Seatalk GND is not tied to ESP32 GND, before the bus plugs in.
- Other instruments should be off while the yellow wire and the opto collector are first connected. Power the bus afterward and check that GPIO26 idles high and pulses low while those instruments talk.
- Do not leave another Seatalk GPS talker on the same bus. This box also transmits GPS datagrams.
- WiFi SSID and password in `include/config.h` are still the placeholders until you pass build flags.

## What this guide does not change

Sentence layout, the Knauf datagram table, true-wind behaviour, and the firmware flags are documented in [README.md](README.md). Knauf rev 3.23 has apparent wind only. This firmware does not emit true-wind sentences. GPIO4 and GPIO5 stay unconfigured so a later transceiver can use them without moving the pins above.
