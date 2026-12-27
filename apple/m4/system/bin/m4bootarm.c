#include <apple_m4_platform.h>
#include <bsp/bsp_nvme.h>
#include <ewoksys/klog.h>
#include <ewoksys/proc.h>
#include <ewoksys/syscall.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define MAX_BS 4096u

struct fat_vol {
    uint64_t part_off;
    uint32_t bps;
    uint8_t spc;
    uint16_t reserved;
    uint8_t num_fats;
    uint32_t fat_size;
    uint32_t root_cluster;
    uint32_t total_clusters;
};

static uint32_t dev_bs;
static uint8_t bounce[MAX_BS];

static uint16_t rd16(const uint8_t* p) {
    return (uint16_t)(p[0] | ((uint16_t)p[1] << 8));
}

static uint32_t rd32(const uint8_t* p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static uint64_t rd64(const uint8_t* p) {
    return (uint64_t)rd32(p) | ((uint64_t)rd32(p + 4) << 32);
}

static int nv_read(uint64_t off, void* buf, uint32_t len) {
    uint8_t* out = (uint8_t*)buf;
    while (len > 0) {
        uint64_t lba = off / dev_bs;
        uint32_t o = (uint32_t)(off % dev_bs);
        if (o == 0 && len >= dev_bs) {
            uint32_t n = len / dev_bs;
            if (n > 0x7fffffffu)
                n = 0x7fffffffu;
            if (bsp_nvme_read(lba, out, n) != (int32_t)n)
                return -1;
            uint32_t bytes = n * dev_bs;
            out += bytes;
            off += bytes;
            len -= bytes;
        } else {
            uint32_t chunk = dev_bs - o;
            if (chunk > len)
                chunk = len;
            if (bsp_nvme_read(lba, bounce, 1) != 1)
                return -1;
            memcpy(out, bounce + o, chunk);
            out += chunk;
            off += chunk;
            len -= chunk;
        }
    }
    return 0;
}

static int nv_write(uint64_t off, const void* buf, uint32_t len) {
    const uint8_t* in = (const uint8_t*)buf;
    while (len > 0) {
        uint64_t lba = off / dev_bs;
        uint32_t o = (uint32_t)(off % dev_bs);
        if (o == 0 && len >= dev_bs) {
            uint32_t n = len / dev_bs;
            if (n > 0x7fffffffu)
                n = 0x7fffffffu;
            if (bsp_nvme_write(lba, in, n) != (int32_t)n)
                return -1;
            uint32_t bytes = n * dev_bs;
            in += bytes;
            off += bytes;
            len -= bytes;
        } else {
            uint32_t chunk = dev_bs - o;
            if (chunk > len)
                chunk = len;
            if (bsp_nvme_read(lba, bounce, 1) != 1)
                return -1;
            memcpy(bounce + o, in, chunk);
            if (bsp_nvme_write(lba, bounce, 1) != 1)
                return -1;
            in += chunk;
            off += chunk;
            len -= chunk;
        }
    }
    return 0;
}

static int probe_fat32(uint64_t part_off, struct fat_vol* v) {
    uint8_t sec[512];
    if (nv_read(part_off, sec, sizeof(sec)) != 0)
        return -1;
    if (sec[510] != 0x55 || sec[511] != 0xaa)
        return -1;
    if (memcmp(sec + 82, "FAT32", 5) != 0)
        return -1;
    uint32_t bps = rd16(sec + 11);
    uint8_t spc = sec[13];
    uint16_t reserved = rd16(sec + 14);
    uint8_t num_fats = sec[16];
    uint32_t fat_size = rd32(sec + 36);
    uint32_t root_cluster = rd32(sec + 44);
    uint32_t total = rd32(sec + 32);
    if (total == 0)
        total = rd16(sec + 19);
    if (bps != 512 && bps != 1024 && bps != 2048 && bps != 4096)
        return -1;
    if (spc == 0 || (spc & (spc - 1)) != 0 || spc > 128)
        return -1;
    if (reserved == 0 || num_fats == 0 || fat_size == 0 ||
            root_cluster < 2)
        return -1;
    uint64_t data_start = (uint64_t)reserved +
            (uint64_t)num_fats * fat_size;
    if (total <= data_start)
        return -1;
    v->part_off = part_off;
    v->bps = bps;
    v->spc = spc;
    v->reserved = reserved;
    v->num_fats = num_fats;
    v->fat_size = fat_size;
    v->root_cluster = root_cluster;
    v->total_clusters = (uint32_t)((total - data_start) / spc);
    return 0;
}

static int find_esp(struct fat_vol* v) {
    uint8_t sec[512];
    if (nv_read(dev_bs, sec, sizeof(sec)) != 0 ||
            memcmp(sec, "EFI PART", 8) != 0)
        return -1;
    uint64_t entry_lba = rd64(sec + 72);
    uint32_t entry_count = rd32(sec + 80);
    uint32_t entry_size = rd32(sec + 84);
    if (entry_count == 0 || entry_count > 256 || entry_size < 128 ||
            entry_size > 1024)
        return -1;
    uint32_t bytes = entry_count * entry_size;
    uint8_t* ents = (uint8_t*)malloc(bytes);
    if (ents == NULL)
        return -1;
    int rc = -1;
    if (nv_read(entry_lba * dev_bs, ents, bytes) == 0) {
        for (uint32_t i = 0; i < entry_count; i++) {
            const uint8_t* e = ents + i * entry_size;
            int used = 0;
            for (int j = 0; j < 16; j++)
                used |= e[j];
            if (!used)
                continue;
            uint64_t first = rd64(e + 32);
            if (first != 0 && probe_fat32(first * dev_bs, v) == 0) {
                rc = 0;
                break;
            }
        }
    }
    free(ents);
    return rc;
}

static uint64_t cluster_off(const struct fat_vol* v, uint32_t cluster) {
    uint64_t data_start = (uint64_t)v->reserved +
            (uint64_t)v->num_fats * v->fat_size;
    uint64_t sector = data_start + (uint64_t)(cluster - 2) * v->spc;
    return v->part_off + sector * v->bps;
}

static int fat_next(const struct fat_vol* v, uint32_t cluster,
        uint32_t* next) {
    uint64_t off = v->part_off +
            (uint64_t)v->reserved * v->bps + (uint64_t)cluster * 4;
    uint8_t b[4];
    if (nv_read(off, b, sizeof(b)) != 0)
        return -1;
    *next = rd32(b) & 0x0fffffffu;
    return 0;
}

static char lower(char c) {
    return (c >= 'A' && c <= 'Z') ? (char)(c + ('a' - 'A')) : c;
}

static int name_eq(const char* a, const char* b) {
    while (*a && *b) {
        if (lower(*a) != lower(*b))
            return 0;
        a++;
        b++;
    }
    return *a == 0 && *b == 0;
}

static void short_name(const uint8_t* e, char* out, size_t n) {
    size_t k = 0;
    int base_lower = (e[12] & 0x08) != 0;
    int ext_lower = (e[12] & 0x10) != 0;
    for (int i = 0; i < 8 && k + 1 < n; i++) {
        if (e[i] == ' ')
            continue;
        char c = (char)e[i];
        if (base_lower)
            c = lower(c);
        out[k++] = c;
    }
    int ext_start = (int)k;
    int ext_len = 0;
    for (int i = 8; i < 11; i++) {
        if (e[i] == ' ')
            continue;
        if (ext_len == 0 && k + 1 < n)
            out[k++] = '.';
        char c = (char)e[i];
        if (ext_lower)
            c = lower(c);
        out[k++] = c;
        ext_len++;
    }
    (void)ext_start;
    out[k] = 0;
}

static int find_entry(const struct fat_vol* v, uint32_t dir_cluster,
        const char* name, int want_dir, uint32_t* out_cluster,
        uint64_t* out_entry_off) {
    uint32_t c = dir_cluster;
    uint32_t cluster_bytes = (uint32_t)v->bps * v->spc;
    if (cluster_bytes == 0 || cluster_bytes > (1u << 20))
        return -1;
    uint8_t* buf = (uint8_t*)malloc(cluster_bytes);
    if (buf == NULL)
        return -1;
    int rc = -1;
    for (int depth = 0; depth < 256; depth++) {
        if (c < 2 || c >= v->total_clusters + 2)
            break;
        if (nv_read(cluster_off(v, c), buf, cluster_bytes) != 0)
            break;
        int done = 0;
        for (uint32_t off = 0; off + 32 <= cluster_bytes; off += 32) {
            const uint8_t* e = buf + off;
            if (e[0] == 0x00) {
                done = 1;
                break;
            }
            if (e[0] == 0xe5)
                continue;
            uint8_t attr = e[11];
            if (attr == 0x0f || (attr & 0x08))
                continue;
            char sname[32];
            short_name(e, sname, sizeof(sname));
            if (!name_eq(sname, name))
                continue;
            int is_dir = (attr & 0x10) != 0;
            if (is_dir != want_dir)
                continue;
            uint32_t cl = (uint32_t)rd16(e + 26) |
                    ((uint32_t)rd16(e + 20) << 16);
            if (want_dir && (cl < 2 || cl >= v->total_clusters + 2))
                continue;
            if (out_cluster)
                *out_cluster = cl;
            if (out_entry_off)
                *out_entry_off = cluster_off(v, c) + off;
            rc = 0;
            break;
        }
        if (rc == 0 || done)
            break;
        uint32_t next = 0;
        if (fat_next(v, c, &next) != 0 || next < 2 ||
                next >= 0x0ffffff8u || next >= v->total_clusters + 2)
            break;
        c = next;
    }
    free(buf);
    return rc;
}

static int write_request(const struct fat_vol* v, const char* marker, uint32_t marker_len) {
    uint32_t dir = v->root_cluster;
    const char* dirs[2] = {"EFI", "EWOKOS"};
    for (int i = 0; i < 2; i++) {
        uint32_t next = 0;
        if (find_entry(v, dir, dirs[i], 1, &next, NULL) != 0)
            return -1;
        dir = next;
    }
    uint32_t file_cluster = 0;
    uint64_t entry_off = 0;
    if (find_entry(v, dir, "request", 0, &file_cluster, &entry_off) != 0)
        return -1;
    if (file_cluster < 2 || file_cluster >= v->total_clusters + 2)
        return -1;
    uint64_t data_off = cluster_off(v, file_cluster);
    if (nv_write(data_off, marker, marker_len) != 0)
        return -1;
    uint8_t de[32];
    if (nv_read(entry_off, de, sizeof(de)) != 0)
        return -1;
    de[28] = (uint8_t)(marker_len & 0xffu);
    de[29] = (uint8_t)((marker_len >> 8) & 0xffu);
    de[30] = 0;
    de[31] = 0;
    if (nv_write(entry_off, de, sizeof(de)) != 0)
        return -1;
    if (bsp_nvme_flush() != 0)
        return -1;
    char verify[16];
    uint8_t vde[32];
    if (marker_len > sizeof(verify))
        return -1;
    if (nv_read(data_off, verify, marker_len) != 0 ||
            nv_read(entry_off, vde, sizeof(vde)) != 0)
        return -1;
    if (memcmp(verify, marker, marker_len) != 0 ||
            vde[28] != (uint8_t)(marker_len & 0xffu) ||
            vde[29] != (uint8_t)((marker_len >> 8) & 0xffu) ||
            vde[30] != 0 || vde[31] != 0)
        return -1;
    return 0;
}

static int write_control_file(const char* path, const char* text) {
    int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd < 0)
        return -1;
    int len = (int)strlen(text);
    ssize_t n = write(fd, text, (size_t)len);
    close(fd);
    return n == len ? 0 : -1;
}

