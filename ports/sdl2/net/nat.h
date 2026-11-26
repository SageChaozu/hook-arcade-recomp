/* nat.h - STUN and UPnP port mapping, best effort */
#ifndef HOOK_NAT_H
#define HOOK_NAT_H
#include "sock.h"

typedef struct NatUpnp {
	bool found;
	uint32_t ip;               /* the router's control endpoint */
	uint16_t port;
	char control_path[512];
	char service[96];
	uint16_t mapped_port;
} NatUpnp;

/* the public address of socket `s` as a STUN server sees it */
bool nat_stun(NetSock *s, NetAddr *mapped, int timeout_ms);
bool nat_upnp_discover(NatUpnp *u, int timeout_ms);
bool nat_upnp_map(NatUpnp *u, uint16_t port, uint32_t local_ip, const char *desc);
bool nat_upnp_external_ip(NatUpnp *u, uint32_t *ip);
void nat_upnp_unmap(NatUpnp *u);

#endif
