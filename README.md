# Seatalk 1 to NMEA 0183 bridge

> [!WARNING]
> **Work in progress. Not ready for production use.** Firmware, wiring, and bench validation are unfinished. Do not flash this onto a boat without your own testing. WiFi stays off until you supply credentials locally. Do not commit a network name or password.

ESP32 firmware that bridges Seatalk 1 and NMEA 0183 on a DevKitC-style ESP32-WROOM-32E board. Apparent wind, depth, and water speed leave the Seatalk bus as NMEA 0183, on the RS-422 wire and over WiFi UDP/TCP port 10110. GPS from the plotter is copied back onto Seatalk. NMEA 2000 is not implemented. GPIO4 and GPIO5 are left untouched so a later CAN transceiver can sit on TWAI without moving these pins.

Wiring for the parts in this build (power, Seatalk optocouplers, NMEA RS-422) is in [HARDWARE.md](HARDWARE.md). That page is a plan. It is not a tested installation.

There is no board in this build. `make test` runs the host codec tests. `pio run` compiles the firmware. It does not flash anything.

## Why Arduino

The protocol codec is plain C++ and is tested on the host. The rest is UART2, a GPIO bit-bang, and a small UDP/TCP sender. Arduino on PlatformIO's `esp32dev` target is the DevKitC-style ESP32-WROOM-32E definition (4 MB flash, no PSRAM) with less boilerplate than ESP-IDF for that I/O. ESP-IDF would use the same pins and the same codec.

Seatalk is not put on a hardware UART. The ESP32 UART only does 5–8 data bits, and the Seatalk 9th bit is a command flag, not parity. RX and TX are bit-banged on core 1. At 240 MHz one bit is `F_CPU/4800` cycles (50000). RMT was not used: the talker has to read the opto while it is transmitting so it can abort on a collision, and one loop keeps that next to the polarity code.

## Pin map

| Function | GPIO | Notes |
| --- | --- | --- |
| USB log | 1 TX, 3 RX | Onboard USB-UART, 115200 8N1. Not used for Seatalk or NMEA. |
| NMEA 0183 RX | 16 | UART2 RX, TTL into the isolated converter RXD |
| NMEA 0183 TX | 17 | UART2 TX, TTL into the isolated converter TXD |
| Seatalk RX | 26 | Optocoupler phototransistor. Not a 5 V or 12 V UART pin. |
| Seatalk TX | 27 | Optocoupler LED. Open-collector onto the bus is the phototransistor, not the GPIO. |
| Later NMEA 2000 | 4 TX, 5 RX | Reserved. Never configured. |
| Do not use | 0, 2 | Strapping pins. |

Connection diagrams for these pins, the opto paths, the converter A/B pairs, and the 12 V feed are in [HARDWARE.md](HARDWARE.md).

GPIO26/27 are the Seatalk pair (the plan also allowed 32/33). Both are normal I/O, not strapping pins, and not the USB UART. This build assumes an ESP32-WROOM-32E. A module that maps PSRAM onto GPIO16/17 would collide with NMEA.

The isolated TTL↔RS-422 converter is powered from the ESP32 3.3 V pin. Open both 120 ohm termination jumpers for a short NMEA run. Do not connect Seatalk 12 V or the yellow DATA wire to any ESP32 pin. The optocouplers are the only connection, and the Seatalk ground stays on the bus side of the optos.

## Seatalk polarity

Bus idle is near 12 V (mark, logic 1). A talker pulls DATA to ground (space, logic 0, the start bit). 4800 baud, 8 data bits LSB first, then the command bit, then a stop bit at 12 V. A command byte has the 9th bit set.

RX, the wiring this firmware expects (`SEATALK_RX_INVERT` 0, `SEATALK_RX_PULLUP` 1):

```
Seatalk +12 V --- 4.7 k --- LED anode
LED cathode ----------------- Seatalk DATA

ESP32 3.3 V --- 10 k --- GPIO26 --- phototransistor collector
phototransistor emitter -------- ESP32 GND
```

DATA at 12 V: LED off, GPIO high (mark). DATA at 0 V: LED on, GPIO low (space). That is the same sense as a UART. If the phototransistor is placed up at 3.3 V and a pull-down holds the GPIO, idle is low: set `SEATALK_RX_INVERT` to 1 and `SEATALK_RX_PULLUP` to 0.

TX (`SEATALK_TX_ACTIVE_HIGH` 1):

```
GPIO27 --- 330 ohm --- LED anode
LED cathode ---------------- ESP32 GND

phototransistor collector -- Seatalk DATA
phototransistor emitter ---- Seatalk GND
```

