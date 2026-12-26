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
#include <sys/socket.h>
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
