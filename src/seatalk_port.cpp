#include "seatalk_port.h"

#include "config.h"
#include "line_level.h"

#include <Arduino.h>
#include <atomic>
#include <driver/gpio.h>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>
#include <freertos/task.h>

// Seatalk is 4800 baud, 1 start + 8 data + 1 command + 1 stop.
// The ESP32 UART hardware is only 5 to 8 data bits, and the 9th bit is a
// command flag rather than parity, so this is bit-banged on core 1.
// At 240 MHz one bit is exactly F_CPU/4800 cycles. RX samples from a GPIO
// edge interrupt; TX is the same loop so a collision (bus still low while
// we have released it) can abort the datagram.

static constexpr uint32_t kCyclesPerBit = F_CPU / 4800;
static_assert(F_CPU % 4800 == 0, "CPU clock must divide the 4800 baud bit time");

static portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;
static TaskHandle_t s_task = nullptr;
static volatile uint32_t s_edge_cc = 0;
static QueueHandle_t s_rx_queue = nullptr;
static QueueHandle_t s_tx_queue = nullptr;
static std::atomic<uint32_t> s_rx_count{0};
static std::atomic<uint32_t> s_tx_count{0};
static std::atomic<uint32_t> s_framing_errors{0};
static std::atomic<uint32_t> s_collisions{0};
static std::atomic<uint32_t> s_tx_drops{0};
static uint8_t s_tx_tries = 0;
static SeatalkParser s_parser;

static inline uint32_t cpu_ccount() {
    uint32_t cycles;
    __asm__ __volatile__("rsr %0, ccount" : "=a"(cycles));
    return cycles;
}

static bool rx_mark() {
    int level = gpio_get_level((gpio_num_t)PIN_SEATALK_RX);
    return seatalk_rx_is_mark(level != 0, SEATALK_RX_INVERT != 0);
}

static void tx_level(bool logical_mark) {
    bool high = seatalk_tx_gpio_is_high(logical_mark, SEATALK_TX_ACTIVE_HIGH != 0);
    gpio_set_level((gpio_num_t)PIN_SEATALK_TX, high ? 1 : 0);
}

static void IRAM_ATTR seatalk_isr(void* arg) {
    (void)arg;
    s_edge_cc = cpu_ccount();
    BaseType_t wake = pdFALSE;
    if (s_task != nullptr) {
        vTaskNotifyGiveFromISR(s_task, &wake);
    }
    portYIELD_FROM_ISR(wake);
}

static bool spin_until(uint32_t deadline) {
    int32_t late = (int32_t)(cpu_ccount() - deadline);
    if (late > (int32_t)(kCyclesPerBit / 2)) {
        return false;
    }
    while ((int32_t)(cpu_ccount() - deadline) < 0) {
    }
    return true;
}

// Eleven bits, sampled at the centre. The 9th data bit is the command flag.
static bool read_byte(uint32_t edge, uint8_t* data, bool* command) {
    uint32_t confirm = edge + kCyclesPerBit / 2;
    if (!spin_until(confirm) || rx_mark()) {
        return false;
    }
    uint32_t sample = edge + (kCyclesPerBit * 3) / 2;
    uint8_t value = 0;
    bool cmd = false;
    for (int bit = 0; bit < 9; bit++) {
        if (!spin_until(sample)) {
            return false;
        }
        bool mark = rx_mark();
        if (bit < 8) {
            if (mark) {
                value = (uint8_t)(value | (1u << bit));
            }
        } else {
            cmd = mark;
        }
        sample += kCyclesPerBit;
    }
    if (!spin_until(sample) || !rx_mark()) {
        return false;
    }
    *data = value;
    *command = cmd;
    return true;
}

// Bytes inside one datagram are back-to-back. A mark longer than a few bit
// times is the gap before the next datagram, caught later by the edge ISR.
static bool wait_next_start(uint32_t* edge_out) {
    uint32_t limit = cpu_ccount() + kCyclesPerBit * 3;
    bool saw_mark = rx_mark();
    while ((int32_t)(cpu_ccount() - limit) < 0) {
        bool mark = rx_mark();
        if (saw_mark && !mark) {
            *edge_out = cpu_ccount();
            return true;
        }
        saw_mark = mark;
    }
    return false;
}

static bool send_datagram(const SeatalkDatagram* datagram) {
    for (uint8_t i = 0; i < datagram->len; i++) {
        bool logical[SEATALK_FRAME_BITS];
        SeatalkFrame frame;
        frame.data = datagram->bytes[i];
        frame.command = (i == 0);
        seatalk_frame_logical_bits(frame, logical);
        uint32_t t = cpu_ccount();
        bool collision = false;
        for (int bit = 0; bit < SEATALK_FRAME_BITS; bit++) {
            tx_level(logical[bit]);
            t += kCyclesPerBit;
            spin_until(t);
            // Sample at the end of a mark bit. The opto and the bus pull-up
            // need the bit time to release; an earlier sample false-triggers.
            if (SEATALK_COLLISION_CHECK && logical[bit] && !rx_mark()) {
                collision = true;
                break;
            }
        }
        tx_level(true);
        if (collision) {
            return false;
        }
    }
    tx_level(true);
    return true;
}

static void try_send() {
    if (!rx_mark()) {
        return;
    }
    SeatalkDatagram datagram;
    if (xQueueReceive(s_tx_queue, &datagram, 0) != pdTRUE) {
        return;
    }
    bool sent;
    portENTER_CRITICAL(&s_mux);
    sent = send_datagram(&datagram);
    portEXIT_CRITICAL(&s_mux);
    if (sent) {
        s_tx_count.fetch_add(1, std::memory_order_relaxed);
        s_tx_tries = 0;
        return;
    }
    s_collisions.fetch_add(1, std::memory_order_relaxed);
    if (++s_tx_tries >= 3) {
        s_tx_tries = 0;
        s_tx_drops.fetch_add(1, std::memory_order_relaxed);
        return;
    }
    xQueueSendToFront(s_tx_queue, &datagram, 0);
}