GPIO high lights the LED and pulls DATA to ground. GPIO low is idle/mark, so the pin rests near 0 V. This is inverted from a normal UART TX pin, on purpose. If the LED is instead fed from 3.3 V and the GPIO sinks it, set `SEATALK_TX_ACTIVE_HIGH` to 0.

About 6 mA of LED current at 330 ohm. If a scope shows DATA not reaching a solid low once the real bus pull-ups are on, 220 ohm is still within the ESP32 pin and a PC817-class optocoupler. That is a hardware change, not a firmware one.

## NMEA 0183 polarity

IEC 61162-1 / NMEA 0183: idle, mark, logic 1 is line A negative with respect to line B. A start bit is A positive with respect to B. The standard says this is inverted from a normal UART, and that many drivers invert inside the chip.

The isolated TTL↔RS-422 converter in this build is not an NMEA-specific driver. Its T+ terminal is the non-inverting driver output (RS-422 A / RS-485 A+). A TTL high makes T+ positive with respect to T-. Wired T+ to plotter A and T- to plotter B, a normal UART idle (pin high) is an NMEA space, not a mark.

`NMEA_RX_INVERT` and `NMEA_TX_INVERT` therefore default to 1. Logical idle drives GPIO17 low, T+ sits negative of T-, and that is NMEA mark. Swapping the A/B pair is the same as clearing both flags. The wire path does not wait for WiFi.

Default baud is 4800 8N1. For 38400, build with `-DNMEA0183_BAUD=38400`.

Wiring:

```
GPIO17 -> module TXD
GPIO16 -> module RXD
3.3 V  -> module VCC
GND    -> module GND
module T+ -> plotter RX A
module T- -> plotter RX B
module R+ -> plotter TX A
module R- -> plotter TX B
```

## WiFi

This tree does not contain a network name or password. `WIFI_STA_SSID`, `WIFI_STA_PASS`, `WIFI_AP_SSID`, and `WIFI_AP_PASS` default to empty strings. An empty station SSID skips STA. The access point stays off unless both an SSID and a password of at least 8 characters are set at build time. The RS-422 path does not wait for WiFi. The USB log does not print the network name or the password.

Set credentials only on your machine, and do not commit them:

1. Copy [`include/secrets.h.example`](include/secrets.h.example) to `include/secrets.h`. That file is gitignored. Define the macros there.
2. Or pass build flags locally, for example `-DWIFI_STA_SSID=\"...\" -DWIFI_STA_PASS=\"...\"`, and the same form for `WIFI_AP_SSID` and `WIFI_AP_PASS`.

Do not put a real SSID or password in git, in `include/config.h`, or in `platformio.ini`.

Sentences go out as UDP broadcast to port **10110** and to every client of a TCP server on **10110** once WiFi is up. The same wind sentences are written to UART2 whether or not WiFi associates. Checksum-valid sentences received on the wire are also copied to WiFi (`NMEA_WIFI_FORWARD_RX`). They are not echoed back onto the RS-422 pair.

## What is on the bus

Apparent wind is taken only from real Seatalk datagrams. Nothing is sent until both angle and speed have been heard, and a value older than 2 s is dropped. The same 2 s limit applies to depth, water speed, and the log. Output is `$WIMWV` (reference `R`) and `$WIVWR`, talker `WI`, about twice a second, and the same cadence carries depth and speed when those datagrams are fresh. Wind sentences can be turned off with `-DNMEA_TX_MWV=0` or `-DNMEA_TX_VWR=0`. Depth and speed sentences use `-DNMEA_TX_DBT=0`, `-DNMEA_TX_DPT=0`, `-DNMEA_TX_VHW=0`, and `-DNMEA_TX_VLW=0`.

Knauf rev 3.23 documents apparent wind only: 0x10 and 0x11, both mapped to MWV. There is no true-wind angle or speed datagram. 0x66 is an alarm-flag byte that mentions true-wind alarms; it is not a wind measurement, so this firmware does not emit `$WIMWV` with reference `T` or `$WIVWT`. It also does not synthesize true wind from apparent wind plus boat speed. A Seatalk wind instrument can compute true wind locally from apparent wind and the boat speed already on the bus. Knauf does not say that transmitting 0x20 or 0x52 is what makes that calculation happen, and this box does not claim that. The USB log lists every distinct Seatalk command byte and its count (`[st] new cmd XX` once, then `[st] cmds` every 10 s) so a bench run can show whether this gauge sends anything beyond 0x10 and 0x11.

Depth and water speed are copied off the bus only. DBT, DPT, and VHW from the plotter are not turned back into 0x00 or 0x20. GPS datagrams are unchanged.

GPS datagrams are sent about once a second, and only for fields the plotter actually sent. Order is time, date, raw lat/lon, latitude, longitude, SOG, magnetic COG, variation. A fix that goes quiet for 5 s stops being repeated.

