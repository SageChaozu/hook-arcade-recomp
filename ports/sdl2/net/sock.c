/* sock.c - UDP sockets for netplay */
#include "sock.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
typedef int socklen_t;
#define CLOSESOCK closesocket
#else
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <netdb.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/select.h>
#include <time.h>
#define CLOSESOCK close
#define INVALID_SOCKET (-1)
#endif

bool net_init(void)
{
#ifdef _WIN32
	static bool done;
	if (done) return true;
	WSADATA w;
	done = WSAStartup(MAKEWORD(2, 2), &w) == 0;
	return done;
#else
	return true;
#endif
}

bool net_open(NetSock *s, uint16_t port)
{
	net_init();
	s->fd = (intptr_t)socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
	if (s->fd == (intptr_t)INVALID_SOCKET) return false;
	struct sockaddr_in a;
	memset(&a, 0, sizeof(a));
	a.sin_family = AF_INET;
	a.sin_addr.s_addr = htonl(INADDR_ANY);
	a.sin_port = htons(port);
	if (bind((int)s->fd, (struct sockaddr *)&a, sizeof(a)) != 0) {
		CLOSESOCK((int)s->fd);
		s->fd = (intptr_t)INVALID_SOCKET;
		return false;
	}
#ifdef _WIN32
	u_long nb = 1;
	ioctlsocket((SOCKET)s->fd, FIONBIO, &nb);
	/* don't report ICMP "port unreachable" as WSAECONNRESET on recvfrom */
	BOOL off = FALSE;
	DWORD ret = 0;
	WSAIoctl((SOCKET)s->fd, _WSAIOW(IOC_VENDOR, 12), &off, sizeof(off), NULL, 0, &ret, NULL, NULL);
#else
	fcntl((int)s->fd, F_SETFL, fcntl((int)s->fd, F_GETFL) | O_NONBLOCK);
#endif
	int yes = 1;
	setsockopt((int)s->fd, SOL_SOCKET, SO_BROADCAST, (const char *)&yes, sizeof(yes));
	socklen_t len = sizeof(a);
	getsockname((int)s->fd, (struct sockaddr *)&a, &len);
	s->port = ntohs(a.sin_port);
	return true;
}

void net_close(NetSock *s)
{
	if (s->fd != (intptr_t)INVALID_SOCKET && s->fd != 0) CLOSESOCK((int)s->fd);
	s->fd = (intptr_t)INVALID_SOCKET;
}

int net_send(NetSock *s, const NetAddr *to, const void *buf, int len)
{
	struct sockaddr_in a;
	memset(&a, 0, sizeof(a));
	a.sin_family = AF_INET;
	a.sin_addr.s_addr = htonl(to->ip);
	a.sin_port = htons(to->port);
	return (int)sendto((int)s->fd, (const char *)buf, len, 0, (struct sockaddr *)&a, sizeof(a));
}

int net_recv(NetSock *s, NetAddr *from, void *buf, int cap)
{
	struct sockaddr_in a;
	socklen_t len = sizeof(a);
	int n = (int)recvfrom((int)s->fd, (char *)buf, cap, 0, (struct sockaddr *)&a, &len);
	if (n < 0) return -1;
	from->ip = ntohl(a.sin_addr.s_addr);
	from->port = ntohs(a.sin_port);
	return n;
}

bool net_wait(NetSock *s, int ms)
{
	fd_set r;
	FD_ZERO(&r);
	FD_SET((int)s->fd, &r);
	struct timeval tv = { ms / 1000, (ms % 1000) * 1000 };
	return select((int)s->fd + 1, &r, NULL, NULL, &tv) > 0;
}

bool net_addr_eq(const NetAddr *a, const NetAddr *b) { return a->ip == b->ip && a->port == b->port; }

void net_addr_str(const NetAddr *a, char *out, size_t n)
{
	snprintf(out, n, "%u.%u.%u.%u:%u", a->ip >> 24, (a->ip >> 16) & 255, (a->ip >> 8) & 255, a->ip & 255, a->port);
}

bool net_parse(const char *text, uint16_t default_port, NetAddr *out)
{
	char host[256];
	snprintf(host, sizeof(host), "%s", text);
	char *colon = strrchr(host, ':');
	uint16_t port = default_port;
	if (colon) { *colon = 0; port = (uint16_t)atoi(colon + 1); }
	unsigned a, b, c, d;
	if (sscanf(host, "%u.%u.%u.%u", &a, &b, &c, &d) == 4 && a < 256 && b < 256 && c < 256 && d < 256) {
		out->ip = (a << 24) | (b << 16) | (c << 8) | d;
		out->port = port;
		return port != 0;
	}
	net_init();
	struct addrinfo hints, *res = NULL;
	memset(&hints, 0, sizeof(hints));
	hints.ai_family = AF_INET;
	hints.ai_socktype = SOCK_DGRAM;
	if (getaddrinfo(host, NULL, &hints, &res) != 0 || !res) return false;
	out->ip = ntohl(((struct sockaddr_in *)res->ai_addr)->sin_addr.s_addr);
	out->port = port;
	freeaddrinfo(res);
	return port != 0;
}

uint32_t net_local_ip(void)
{
	/* the interface the OS would use to reach the internet (no packet is sent) */
	net_init();
	intptr_t fd = (intptr_t)socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
	if (fd == (intptr_t)INVALID_SOCKET) return 0;
	struct sockaddr_in a;
	memset(&a, 0, sizeof(a));
	a.sin_family = AF_INET;
	a.sin_addr.s_addr = htonl(0x08080808);
	a.sin_port = htons(53);
	uint32_t ip = 0;
	if (connect((int)fd, (struct sockaddr *)&a, sizeof(a)) == 0) {
		socklen_t len = sizeof(a);
		if (getsockname((int)fd, (struct sockaddr *)&a, &len) == 0) ip = ntohl(a.sin_addr.s_addr);
	}
	CLOSESOCK((int)fd);
	return ip;
}

bool net_is_private(uint32_t ip)
{
	return (ip >> 24) == 10 || (ip >> 20) == 0xAC1 || (ip >> 16) == 0xC0A8 || (ip >> 22) == (100u << 2 | 1) /* 100.64/10 CGNAT */;
}

uint32_t net_ms(void)
{
#ifdef _WIN32
	return (uint32_t)GetTickCount64();
#else
	struct timespec ts;
	clock_gettime(CLOCK_MONOTONIC, &ts);
	return (uint32_t)(ts.tv_sec * 1000 + ts.tv_nsec / 1000000);
#endif
}
