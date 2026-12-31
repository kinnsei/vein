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
#include "pfvar_macos.h"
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
#define BCT_BATCH_MAX 256u
#define BCT_BATCH_SLOTS 1024u
#define BCT_NO_RESULT UINT64_MAX

typedef struct {
    uint32_t s1;
    uint32_t d1;
    uint16_t sport1;
    uint16_t dport1;
    uint16_t sport2;
    uint16_t dport2;
} bct_udp_tuple;

static int bct_parse_u16(const char *s, const char **endp, uint16_t *out) {
    unsigned v = 0;
    int n = 0;
    while (*s >= '0' && *s <= '9') {
        v = v * 10u + (unsigned)(*s - '0');
        s++;
        n++;
        if (v > 65535u) return -1;
    }
    if (n == 0) return -1;
    *out = (uint16_t)v;
    if (endp) *endp = s;
    return 0;
}

static int bct_parse_ipv4(const char *s, const char **endp, uint32_t *out) {
    uint32_t ip = 0;
    for (int part = 0; part < 4; part++) {
        unsigned v = 0;
        int n = 0;
        while (*s >= '0' && *s <= '9') {
            v = v * 10u + (unsigned)(*s - '0');
            s++;
            n++;
            if (v > 255u) return -1;
        }
        if (n == 0) return -1;
        ip = (ip << 8) | v;
        if (part < 3) {
            if (*s != '.') return -1;
            s++;
        }
    }
    if (endp) *endp = s;
    *out = ip;
    return 0;
}

static int bct_parse_udp_tuple(const char *line, bct_udp_tuple *out) {
    if (!line || !out) return -1;
    if (!strstr(line, " udp ")) return -1;
    const char *p = strstr(line, "src=");
    if (!p) return -1;
    p += 4;
    if (bct_parse_ipv4(p, &p, &out->s1) != 0) return -1;
    while (*p == ' ' || *p == '\t') p++;
    if (strncmp(p, "dst=", 4) != 0) return -1;
    p += 4;
    if (bct_parse_ipv4(p, &p, &out->d1) != 0) return -1;
    while (*p == ' ' || *p == '\t') p++;
    if (strncmp(p, "sport=", 6) != 0) return -1;
    p += 6;
    if (bct_parse_u16(p, &p, &out->sport1) != 0) return -1;
    while (*p == ' ' || *p == '\t') p++;
    if (strncmp(p, "dport=", 6) != 0) return -1;
    p += 6;
    if (bct_parse_u16(p, &p, &out->dport1) != 0) return -1;
    const char *q = strstr(p, "src=");
    if (!q) return -1;
    q += 4;
    uint32_t s2 = 0;
    if (bct_parse_ipv4(q, &q, &s2) != 0) return -1;
    (void)s2;
    while (*q == ' ' || *q == '\t') q++;
    if (strncmp(q, "dst=", 4) != 0) return -1;
    q += 4;
    uint32_t d2 = 0;
    if (bct_parse_ipv4(q, &q, &d2) != 0) return -1;
    (void)d2;
    while (*q == ' ' || *q == '\t') q++;
    if (strncmp(q, "sport=", 6) != 0) return -1;
    q += 6;
    if (bct_parse_u16(q, &q, &out->sport2) != 0) return -1;
    while (*q == ' ' || *q == '\t') q++;
    if (strncmp(q, "dport=", 6) != 0) return -1;
    q += 6;
    if (bct_parse_u16(q, &q, &out->dport2) != 0) return -1;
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
        bct_udp_tuple t;
        if (bct_parse_udp_tuple(line, &t) != 0) continue;
        if (t.s1 == client_ip && t.sport1 == client_port && t.sport2 == local_port && t.dport2 == client_port) {
            *dst_ip_out = t.d1;
            *dst_port_out = t.dport1;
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

int32_t blood_transparent_udp_original_dst_batch(const uint64_t *queries, size_t query_count, uint32_t local_ip,
                                                 uint16_t local_port, uint64_t *results, size_t results_len) {
    if (!queries || !results || results_len < query_count) return -EINVAL;
    if (query_count == 0) return 0;
#ifdef __linux__
    if (query_count > BCT_BATCH_MAX) return -EINVAL;
    (void)local_ip;
    for (size_t i = 0; i < query_count; i++) results[i] = BCT_NO_RESULT;
    uint64_t slot_keys[BCT_BATCH_SLOTS];
    int32_t slot_head[BCT_BATCH_SLOTS];
    int32_t next[BCT_BATCH_MAX];
    for (size_t i = 0; i < BCT_BATCH_SLOTS; i++) slot_head[i] = -1;
    for (size_t i = 0; i < query_count; i++) {
        uint64_t key = queries[i];
        uint32_t slot = (uint32_t)((key * 11400714819323198485ULL) >> 54);
        while (slot_head[slot] != -1 && slot_keys[slot] != key) slot = (slot + 1u) & (BCT_BATCH_SLOTS - 1u);
        if (slot_head[slot] == -1) slot_keys[slot] = key;
        next[i] = slot_head[slot];
        slot_head[slot] = (int32_t)i;
    }
    FILE *f = fopen("/proc/net/nf_conntrack", "r");
    if (!f) return -errno;
    char line[1024];
    size_t resolved = 0;
    while (resolved < query_count && fgets(line, sizeof(line), f)) {
        bct_udp_tuple t;
        if (bct_parse_udp_tuple(line, &t) != 0) continue;
        if (t.sport2 != local_port || t.dport2 != t.sport1) continue;
        uint64_t key = ((uint64_t)t.s1 << 32) | (uint64_t)t.sport1;
        uint32_t slot = (uint32_t)((key * 11400714819323198485ULL) >> 54);
        while (slot_head[slot] != -1 && slot_keys[slot] != key) slot = (slot + 1u) & (BCT_BATCH_SLOTS - 1u);
        if (slot_head[slot] == -1) continue;
        uint64_t val = ((uint64_t)t.d1 << 32) | (uint64_t)t.dport1;
        for (int32_t idx = slot_head[slot]; idx != -1; idx = next[idx]) {
            if (queries[idx] == key && results[idx] == BCT_NO_RESULT) {
                results[idx] = val;
                resolved++;
            }
        }
    }
    fclose(f);
    return 0;
#else
    (void)local_ip;
    (void)local_port;
    for (size_t i = 0; i < query_count; i++) results[i] = UINT64_MAX;
    return -ENOTSUP;
#endif
}

int32_t blood_transparent_set_udp_rcvbuf(int32_t fd, uint32_t bytes) {
    if (fd < 0 || bytes == 0) return -EINVAL;
#ifdef __linux__
#ifdef SO_RCVBUFFORCE
    if (setsockopt(fd, SOL_SOCKET, SO_RCVBUFFORCE, &bytes, sizeof(bytes)) == 0) return 0;
#endif
    int v = (int)bytes;
    if (setsockopt(fd, SOL_SOCKET, SO_RCVBUF, &v, sizeof(v)) == 0) return 0;
    return -errno;
#elif defined(__APPLE__)
    int v = (int)bytes;
    if (setsockopt(fd, SOL_SOCKET, SO_RCVBUF, &v, sizeof(v)) == 0) return 0;
    return -errno;
#else
    (void)fd;
    (void)bytes;
    return -ENOTSUP;
#endif
}
