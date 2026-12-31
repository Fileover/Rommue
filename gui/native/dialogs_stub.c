/* Non-Windows stub: returns -1 so Rommue opens its built-in path input dialog. */
#include <stdint.h>

int32_t rommue_pick_path(
    uint32_t mode,
    const uint8_t *title, uint64_t title_len,
    const uint8_t *default_name, uint64_t default_name_len,
    const uint8_t *exts_nl, uint64_t exts_nl_len,
    uint8_t *out_buf, uint64_t out_cap,
    uint64_t *out_len
) {
    (void)mode;
    (void)title;
    (void)title_len;
    (void)default_name;
    (void)default_name_len;
    (void)exts_nl;
    (void)exts_nl_len;
    (void)out_buf;
    (void)out_cap;
    if (out_len != (uint64_t *)0) {
        *out_len = 0u;
    }
    return -1;
}

void rommue_apply_window_icon(uint64_t host_handle) {
    (void)host_handle;
}
