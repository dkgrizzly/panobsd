/*
 * Copyright (c) 2026 PanoBSD Contributors. All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions
 * are met:
 * 1. Redistributions of source code must retain the above copyright
 *    notice, this list of conditions and the following disclaimer.
 * 2. Redistributions in binary form must reproduce the above copyright
 *    notice, this list of conditions and the following disclaimer in the
 *    documentation and/or other materials provided with the distribution.
 * 3. Neither the name of the University nor the names of its contributors
 *    may be used to endorse or promote products derived from this software
 *    without specific prior written permission.
 *
 * THIS SOFTWARE IS PROVIDED BY THE REGENTS AND CONTRIBUTORS ``AS IS'' AND
 * ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
 * IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE
 * ARE DISCLAIMED.  IN NO EVENT SHALL THE REGENTS OR CONTRIBUTORS BE LIABLE
 * FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL
 * DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS
 * OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION)
 * HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT
 * LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY
 * OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF
 * SUCH DAMAGE.
 */

#include <sys/types.h>
#include <sys/param.h>
#include <sys/socket.h>
#include <sys/ioctl.h>
#include <sys/time.h>

#include <net/if.h>
#include <net/if_dl.h>
#include <net/route.h>
#include <netinet/in.h>
#include <arpa/inet.h>

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define DHCP_SERVER_PORT 67
#define DHCP_CLIENT_PORT 68

#define BOOTREQUEST 1
#define BOOTREPLY   2

#define DHCPDISCOVER 1
#define DHCPOFFER    2
#define DHCPREQUEST  3
#define DHCPACK      5

#define OPT_SUBNET  1
#define OPT_ROUTER  3
#define OPT_DNS     6
#define OPT_REQIP   50
#define OPT_MSGTYPE 53
#define OPT_SRVID   54
#define OPT_PRL     55
#define OPT_END     255

struct dhcp_pkt {
	u_int8_t  op;
	u_int8_t  htype;
	u_int8_t  hlen;
	u_int8_t  hops;
	u_int32_t xid;
	u_int16_t secs;
	u_int16_t flags;
	u_int32_t ciaddr;
	u_int32_t yiaddr;
	u_int32_t siaddr;
	u_int32_t giaddr;
	u_int8_t  chaddr[16];
	u_int8_t  sname[64];
	u_int8_t  file[128];
	u_int8_t  options[312];
};

static int
get_mac_addr(int fd, const char *ifname, u_int8_t mac[6])
{
	char buf[1024];
	struct ifconf ifc;
	char *p, *end;

	memset(buf, 0, sizeof(buf));
	ifc.ifc_len = sizeof(buf);
	ifc.ifc_buf = buf;
	if (ioctl(fd, SIOCGIFCONF, &ifc) < 0)
		return -1;

	p = buf;
	end = buf + ifc.ifc_len;
	while (p + sizeof(struct ifreq) <= end) {
		struct ifreq *ifr = (struct ifreq *)p;
		size_t len = ifr->ifr_addr.sa_len;
		if (len < sizeof(struct sockaddr))
			len = sizeof(struct sockaddr);
		if (strncmp(ifr->ifr_name, ifname, IFNAMSIZ) == 0 &&
		    ifr->ifr_addr.sa_family == AF_LINK) {
			struct sockaddr_dl *sdl =
			    (struct sockaddr_dl *)&ifr->ifr_addr;
			if (sdl->sdl_alen >= 6) {
				memcpy(mac, LLADDR(sdl), 6);
				return 0;
			}
		}
		p += IFNAMSIZ + len;
	}
	return -1;
}

static int
if_set_zero_up(int fd, const char *ifname)
{
	struct ifaliasreq ifra;
	struct ifreq ifr;
	struct sockaddr_in *sin;

	memset(&ifra, 0, sizeof(ifra));
	strncpy(ifra.ifra_name, ifname, IFNAMSIZ - 1);

	sin = (struct sockaddr_in *)&ifra.ifra_addr;
	sin->sin_len = sizeof(*sin);
	sin->sin_family = AF_INET;
	sin->sin_addr.s_addr = htonl(INADDR_ANY);

	sin = (struct sockaddr_in *)&ifra.ifra_mask;
	sin->sin_len = sizeof(*sin);
	sin->sin_family = AF_INET;
	sin->sin_addr.s_addr = htonl(0xff000000u);

	sin = (struct sockaddr_in *)&ifra.ifra_broadaddr;
	sin->sin_len = sizeof(*sin);
	sin->sin_family = AF_INET;
	sin->sin_addr.s_addr = htonl(INADDR_BROADCAST);

	if (ioctl(fd, SIOCAIFADDR, &ifra) < 0 && errno != EEXIST)
		return -1;

	memset(&ifr, 0, sizeof(ifr));
	strncpy(ifr.ifr_name, ifname, IFNAMSIZ - 1);
	if (ioctl(fd, SIOCGIFFLAGS, &ifr) < 0)
		return -1;
	ifr.ifr_flags |= IFF_UP;
	if (ioctl(fd, SIOCSIFFLAGS, &ifr) < 0)
		return -1;
	return 0;
}

