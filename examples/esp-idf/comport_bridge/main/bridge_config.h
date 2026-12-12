#ifndef BRIDGE_CONFIG_H
#define BRIDGE_CONFIG_H

/* The serial port the bridge drives, its pins (GPIO numbers), and the TCP port it serves. RTS
 * and CTS are for hardware flow control and the RTS line (-1: not wired, so neither). */
#define BRIDGE_UART    UART_NUM_1
#define BRIDGE_TX_PIN  17
#define BRIDGE_RX_PIN  16
#define BRIDGE_RTS_PIN (-1)
#define BRIDGE_CTS_PIN (-1)
#define BRIDGE_PORT    2217U /* RFC 2217's usual port */

#endif
