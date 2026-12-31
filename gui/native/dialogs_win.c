/* Native Windows helpers: COM file/folder pickers, drag-and-drop, window icon, and placement.
 * Intentionally avoids <wchar.h> so Clang 21 does not pull in <intrin.h> __asm__ blocks.
 */
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#ifndef COBJMACROS
#define COBJMACROS
#endif

#include <windows.h>
#include <objbase.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <shtypes.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#define MAX_FILTERS 16u
#define MAX_DROP_QUEUE 512u
#ifndef WM_COPYGLOBALDATA
#define WM_COPYGLOBALDATA 0x0049u
#endif

/* Blood 0.0.28 exports these symbols (renamed from ui_win_* in 0.0.25). */
extern void *blood_win_hwnd_for_host(uint64_t host);
extern void blood_win_wake_ui(void);

static wchar_t *utf8_to_wide(const uint8_t *src, uint64_t len) {
    if (src == NULL || len == 0u || len > 32768u) {
        return NULL;
    }
    int needed = MultiByteToWideChar(CP_UTF8, 0, (const char *)src, (int)len, NULL, 0);
    if (needed <= 0) {
        return NULL;
    }
    wchar_t *buf = (wchar_t *)calloc((size_t)needed + 1u, sizeof(wchar_t));
    if (buf == NULL) {
        return NULL;
    }
    if (MultiByteToWideChar(CP_UTF8, 0, (const char *)src, (int)len, buf, needed) <= 0) {
        free(buf);
        return NULL;
    }
    buf[needed] = L'\0';
    return buf;
}

static int32_t wide_to_utf8_out(const wchar_t *src, uint8_t *out_buf, uint64_t out_cap, uint64_t *out_len) {
    if (src == NULL || out_buf == NULL || out_len == NULL || out_cap == 0u) {
        return -1;
    }
    int needed = WideCharToMultiByte(CP_UTF8, 0, src, -1, NULL, 0, NULL, NULL);
    if (needed <= 1) {
        return -1;
    }
    uint64_t bytes = (uint64_t)(needed - 1);
    if (bytes > out_cap) {
        return -1;
    }
    int written = WideCharToMultiByte(CP_UTF8, 0, src, -1, (char *)out_buf, (int)out_cap, NULL, NULL);
    if (written <= 1) {
        return -1;
    }
    *out_len = (uint64_t)(written - 1);
    return 0;
}

static uint32_t build_ext_filters(const uint8_t *exts_nl, uint64_t exts_nl_len, COMDLG_FILTERSPEC *specs, wchar_t **owned, uint32_t *owned_count) {
    *owned_count = 0u;
    if (exts_nl == NULL || exts_nl_len == 0u || exts_nl_len > 4096u) {
        return 0u;
    }
    wchar_t *combined = (wchar_t *)calloc((size_t)exts_nl_len * 4u + 16u, sizeof(wchar_t));
    if (combined == NULL) {
        return 0u;
    }
    size_t pos = 0u;
    uint64_t i = 0u;
    uint32_t any = 0u;
    while (i < exts_nl_len) {
        uint64_t start = i;
        while (i < exts_nl_len && exts_nl[i] != '\n' && exts_nl[i] != '\r') {
            i++;
        }
        uint64_t seg_len = i - start;
        if (seg_len > 0u && seg_len <= 32u) {
            if (any > 0u) {
                combined[pos++] = L';';
            }
            combined[pos++] = L'*';
            combined[pos++] = L'.';
            for (uint64_t k = 0u; k < seg_len; k++) {
                uint8_t c = exts_nl[start + k];
                if (c < 128u && c != '*' && c != ';' && c != '?') {
                    combined[pos++] = (wchar_t)c;
                }
            }
            any++;
        }
        while (i < exts_nl_len && (exts_nl[i] == '\n' || exts_nl[i] == '\r')) {
            i++;
        }
    }
    combined[pos] = L'\0';
    if (any == 0u) {
        free(combined);
        return 0u;
    }
    owned[(*owned_count)++] = combined;
    specs[0].pszName = L"Supported files";
    specs[0].pszSpec = combined;
    specs[1].pszName = L"All files";
    specs[1].pszSpec = L"*.*";
    return 2u;
}