static void
if_flush_ipv4(int fd, const char *ifname)
{
	struct ifreq ifr;
	struct sockaddr_in *sin;
	int i;

	for (i = 0; i < 16; i++) {
		memset(&ifr, 0, sizeof(ifr));
		strncpy(ifr.ifr_name, ifname, IFNAMSIZ - 1);
		sin = (struct sockaddr_in *)&ifr.ifr_addr;
		sin->sin_len = sizeof(*sin);
		sin->sin_family = AF_INET;
		if (ioctl(fd, SIOCGIFADDR, &ifr) < 0)
			break;
		if (ioctl(fd, SIOCDIFADDR, &ifr) < 0)
			break;
	}
}

static int
route_bcast_host(int add)
{
	struct {
		struct rt_msghdr rtm;
		struct sockaddr_in dst;
		struct sockaddr_in gw;
	} msg;
	int rfd, n;

	rfd = socket(PF_ROUTE, SOCK_RAW, 0);
	if (rfd < 0)
		return -1;

	memset(&msg, 0, sizeof(msg));
	msg.rtm.rtm_msglen = sizeof(msg);
	msg.rtm.rtm_version = RTM_VERSION;
	msg.rtm.rtm_type = add ? RTM_ADD : RTM_DELETE;
	msg.rtm.rtm_flags = RTF_UP | RTF_HOST | RTF_STATIC;
	msg.rtm.rtm_addrs = RTA_DST | RTA_GATEWAY;
	msg.rtm.rtm_pid = getpid();
	msg.rtm.rtm_seq = 2;

	msg.dst.sin_len = sizeof(msg.dst);
	msg.dst.sin_family = AF_INET;
	msg.dst.sin_addr.s_addr = htonl(INADDR_BROADCAST);

	msg.gw.sin_len = sizeof(msg.gw);
	msg.gw.sin_family = AF_INET;
	msg.gw.sin_addr.s_addr = htonl(INADDR_ANY);

	n = write(rfd, &msg, sizeof(msg));
	close(rfd);
	if (n < 0 && (!add || errno != EEXIST))
		return -1;
	return 0;
}

static int
if_config_ipv4(int fd, const char *ifname, u_int32_t ip, u_int32_t mask)
{
	struct ifaliasreq ifra;
	struct ifreq ifr;
	struct sockaddr_in *sin;
	u_int32_t bcast;

	if (mask == 0)
		mask = htonl(0xffffff00u);
	bcast = (ip & mask) | ~mask;

	memset(&ifra, 0, sizeof(ifra));
	strncpy(ifra.ifra_name, ifname, IFNAMSIZ - 1);

	sin = (struct sockaddr_in *)&ifra.ifra_addr;
	sin->sin_len = sizeof(*sin);
	sin->sin_family = AF_INET;
	sin->sin_addr.s_addr = ip;

	sin = (struct sockaddr_in *)&ifra.ifra_mask;
	sin->sin_len = sizeof(*sin);
	sin->sin_family = AF_INET;
	sin->sin_addr.s_addr = mask;

	sin = (struct sockaddr_in *)&ifra.ifra_broadaddr;
	sin->sin_len = sizeof(*sin);
	sin->sin_family = AF_INET;
	sin->sin_addr.s_addr = bcast;

	if (ioctl(fd, SIOCAIFADDR, &ifra) < 0)
		return -1;

	memset(&ifr, 0, sizeof(ifr));
	strncpy(ifr.ifr_name, ifname, IFNAMSIZ - 1);
	if (ioctl(fd, SIOCGIFFLAGS, &ifr) == 0) {
		ifr.ifr_flags |= IFF_UP;
		(void)ioctl(fd, SIOCSIFFLAGS, &ifr);
	}
	return 0;
}

