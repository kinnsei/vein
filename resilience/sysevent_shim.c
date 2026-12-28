/*
 * Narrow C11 shim for platform network-change events.
 * Linux: NETLINK_ROUTE socket subscribed to link and interface-address groups.
 * macOS: implemented in sysevent_macos.m (NWPathMonitor + NSWorkspace wake notifications).
 * Other platforms: returns -ENOTSUP so the Blood provider falls back to polling.
 */

#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif

#include <errno.h>
#include <limits.h>
#include <stdint.h>
#include <string.h>

#ifdef __linux__
#include <linux/netlink.h>
#include <linux/rtnetlink.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

int32_t blood_sysevent_open(void) {
    int fd = socket(AF_NETLINK, SOCK_RAW | SOCK_NONBLOCK | SOCK_CLOEXEC, NETLINK_ROUTE);
    if (fd < 0) return -errno;
    struct sockaddr_nl addr;
    memset(&addr, 0, sizeof(addr));
    addr.nl_family = AF_NETLINK;
    addr.nl_groups = RTMGRP_LINK | RTMGRP_IPV4_IFADDR | RTMGRP_IPV6_IFADDR;
    if (bind(fd, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
        int err = errno;
        close(fd);
        return -err;
    }
    return fd;
}

int32_t blood_sysevent_wait(int32_t fd, uint32_t timeout_ms) {
    if (fd < 0) return -EINVAL;
    struct pollfd pfd;
    pfd.fd = fd;
    pfd.events = POLLIN;
    pfd.revents = 0;
    int timeout = timeout_ms > (uint32_t)INT_MAX ? INT_MAX : (int)timeout_ms;
    int rc = poll(&pfd, 1, timeout);
    if (rc < 0) return -errno;
    if (rc == 0) return 0;
    if (pfd.revents & (POLLERR | POLLHUP | POLLNVAL)) return -EIO;
    return 1;
}

int32_t blood_sysevent_drain(int32_t fd) {
    if (fd < 0) return -EINVAL;
    char buf[8192];
    int32_t seen = 0;
    for (;;) {
        ssize_t n = recv(fd, buf, sizeof(buf), 0);
        if (n < 0) {
            if (errno == EINTR) continue;
            if (errno == EAGAIN || errno == EWOULDBLOCK) break;
            if (errno == ENOBUFS) {
                seen = 1;
                break;
            }
            return -errno;
        }
        if (n == 0) break;
        seen = 1;
    }
    return seen;
}

void blood_sysevent_close(int32_t fd) {
    if (fd >= 0) close(fd);
}
#elif !defined(__APPLE__)
int32_t blood_sysevent_open(void) { return -ENOTSUP; }
int32_t blood_sysevent_wait(int32_t fd, uint32_t timeout_ms) {
    (void)fd;
    (void)timeout_ms;
    return -ENOTSUP;
}
int32_t blood_sysevent_drain(int32_t fd) {
    (void)fd;
    return -ENOTSUP;
}
void blood_sysevent_close(int32_t fd) { (void)fd; }
#endif