static void free_owned(wchar_t **owned, uint32_t count) {
    for (uint32_t i = 0u; i < count; i++) {
        free(owned[i]);
    }
}

/* mode: 0 = open file, 1 = pick folder, 2 = save file.
 * returns: 0 = picked, 1 = cancelled, -1 = error / unavailable.
 */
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

    HRESULT init_hr = CoInitializeEx(NULL, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    int should_uninit = (init_hr == S_OK || init_hr == S_FALSE);
    if (FAILED(init_hr) && init_hr != RPC_E_CHANGED_MODE) {
        return -1;
    }

    wchar_t *wtitle = utf8_to_wide(title, title_len);
    wchar_t *wname = utf8_to_wide(default_name, default_name_len);
    COMDLG_FILTERSPEC specs[MAX_FILTERS];
    wchar_t *owned[MAX_FILTERS];
    uint32_t owned_count = 0u;
    uint32_t filter_count = build_ext_filters(exts_nl, exts_nl_len, specs, owned, &owned_count);

    int32_t rc = -1;
    IShellItem *item = NULL;
    PWSTR path_w = NULL;

    if (mode == 2u) {
        IFileSaveDialog *dlg = NULL;
        HRESULT hr = CoCreateInstance(&CLSID_FileSaveDialog, NULL, CLSCTX_INPROC_SERVER, &IID_IFileSaveDialog, (void **)&dlg);
        if (SUCCEEDED(hr) && dlg != NULL) {
            DWORD opts = 0u;
            if (SUCCEEDED(IFileSaveDialog_GetOptions(dlg, &opts))) {
                opts |= FOS_FORCEFILESYSTEM | FOS_OVERWRITEPROMPT;
                (void)IFileSaveDialog_SetOptions(dlg, opts);
            }
            if (wtitle != NULL) {
                (void)IFileSaveDialog_SetTitle(dlg, wtitle);
            }
            if (wname != NULL) {
                (void)IFileSaveDialog_SetFileName(dlg, wname);
            }
            if (filter_count > 0u) {
                (void)IFileSaveDialog_SetFileTypes(dlg, filter_count, specs);
            }
            hr = IFileSaveDialog_Show(dlg, NULL);
            if (hr == HRESULT_FROM_WIN32(ERROR_CANCELLED)) {
                rc = 1;
            } else if (SUCCEEDED(hr)) {
                if (SUCCEEDED(IFileSaveDialog_GetResult(dlg, &item)) && item != NULL) {
                    if (SUCCEEDED(IShellItem_GetDisplayName(item, SIGDN_FILESYSPATH, &path_w)) && path_w != NULL) {
                        rc = wide_to_utf8_out(path_w, out_buf, out_cap, out_len);
                        CoTaskMemFree(path_w);
                    }
                    IShellItem_Release(item);
                }
            }
            IFileSaveDialog_Release(dlg);
        }
    } else {
        IFileOpenDialog *dlg = NULL;
        HRESULT hr = CoCreateInstance(&CLSID_FileOpenDialog, NULL, CLSCTX_INPROC_SERVER, &IID_IFileOpenDialog, (void **)&dlg);
        if (SUCCEEDED(hr) && dlg != NULL) {
            DWORD opts = 0u;
            if (SUCCEEDED(IFileOpenDialog_GetOptions(dlg, &opts))) {
                opts |= FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST;
                if (mode == 1u) {
                    opts |= FOS_PICKFOLDERS;
                } else {
                    opts |= FOS_FILEMUSTEXIST;
                }
                (void)IFileOpenDialog_SetOptions(dlg, opts);
            }
            if (wtitle != NULL) {
                (void)IFileOpenDialog_SetTitle(dlg, wtitle);
            }
            if (mode == 0u && filter_count > 0u) {
                (void)IFileOpenDialog_SetFileTypes(dlg, filter_count, specs);
            }
            hr = IFileOpenDialog_Show(dlg, NULL);
            if (hr == HRESULT_FROM_WIN32(ERROR_CANCELLED)) {
                rc = 1;
            } else if (SUCCEEDED(hr)) {
                if (SUCCEEDED(IFileOpenDialog_GetResult(dlg, &item)) && item != NULL) {
                    if (SUCCEEDED(IShellItem_GetDisplayName(item, SIGDN_FILESYSPATH, &path_w)) && path_w != NULL) {
                        rc = wide_to_utf8_out(path_w, out_buf, out_cap, out_len);
                        CoTaskMemFree(path_w);
                    }
                    IShellItem_Release(item);
                }
            }
            IFileOpenDialog_Release(dlg);
        }
    }

    free_owned(owned, owned_count);
    free(wtitle);
    free(wname);
    if (should_uninit) {
        CoUninitialize();
    }
    return rc;
}