static int
add_default_route(u_int32_t gw_ip)
{
	struct {
		struct rt_msghdr rtm;
		struct sockaddr_in dst;
		struct sockaddr_in mask;
	} delmsg;
	struct {
		struct rt_msghdr rtm;
		struct sockaddr_in dst;
		struct sockaddr_in gw;
		struct sockaddr_in mask;
	} msg;
	int rfd, n;

	if (gw_ip == 0)
		return 0;

	rfd = socket(PF_ROUTE, SOCK_RAW, 0);
	if (rfd < 0)
		return -1;

	memset(&delmsg, 0, sizeof(delmsg));
	delmsg.rtm.rtm_msglen = sizeof(delmsg);
	delmsg.rtm.rtm_version = RTM_VERSION;
	delmsg.rtm.rtm_type = RTM_DELETE;
	delmsg.rtm.rtm_addrs = RTA_DST | RTA_NETMASK;
	delmsg.rtm.rtm_pid = getpid();
	delmsg.rtm.rtm_seq = 1;
	delmsg.dst.sin_len = sizeof(delmsg.dst);
	delmsg.dst.sin_family = AF_INET;
	delmsg.mask.sin_len = sizeof(delmsg.mask);
	delmsg.mask.sin_family = AF_INET;
	(void)write(rfd, &delmsg, sizeof(delmsg));

	memset(&msg, 0, sizeof(msg));
	msg.rtm.rtm_msglen = sizeof(msg);
	msg.rtm.rtm_version = RTM_VERSION;
	msg.rtm.rtm_type = RTM_ADD;
	msg.rtm.rtm_flags = RTF_UP | RTF_GATEWAY | RTF_STATIC;
	msg.rtm.rtm_addrs = RTA_DST | RTA_GATEWAY | RTA_NETMASK;
	msg.rtm.rtm_pid = getpid();
	msg.rtm.rtm_seq = 2;

	msg.dst.sin_len = sizeof(msg.dst);
	msg.dst.sin_family = AF_INET;
	msg.dst.sin_addr.s_addr = htonl(INADDR_ANY);

	msg.gw.sin_len = sizeof(msg.gw);
	msg.gw.sin_family = AF_INET;
	msg.gw.sin_addr.s_addr = gw_ip;

	msg.mask.sin_len = sizeof(msg.mask);
	msg.mask.sin_family = AF_INET;
	msg.mask.sin_addr.s_addr = htonl(INADDR_ANY);

	n = write(rfd, &msg, sizeof(msg));
	close(rfd);
	if (n < 0 && errno != EEXIST)
		return -1;
	return 0;
}

static void
build_dhcp_pkt(struct dhcp_pkt *pkt, u_int32_t xid, const u_int8_t mac[6],
    u_int8_t msgtype, u_int32_t req_ip, u_int32_t srv_id)
{
	int o = 0;

	memset(pkt, 0, sizeof(*pkt));
	pkt->op = BOOTREQUEST;
	pkt->htype = 1;
	pkt->hlen = 6;
	pkt->xid = htonl(xid);
	pkt->flags = htons(0x8000u);
	memcpy(pkt->chaddr, mac, 6);

	pkt->options[o++] = 99;
	pkt->options[o++] = 130;
	pkt->options[o++] = 83;
	pkt->options[o++] = 99;

	pkt->options[o++] = OPT_MSGTYPE;
	pkt->options[o++] = 1;
	pkt->options[o++] = msgtype;

	if (req_ip != 0) {
		pkt->options[o++] = OPT_REQIP;
		pkt->options[o++] = 4;
		memcpy(&pkt->options[o], &req_ip, 4);
		o += 4;
	}
	if (srv_id != 0) {
		pkt->options[o++] = OPT_SRVID;
		pkt->options[o++] = 4;
		memcpy(&pkt->options[o], &srv_id, 4);
		o += 4;
	}

	pkt->options[o++] = OPT_PRL;
	pkt->options[o++] = 3;
	pkt->options[o++] = OPT_SUBNET;
	pkt->options[o++] = OPT_ROUTER;
	pkt->options[o++] = OPT_DNS;
	pkt->options[o++] = OPT_END;
}

