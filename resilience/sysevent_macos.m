// macOS native SysEvent shim: NWPathMonitor for interface changes and NSWorkspace wake
// notifications, multiplexed onto a non-blocking pipe so the Blood provider keeps the same
// fd-based open/wait/drain/close interface as the Linux netlink shim.
// Compiled only on macOS (see resilience/package.blood ffi.macos); ARC is enabled.

#import <AppKit/AppKit.h>
#import <Network/Network.h>

#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <poll.h>
#include <stdint.h>
#include <unistd.h>

@interface VeinSysEventState : NSObject
@property (nonatomic, assign) int writeFd;
@property (nonatomic, strong) nw_path_monitor_t monitor;
@property (nonatomic, strong) dispatch_queue_t queue;
@property (nonatomic, strong) id<NSObject> wakeObserver;
@property (nonatomic, assign) BOOL sawPath;
- (void)signalEvent;
- (void)shutdown;
@end

@implementation VeinSysEventState

- (instancetype)init {
    self = [super init];
    if (self != nil) {
        _writeFd = -1;
        _sawPath = NO;
    }
    return self;
}

- (void)signalEvent {
    @synchronized(self) {
        if (self.writeFd < 0) {
            return;
        }
        uint8_t byte = 1;
        ssize_t rc = write(self.writeFd, &byte, 1);
        (void)rc;
    }
}

- (void)shutdown {
    @synchronized(self) {
        if (self.writeFd >= 0) {
            close(self.writeFd);
            self.writeFd = -1;
        }
    }
    if (self.monitor != nil) {
        nw_path_monitor_cancel(self.monitor);
        self.monitor = nil;
    }
    if (self.wakeObserver != nil) {
        [[[NSWorkspace sharedWorkspace] notificationCenter] removeObserver:self.wakeObserver];
        self.wakeObserver = nil;
    }
}

- (void)dealloc {
    if (_writeFd >= 0) {
        close(_writeFd);
        _writeFd = -1;
    }
}

@end

static NSMutableDictionary<NSNumber *, VeinSysEventState *> *gVeinSysEventStates = nil;

static int vein_set_nonblock(int fd) {
    int flags = fcntl(fd, F_GETFL, 0);
    if (flags < 0) {
        return -1;
    }
    return fcntl(fd, F_SETFL, flags | O_NONBLOCK);
}

int32_t blood_sysevent_open(void) {
    @autoreleasepool {
        int fds[2];
        if (pipe(fds) != 0) {
            return -errno;
        }
        if (vein_set_nonblock(fds[0]) != 0 || vein_set_nonblock(fds[1]) != 0) {
            int err = errno;
            close(fds[0]);
            close(fds[1]);
            return -err;
        }
        (void)fcntl(fds[0], F_SETFD, FD_CLOEXEC);
        (void)fcntl(fds[1], F_SETFD, FD_CLOEXEC);

        VeinSysEventState *state = [[VeinSysEventState alloc] init];
        state.writeFd = fds[1];

        dispatch_queue_t queue = dispatch_queue_create("vein.sysevent", DISPATCH_QUEUE_SERIAL);
        state.queue = queue;

        nw_path_monitor_t monitor = nw_path_monitor_create();
        state.monitor = monitor;
        __weak VeinSysEventState *weakState = state;
        nw_path_monitor_set_update_handler(monitor, ^(nw_path_t path) {
            (void)path;
            VeinSysEventState *strongState = weakState;
            if (strongState == nil) {
                return;
            }
            @synchronized(strongState) {
                if (!strongState.sawPath) {
                    strongState.sawPath = YES;
                    return;
                }
            }
            [strongState signalEvent];
        });
        nw_path_monitor_set_queue(monitor, queue);
        nw_path_monitor_start(monitor);

        NSWorkspace *workspace = [NSWorkspace sharedWorkspace];
        id<NSObject> observer = [[workspace notificationCenter]
            addObserverForName:NSWorkspaceDidWakeNotification
                        object:nil
                         queue:nil
                    usingBlock:^(NSNotification *note) {
                        (void)note;
                        VeinSysEventState *strongState = weakState;
                        if (strongState != nil) {
                            [strongState signalEvent];
                        }
                    }];
        state.wakeObserver = observer;

        if (gVeinSysEventStates == nil) {
            gVeinSysEventStates = [NSMutableDictionary dictionary];
        }
        gVeinSysEventStates[@(fds[0])] = state;
        return fds[0];
    }
}

int32_t blood_sysevent_wait(int32_t fd, uint32_t timeout_ms) {
    if (fd < 0) {
        return -EINVAL;
    }
    struct pollfd pfd;
    pfd.fd = fd;
    pfd.events = POLLIN;
    pfd.revents = 0;
    int timeout = timeout_ms > (uint32_t)INT_MAX ? INT_MAX : (int)timeout_ms;
    int rc = poll(&pfd, 1, timeout);
    if (rc < 0) {
        return -errno;
    }
    if (rc == 0) {
        return 0;
    }
    if (pfd.revents & (POLLERR | POLLHUP | POLLNVAL)) {
        return -EIO;
    }
    return 1;
}

int32_t blood_sysevent_drain(int32_t fd) {
    if (fd < 0) {
        return -EINVAL;
    }
    uint8_t buf[256];
    int32_t seen = 0;
    for (;;) {
        ssize_t n = read(fd, buf, sizeof(buf));
        if (n < 0) {
            if (errno == EINTR) {
                continue;
            }
            if (errno == EAGAIN || errno == EWOULDBLOCK) {
                break;
            }
            return -errno;
        }
        if (n == 0) {
            break;
        }
        seen = 1;
    }
    return seen;
}

void blood_sysevent_close(int32_t fd) {
    if (fd < 0) {
        return;
    }
    @autoreleasepool {
        VeinSysEventState *state = gVeinSysEventStates[@(fd)];
        if (state != nil) {
            [gVeinSysEventStates removeObjectForKey:@(fd)];
            [state shutdown];
        }
        close(fd);
    }
}