static void apply_window_icon_hwnd(HWND hwnd) {
    if (hwnd == NULL || !IsWindow(hwnd)) {
        return;
    }
    HINSTANCE hinst = GetModuleHandleW(NULL);
    if (hinst == NULL) {
        return;
    }
    int big_w = GetSystemMetrics(SM_CXICON);
    int big_h = GetSystemMetrics(SM_CYICON);
    int small_w = GetSystemMetrics(SM_CXSMICON);
    int small_h = GetSystemMetrics(SM_CYSMICON);
    HICON hbig = (HICON)LoadImageW(hinst, MAKEINTRESOURCEW(1), IMAGE_ICON, big_w, big_h, LR_SHARED);
    HICON hsmall = (HICON)LoadImageW(hinst, MAKEINTRESOURCEW(1), IMAGE_ICON, small_w, small_h, LR_SHARED);
    if (hbig != NULL) {
        (void)SendMessageW(hwnd, WM_SETICON, ICON_BIG, (LPARAM)hbig);
    }
    if (hsmall != NULL) {
        (void)SendMessageW(hwnd, WM_SETICON, ICON_SMALL, (LPARAM)hsmall);
    }
}

void rommue_apply_window_icon(uint64_t host_handle) {
    if (host_handle == 0uLL) {
        return;
    }
    HWND hwnd = (HWND)blood_win_hwnd_for_host(host_handle);
    apply_window_icon_hwnd(hwnd);
}

