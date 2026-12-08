#pragma once

// Logical mark is a UART 1: Seatalk bus near 12 V, NMEA stop/idle, bit value 1.
// Logical space is a UART 0: Seatalk DATA pulled to ground, NMEA start bit.

// Recommended Seatalk RX wiring (SEATALK_RX_INVERT 0):
//   Seatalk +12 V -- 4.7 k -- optocoupler LED anode, cathode to Seatalk DATA.
//   ESP32 3V3 -- 10 k -- GPIO -- phototransistor collector, emitter to ESP GND.
// Idle (DATA at 12 V) leaves the LED off and the GPIO high.
// A talker pulling DATA to ground lights the LED and pulls the GPIO low.
// invert flips that, for the phototransistor placed up at 3V3 with a pull-down.
inline bool seatalk_rx_gpio_is_high(bool bus_mark_12v, bool invert) {
    bool gpio_high = bus_mark_12v;
    if (invert) {
        gpio_high = !gpio_high;
    }
    return gpio_high;
}

inline bool seatalk_rx_is_mark(bool gpio_high, bool invert) {
    bool mark = gpio_high;
    if (invert) {
        mark = !mark;
    }
    return mark;
}

// Driving the TX opto LED pulls Seatalk DATA low (space). Idle/mark is LED off.
// active_high 1: GPIO sources the LED through ~330 ohm, cathode at ESP GND.
// active_high 0: GPIO sinks an LED fed from 3V3.
inline bool seatalk_tx_gpio_is_high(bool logical_mark, bool active_high) {
    bool led_on = !logical_mark;
    return active_high ? led_on : !led_on;
}

inline bool seatalk_tx_bus_is_mark(bool gpio_high, bool active_high) {
    bool led_on = active_high ? gpio_high : !gpio_high;
    return !led_on;
}

// An isolated TTL to RS-422 converter of this kind is a non-inverting TTL UART to RS-422 transceiver:
// a high TTL pin drives T+ positive with respect to T- (A+ / B- on modules that label them that way).
// NMEA 0183 mark is the opposite: line A negative with respect to line B.
// uart_invert 1 makes a logical mark drive the TTL pin low, which is NMEA mark
// when T+ is wired to NMEA A and T- to NMEA B.
inline bool nmea_ttl_pin_is_high(bool logical_mark, bool uart_invert) {
    return uart_invert ? !logical_mark : logical_mark;
}

inline bool nmea_t_plus_positive(bool ttl_pin_high) {
    return ttl_pin_high;
}

// True when A is negative versus B, i.e. the NMEA idle/mark state,
// assuming T+ is wired to A and T- to B.
inline bool nmea_wire_is_mark(bool t_plus_positive) {
    return !t_plus_positive;
}
