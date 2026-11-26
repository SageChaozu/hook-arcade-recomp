/*
 * nat.c - getting a host reachable from the internet without a server:
 *  - STUN (RFC 5389) binding requests from the game's own socket tell the
 *    public address and port the router maps it to;
 *  - UPnP IGD (SSDP discovery, then SOAP AddPortMapping /
 *    GetExternalIPAddress) asks the router to forward the game's port.
 * Both are best effort: either may be missing on a given network.
 */
#include "nat.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#define CLOSESOCK closesocket
typedef int socklen_t;
#else
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <unistd.h>
#include <sys/select.h>
#define CLOSESOCK close
#endif

/* ---- STUN ------------------------------------------------------------------------- */
static const char *stun_servers[] = { "stun.l.google.com:19302", "stun1.l.google.com:19302", "stun.cloudflare.com:3478" };

bool nat_stun(NetSock *s, NetAddr *mapped, int timeout_ms)
{
	uint8_t req[20], buf[512];
	req[0] = 0x00; req[1] = 0x01; req[2] = 0; req[3] = 0;
	req[4] = 0x21; req[5] = 0x12; req[6] = 0xA4; req[7] = 0x42;
	for (int i = 0; i < 12; i++) req[8 + i] = (uint8_t)(rand() ^ (i * 37));
	NetAddr srv[3];
	int nsrv = 0;
	for (int i = 0; i < 3; i++)
		if (net_parse(stun_servers[i], 3478, &srv[nsrv])) nsrv++;
	if (!nsrv) return false;
	uint32_t start = net_ms();
	uint32_t last_send = 0;
	while ((int)(net_ms() - start) < timeout_ms) {
		if (!last_send || net_ms() - last_send > 300) {
			for (int i = 0; i < nsrv; i++) net_send(s, &srv[i], req, 20);
			last_send = net_ms();
		}
		if (!net_wait(s, 50)) continue;
		NetAddr from;
		int n;
		while ((n = net_recv(s, &from, buf, sizeof(buf))) > 0) {
			if (n < 20 || buf[0] != 0x01 || buf[1] != 0x01 || memcmp(buf + 8, req + 8, 12)) continue;
			int len = (buf[2] << 8) | buf[3];
			for (int p = 20; p + 4 <= 20 + len && p + 4 <= n; ) {
				int type = (buf[p] << 8) | buf[p + 1], alen = (buf[p + 2] << 8) | buf[p + 3];
				const uint8_t *v = buf + p + 4;
				if ((type == 0x0020 || type == 0x0001) && alen >= 8 && v[1] == 0x01) {
					uint16_t port = (uint16_t)((v[2] << 8) | v[3]);
					uint32_t ip = ((uint32_t)v[4] << 24) | (v[5] << 16) | (v[6] << 8) | v[7];
					if (type == 0x0020) { port ^= 0x2112; ip ^= 0x2112A442; }
					mapped->ip = ip;
					mapped->port = port;
					return true;
				}
				p += 4 + ((alen + 3) & ~3);
			}
		}
	}
	return false;
}

