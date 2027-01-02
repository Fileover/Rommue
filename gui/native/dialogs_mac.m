/* Native macOS file and folder pickers (NSOpenPanel / NSSavePanel).
 * Same contract as dialogs_win.c:
 *   mode: 0 = open file, 1 = pick folder, 2 = save file.
 *   returns: 0 = picked, 1 = cancelled, -1 = error / unavailable (Rommue then asks in its own dialog).
 */
#if !__has_feature(objc_arc)
#error "dialogs_mac.m requires -fobjc-arc"
#endif
#import <AppKit/AppKit.h>
#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>
#include <stdint.h>
#include <string.h>

static NSString *string_from(const uint8_t *bytes, uint64_t len) {
    if (bytes == NULL || len == 0u || len > 32768u) {
        return nil;
    }
    return [[NSString alloc] initWithBytes:bytes length:(NSUInteger)len encoding:NSUTF8StringEncoding];
}

/* One extension per line ("dat\nxml"); unknown extensions get a dynamic type. */
static NSArray<UTType *> *types_from(const uint8_t *exts_nl, uint64_t exts_nl_len) {
    NSString *all = string_from(exts_nl, exts_nl_len);
    if (all == nil) {
        return @[];
    }
    NSMutableArray<UTType *> *types = [NSMutableArray array];
    for (NSString *line in [all componentsSeparatedByCharactersInSet:[NSCharacterSet newlineCharacterSet]]) {
        NSString *ext = [line stringByTrimmingCharactersInSet:[NSCharacterSet whitespaceCharacterSet]];
        if (ext.length == 0u || ext.length > 32u) {
            continue;
        }
        UTType *type = [UTType typeWithFilenameExtension:ext];
        if (type != nil) {
            [types addObject:type];
        }
    }
    return types;
}

static int32_t copy_path(NSURL *url, uint8_t *out_buf, uint64_t out_cap, uint64_t *out_len) {
    const char *path = url.fileSystemRepresentation;
    if (path == NULL) {
        return -1;
    }
    size_t n = strlen(path);
    if (n == 0u || (uint64_t)n > out_cap) {
        return -1;
    }
    memcpy(out_buf, path, n);
    *out_len = (uint64_t)n;
    return 0;
}

int32_t rommue_pick_path(
    uint32_t mode,
    const uint8_t *title, uint64_t title_len,
    const uint8_t *default_name, uint64_t default_name_len,
    const uint8_t *exts_nl, uint64_t exts_nl_len,
    uint8_t *out_buf, uint64_t out_cap,
    uint64_t *out_len
) {
    if (out_buf == NULL || out_len == NULL || out_cap == 0u) {
        return -1;
    }
    *out_len = 0u;
    /* AppKit panels only run on the main thread; elsewhere fall back to the in-app dialog. */
    if (![NSThread isMainThread] || NSApp == nil) {
        return -1;
    }
    @autoreleasepool {
        NSString *message = string_from(title, title_len);
        NSSavePanel *panel = nil;
        if (mode == 2u) {
            NSSavePanel *save = [NSSavePanel savePanel];
            save.canCreateDirectories = YES;
            NSString *name = string_from(default_name, default_name_len);
            if (name != nil) {
                save.nameFieldStringValue = name;
            }
            panel = save;
        } else {
            NSOpenPanel *open = [NSOpenPanel openPanel];
            open.allowsMultipleSelection = NO;
            open.resolvesAliases = YES;
            if (mode == 1u) {
                open.canChooseDirectories = YES;
                open.canChooseFiles = NO;
                open.canCreateDirectories = YES;
            } else {
                open.canChooseDirectories = NO;
                open.canChooseFiles = YES;
                NSArray<UTType *> *types = types_from(exts_nl, exts_nl_len);
                if (types.count > 0u) {
                    open.allowedContentTypes = types;
                }
            }
            panel = open;
        }
        if (message != nil) {
            panel.title = message;
            panel.message = message;
        }
        NSModalResponse response = [panel runModal];
        if (response != NSModalResponseOK) {
            return 1;
        }
        NSURL *url = panel.URL;
        if (url == nil) {
            return -1;
        }
        return copy_path(url, out_buf, out_cap, out_len);
    }
}

/* Drag and drop of DAT files onto the window is not wired up on macOS yet: report no drops. */
int32_t rommue_drop_attach(uint64_t host_handle) {
    (void)host_handle;
    return 0;
}

void rommue_drop_enable(uint32_t enabled) {
    (void)enabled;
}

int32_t rommue_drop_poll(uint8_t *out_buf, uint64_t out_cap, uint64_t *out_len) {
    (void)out_buf;
    (void)out_cap;
    if (out_len != NULL) {
        *out_len = 0u;
    }
    return 0;
}

void rommue_drop_detach(void) {
}