// Returns false when the bus has been idle long enough for a low-priority talker.
static bool wait_for_start(uint32_t* edge_out) {
    const gpio_num_t pin = (gpio_num_t)PIN_SEATALK_RX;
    gpio_intr_disable(pin);
    while (!rx_mark()) {
        vTaskDelay(pdMS_TO_TICKS(1));
    }
    uint32_t need = cpu_ccount() + kCyclesPerBit;
    while ((int32_t)(need - cpu_ccount()) > 0) {
        if (!rx_mark()) {
            *edge_out = cpu_ccount();
            return true;
        }
    }
    ulTaskNotifyTake(pdTRUE, 0);
    gpio_intr_enable(pin);
    if (!rx_mark()) {
        gpio_intr_disable(pin);
        *edge_out = cpu_ccount();
        return true;
    }
    if (ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(SEATALK_TX_IDLE_MS)) == pdTRUE) {
        gpio_intr_disable(pin);
        *edge_out = s_edge_cc;
        return true;
    }
    gpio_intr_disable(pin);
    return false;
}

static void receive_from(uint32_t edge) {
    for (;;) {
        uint8_t data = 0;
        bool command = false;
        bool more = false;
        uint32_t next = 0;
        portENTER_CRITICAL(&s_mux);
        bool ok = read_byte(edge, &data, &command);
        if (ok) {
            more = wait_next_start(&next);
        }
        portEXIT_CRITICAL(&s_mux);
        if (!ok) {
            s_framing_errors.fetch_add(1, std::memory_order_relaxed);
            s_parser.got = 0;
            s_parser.expected = 0;
            return;
        }
        SeatalkDatagram datagram;
        if (seatalk_parser_feed(&s_parser, data, command, &datagram)) {
            if (xQueueSend(s_rx_queue, &datagram, 0) == pdTRUE) {
                s_rx_count.fetch_add(1, std::memory_order_relaxed);
            }
        }
        if (!more) {
            if (s_parser.got != 0 && s_parser.expected != 0 && s_parser.got < s_parser.expected) {
                s_parser.got = 0;
                s_parser.expected = 0;
            }
            return;
        }
        edge = next;
    }
}

static void seatalk_task(void* arg) {
    (void)arg;
    s_task = xTaskGetCurrentTaskHandle();
    const gpio_num_t rx = (gpio_num_t)PIN_SEATALK_RX;
    const gpio_num_t tx = (gpio_num_t)PIN_SEATALK_TX;

    gpio_config_t rx_conf = {};
    rx_conf.pin_bit_mask = 1ULL << PIN_SEATALK_RX;
    rx_conf.mode = GPIO_MODE_INPUT;
    rx_conf.pull_up_en = SEATALK_RX_PULLUP ? GPIO_PULLUP_ENABLE : GPIO_PULLUP_DISABLE;
    rx_conf.pull_down_en = GPIO_PULLDOWN_DISABLE;
    rx_conf.intr_type = SEATALK_RX_INVERT ? GPIO_INTR_POSEDGE : GPIO_INTR_NEGEDGE;
    gpio_config(&rx_conf);

    gpio_config_t tx_conf = {};
    tx_conf.pin_bit_mask = 1ULL << PIN_SEATALK_TX;
    tx_conf.mode = GPIO_MODE_OUTPUT;
    tx_conf.intr_type = GPIO_INTR_DISABLE;
    gpio_config(&tx_conf);
    tx_level(true);

    esp_err_t isr = gpio_install_isr_service(ESP_INTR_FLAG_IRAM);
    if (isr != ESP_OK && isr != ESP_ERR_INVALID_STATE) {
        vTaskDelete(nullptr);
        return;
    }
    gpio_isr_handler_add(rx, seatalk_isr, nullptr);
    gpio_intr_disable(rx);
    (void)tx;

    seatalk_parser_reset(&s_parser);
    for (;;) {
        uint32_t edge = 0;
        if (!wait_for_start(&edge)) {
            try_send();
            continue;
        }
        receive_from(edge);
    }
}

void seatalk_port_start() {
    if (s_rx_queue != nullptr) {
        return;
    }
    s_rx_queue = xQueueCreate(24, sizeof(SeatalkDatagram));
    s_tx_queue = xQueueCreate(24, sizeof(SeatalkDatagram));
    xTaskCreatePinnedToCore(seatalk_task, "seatalk", 4096, nullptr, 10, nullptr, 1);
}

bool seatalk_port_send(const SeatalkDatagram* datagram) {
    if (s_tx_queue == nullptr || datagram == nullptr || !seatalk_datagram_well_formed(datagram)) {
        return false;
    }
    return xQueueSend(s_tx_queue, datagram, 0) == pdTRUE;
}

bool seatalk_port_receive(SeatalkDatagram* datagram) {
    if (s_rx_queue == nullptr || datagram == nullptr) {
        return false;
    }
    return xQueueReceive(s_rx_queue, datagram, 0) == pdTRUE;
}

uint32_t seatalk_port_rx_count() { return s_rx_count.load(std::memory_order_relaxed); }
uint32_t seatalk_port_tx_count() { return s_tx_count.load(std::memory_order_relaxed); }
uint32_t seatalk_port_framing_errors() { return s_framing_errors.load(std::memory_order_relaxed); }
uint32_t seatalk_port_collisions() { return s_collisions.load(std::memory_order_relaxed); }
uint32_t seatalk_port_tx_drops() { return s_tx_drops.load(std::memory_order_relaxed); }
