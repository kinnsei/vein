/*
 * Narrow C11 shim for the P1 TUN device (Linux /dev/net/tun, macOS utun).
 *
 * Linux: opens /dev/net/tun with IFF_TUN | IFF_NO_PI, so read/write carry raw IP packets.
 * macOS: opens a utun control socket and strips/prepends the 4-byte address-family header so
 * Blood sees raw IP packets on both platforms.
 *
 * All functions are non-blocking after open; errors are returned as negative errno values.
 */

#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif

#include <errno.h>
#include <fcntl.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#ifdef __linux__
#include <linux/if.h>
#include <linux/if_tun.h>
#include <sys/ioctl.h>
#endif

#ifdef __APPLE__
#include <arpa/inet.h>
#include <net/if.h>
#include <net/if_utun.h>
#include <netinet/in.h>
#include <sys/ioctl.h>
#include <sys/kern_control.h>
#include <sys/sys_domain.h>
#include <sys/socket.h>
#include <sys/uio.h>
#endif

static void copy_name_out(const char *src, uint8_t *dst, size_t cap, size_t *out_len) {
    if (out_len) *out_len = 0;
    if (!dst || cap == 0) return;
    size_t n = 0;
    while (n < cap && src[n] != '\0') n++;
    memcpy(dst, src, n);
    if (out_len) *out_len = n;
}

#ifdef __linux__
int32_t blood_tun_open(const uint8_t *name, size_t name_len,
                       uint8_t *name_out, size_t name_cap, size_t *name_len_out) {
    if (name_len_out) *name_len_out = 0;
    int fd = open("/dev/net/tun", O_RDWR | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0) return -errno;
    struct ifreq ifr;
    memset(&ifr, 0, sizeof(ifr));
    ifr.ifr_flags = IFF_TUN | IFF_NO_PI;
    if (name && name_len > 0) {
        size_t n = name_len < IFNAMSIZ - 1 ? name_len : IFNAMSIZ - 1;
        memcpy(ifr.ifr_name, name, n);
        ifr.ifr_name[n] = '\0';
    }
    if (ioctl(fd, TUNSETIFF, &ifr) < 0) {
        int e = errno;
        close(fd);
        return -e;
    }
    copy_name_out(ifr.ifr_name, name_out, name_cap, name_len_out);
    return fd;
}

int64_t blood_tun_read(int32_t fd, uint8_t *buf, size_t len) {
    if (fd < 0 || !buf || len == 0) return -EINVAL;
    ssize_t n = read(fd, buf, len);
    if (n < 0) return (errno == EAGAIN || errno == EWOULDBLOCK) ? -EAGAIN : -errno;
    return (int64_t)n;
}

int64_t blood_tun_write(int32_t fd, const uint8_t *buf, size_t len) {
    if (fd < 0 || !buf || len == 0) return -EINVAL;
    ssize_t n = write(fd, buf, len);
    if (n < 0) return (errno == EAGAIN || errno == EWOULDBLOCK) ? -EAGAIN : -errno;
    return (int64_t)n;
}

void blood_tun_close(int32_t fd) {
    if (fd >= 0) close(fd);
}
#endif

#ifdef __APPLE__
int32_t blood_tun_open(const uint8_t *name, size_t name_len,
                       uint8_t *name_out, size_t name_cap, size_t *name_len_out) {
    (void)name;
    (void)name_len;
    if (name_len_out) *name_len_out = 0;
    int fd = socket(PF_SYSTEM, SOCK_DGRAM, SYSPROTO_CONTROL);
    if (fd < 0) return -errno;
    struct ctl_info info;
    memset(&info, 0, sizeof(info));
    strncpy(info.ctl_name, UTUN_CONTROL_NAME, sizeof(info.ctl_name) - 1);
    if (ioctl(fd, CTLIOCGINFO, &info) < 0) {
        int e = errno;
        close(fd);
        return -e;
    }
    struct sockaddr_ctl addr;
    memset(&addr, 0, sizeof(addr));
    addr.sc_len = sizeof(addr);
    addr.sc_family = AF_SYSTEM;
    addr.ss_sysaddr = AF_SYS_CONTROL;
    addr.sc_id = info.ctl_id;
    addr.sc_unit = 0;
    if (connect(fd, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
        int e = errno;
        close(fd);
        return -e;
    }
    char ifname[IFNAMSIZ];
    memset(ifname, 0, sizeof(ifname));
    socklen_t iflen = sizeof(ifname);
    if (getsockopt(fd, SYSPROTO_CONTROL, UTUN_OPT_IFNAME, ifname, &iflen) < 0) {
        int e = errno;
        close(fd);
        return -e;
    }
    int flags = fcntl(fd, F_GETFL, 0);
    if (flags >= 0) (void)fcntl(fd, F_SETFL, flags | O_NONBLOCK);
    copy_name_out(ifname, name_out, name_cap, name_len_out);
    return fd;
}

int64_t blood_tun_read(int32_t fd, uint8_t *buf, size_t len) {
    if (fd < 0 || !buf || len == 0) return -EINVAL;
    uint8_t *tmp = (uint8_t *)malloc(len + 4);
    if (!tmp) return -ENOMEM;
    ssize_t n = read(fd, tmp, len + 4);
    if (n < 0) {
        int e = errno;
        free(tmp);
        return (e == EAGAIN || e == EWOULDBLOCK) ? -EAGAIN : -e;
    }
    if (n < 4) {
        free(tmp);
        return 0;
    }
    size_t payload = (size_t)n - 4;
    if (payload > len) payload = len;
    memcpy(buf, tmp + 4, payload);
    free(tmp);
    return (int64_t)payload;
}

int64_t blood_tun_write(int32_t fd, const uint8_t *buf, size_t len) {
    if (fd < 0 || !buf || len == 0) return -EINVAL;
    uint8_t version = (buf[0] >> 4) & 0x0F;
    uint32_t af = htonl(version == 6 ? AF_INET6 : AF_INET);
    struct iovec iov[2];
    iov[0].iov_base = &af;
    iov[0].iov_len = sizeof(af);
    iov[1].iov_base = (void *)buf;
    iov[1].iov_len = len;
    ssize_t n = writev(fd, iov, 2);
    if (n < 0) return (errno == EAGAIN || errno == EWOULDBLOCK) ? -EAGAIN : -errno;
    if ((size_t)n < sizeof(af)) return 0;
    return (int64_t)((size_t)n - sizeof(af));
}

void blood_tun_close(int32_t fd) {
    if (fd >= 0) close(fd);
}
#endif
