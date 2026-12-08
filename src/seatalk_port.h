#pragma once

#include "seatalk_proto.h"

#include <stdint.h>

void seatalk_port_start();
bool seatalk_port_send(const SeatalkDatagram* datagram);
bool seatalk_port_receive(SeatalkDatagram* datagram);

uint32_t seatalk_port_rx_count();
uint32_t seatalk_port_tx_count();
uint32_t seatalk_port_framing_errors();
uint32_t seatalk_port_collisions();
uint32_t seatalk_port_tx_drops();