static int
parse_dhcp_reply(const struct dhcp_pkt *pkt, int pktlen, u_int32_t xid,
    const u_int8_t mac[6], u_int8_t *msgtype, u_int32_t *mask,
    u_int32_t *gw, u_int32_t *dns, u_int32_t *srvid)
{
	int opt_len, i;

	if (pktlen < (int)(sizeof(*pkt) - sizeof(pkt->options) + 4))
		return -1;
	if (pkt->op != BOOTREPLY || ntohl(pkt->xid) != xid)
		return -1;
	if (memcmp(pkt->chaddr, mac, 6) != 0)
		return -1;
	if (pkt->options[0] != 99 || pkt->options[1] != 130 ||
	    pkt->options[2] != 83 || pkt->options[3] != 99)
		return -1;

	*msgtype = 0;
	*mask = 0;
	*gw = 0;
	*dns = 0;
	*srvid = 0;

	opt_len = pktlen - (int)(sizeof(*pkt) - sizeof(pkt->options));
	i = 4;
	while (i < opt_len) {
		u_int8_t code = pkt->options[i++];
		u_int8_t len;

		if (code == 0)
			continue;
		if (code == OPT_END)
			break;
		if (i >= opt_len)
			break;
		len = pkt->options[i++];
		if (i + len > opt_len)
			break;

		if (code == OPT_MSGTYPE && len >= 1)
			*msgtype = pkt->options[i];
		else if (code == OPT_SUBNET && len >= 4)
			memcpy(mask, &pkt->options[i], 4);
		else if (code == OPT_ROUTER && len >= 4)
			memcpy(gw, &pkt->options[i], 4);
		else if (code == OPT_DNS && len >= 4)
			memcpy(dns, &pkt->options[i], 4);
		else if (code == OPT_SRVID && len >= 4)
			memcpy(srvid, &pkt->options[i], 4);

		i += len;
	}
	return (*msgtype != 0) ? 0 : -1;
}

static int
recv_dhcp_match(int s, u_int32_t xid, const u_int8_t mac[6],
    u_int8_t want_type, struct dhcp_pkt *out_pkt, u_int32_t *mask,
    u_int32_t *gw, u_int32_t *dns, u_int32_t *srvid)
{
	fd_set fds;
	struct timeval tv;
	int tries;

	for (tries = 0; tries < 4; tries++) {
		int n, rlen;
		u_int8_t mtype;

		FD_ZERO(&fds);
		FD_SET(s, &fds);
		tv.tv_sec = 2;
		tv.tv_usec = 0;
		n = select(s + 1, &fds, NULL, NULL, &tv);
		if (n <= 0)
			return -1;

		rlen = recvfrom(s, out_pkt, sizeof(*out_pkt), 0, NULL, NULL);
		if (rlen <= 0)
			continue;
		if (parse_dhcp_reply(out_pkt, rlen, xid, mac, &mtype,
		    mask, gw, dns, srvid) == 0 && mtype == want_type)
			return 0;
	}
	return -1;
}

static void
write_resolv_conf(u_int32_t dns_ip)
{
	struct in_addr in;
	FILE *fp;

	if (dns_ip == 0)
		return;
	fp = fopen("/etc/resolv.conf", "w");
	if (fp == NULL)
		return;
	in.s_addr = dns_ip;
	fprintf(fp, "nameserver %s\n", inet_ntoa(in));
	fclose(fp);
}

