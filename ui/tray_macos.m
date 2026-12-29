// macOS NSStatusItem shim for vein.ui.TrayIcon.Mac.
// Compiled only on macOS (see ui/package.blood ffi.macos); ARC is enabled.

#import <AppKit/AppKit.h>
#include <stdint.h>

@interface VeinTrayDelegate : NSObject
@property (nonatomic, assign) BOOL clicked;
- (void)onClick:(id)sender;
@end

@implementation VeinTrayDelegate
- (void)onClick:(id)sender {
    (void)sender;
    self.clicked = YES;
}
@end

static NSMutableDictionary<NSNumber *, NSStatusItem *> *gVeinTrayItems = nil;
static NSMutableDictionary<NSNumber *, VeinTrayDelegate *> *gVeinTrayDelegates = nil;
static uint64_t gVeinTrayNextHandle = 1;

uint64_t blood_tray_create(void) {
    @autoreleasepool {
        if (gVeinTrayItems == nil) {
            gVeinTrayItems = [NSMutableDictionary dictionary];
            gVeinTrayDelegates = [NSMutableDictionary dictionary];
        }
        NSStatusItem *item = [[NSStatusBar systemStatusBar] statusItemWithLength:NSVariableStatusItemLength];
        VeinTrayDelegate *delegate = [[VeinTrayDelegate alloc] init];
        item.button.target = delegate;
        item.button.action = @selector(onClick:);
        item.button.toolTip = @"Vein";
        NSImage *image = [NSImage imageWithSystemSymbolName:@"network" accessibilityDescription:@"Vein"];
        if (image != nil) {
            image.template = YES;
            item.button.image = image;
        }
        uint64_t handle = gVeinTrayNextHandle++;
        gVeinTrayItems[@(handle)] = item;
        gVeinTrayDelegates[@(handle)] = delegate;
        return handle;
    }
}

int32_t blood_tray_set_icon(uint64_t handle, uint32_t state) {
    @autoreleasepool {
        NSStatusItem *item = gVeinTrayItems[@(handle)];
        if (item == nil) {
            return -1;
        }
        NSString *symbol = @"network";
        switch (state) {
            case 0: symbol = @"arrow.right.circle"; break;
            case 1: symbol = @"arrow.triangle.branch"; break;
            case 2: symbol = @"globe"; break;
            default: symbol = @"exclamationmark.triangle"; break;
        }
        NSImage *image = [NSImage imageWithSystemSymbolName:symbol accessibilityDescription:@"Vein"];
        if (image != nil) {
            image.template = YES;
            item.button.image = image;
        }
        return 0;
    }
}

int32_t blood_tray_set_title(uint64_t handle, const char *title) {
    @autoreleasepool {
        NSStatusItem *item = gVeinTrayItems[@(handle)];
        if (item == nil) {
            return -1;
        }
        NSString *text = title != NULL ? [NSString stringWithUTF8String:title] : @"Vein";
        item.button.toolTip = text;
        return 0;
    }
}

int32_t blood_tray_poll_click(uint64_t handle) {
    @autoreleasepool {
        VeinTrayDelegate *delegate = gVeinTrayDelegates[@(handle)];
        if (delegate == nil) {
            return 0;
        }
        if (delegate.clicked) {
            delegate.clicked = NO;
            return 1;
        }
        return 0;
    }
}

void blood_tray_activate(void) {
    @autoreleasepool {
        [NSApp activateIgnoringOtherApps:YES];
        NSWindow *win = [NSApp mainWindow];
        if (win == nil) {
            NSArray<NSWindow *> *wins = [NSApp windows];
            if ([wins count] > 0) {
                win = [wins objectAtIndex:0];
            }
        }
        if (win != nil) {
            [win makeKeyAndOrderFront:nil];
        }
    }
}

void blood_tray_destroy(uint64_t handle) {
    @autoreleasepool {
        NSStatusItem *item = gVeinTrayItems[@(handle)];
        if (item != nil) {
            [[NSStatusBar systemStatusBar] removeStatusItem:item];
            [gVeinTrayItems removeObjectForKey:@(handle)];
        }
        [gVeinTrayDelegates removeObjectForKey:@(handle)];
    }
}