void rommue_place_beside(uint64_t target_host, uint64_t anchor_host) {
    if (target_host == 0uLL || anchor_host == 0uLL) {
        return;
    }
    HWND target = (HWND)blood_win_hwnd_for_host(target_host);
    HWND anchor = (HWND)blood_win_hwnd_for_host(anchor_host);
    if (target == NULL || anchor == NULL || !IsWindow(target) || !IsWindow(anchor)) {
        return;
    }
    RECT ar;
    RECT tr;
    if (!GetWindowRect(anchor, &ar) || !GetWindowRect(target, &tr)) {
        return;
    }
    int tw = tr.right - tr.left;
    int th = tr.bottom - tr.top;
    int x = ar.right + 12;
    int y = ar.top;

    HMONITOR mon = MonitorFromWindow(anchor, MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi;
    mi.cbSize = sizeof(mi);
    if (mon != NULL && GetMonitorInfoW(mon, &mi)) {
        RECT wa = mi.rcWork;
        if (x + tw > wa.right) {
            x = ar.left - tw - 12;
        }
        if (x < wa.left) {
            x = wa.right - tw;
        }
        if (x < wa.left) {
            x = wa.left;
        }
        if (y + th > wa.bottom) {
            y = wa.bottom - th;
        }
        if (y < wa.top) {
            y = wa.top;
        }
    }
    (void)SetWindowPos(target, NULL, x, y, 0, 0, SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOZORDER);
}

typedef struct DropEntry {
    uint8_t *bytes;
    uint64_t len;
} DropEntry;

static SRWLOCK g_drop_lock = SRWLOCK_INIT;
static HWND g_drop_hwnd = NULL;
static WNDPROC g_drop_prev_proc = NULL;
static uint32_t g_drop_enabled = 0u;
static DropEntry g_drop_queue[MAX_DROP_QUEUE];
static uint32_t g_drop_head = 0u;
static uint32_t g_drop_count = 0u;

static void drop_queue_clear_locked(void) {
    while (g_drop_count > 0u) {
        free(g_drop_queue[g_drop_head].bytes);
        g_drop_queue[g_drop_head].bytes = NULL;
        g_drop_queue[g_drop_head].len = 0u;
        g_drop_head = (g_drop_head + 1u) % MAX_DROP_QUEUE;
        g_drop_count--;
    }
    g_drop_head = 0u;
}

static void drop_queue_push_wide(const wchar_t *src) {
    if (src == NULL) {
        return;
    }
    int needed = WideCharToMultiByte(CP_UTF8, 0, src, -1, NULL, 0, NULL, NULL);
    if (needed <= 1) {
        return;
    }
    uint64_t len = (uint64_t)(needed - 1);
    uint8_t *buf = (uint8_t *)malloc((size_t)len + 1u);
    if (buf == NULL) {
        return;
    }
    int written = WideCharToMultiByte(CP_UTF8, 0, src, -1, (char *)buf, needed, NULL, NULL);
    if (written <= 1) {
        free(buf);
        return;
    }
    AcquireSRWLockExclusive(&g_drop_lock);
    if (g_drop_count < MAX_DROP_QUEUE) {
        uint32_t slot = (g_drop_head + g_drop_count) % MAX_DROP_QUEUE;
        g_drop_queue[slot].bytes = buf;
        g_drop_queue[slot].len = (uint64_t)(written - 1);
        g_drop_count++;
        buf = NULL;
    }
    ReleaseSRWLockExclusive(&g_drop_lock);
    free(buf);
}

static LRESULT CALLBACK rommue_drop_wndproc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    WNDPROC prev = g_drop_prev_proc;
    if (msg == WM_DROPFILES) {
        HDROP hdrop = (HDROP)wp;
        uint32_t enabled = 0u;
        AcquireSRWLockExclusive(&g_drop_lock);
        enabled = g_drop_enabled;
        ReleaseSRWLockExclusive(&g_drop_lock);
        if (enabled != 0u && hdrop != NULL) {
            UINT total = DragQueryFileW(hdrop, 0xFFFFFFFFu, NULL, 0u);
            UINT pushed = 0u;
            for (UINT i = 0u; i < total; i++) {
                UINT len = DragQueryFileW(hdrop, i, NULL, 0u);
                if (len == 0u || len > 32768u) {
                    continue;
                }
                wchar_t *wbuf = (wchar_t *)calloc((size_t)len + 1u, sizeof(wchar_t));
                if (wbuf == NULL) {
                    continue;
                }
                if (DragQueryFileW(hdrop, i, wbuf, len + 1u) > 0u) {
                    drop_queue_push_wide(wbuf);
                    pushed++;
                }
                free(wbuf);
            }
            if (pushed > 0u) {
                blood_win_wake_ui();
            }
        }
        if (hdrop != NULL) {
            DragFinish(hdrop);
        }
        return 0;
    }
    if (msg == WM_NCDESTROY) {
        AcquireSRWLockExclusive(&g_drop_lock);
        if (g_drop_hwnd == hwnd) {
            if (prev != NULL && (WNDPROC)GetWindowLongPtrW(hwnd, GWLP_WNDPROC) == rommue_drop_wndproc) {
                (void)SetWindowLongPtrW(hwnd, GWLP_WNDPROC, (LONG_PTR)prev);
            }
            g_drop_hwnd = NULL;
            g_drop_prev_proc = NULL;
            g_drop_enabled = 0u;
            drop_queue_clear_locked();
        }
        ReleaseSRWLockExclusive(&g_drop_lock);
    }
    if (prev != NULL) {
        return CallWindowProcW(prev, hwnd, msg, wp, lp);
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

void rommue_drop_detach(void) {
    AcquireSRWLockExclusive(&g_drop_lock);
    HWND hwnd = g_drop_hwnd;
    WNDPROC prev = g_drop_prev_proc;
    g_drop_hwnd = NULL;
    g_drop_prev_proc = NULL;
    g_drop_enabled = 0u;
    drop_queue_clear_locked();
    ReleaseSRWLockExclusive(&g_drop_lock);
    if (hwnd != NULL && IsWindow(hwnd)) {
        DragAcceptFiles(hwnd, FALSE);
        if (prev != NULL && (WNDPROC)GetWindowLongPtrW(hwnd, GWLP_WNDPROC) == rommue_drop_wndproc) {
            (void)SetWindowLongPtrW(hwnd, GWLP_WNDPROC, (LONG_PTR)prev);
        }
    }
}

int32_t rommue_drop_attach(uint64_t host_handle) {
    if (host_handle == 0uLL) {
        return 0;
    }
    HWND hwnd = (HWND)blood_win_hwnd_for_host(host_handle);
    if (hwnd == NULL || !IsWindow(hwnd)) {
        return 0;
    }
    apply_window_icon_hwnd(hwnd);
    AcquireSRWLockExclusive(&g_drop_lock);
    if (g_drop_hwnd == hwnd && g_drop_prev_proc != NULL) {
        ReleaseSRWLockExclusive(&g_drop_lock);
        return 1;
    }
    ReleaseSRWLockExclusive(&g_drop_lock);

    rommue_drop_detach();
    (void)ChangeWindowMessageFilterEx(hwnd, WM_DROPFILES, MSGFLT_ALLOW, NULL);
    (void)ChangeWindowMessageFilterEx(hwnd, WM_COPYGLOBALDATA, MSGFLT_ALLOW, NULL);
    LONG_PTR current = GetWindowLongPtrW(hwnd, GWLP_WNDPROC);
    if (current == 0 || (WNDPROC)current == rommue_drop_wndproc) {
        return 0;
    }
    AcquireSRWLockExclusive(&g_drop_lock);
    g_drop_hwnd = hwnd;
    g_drop_prev_proc = (WNDPROC)current;
    g_drop_enabled = 0u;
    ReleaseSRWLockExclusive(&g_drop_lock);
    (void)SetWindowLongPtrW(hwnd, GWLP_WNDPROC, (LONG_PTR)rommue_drop_wndproc);
    DragAcceptFiles(hwnd, FALSE);
    return 1;
}

void rommue_drop_enable(uint32_t enabled) {
    AcquireSRWLockExclusive(&g_drop_lock);
    HWND hwnd = g_drop_hwnd;
    uint32_t next = enabled != 0u ? 1u : 0u;
    if (hwnd != NULL && g_drop_enabled == next) {
        ReleaseSRWLockExclusive(&g_drop_lock);
        return;
    }
    g_drop_enabled = next;
    ReleaseSRWLockExclusive(&g_drop_lock);
    if (hwnd != NULL && IsWindow(hwnd)) {
        DragAcceptFiles(hwnd, next != 0u ? TRUE : FALSE);
    }
}

/* returns: 1 = popped path, 0 = empty, -1 = error / buffer too small. */
int32_t rommue_drop_poll(uint8_t *out_buf, uint64_t out_cap, uint64_t *out_len) {
    if (out_buf == NULL || out_len == NULL || out_cap == 0u) {
        return -1;
    }
    *out_len = 0u;
    AcquireSRWLockExclusive(&g_drop_lock);
    if (g_drop_count == 0u) {
        ReleaseSRWLockExclusive(&g_drop_lock);
        return 0;
    }
    DropEntry entry = g_drop_queue[g_drop_head];
    g_drop_queue[g_drop_head].bytes = NULL;
    g_drop_queue[g_drop_head].len = 0u;
    g_drop_head = (g_drop_head + 1u) % MAX_DROP_QUEUE;
    g_drop_count--;
    ReleaseSRWLockExclusive(&g_drop_lock);

    int32_t rc = -1;
    if (entry.bytes != NULL && entry.len > 0u && entry.len <= out_cap) {
        memcpy(out_buf, entry.bytes, (size_t)entry.len);
        *out_len = entry.len;
        rc = 1;
    }
    free(entry.bytes);
    return rc;
}