static int run_client(const char* cmd, int reboot_now) {
    int ready = 0;
    for (int i = 0; i < 150; i++) {
        if (access("/tmp/boot_daemon_ready", F_OK) == 0) {
            ready = 1;
            break;
        }
        usleep(100000);
    }
    if (!ready) {
        printf("m4bootarm: daemon not ready\n");
        return 1;
    }
    unlink("/tmp/boot_mark_ack");
    if (write_control_file("/tmp/boot_mark_cmd", cmd) != 0) {
        printf("m4bootarm: cannot queue command\n");
        return 1;
    }
    char ack[16];
    memset(ack, 0, sizeof(ack));
    for (int i = 0; i < 150; i++) {
        int fd = open("/tmp/boot_mark_ack", O_RDONLY);
        if (fd >= 0) {
            ssize_t n = read(fd, ack, sizeof(ack) - 1);
            (void)n;
            close(fd);
            break;
        }
        usleep(100000);
    }
    unlink("/tmp/boot_mark_ack");
    if (strncmp(ack, "ok", 2) != 0) {
        printf("m4bootarm: request update failed\n");
        return 1;
    }
    printf("m4bootarm: request cleared for Linux boot\n");
    if (reboot_now) {
        proc_exec("/bin/reboot");
        printf("m4bootarm: reboot exec failed\n");
        return 1;
    }
    return 0;
}