int
main(int argc, char **argv)
{
	const char *ifname = (argc > 1) ? argv[1] : "pano0";
	u_int8_t mac[6];
	struct sockaddr_in bind_sa, bcast_sa;
	struct dhcp_pkt tx_pkt, rx_pkt;
	struct in_addr a_ip, a_mask, a_gw;
	u_int32_t xid, yiaddr = 0, mask = 0, gw = 0, dns = 0, srvid = 0;
	int ctl_fd, s, on = 1, attempt, got_ack = 0;

	ctl_fd = socket(AF_INET, SOCK_DGRAM, 0);
	if (ctl_fd < 0) {
		perror("dhclient: socket");
		return 1;
	}
	if (get_mac_addr(ctl_fd, ifname, mac) < 0) {
		fprintf(stderr, "dhclient: failed to get MAC for %s\n", ifname);
		close(ctl_fd);
		return 1;
	}
	if_flush_ipv4(ctl_fd, ifname);
	if (if_set_zero_up(ctl_fd, ifname) < 0) {
		perror("dhclient: SIOCAIFADDR/SIOCSIFFLAGS 0.0.0.0");
		close(ctl_fd);
		return 1;
	}
	if (route_bcast_host(1) < 0)
		perror("dhclient: RTM_ADD bcast");

	s = socket(AF_INET, SOCK_DGRAM, 0);
	if (s < 0) {
		perror("dhclient: udp socket");
		(void)route_bcast_host(0);
		if_flush_ipv4(ctl_fd, ifname);
		close(ctl_fd);
		return 1;
	}
	setsockopt(s, SOL_SOCKET, SO_REUSEADDR, &on, sizeof(on));
	setsockopt(s, SOL_SOCKET, SO_BROADCAST, &on, sizeof(on));

	memset(&bind_sa, 0, sizeof(bind_sa));
	bind_sa.sin_len = sizeof(bind_sa);
	bind_sa.sin_family = AF_INET;
	bind_sa.sin_port = htons(DHCP_CLIENT_PORT);
	bind_sa.sin_addr.s_addr = htonl(INADDR_ANY);
	if (bind(s, (struct sockaddr *)&bind_sa, sizeof(bind_sa)) < 0) {
		perror("dhclient: bind :68");
		close(s);
		(void)route_bcast_host(0);
		if_flush_ipv4(ctl_fd, ifname);
		close(ctl_fd);
		return 1;
	}

	memset(&bcast_sa, 0, sizeof(bcast_sa));
	bcast_sa.sin_len = sizeof(bcast_sa);
	bcast_sa.sin_family = AF_INET;
	bcast_sa.sin_port = htons(DHCP_SERVER_PORT);
	bcast_sa.sin_addr.s_addr = htonl(INADDR_BROADCAST);

	xid = 0x50420000u ^ ((u_int32_t)mac[4] << 8) ^ (u_int32_t)mac[5] ^
	    (u_int32_t)getpid();

	for (attempt = 0; attempt < 4; attempt++) {
		u_int32_t off_mask = 0, off_gw = 0, off_dns = 0, off_srv = 0;

		build_dhcp_pkt(&tx_pkt, xid, mac, DHCPDISCOVER, 0, 0);
		if (sendto(s, &tx_pkt, sizeof(tx_pkt), 0,
		    (struct sockaddr *)&bcast_sa, sizeof(bcast_sa)) < 0) {
			fprintf(stderr, "dhclient: sendto DHCPDISCOVER failed (errno=%d)\n", errno);
			break;
		}
		if (recv_dhcp_match(s, xid, mac, DHCPOFFER, &rx_pkt,
		    &off_mask, &off_gw, &off_dns, &off_srv) < 0) {
			continue;
		}

		yiaddr = rx_pkt.yiaddr;
		srvid = off_srv ? off_srv : rx_pkt.siaddr;
		build_dhcp_pkt(&tx_pkt, xid, mac, DHCPREQUEST, yiaddr, srvid);
		if (sendto(s, &tx_pkt, sizeof(tx_pkt), 0,
		    (struct sockaddr *)&bcast_sa, sizeof(bcast_sa)) < 0) {
			fprintf(stderr, "dhclient: sendto DHCPREQUEST failed (errno=%d)\n", errno);
			break;
		}
		if (recv_dhcp_match(s, xid, mac, DHCPACK, &rx_pkt,
		    &mask, &gw, &dns, &srvid) == 0) {
			yiaddr = rx_pkt.yiaddr;
			if (mask == 0)
				mask = off_mask;
			if (gw == 0)
				gw = off_gw;
			if (dns == 0)
				dns = off_dns;
			got_ack = 1;
			break;
		}
	}

	close(s);
	(void)route_bcast_host(0);
	if_flush_ipv4(ctl_fd, ifname);
	if (!got_ack || yiaddr == 0) {
		fprintf(stderr, "dhclient: %s: no DHCPACK received\n", ifname);
		close(ctl_fd);
		return 1;
	}

	if (if_config_ipv4(ctl_fd, ifname, yiaddr, mask) < 0) {
		perror("dhclient: SIOCAIFADDR");
		close(ctl_fd);
		return 1;
	}
	close(ctl_fd);

	if (gw != 0 && add_default_route(gw) < 0)
		perror("dhclient: RTM_ADD default");
	write_resolv_conf(dns);

	a_ip.s_addr = yiaddr;
	a_mask.s_addr = mask ? mask : htonl(0xffffff00u);
	a_gw.s_addr = gw;
	printf("dhclient: %s bound %s", ifname, inet_ntoa(a_ip));
	printf(" mask %s", inet_ntoa(a_mask));
	printf(" gw %s\n", gw ? inet_ntoa(a_gw) : "none");
	return 0;
}
