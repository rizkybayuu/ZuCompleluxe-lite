#import "zc_macos_bridge.h"

#import <AppKit/AppKit.h>
#import <Foundation/Foundation.h>
#include <stdio.h>
#include <string.h>

int zc_macos_pick_folder(const char *start_dir, const char *title, char *out_path, size_t out_sz) {
    if (!out_path || out_sz == 0) return -1;
    out_path[0] = '\0';

    @autoreleasepool {
        __block int result = -1;
        __block NSString *selectedPath = nil;
        NSString *startStr = (start_dir && start_dir[0]) ? [NSString stringWithUTF8String:start_dir] : nil;
        NSString *titleStr = (title && title[0]) ? [NSString stringWithUTF8String:title] : @"Select Folder";

        void (^runPanel)(void) = ^{
            @autoreleasepool {
                NSOpenPanel *panel = [NSOpenPanel openPanel];
                [panel setCanChooseDirectories:YES];
                [panel setCanChooseFiles:NO];
                [panel setAllowsMultipleSelection:NO];
                [panel setCanCreateDirectories:YES];
                [panel setTitle:titleStr];
                [panel setMessage:titleStr];
                if (startStr.length > 0) {
                    [panel setDirectoryURL:[NSURL fileURLWithPath:startStr isDirectory:YES]];
                }
                [NSApp activateIgnoringOtherApps:YES];
                NSModalResponse resp = [panel runModal];
                if (resp == NSModalResponseOK && panel.URL != nil) {
                    selectedPath = [panel.URL.path copy];
                    result = 1;
                } else {
                    result = 0;
                }
            }
        };

        if ([NSThread isMainThread]) {
            runPanel();
        } else {
            dispatch_sync(dispatch_get_main_queue(), runPanel);
        }

        if (result == 1 && selectedPath.length > 0) {
            const char *utf8 = [selectedPath UTF8String];
            if (utf8 && utf8[0]) {
                snprintf(out_path, out_sz, "%s", utf8);
                return 1;
            }
            return -1;
        }
        return result;
    }
}

int zc_macos_save_file(const char *start_dir, const char *suggested_name, const char *title,
                       const char *def_ext, char *out_path, size_t out_sz) {
    if (!out_path || out_sz == 0) return -1;
    out_path[0] = '\0';

    @autoreleasepool {
        __block int result = -1;
        __block NSString *selectedPath = nil;
        NSString *startStr = (start_dir && start_dir[0]) ? [NSString stringWithUTF8String:start_dir] : nil;
        NSString *nameStr = (suggested_name && suggested_name[0]) ? [NSString stringWithUTF8String:suggested_name] : @"trophy_card.jpg";
        NSString *titleStr = (title && title[0]) ? [NSString stringWithUTF8String:title] : @"Save File";
        NSString *extStr = (def_ext && def_ext[0]) ? [NSString stringWithUTF8String:def_ext] : @"";

        void (^runPanel)(void) = ^{
            @autoreleasepool {
                NSSavePanel *panel = [NSSavePanel savePanel];
                [panel setTitle:titleStr];
                [panel setNameFieldStringValue:nameStr];
                [panel setCanCreateDirectories:YES];
                if (extStr.length > 0) {
                    [panel setAllowedFileTypes:@[extStr]];
                }
                if (startStr.length > 0) {
                    [panel setDirectoryURL:[NSURL fileURLWithPath:startStr isDirectory:YES]];
                }
                [NSApp activateIgnoringOtherApps:YES];
                NSModalResponse resp = [panel runModal];
                if (resp == NSModalResponseOK && panel.URL != nil) {
                    selectedPath = [panel.URL.path copy];
                    result = 1;
                } else {
                    result = 0;
                }
            }
        };

        if ([NSThread isMainThread]) {
            runPanel();
        } else {
            dispatch_sync(dispatch_get_main_queue(), runPanel);
        }

        if (result == 1 && selectedPath.length > 0) {
            const char *utf8 = [selectedPath UTF8String];
            if (utf8 && utf8[0]) {
                snprintf(out_path, out_sz, "%s", utf8);
                return 1;
            }
            return -1;
        }
        return result;
    }
}

void zc_macos_open_url(const char *url) {
    if (!url || !url[0]) return;
    if (strncmp(url, "http://", 7) != 0 && strncmp(url, "https://", 8) != 0) return;
    @autoreleasepool {
        NSString *s = [NSString stringWithUTF8String:url];
        if (!s) return;
        NSURL *u = [NSURL URLWithString:s];
        if (u) {
            [[NSWorkspace sharedWorkspace] openURL:u];
        }
    }
}

bool zc_macos_is_dark_mode(void) {
    @autoreleasepool {
        NSString *style = [[NSUserDefaults standardUserDefaults] stringForKey:@"AppleInterfaceStyle"];
        if (style && [style caseInsensitiveCompare:@"Dark"] == NSOrderedSame) {
            return true;
        }
        if (@available(macOS 10.14, *)) {
            NSAppearance *appearance = [NSApp effectiveAppearance];
            if (appearance) {
                NSAppearanceName best = [appearance bestMatchFromAppearancesWithNames:@[
                    NSAppearanceNameAqua,
                    NSAppearanceNameDarkAqua
                ]];
                return [best isEqualToString:NSAppearanceNameDarkAqua];
            }
        }
        return false;
    }
}

bool zc_macos_get_resources_dir(char *out_dir, size_t out_sz) {
    if (!out_dir || out_sz == 0) return false;
    out_dir[0] = '\0';
    @autoreleasepool {
        NSString *res = [[NSBundle mainBundle] resourcePath];
        if (res.length > 0) {
            const char *utf8 = [res UTF8String];
            if (utf8 && utf8[0]) {
                snprintf(out_dir, out_sz, "%s", utf8);
                return true;
            }
        }
        return false;
    }
}

static bool macos_library_subdir(NSSearchPathDirectory dir, char *out_dir, size_t out_sz) {
    if (!out_dir || out_sz == 0) return false;
    out_dir[0] = '\0';
    @autoreleasepool {
        NSArray<NSString *> *paths = NSSearchPathForDirectoriesInDomains(dir, NSUserDomainMask, YES);
        if (paths.count == 0) return false;
        NSString *sub = [paths[0] stringByAppendingPathComponent:@"ZuCompleluxe"];
        [[NSFileManager defaultManager] createDirectoryAtPath:sub
                                  withIntermediateDirectories:YES
                                                   attributes:nil
                                                        error:nil];
        const char *utf8 = [sub UTF8String];
        if (utf8 && utf8[0]) {
            snprintf(out_dir, out_sz, "%s", utf8);
            return true;
        }
        return false;
    }
}

bool zc_macos_get_config_dir(char *out_dir, size_t out_sz) {
    return macos_library_subdir(NSApplicationSupportDirectory, out_dir, out_sz);
}

bool zc_macos_get_cache_dir(char *out_dir, size_t out_sz) {
    return macos_library_subdir(NSCachesDirectory, out_dir, out_sz);
}
