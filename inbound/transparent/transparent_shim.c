/*
 * Narrow C11 shim for Linux transparent proxy (REDIRECT + SO_ORIGINAL_DST).
 * macOS has no SO_ORIGINAL_DST equivalent; the shim returns -ENOTSUP there.
 */

#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif

#include <errno.h>
#include <stdint.h>

#ifdef __linux__
#include <arpa/inet.h>
#include <linux/netfilter_ipv4.h>
#include <netinet/in.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>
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
#else
    return -ENOTSUP;
#endif
}

static int32_t parse_ipv4_text(const char *text, uint32_t *out) {
    struct in_addr addr;
    if (!text || !out) return -EINVAL;
    if (inet_pton(AF_INET, text, &addr) != 1) return -EINVAL;
    *out = ntohl(addr.s_addr);
    return 0;
}

/* Resolves the pre-NAT destination of a REDIRECTed UDP datagram by matching its
 * conntrack entry. `/proc/net/nf_conntrack` is readable by root/CAP_NET_ADMIN. */
int32_t blood_transparent_udp_original_dst(uint32_t client_ip, uint16_t client_port, uint16_t local_port,
                                           uint32_t *dst_ip_out, uint16_t *dst_port_out) {
    if (!dst_ip_out || !dst_port_out) return -EINVAL;
#ifdef __linux__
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
#else
    return -ENOTSUP;
#endif
}
