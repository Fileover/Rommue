/* Native Windows file and folder pickers via Win32 COM (IFileOpenDialog / IFileSaveDialog).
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
#include <shlobj.h>
#include <shobjidl.h>
#include <shtypes.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#define MAX_FILTERS 16u

extern void *ui_win_hwnd_for_host(uint64_t host);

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

void rommue_apply_window_icon(uint64_t host_handle) {
    if (host_handle == 0uLL) {
        return;
    }
    HWND hwnd = (HWND)ui_win_hwnd_for_host(host_handle);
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
