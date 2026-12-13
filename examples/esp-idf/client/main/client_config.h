#ifndef CLIENT_CONFIG_H
#define CLIENT_CONFIG_H

/* The Telnet host the client connects to (an address or a name; not a credential). */
#define CLIENT_HOST "192.168.1.10"
#define CLIENT_PORT 2323U

/* Take a subnegotiation for an option offered but not yet agreed, as BSD telnet does: for
 * hosts that send SEND without answering our WILL, such as telnetlib3's server. */
#define CLIENT_SB_WHILE_ASKED false

#endif