| Seatalk | Direction | Meaning | Source |
| --- | --- | --- | --- |
| 0x10 | receive | Apparent wind angle, `(byte2<<8 \| byte3)/2` degrees right of the bow. `$WIMWV` reference `R`, `$WIVWR`, talker `WI` | Knauf; first byte is the high byte, as in his `XXYY/2` notation |
| 0x11 | receive | Apparent wind speed, `(byte2 & 0x7F) + (byte3 & 0x0F)/10`. Bit 7 set means m/s, converted with 1852/3600 | Knauf. Both 0x10 and 0x11 are apparent |
| 0x00 | receive | Depth below the transducer, little-endian tenths of a foot. `$SDDBT` (feet, metres, fathoms) and `$SDDPT` (metres, offset empty). Not transmitted back | Knauf `00 02 YZ XX XX`, value `XXXX/10` feet, NMEA DPT and DBT. Part 1: least significant byte first, same rule as 0x52 |
| 0x20 | receive | Speed through water, little-endian tenths of a knot. `$VWVHW` with heading fields empty | Knauf `20 01 XX XX`, `XXXX/10` knots, NMEA VHW |
| 0x26 | receive | Speed through water, little-endian hundredths of a knot, used for VHW only when `D&4` is set. Preferred over 0x20 while it is fresh | Knauf `26 04 XX XX YY YY DE`. `YYYY` is average or a second sensor and is not copied into VHW. `E&2` is a display-in-MPH flag; the formula still says knots |
| 0x21 | receive | Trip mileage, `XXXXX/100` nm, low 20 bits little-endian. `$VWVLW` trip field | Knauf `21 02 XX XX 0X` |
| 0x22 | receive | Total mileage, little-endian `XXXX/10` nm. `$VWVLW` total field | Knauf `22 02 XX XX 00` |
| 0x25 | receive | Total and trip together. Preferred over 0x21 and 0x22 while it is fresh | Knauf `25 Z4 XX YY UU VV AW`: total `(XX+YY*256+Z0*4096)/10` nm, trip `(UU+VV*256+0W*65536)/100` nm |
| 0x54 | transmit | UTC time. Minutes are the top 6 bits of `RST`; seconds are the low 6 | Knauf rev 3.21 |
| 0x56 | transmit | Date, year mod 100, as in the RMC year | Knauf |
| 0x58 | transmit | Lat/lon, 0.001 minute. `Z&1` south, `Z&2` east. Minutes are `XX*256+YY` | Knauf |
| 0x50, 0x51 | transmit | Same fix at 0.01 minute, little-endian. South (lat) or east (lon) is a negative value | Knauf LSB-first rule, plus the Tehani/OpenCPN correction. `Z` defaults to 0 |
| 0x52 | transmit | SOG, little-endian tenths of a knot | Knauf, LSB first |
| 0x53 | transmit | Magnetic COG, 0.5 degree, `(U&3)*90 + (VW&0x3F)*2 + (U&0xC)/8` | Knauf rev 3.22. The published sample `53 E0 27` is 259.5° |
| 0x99 | transmit | Variation, signed byte, west positive, whole degrees | Knauf. `99 00 02` is 2° west |

NMEA in: RMC, GGA, GLL, and VTG. RMC status `V`, GGA quality 0, and GLL status `V` do not update position. Magnetic COG prefers VTG's magnetic field. Otherwise it is true COG plus variation (east is least, west is best). If neither has ever arrived, 0x53 and 0x99 are not sent. Every outgoing NMEA sentence has a checksum.

0x50/0x51 and 0x58 carry the same fix. Knauf calls 50/51 the filtered 0.01' form and 58 the raw 0.001' form. This box has one GNSS fix, so it does not invent a second filter. 0x58 is the one with useful precision.

## Left out on purpose

- NMEA 2000, Seatalk NG, and any TWAI driver. GPIO4 and GPIO5 are not configured.
- Compass, autopilot, lamp, waypoint, and key datagrams. Heading stays empty in VHW because 0x84, 0x89, and 0x9C are not decoded.
- 0x57 satellite / HDOP. Knauf does not give a scale for `DD` (the note `S=1 -> DD=0x94` is not a formula).
- 0xA5 GPS/DGPS info. The page marks parts of it unknown.
- 0x90 and 0xA4 device identity. Other instruments do not need them to read position, and a made-up identity is not useful.
- True-wind sentences (`MWV` with `T`, `VWT`). Knauf does not document a true-wind datagram, and apparent wind is not converted.
- A second Seatalk GPS. Do not leave another Seatalk GPS talker on the same bus.

The codec is original. Layouts were checked against Knauf rev 3.23 and the Tehani Seatalk addendum on the OpenCPN wiki. Source trees of other Seatalk projects were not copied.