/* ---- tiny HTTP over TCP ----------------------------------------------------------------- */
static int tcp_request(uint32_t ip, uint16_t port, const char *req, char *resp, int cap, int timeout_ms)
{
	intptr_t fd = (intptr_t)socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
	if (fd < 0) return -1;
	struct sockaddr_in a;
	memset(&a, 0, sizeof(a));
	a.sin_family = AF_INET;
	a.sin_addr.s_addr = htonl(ip);
	a.sin_port = htons(port);
#ifdef _WIN32
	DWORD tv = (DWORD)timeout_ms;
	setsockopt((SOCKET)fd, SOL_SOCKET, SO_RCVTIMEO, (const char *)&tv, sizeof(tv));
	setsockopt((SOCKET)fd, SOL_SOCKET, SO_SNDTIMEO, (const char *)&tv, sizeof(tv));
#else
	struct timeval tv = { timeout_ms / 1000, (timeout_ms % 1000) * 1000 };
	setsockopt((int)fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
	setsockopt((int)fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
#endif
	if (connect((int)fd, (struct sockaddr *)&a, sizeof(a)) != 0) { CLOSESOCK((int)fd); return -1; }
	send((int)fd, req, (int)strlen(req), 0);
	int total = 0, n;
	while (total < cap - 1 && (n = (int)recv((int)fd, resp + total, cap - 1 - total, 0)) > 0) total += n;
	resp[total] = 0;
	CLOSESOCK((int)fd);
	return total;
}

static bool parse_url(const char *url, uint32_t *ip, uint16_t *port, char *path, size_t pn)
{
	unsigned a, b, c, d, p = 80;
	const char *s = strstr(url, "://");
	s = s ? s + 3 : url;
	if (sscanf(s, "%u.%u.%u.%u:%u", &a, &b, &c, &d, &p) < 4) return false;
	*ip = (a << 24) | (b << 16) | (c << 8) | d;
	*port = (uint16_t)p;
	const char *sl = strchr(s, '/');
	snprintf(path, pn, "%s", sl ? sl : "/");
	return true;
}

/* text between <tag> and </tag> (first match after `from`) */
static bool xml_value(const char *xml, const char *tag, char *out, size_t n)
{
	char open[64], close[64];
	snprintf(open, sizeof(open), "<%s>", tag);
	snprintf(close, sizeof(close), "</%s>", tag);
	const char *a = strstr(xml, open);
	if (!a) return false;
	a += strlen(open);
	const char *b = strstr(a, close);
	if (!b) return false;
	size_t len = (size_t)(b - a);
	if (len >= n) len = n - 1;
	memcpy(out, a, len);
	out[len] = 0;
	return true;
}

static bool soap(const NatUpnp *u, const char *action, const char *args, char *resp, int cap)
{
	char body[2048], req[4096];
	snprintf(body, sizeof(body),
		"<?xml version=\"1.0\"?><s:Envelope xmlns:s=\"http://schemas.xmlsoap.org/soap/envelope/\" "
		"s:encodingStyle=\"http://schemas.xmlsoap.org/soap/encoding/\"><s:Body><u:%s xmlns:u=\"%s\">%s</u:%s></s:Body></s:Envelope>",
		action, u->service, args, action);
	snprintf(req, sizeof(req),
		"POST %s HTTP/1.1\r\nHost: %u.%u.%u.%u:%u\r\nContent-Type: text/xml; charset=\"utf-8\"\r\n"
		"SOAPAction: \"%s#%s\"\r\nContent-Length: %d\r\nConnection: close\r\n\r\n%s",
		u->control_path, u->ip >> 24, (u->ip >> 16) & 255, (u->ip >> 8) & 255, u->ip & 255, u->port,
		u->service, action, (int)strlen(body), body);
	int n = tcp_request(u->ip, u->port, req, resp, cap, 2000);
	return n > 0 && strstr(resp, " 200 ") != NULL;
}

bool nat_upnp_discover(NatUpnp *u, int timeout_ms)
{
	memset(u, 0, sizeof(*u));
	NetSock s;
	if (!net_open(&s, 0)) return false;
	static const char *msearch =
		"M-SEARCH * HTTP/1.1\r\nHOST: 239.255.255.250:1900\r\nMAN: \"ssdp:discover\"\r\nMX: 1\r\n"
		"ST: urn:schemas-upnp-org:device:InternetGatewayDevice:1\r\n\r\n";
	NetAddr mc = { 0xEFFFFFFA, 1900 };
	net_send(&s, &mc, msearch, (int)strlen(msearch));
	char buf[2048], location[512] = "";
	uint32_t start = net_ms();
	while ((int)(net_ms() - start) < timeout_ms && !location[0]) {
		if (!net_wait(&s, 100)) continue;
		NetAddr from;
		int n = net_recv(&s, &from, buf, sizeof(buf) - 1);
		if (n <= 0) continue;
		buf[n] = 0;
		for (char *line = buf; line && *line; ) {
			char *nl = strstr(line, "\r\n");
			if (nl) *nl = 0;
			if (!strncmp(line, "LOCATION:", 9) || !strncmp(line, "Location:", 9) || !strncmp(line, "location:", 9)) {
				const char *v = line + 9;
				while (*v == ' ') v++;
				snprintf(location, sizeof(location), "%s", v);
			}
			line = nl ? nl + 2 : NULL;
		}
	}
	net_close(&s);
	if (!location[0]) return false;
	uint32_t ip;
	uint16_t port;
	char path[512];
	if (!parse_url(location, &ip, &port, path, sizeof(path))) return false;
	char req[1024];
	static char desc[65536];
	snprintf(req, sizeof(req), "GET %s HTTP/1.1\r\nHost: %u.%u.%u.%u:%u\r\nConnection: close\r\n\r\n",
		path, ip >> 24, (ip >> 16) & 255, (ip >> 8) & 255, ip & 255, port);
	if (tcp_request(ip, port, req, desc, sizeof(desc), 2000) <= 0) return false;
	/* the WAN connection service and its control URL */
	static const char *services[] = { "urn:schemas-upnp-org:service:WANIPConnection:2",
		"urn:schemas-upnp-org:service:WANIPConnection:1", "urn:schemas-upnp-org:service:WANPPPConnection:1" };
	for (int i = 0; i < 3; i++) {
		const char *at = strstr(desc, services[i]);
		if (!at) continue;
		char ctl[512];
		if (!xml_value(at, "controlURL", ctl, sizeof(ctl))) continue;
		u->ip = ip;
		u->port = port;
		snprintf(u->service, sizeof(u->service), "%s", services[i]);
		if (!strncmp(ctl, "http", 4)) {
			uint32_t cip; uint16_t cport;
			parse_url(ctl, &cip, &cport, u->control_path, sizeof(u->control_path));
			u->ip = cip; u->port = cport;
		} else {
			snprintf(u->control_path, sizeof(u->control_path), "%s%s", ctl[0] == '/' ? "" : "/", ctl);
		}
		u->found = true;
		return true;
	}
	return false;
}

bool nat_upnp_map(NatUpnp *u, uint16_t port, uint32_t local_ip, const char *desc)
{
	if (!u->found) return false;
	char args[1024], resp[4096];
	snprintf(args, sizeof(args),
		"<NewRemoteHost></NewRemoteHost><NewExternalPort>%u</NewExternalPort><NewProtocol>UDP</NewProtocol>"
		"<NewInternalPort>%u</NewInternalPort><NewInternalClient>%u.%u.%u.%u</NewInternalClient>"
		"<NewEnabled>1</NewEnabled><NewPortMappingDescription>%s</NewPortMappingDescription>"
		"<NewLeaseDuration>0</NewLeaseDuration>",
		port, port, local_ip >> 24, (local_ip >> 16) & 255, (local_ip >> 8) & 255, local_ip & 255, desc);
	if (!soap(u, "AddPortMapping", args, resp, sizeof(resp))) {
		/* some routers refuse a permanent lease: ask for two hours */
		snprintf(args, sizeof(args),
			"<NewRemoteHost></NewRemoteHost><NewExternalPort>%u</NewExternalPort><NewProtocol>UDP</NewProtocol>"
			"<NewInternalPort>%u</NewInternalPort><NewInternalClient>%u.%u.%u.%u</NewInternalClient>"
			"<NewEnabled>1</NewEnabled><NewPortMappingDescription>%s</NewPortMappingDescription>"
			"<NewLeaseDuration>7200</NewLeaseDuration>",
			port, port, local_ip >> 24, (local_ip >> 16) & 255, (local_ip >> 8) & 255, local_ip & 255, desc);
		if (!soap(u, "AddPortMapping", args, resp, sizeof(resp))) return false;
	}
	u->mapped_port = port;
	return true;
}

bool nat_upnp_external_ip(NatUpnp *u, uint32_t *ip)
{
	char resp[4096], v[64];
	if (!u->found || !soap(u, "GetExternalIPAddress", "", resp, sizeof(resp))) return false;
	if (!xml_value(resp, "NewExternalIPAddress", v, sizeof(v))) return false;
	unsigned a, b, c, d;
	if (sscanf(v, "%u.%u.%u.%u", &a, &b, &c, &d) != 4) return false;
	*ip = (a << 24) | (b << 16) | (c << 8) | d;
	return *ip != 0;
}

void nat_upnp_unmap(NatUpnp *u)
{
	if (!u->found || !u->mapped_port) return;
	char args[512], resp[2048];
	snprintf(args, sizeof(args), "<NewRemoteHost></NewRemoteHost><NewExternalPort>%u</NewExternalPort><NewProtocol>UDP</NewProtocol>",
		u->mapped_port);
	soap(u, "DeletePortMapping", args, resp, sizeof(resp));
	u->mapped_port = 0;
}
