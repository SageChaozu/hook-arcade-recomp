/* sock.h - a non-blocking UDP socket and IPv4 addresses (Winsock / BSD) */
#ifndef HOOK_SOCK_H
#define HOOK_SOCK_H
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>

typedef struct NetAddr {
	uint32_t ip;      /* host order: 192.168.1.2 = 0xC0A80102 */
	uint16_t port;
} NetAddr;

typedef struct NetSock {
	intptr_t fd;
	uint16_t port;    /* the bound local port */
} NetSock;

bool net_init(void);
bool net_open(NetSock *s, uint16_t port);          /* 0: any port */
void net_close(NetSock *s);
int net_send(NetSock *s, const NetAddr *to, const void *buf, int len);
int net_recv(NetSock *s, NetAddr *from, void *buf, int cap);   /* -1: nothing waiting */
/* wait up to ms milliseconds for a datagram (for blocking helpers) */
bool net_wait(NetSock *s, int ms);
bool net_addr_eq(const NetAddr *a, const NetAddr *b);
void net_addr_str(const NetAddr *a, char *out, size_t n);
bool net_parse(const char *text, uint16_t default_port, NetAddr *out);   /* "1.2.3.4[:port]" or a host name */
uint32_t net_local_ip(void);      /* the address of the LAN interface used for the internet, 0 if none */
bool net_is_private(uint32_t ip);
uint32_t net_ms(void);            /* a millisecond clock */

#endif
