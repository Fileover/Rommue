/* Non-Windows stubs: returns -1 for pickers so Rommue opens its built-in path input dialog. */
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

void rommue_place_beside(uint64_t target_host, uint64_t anchor_host) {
    (void)target_host;
    (void)anchor_host;
}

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
    if (out_len != (uint64_t *)0) {
        *out_len = 0u;
    }
    return 0;
}

void rommue_drop_detach(void) {
}
