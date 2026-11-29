// SPDX-License-Identifier: GPL-2.0-only
/*
 * sfp_hw_a0.c — Probe the physical EEPROM on the SFP host I2C bus (gpio1 7=SDA, gpio1 8=SCL)
 * and mirror its 128 bytes into Falcon driver instance 0 (/dev/sfp_eeprom0).
 *
 * On modules with a physical EEPROM chip (Alcatel-Lucent G-010S-P, Nokia G-010S-A), the SoC's
 * emulated A0h is disabled (set to address 0xFF) so the host router reads the physical chip
 * directly. This utility mirrors the physical chip's content into instance 0 so that Linux
 * userland (omci_ngd, sfp_daemon, LuCI) can read the module's real SFP identity (vendor,
 * part number, serial number, date code).
 */

#include <stdio.h>
#include <fcntl.h>
#include <sys/mman.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <unistd.h>
#include <stdint.h>
#include <string.h>

#define PAGE_SIZE 4096
#define TARGET_ADDR 0x1e800100
#define SDA_BIT 7
#define SCL_BIT 8
#define SFP_NR_SET 0x82845300u

static volatile uint32_t *IN, *DIR, *OUTCLR, *DIRSET, *DIRCLR;

static void sda_lo(void) { *OUTCLR = (1u << SDA_BIT); *DIRSET = (1u << SDA_BIT); }
static void sda_hi(void) { *DIRCLR = (1u << SDA_BIT); }
static int sda_get(void) { return (*IN >> SDA_BIT) & 1; }
static void scl_lo(void) { *OUTCLR = (1u << SCL_BIT); *DIRSET = (1u << SCL_BIT); }
static void scl_hi(void) { *DIRCLR = (1u << SCL_BIT); }
static int scl_get(void) { return (*IN >> SCL_BIT) & 1; }

static inline void i2c_delay(void) { usleep(10); }

static void i2c_start(void) {
    sda_hi(); scl_hi(); i2c_delay();
    sda_lo(); i2c_delay();
    scl_lo(); i2c_delay();
}

static void i2c_stop(void) {
    sda_lo(); i2c_delay();
    scl_hi(); i2c_delay();
    sda_hi(); i2c_delay();
}

static int i2c_write_byte(uint8_t byte) {
    for (int i = 7; i >= 0; i--) {
        if ((byte >> i) & 1) sda_hi(); else sda_lo();
        i2c_delay();
        scl_hi(); i2c_delay();
        scl_lo(); i2c_delay();
    }
    sda_hi(); i2c_delay();
    scl_hi(); i2c_delay();
    int ack = !sda_get();
    scl_lo(); i2c_delay();
    return ack;
}

static uint8_t i2c_read_byte(int ack) {
    uint8_t byte = 0;
    sda_hi();
    for (int i = 7; i >= 0; i--) {
        scl_hi(); i2c_delay();
        if (sda_get()) byte |= (1 << i);
        scl_lo(); i2c_delay();
    }
    if (ack) sda_lo(); else sda_hi();
    i2c_delay();
    scl_hi(); i2c_delay();
    scl_lo(); sda_hi(); i2c_delay();
    return byte;
}

struct sfp_ctrl { uint32_t rc; uint32_t len; void *pdata; };
struct sfp_buf { uint8_t cnt[2]; uint8_t start[2]; uint8_t data[640]; uint8_t pad[4]; };

static int a0_valid(const uint8_t *a0)
{
    uint8_t base = 0, ext = 0;
    for (int i = 0; i < 63; i++) base += a0[i];
    for (int i = 64; i < 95; i++) ext += a0[i];
    return a0[0] == 0x03 && a0[1] == 0x04 && base == a0[63] && ext == a0[95];
}

static int read_a0(uint8_t *a0)
{
    i2c_start();
    if (!i2c_write_byte(0xa0) || !i2c_write_byte(0x00)) {
        i2c_stop();
        return -1;
    }
    i2c_start();
    if (!i2c_write_byte(0xa1)) {
        i2c_stop();
        return -1;
    }
    for (int i = 0; i < 128; i++) a0[i] = i2c_read_byte(i < 127);
    i2c_stop();
    return 0;
}