## Build and host tests

```
make test
pio run
```

`make test` compiles the codec with the host g++ and does not need the board. It covers 9-bit frame assembly, the opto and RS-422 polarity flags, 0x10/0x11 through MWV and VWR, 0x00 through DBT and DPT, 0x20/0x26 through VHW, 0x21/0x22/0x25 through VLW, NMEA checksums (including the usual GGA `*47` and GLL `*31` vectors), and RMC/GGA/GLL/VTG into the Seatalk GPS datagrams above.

`pio run` builds `esp32dev` (espressif32, Arduino). The console is the onboard USB-UART; that only matters later, for a monitor at 115200. Do not run `pio run -t upload` until the wiring has been checked.

PlatformIO is not required for the host tests. The firmware target downloads the Espressif toolchain on first use.

## Bench, once the parts exist

Power and opto wiring are drawn in [HARDWARE.md](HARDWARE.md). Measure the buck at about 5 V before it touches the ESP32, and do not rewire a live Seatalk or NMEA bus. These checks come after that.

1. Power the board from USB. Do not connect 12 V to the ESP32. Confirm the boot log on the onboard USB-UART at 115200. It prints the pin map and the invert flags. It must not print bare NMEA sentences; those are only on UART2 and WiFi.
2. GPIO27 should rest near 0 V (`SEATALK_TX_ACTIVE_HIGH` 1, LED off). GPIO26 should rest high (pull-up, LED off). GPIO17 should rest near 0 V (NMEA invert on). GPIO4 and GPIO5 should not be driven.
3. With the RS-422 module powered and idle, T+ should be negative with respect to T-. If the plotter shows garbage, either swap each A/B pair or rebuild with `-DNMEA_RX_INVERT=0 -DNMEA_TX_INVERT=0`.
4. No wind sentences appear until real 0x10 and 0x11 datagrams arrive, and no depth or speed sentences until 0x00, 0x20, or 0x26. A USB-RS422 dongle on the plotter side of the module is enough to watch them. The USB log's `[st] cmds` line is the list of command bytes actually seen.
5. Feed a known RMC or GGA from that dongle and confirm the log counts a good sentence. On a scope, GPIO27 should then pulse high in short bursts about once a second. Do not expect Seatalk traffic with the TX opto unplugged to light a bus LED.
6. With the defaults in git, WiFi stays idle and the wire still carries the sentences. After you set station or access-point credentials locally, UDP and TCP port 10110 should match the wire.
7. On the real bus, confirm GPIO26 idles high and pulses low while other instruments talk. A rising idle means the opto output is the other way around: set the RX invert and turn the pull-up off.
8. If east or south positions are the right hemisphere but the minutes are wrong, rebuild with `-DSEATALK_POS_CODE=1` (Knauf's sign-bit form). North and west match either form. If a display ignores 0x50/0x51 entirely, try `-DSEATALK_LATLON_Z=0xA`.
9. If `coll` in the status line climbs while this box is the only new talker, the opto is slower than one bit and the collision check is aborting good datagrams. Rebuild with `-DSEATALK_COLLISION_CHECK=0`. A T+/R+ and T-/R- loopback also copies our own wind sentences back onto WiFi; that is the dongle, not a second wind source.

## Confirm on the instruments

These are not in the code because they depend on the chart plotter menu and the opto wiring:

- Plotter baud, 4800 or 38400, and which sentences it actually transmits. This firmware reads RMC, GGA, GLL, and VTG. Position needs RMC, GGA, or GLL. Magnetic COG needs VTG's magnetic field, or RMC variation together with true COG. A plotter that sends only GGA still gets position and time onto Seatalk, and does not get SOG or COG.
- A/B labelling on the chart plotter versus the converter T+/T- terminals. The idle-voltage check above is the one that matters.
- Which wind sentence the plotter displays. Both MWV (apparent only) and VWR are sent until one is compiled out. If the wind instrument shows true wind, check `[st] cmds` before assuming a true-wind datagram exists; Knauf does not list one.
- Depth display units. 0x00 is tenths of a foot even when Y&4 is set. Command 0x65, if it appears in the command log, is Knauf's "select fathom (feet/3.33)" display command. The stored depth is still feet. DBT fathoms are feet/6, and metres are feet times 0.3048. The "3.33" note is not used as a conversion factor.
- 0x26 with E&2 set. Knauf still writes the speed field as knots and calls E&2 a display-in-MPH flag. VHW stays in knots. If the number is high by about 1.15, that flag was a unit change and needs a firmware correction.
- That no other Seatalk GPS is already transmitting 0x50–0x58.
- WiFi. Keep the network name and password in `include/secrets.h` or in local build flags, not in git.
