/*
 * Narrow C11 shim for transparent proxy original-destination recovery.
 * Linux: SO_ORIGINAL_DST + /proc/net/nf_conntrack.
 * macOS: pf DIOCNATLOOK (TCP) + DIOCGETSTATES (UDP) via /dev/pf.
 */

#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif

#include <arpa/inet.h>
#include <errno.h>
#include <netinet/in.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#ifdef __linux__
#include <linux/netfilter_ipv4.h>
#endif

#ifdef __APPLE__
#include <fcntl.h>
#include <net/pfvar.h>
#include <sys/ioctl.h>
#endif

#ifdef __APPLE__
static int32_t pf_open(void) {
    int fd = open("/dev/pf", O_RDONLY);
    if (fd < 0) return -errno;
    int flags = fcntl(fd, F_GETFD);
    if (flags >= 0) (void)fcntl(fd, F_SETFD, flags | FD_CLOEXEC);
    return fd;
}
#endif

int32_t blood_transparent_original_dst(int32_t fd, uint32_t *ip_out, uint16_t *port_out) {
    if (fd < 0 || !ip_out || !port_out) return -EINVAL;
#ifdef __linux__
    struct sockaddr_in addr;
    socklen_t len = sizeof(addr);
    if (getsockopt(fd, SOL_IP, SO_ORIGINAL_DST, &addr, &len) < 0) return -errno;
    *ip_out = ntohl(addr.sin_addr.s_addr);
    *port_out = ntohs(addr.sin_port);
    return 0;
#elif defined(__APPLE__)
    struct sockaddr_storage local;
    socklen_t local_len = sizeof(local);
    if (getsockname(fd, (struct sockaddr *)&local, &local_len) < 0) return -errno;
    struct sockaddr_storage peer;
    socklen_t peer_len = sizeof(peer);
    if (getpeername(fd, (struct sockaddr *)&peer, &peer_len) < 0) return -errno;
    if (local.ss_family != AF_INET || peer.ss_family != AF_INET) return -EAFNOSUPPORT;
    struct sockaddr_in *l4 = (struct sockaddr_in *)&local;
    struct sockaddr_in *p4 = (struct sockaddr_in *)&peer;
    int32_t pfd = pf_open();
    if (pfd < 0) return pfd;
    struct pfioc_natlook pnl;
    memset(&pnl, 0, sizeof(pnl));
    pnl.af = AF_INET;
    pnl.proto = IPPROTO_TCP;
    pnl.direction = PF_OUT;
    memcpy(&pnl.daddr, &l4->sin_addr, sizeof(l4->sin_addr));
    memcpy(&pnl.saddr, &p4->sin_addr, sizeof(p4->sin_addr));
    pnl.dxport.port = l4->sin_port;
    pnl.sxport.port = p4->sin_port;
    if (ioctl(pfd, DIOCNATLOOK, &pnl) < 0) {
        int32_t err = -errno;
        close(pfd);
        return err;
    }
    close(pfd);
    uint32_t addr = 0;
    memcpy(&addr, &pnl.rdaddr, sizeof(addr));
    *ip_out = ntohl(addr);
    *port_out = ntohs(pnl.rdxport.port);
    return 0;
#else
    return -ENOTSUP;
#endif
}

#ifdef __linux__
static int32_t parse_ipv4_text(const char *text, uint32_t *out) {
    struct in_addr addr;
    if (!text || !out) return -EINVAL;
    if (inet_pton(AF_INET, text, &addr) != 1) return -EINVAL;
    *out = ntohl(addr.s_addr);
    return 0;
}
#endif

/* Resolves the pre-NAT destination of a REDIRECTed UDP datagram by matching its
 * conntrack entry. `/proc/net/nf_conntrack` is readable by root/CAP_NET_ADMIN. */