int main(int argc, char** argv) {
    if (argc > 1) {
        if (strcmp(argv[1], "clear") == 0)
            return run_client("clear\n", 0);
        if (strcmp(argv[1], "linux") == 0)
            return run_client("linux\n", 1);
    }
    int ready = 0;
    for (int i = 0; i < 120; i++) {
        if (access("/tmp/display_ok", F_OK) == 0) {
            ready = 1;
            break;
        }
        usleep(1000000);
    }
    if (!ready) {
        slog("m4bootarm: display not ready, request left cleared\n");
        return 1;
    }
    if (bsp_nvme_init() != 0) {
        slog("m4bootarm: nvme init failed\n");
        return 1;
    }
    dev_bs = bsp_nvme_get_block_size();
    if (dev_bs < 512 || dev_bs > MAX_BS || (dev_bs & (dev_bs - 1)) != 0) {
        slog("m4bootarm: bad nvme block size %u\n", dev_bs);
        return 1;
    }
    struct fat_vol v;
    memset(&v, 0, sizeof(v));
    if (find_esp(&v) != 0) {
        slog("m4bootarm: FAT32 ESP not found\n");
        return 1;
    }
    static const char marker[7] = {'e','w','o','k','o','s','\n'};
    if (write_request(&v, marker, sizeof(marker)) != 0) {
        slog("m4bootarm: failed to re-arm request\n");
        return 1;
    }
    (void)write_control_file("/tmp/boot_default", "1\n");
    (void)write_control_file("/tmp/boot_daemon_ready", "1\n");
    slog("m4bootarm: request re-armed for default EwokOS boot\n");
    for (;;) {
        if (access("/tmp/boot_mark_cmd", F_OK) == 0) {
            char cmd[16];
            memset(cmd, 0, sizeof(cmd));
            int fd = open("/tmp/boot_mark_cmd", O_RDONLY);
            if (fd >= 0) {
                ssize_t n = read(fd, cmd, sizeof(cmd) - 1);
                (void)n;
                close(fd);
            }
            unlink("/tmp/boot_mark_cmd");
            int ok = 0;
            if (strncmp(cmd, "clear", 5) == 0 ||
                    strncmp(cmd, "linux", 5) == 0) {
                static const char cleared[8] = {'c','l','e','a','r','e','d','\n'};
                ok = write_request(&v, cleared, sizeof(cleared)) == 0;
                if (ok)
                    unlink("/tmp/boot_default");
                slog(ok ? "m4bootarm: request cleared for Linux boot\n"
                        : "m4bootarm: failed to clear request\n");
            }
            (void)write_control_file("/tmp/boot_mark_ack", ok ? "ok\n" : "fail\n");
        }
        usleep(200000);
    }
}
