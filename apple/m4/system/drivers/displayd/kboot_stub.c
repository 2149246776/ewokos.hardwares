/* SPDX-License-Identifier: MIT */
#include "kboot.h"
extern void m4_logf(const char* fmt, ...);

int kboot_set_chosen(const char* name, const char* value) {
    m4_logf("m4: chosen %s=%s\n", name ? name : "?", value ? value : "?");
    return 0;
}