static void identity_text(char *out, const uint8_t *a0, int len)
{
    int n = 0;
    for (int i = 0; i < len; i++) {
        uint8_t c = a0[i];
        if (c == 0 || c == 0xff) break;
        out[n++] = (c >= 0x20 && c < 0x7f) ? (char)c : '?';
    }
    while (n && out[n - 1] == ' ') n--;
    out[n] = 0;
}

static void json_escape(FILE *f, const char *s)
{
    fputc('"', f);
    for (; *s; s++) {
        if (*s == '"' || *s == '\\') fputc('\\', f);
        fputc(*s, f);
    }
    fputc('"', f);
}

static void export_identity(const uint8_t *a0)
{
    char vendor[17], pn[17], rev[5], sn[17], dc[9], oui[12];
    identity_text(vendor, a0 + 20, 16);
    identity_text(pn, a0 + 40, 16);
    identity_text(rev, a0 + 56, 4);
    identity_text(sn, a0 + 68, 16);
    identity_text(dc, a0 + 84, 8);
    snprintf(oui, sizeof(oui), "%02X:%02X:%02X", a0[37], a0[38], a0[39]);

    mkdir("/var/run", 0755);
    mkdir("/var/run/omci-ng", 0755);
    FILE *f = fopen("/var/run/omci-ng/sfp_hw_a0.id", "w");
    if (f) {
        fprintf(f, "vendor=%s\npart_number=%s\n", vendor, pn);
        fclose(f);
    }
    FILE *jf = fopen("/var/run/omci-ng/sfp_hw_a0.json", "w");
    if (jf) {
        fprintf(jf, "{\"vendor\":"); json_escape(jf, vendor);
        fprintf(jf, ",\"vendor_oui\":"); json_escape(jf, oui);
        fprintf(jf, ",\"part_number\":"); json_escape(jf, pn);
        fprintf(jf, ",\"revision\":"); json_escape(jf, rev);
        fprintf(jf, ",\"vendor_sn\":"); json_escape(jf, sn);
        fprintf(jf, ",\"date_code\":"); json_escape(jf, dc);
        fprintf(jf, ",\"br_nominal\":%u}\n", (unsigned)a0[12]);
        fclose(jf);
    }
}

int main(void) {
    int fd = open("/dev/mem", O_RDWR | O_SYNC);
    if (fd < 0) return 1;

    void *ptr = mmap(NULL, PAGE_SIZE, PROT_READ | PROT_WRITE, MAP_SHARED, fd, TARGET_ADDR & ~(PAGE_SIZE - 1));
    if (ptr == MAP_FAILED) { close(fd); return 1; }

    volatile uint32_t *gpio1 = (volatile uint32_t *)((char *)ptr + (TARGET_ADDR & (PAGE_SIZE - 1)));
    IN     = &gpio1[0x04 / 4];
    DIR    = &gpio1[0x08 / 4];
    OUTCLR = &gpio1[0x44 / 4];
    DIRSET = &gpio1[0x48 / 4];
    DIRCLR = &gpio1[0x4c / 4];

    for (int w = 0; w < 50; w++) {
        if (sda_get() && scl_get()) break;
        usleep(100);
    }

    uint8_t a0[128];
    int valid = 0;
    for (int attempt = 0; attempt < 5 && !valid; attempt++) {
        memset(a0, 0, sizeof(a0));
        if (read_a0(a0) == 0) valid = a0_valid(a0);
        if (!valid) usleep(20000);
    }
    munmap(ptr, PAGE_SIZE);
    close(fd);
    if (!valid) return 4;

    /* Always export hardware A0h identity JSON before attempting /dev/sfp_eeprom0 */
    export_identity(a0);

    int sfp_fd = open("/dev/sfp_eeprom0", O_RDWR);
    if (sfp_fd < 0) return 5;

    struct sfp_buf b;
    memset(&b, 0, sizeof(b));
    b.cnt[0] = 0; b.cnt[1] = 128;
    b.start[0] = 0; b.start[1] = 0;
    memcpy(b.data, a0, 128);

    struct sfp_ctrl c = { 0, 644, &b };
    if (ioctl(sfp_fd, SFP_NR_SET, &c) < 0 || c.rc != 0) {
        close(sfp_fd);
        return 6;
    }
    close(sfp_fd);
    export_identity(a0);
    return 0;
}
