/*
 * Minimal macOS pf ioctl ABI definitions for transparent_shim.c.
 *
 * Apple's SDKs do not ship <net/pfvar.h>, so the layouts below mirror the
 * userland-visible structures from XNU bsd/net/pfvar.h (stable across
 * macOS releases). Only the fields used by transparent_shim.c are named;
 * the byte layout matches the kernel ioctl contract.
 */

#ifndef VEIN_PFVAR_MACOS_H
#define VEIN_PFVAR_MACOS_H

#include <net/if.h>
#include <netinet/in.h>
#include <stdint.h>
#include <sys/ioccom.h>
#include <sys/types.h>

enum { PF_INOUT, PF_IN, PF_OUT };

struct pf_addr {
    union {
        struct in_addr v4;
        struct in6_addr v6;
        uint8_t addr8[16];
        uint16_t addr16[8];
        uint32_t addr32[4];
    } pfa;
};

union pf_state_xport {
    uint16_t port;
    uint16_t call_id;
    uint32_t spi;
};

struct pfioc_natlook {
    struct pf_addr saddr;
    struct pf_addr daddr;
    struct pf_addr rsaddr;
    struct pf_addr rdaddr;
    union pf_state_xport sxport;
    union pf_state_xport dxport;
    union pf_state_xport rsxport;
    union pf_state_xport rdxport;
    sa_family_t af;
    uint8_t proto;
    uint8_t proto_variant;
    uint8_t direction;
};

struct pfsync_state_scrub {
    uint16_t pfss_flags;
    uint8_t pfss_ttl;
    uint8_t scrub_flag;
    uint32_t pfss_ts_mod;
} __attribute__((__packed__));

struct pfsync_state_host {
    struct pf_addr addr;
    union pf_state_xport xport;
    uint16_t pad[2];
} __attribute__((__packed__));

struct pfsync_state_peer {
    struct pfsync_state_scrub scrub;
    uint32_t seqlo;
    uint32_t seqhi;
    uint32_t seqdiff;
    uint16_t max_win;
    uint16_t mss;
    uint8_t state;
    uint8_t wscale;
    uint8_t pad[6];
} __attribute__((__packed__));

struct hook_desc;
struct hook_desc_head {
    struct hook_desc *tqh_first;
    struct hook_desc **tqh_last;
};

struct pfsync_state {
    uint32_t id[2];
    char ifname[IFNAMSIZ];
    struct pfsync_state_host lan;
    struct pfsync_state_host gwy;
    struct pfsync_state_host ext_lan;
    struct pfsync_state_host ext_gwy;
    struct pfsync_state_peer src;
    struct pfsync_state_peer dst;
    struct pf_addr rt_addr;
    struct hook_desc_head unlink_hooks;
    uint32_t rule;
    uint32_t anchor;
    uint32_t nat_rule;
    uint64_t creation;
    uint64_t expire;
    uint32_t packets[2][2];
    uint32_t bytes[2][2];
    uint32_t creatorid;
    uint16_t tag;
    sa_family_t af_lan;
    sa_family_t af_gwy;
    uint8_t proto;
    uint8_t direction;
    uint8_t log;
    uint8_t allow_opts;
    uint8_t timeout;
    uint8_t sync_flags;
    uint8_t updates;
    uint8_t proto_variant;
    uint8_t __pad;
    uint32_t flowhash;
} __attribute__((__packed__));

struct pfioc_states {
    int ps_len;
    union {
        caddr_t psu_buf;
        struct pfsync_state *psu_states;
    } ps_u __attribute__((aligned(8)));
};

#define DIOCNATLOOK _IOWR('D', 23, struct pfioc_natlook)
#define DIOCGETSTATES _IOWR('D', 25, struct pfioc_states)

#endif