int32_t blood_transparent_udp_original_dst(uint32_t client_ip, uint16_t client_port, uint32_t local_ip,
                                           uint16_t local_port, uint32_t *dst_ip_out, uint16_t *dst_port_out) {
    if (!dst_ip_out || !dst_port_out) return -EINVAL;
#ifdef __linux__
    (void)local_ip;
    FILE *f = fopen("/proc/net/nf_conntrack", "r");
    if (!f) return -errno;
    char line[1024];
    int32_t rc = -ENOENT;
    while (fgets(line, sizeof(line), f)) {
        if (!strstr(line, "udp")) continue;
        char src1[32] = {0}, dst1[32] = {0}, src2[32] = {0}, dst2[32] = {0};
        unsigned sport1 = 0, dport1 = 0, sport2 = 0, dport2 = 0;
        int idx = 0;
        char *save = NULL;
        char *tok = strtok_r(line, " \t\r\n", &save);
        while (tok) {
            if (strncmp(tok, "src=", 4) == 0) {
                if (idx == 0) snprintf(src1, sizeof(src1), "%s", tok + 4);
                else if (idx == 4) snprintf(src2, sizeof(src2), "%s", tok + 4);
                idx++;
            } else if (strncmp(tok, "dst=", 4) == 0) {
                if (idx == 1) snprintf(dst1, sizeof(dst1), "%s", tok + 4);
                else if (idx == 5) snprintf(dst2, sizeof(dst2), "%s", tok + 4);
                idx++;
            } else if (strncmp(tok, "sport=", 6) == 0) {
                unsigned v = (unsigned)strtoul(tok + 6, NULL, 10);
                if (idx == 2) sport1 = v;
                else if (idx == 6) sport2 = v;
                idx++;
            } else if (strncmp(tok, "dport=", 6) == 0) {
                unsigned v = (unsigned)strtoul(tok + 6, NULL, 10);
                if (idx == 3) dport1 = v;
                else if (idx == 7) dport2 = v;
                idx++;
            }
            if (idx >= 8) break;
            tok = strtok_r(NULL, " \t\r\n", &save);
        }
        if (idx < 8) continue;
        uint32_t s1 = 0, d1 = 0, s2 = 0, d2 = 0;
        if (parse_ipv4_text(src1, &s1) != 0 || parse_ipv4_text(dst1, &d1) != 0 ||
            parse_ipv4_text(src2, &s2) != 0 || parse_ipv4_text(dst2, &d2) != 0) continue;
        if (s1 == client_ip && sport1 == client_port && sport2 == local_port && dport2 == client_port) {
            *dst_ip_out = d1;
            *dst_port_out = (uint16_t)dport1;
            rc = 0;
            break;
        }
    }
    fclose(f);
    return rc;
#elif defined(__APPLE__)
    int32_t pfd = pf_open();
    if (pfd < 0) return pfd;
    struct pfioc_states ps;
    char *buf = NULL;
    size_t buf_len = 8192;
    int32_t rc = -ENOENT;
    for (;;) {
        char *nb = (char *)realloc(buf, buf_len);
        if (!nb) {
            free(buf);
            close(pfd);
            return -ENOMEM;
        }
        buf = nb;
        memset(&ps, 0, sizeof(ps));
        ps.ps_len = (int)buf_len;
        ps.ps_u.psu_buf = buf;
        if (ioctl(pfd, DIOCGETSTATES, &ps) < 0) {
            rc = -errno;
            break;
        }
        if (ps.ps_len <= (int)buf_len) {
            size_t count = (size_t)ps.ps_len / sizeof(struct pfsync_state);
            struct pfsync_state *states = (struct pfsync_state *)buf;
            uint32_t client_net = htonl(client_ip);
            uint32_t local_net = htonl(local_ip);
            uint16_t client_port_net = htons(client_port);
            uint16_t local_port_net = htons(local_port);
            for (size_t i = 0; i < count; i++) {
                struct pfsync_state *st = &states[i];
                if (st->proto != IPPROTO_UDP) continue;
                if (st->af_lan != AF_INET || st->af_gwy != AF_INET) continue;
                if (st->lan.xport.port != local_port_net) continue;
                if (st->ext_gwy.xport.port != client_port_net) continue;
                uint32_t lan_addr = 0, ext_addr = 0, gwy_addr = 0;
                memcpy(&lan_addr, &st->lan.addr, sizeof(lan_addr));
                memcpy(&ext_addr, &st->ext_gwy.addr, sizeof(ext_addr));
                memcpy(&gwy_addr, &st->gwy.addr, sizeof(gwy_addr));
                if (lan_addr != local_net || ext_addr != client_net) continue;
                *dst_ip_out = ntohl(gwy_addr);
                *dst_port_out = ntohs(st->gwy.xport.port);
                rc = 0;
                break;
            }
            break;
        }
        buf_len = (size_t)ps.ps_len;
    }
    free(buf);
    close(pfd);
    return rc;
#else
    return -ENOTSUP;
#endif
}
