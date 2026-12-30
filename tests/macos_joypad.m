// Simulate a device that Apple claims before SDL has a corresponding controller.
#import <Foundation/Foundation.h>
#import <IOKit/hid/IOHIDKeys.h>
#include "usb_ids.h"

typedef NSDictionary *IOHIDDeviceRef;
typedef enum { SDL_FALSE, SDL_TRUE } SDL_bool;
static BOOL claimed = YES, enabled = YES;
#define SDL_GetHintBoolean(key, fallback) enabled
#define SDL_Delay(ms) ((void)0)
#define IOHIDDeviceGetProperty(device, key) ((__bridge CFTypeRef)device[(__bridge NSString *)key])

@interface GCController : NSObject
+ (BOOL)supportsHIDDevice:(IOHIDDeviceRef)device;
@end
@implementation GCController
+ (BOOL)supportsHIDDevice:(IOHIDDeviceRef)device { return claimed; }
@end

#include "route.inc"

static int check(int vendor, int product, SDL_bool expected)
{
    NSDictionary *device = @{ @kIOHIDVendorIDKey: @(vendor), @kIOHIDProductIDKey: @(product) };
    if (IOS_SupportedHIDDevice(device) == expected)
        return 0;
    fprintf(stderr, "FAIL: %04x:%04x expected %s (claimed=%d, enabled=%d)\n",
            vendor, product, expected ? "GameController" : "IOKit", claimed, enabled);
    return 1;
}

int main(void)
{
    @autoreleasepool {
        int failed = check(0x2dc8, 0x301d, SDL_FALSE);  // Ultimate 2C Wired, HID
        failed += check(0x045e, 0x028e, SDL_TRUE);     // Xbox
        failed += check(0x2dc8, 0x310a, SDL_TRUE);     // XInput mode
        failed += check(0x045e, 0x301d, SDL_TRUE);     // same PID, other vendor
        claimed = NO;
        failed += check(0x045e, 0x028e, SDL_FALSE);
        claimed = YES;
        enabled = NO;
        failed += check(0x045e, 0x028e, SDL_FALSE);
        if (failed)
            return 2;
        puts("macOS joypad routing: ok");
        return 0;
    }
}
