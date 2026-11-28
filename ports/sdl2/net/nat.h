/* nat.h - STUN, and asking the router for a port (UPnP, NAT-PMP), best effort */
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
/* the same, and whether two servers saw the socket at two different ports: a router that gives every destination
 * its own port (a strict, "symmetric" NAT), which no code can lead a friend through */
bool nat_stun_strict(NetSock *s, NetAddr *mapped, bool *strict, int timeout_ms);
bool nat_upnp_discover(NatUpnp *u, int timeout_ms);
/* the router's port `external` to this machine's `port`. external 0: `port` itself, and if the router will not
 * give that one (taken, or refused), a few others in turn; *got: the one it gave */
bool nat_upnp_map(NatUpnp *u, uint16_t port, uint16_t external, uint32_t local_ip, const char *desc, uint16_t *got);
bool nat_upnp_external_ip(NatUpnp *u, uint32_t *ip);
void nat_upnp_unmap(NatUpnp *u);

/* NAT-PMP (RFC 6886): the other way of asking, spoken by routers that have UPnP switched off or never had it */
typedef struct NatPmp {
	uint32_t gateway;
	uint16_t internal, external;   /* external 0: nothing mapped */
} NatPmp;
bool nat_pmp_map(NatPmp *p, uint32_t local_ip, uint16_t port, uint32_t *external_ip);
void nat_pmp_unmap(NatPmp *p);
uint32_t nat_gateway(uint32_t local_ip);   /* the router this machine's traffic goes to (a guess if the system will not say) */

#endif
