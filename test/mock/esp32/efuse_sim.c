/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * The host eFuse simulation tier: efuse_sim.h has the rules. Nothing here
 * touches a device; every bit lives in the array below.
 */
#include <string.h>
#include "efuse_sim.h"

#define KEY_BLOCKS ((unsigned)(EFUSE_BLK_KEY_MAX - EFUSE_BLK_KEY0))

static uint8_t bits[EFUSE_SIM_BLOCKS][EFUSE_SIM_BLOCK_BITS / 8u];

static const esp_efuse_desc_t WR_DIS_D         = {EFUSE_BLK0, 0, 32, -1};
static const esp_efuse_desc_t RD_DIS_D         = {EFUSE_BLK0, 32, 7, EFUSE_SIM_WR_DIS_RD_DIS};
static const esp_efuse_desc_t SECURE_VERSION_D = {EFUSE_BLK0, 96, EFUSE_SIM_SECURE_VERSION_BITS,
                                                  EFUSE_SIM_WR_DIS_SECURE_VERSION};

const esp_efuse_desc_t *ESP_EFUSE_WR_DIS[]         = {&WR_DIS_D, NULL};
const esp_efuse_desc_t *ESP_EFUSE_RD_DIS[]         = {&RD_DIS_D, NULL};
const esp_efuse_desc_t *ESP_EFUSE_SECURE_VERSION[] = {&SECURE_VERSION_D, NULL};

static const esp_efuse_desc_t KEY_D[6] = {
    {EFUSE_BLK_KEY0, 0, 256, EFUSE_SIM_WR_DIS_KEY0 + 0}, {EFUSE_BLK_KEY1, 0, 256, EFUSE_SIM_WR_DIS_KEY0 + 1},
    {EFUSE_BLK_KEY2, 0, 256, EFUSE_SIM_WR_DIS_KEY0 + 2}, {EFUSE_BLK_KEY3, 0, 256, EFUSE_SIM_WR_DIS_KEY0 + 3},
    {EFUSE_BLK_KEY4, 0, 256, EFUSE_SIM_WR_DIS_KEY0 + 4}, {EFUSE_BLK_KEY5, 0, 256, EFUSE_SIM_WR_DIS_KEY0 + 5},
};
const esp_efuse_desc_t *ESP_EFUSE_KEY0[] = {&KEY_D[0], NULL};

static int get_bit(unsigned blk, unsigned bit)
{
    return (bits[blk][bit / 8u] >> (bit % 8u)) & 1;
}

static void set_bit(unsigned blk, unsigned bit)
{
    bits[blk][bit / 8u] |= (uint8_t)(1u << (bit % 8u));
}

static int field_ok(const esp_efuse_desc_t *field[])
{
    if (field == NULL || field[0] == NULL) {
        return 0;
    }
    for (size_t i = 0; field[i] != NULL; i++) {
        const esp_efuse_desc_t *d = field[i];
        if ((unsigned)d->efuse_block >= EFUSE_SIM_BLOCKS || d->bit_count == 0u ||
            (unsigned)d->bit_start + d->bit_count > EFUSE_SIM_BLOCK_BITS) {
            return 0;
        }
    }
    return 1;
}

static size_t width(const esp_efuse_desc_t *field[])
{
    size_t w = 0;
    for (size_t i = 0; field[i] != NULL; i++) {
        w += field[i]->bit_count;
    }
    return w;
}

/* The block and bit of the field's n-th bit, n < width(field). */
static void locate(const esp_efuse_desc_t *field[], size_t n, unsigned *blk, unsigned *bit)
{
    size_t i = 0;
    while (n >= field[i]->bit_count) {
        n -= field[i]->bit_count;
        i++;
    }
    *blk = (unsigned)field[i]->efuse_block;
    *bit = (unsigned)(field[i]->bit_start + n);
}

static int write_disabled(const esp_efuse_desc_t *field[])
{
    for (size_t i = 0; field[i] != NULL; i++) {
        if (field[i]->wr_dis >= 0 && get_bit(EFUSE_BLK0, (unsigned)field[i]->wr_dis)) {
            return 1;
        }
    }
    return 0;
}

esp_err_t esp_efuse_read_field_blob(const esp_efuse_desc_t *field[], void *dst, size_t dst_size_bits)
{
    uint8_t *out = dst;

    if (!field_ok(field) || dst == NULL || dst_size_bits > width(field)) {
        return ESP_ERR_INVALID_ARG;
    }
    memset(out, 0, (dst_size_bits + 7u) / 8u);
    for (size_t n = 0; n < dst_size_bits; n++) {
        unsigned blk, bit;
        locate(field, n, &blk, &bit);
        if (get_bit(blk, bit)) {
            out[n / 8u] |= (uint8_t)(1u << (n % 8u));
        }
    }
    return ESP_OK;
}

esp_err_t esp_efuse_read_field_cnt(const esp_efuse_desc_t *field[], size_t *out_cnt)
{
    size_t cnt = 0;

    if (!field_ok(field) || out_cnt == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    for (size_t n = 0; n < width(field); n++) {
        unsigned blk, bit;
        locate(field, n, &blk, &bit);
        cnt += (size_t)get_bit(blk, bit);
    }
    *out_cnt = cnt;
    return ESP_OK;
}

/* Bit n of the source blob, LSB first in each byte; unsigned throughout so
 * -Wconversion's sign check holds under gcc. */
static bool src_bit(const uint8_t *in, size_t n)
{
    return (((unsigned)in[n / 8u] >> (unsigned)(n % 8u)) & 1u) != 0u;
}

esp_err_t esp_efuse_write_field_blob(const esp_efuse_desc_t *field[], const void *src, size_t src_size_bits)
{
    const uint8_t *in = src;

    if (!field_ok(field) || src == NULL || src_size_bits == 0u || src_size_bits > width(field)) {
        return ESP_ERR_INVALID_ARG;
    }
    if (write_disabled(field)) {
        return ESP_ERR_EFUSE;
    }
    /* Checked whole before any bit is set: a refused burn changes nothing. */
    for (size_t n = 0; n < src_size_bits; n++) {
        unsigned blk, bit;
        locate(field, n, &blk, &bit);
        if (src_bit(in, n) && get_bit(blk, bit)) {
            return ESP_ERR_EFUSE_REPEATED_PROG;
        }
    }
    for (size_t n = 0; n < src_size_bits; n++) {
        unsigned blk, bit;
        locate(field, n, &blk, &bit);
        if (src_bit(in, n)) {
            set_bit(blk, bit);
        }
    }
    return ESP_OK;
}

esp_err_t esp_efuse_write_field_cnt(const esp_efuse_desc_t *field[], size_t cnt)
{
    size_t have = 0;

    if (!field_ok(field) || cnt == 0u) {
        return ESP_ERR_INVALID_ARG;
    }
    if (write_disabled(field)) {
        return ESP_ERR_EFUSE;
    }
    (void)esp_efuse_read_field_cnt(field, &have);
    if (cnt > width(field) - have) {
        return ESP_ERR_EFUSE_CNT_IS_FULL;
    }
    /* Unary: the next zero bits up from the bottom. */
    for (size_t n = 0; n < width(field) && cnt > 0u; n++) {
        unsigned blk, bit;
        locate(field, n, &blk, &bit);
        if (!get_bit(blk, bit)) {
            set_bit(blk, bit);
            cnt--;
        }
    }
    return ESP_OK;
}

uint32_t esp_efuse_read_secure_version(void)
{
    size_t cnt = 0;
    (void)esp_efuse_read_field_cnt(ESP_EFUSE_SECURE_VERSION, &cnt);
    return (uint32_t)cnt;
}

bool esp_efuse_check_secure_version(uint32_t secure_version)
{
    return secure_version >= esp_efuse_read_secure_version();
}

esp_err_t esp_efuse_update_secure_version(uint32_t secure_version)
{
    uint32_t now = esp_efuse_read_secure_version();

    if (secure_version > EFUSE_SIM_SECURE_VERSION_BITS) {
        return ESP_ERR_INVALID_ARG;
    }
    if (secure_version <= now) {
        return ESP_OK; /* never back, and no burn to stay put */
    }
    return esp_efuse_write_field_cnt(ESP_EFUSE_SECURE_VERSION, secure_version - now);
}

static int key_index(esp_efuse_block_t block)
{
    if ((int)block < (int)EFUSE_BLK_KEY0 || (int)block >= (int)EFUSE_BLK_KEY_MAX) {
        return -1;
    }
    return (int)block - (int)EFUSE_BLK_KEY0;
}

static unsigned purpose_of(unsigned k)
{
    unsigned p = 0;
    for (unsigned i = 0; i < 4u; i++) {
        p |= (unsigned)get_bit(EFUSE_BLK0, 64u + 4u * k + i) << i;
    }
    return p;
}

static int key_unused(unsigned k)
{
    if (purpose_of(k) != (unsigned)ESP_EFUSE_KEY_PURPOSE_USER ||
        get_bit(EFUSE_BLK0, EFUSE_SIM_WR_DIS_KEY0 + k) || get_bit(EFUSE_BLK0, EFUSE_SIM_WR_DIS_KEY_PURPOSE0 + k)) {
        return 0;
    }
    for (unsigned b = 0; b < EFUSE_SIM_BLOCK_BITS / 8u; b++) {
        if (bits[EFUSE_BLK_KEY0 + k][b] != 0u) {
            return 0;
        }
    }
    return 1;
}

bool esp_efuse_find_purpose(esp_efuse_purpose_t purpose, esp_efuse_block_t *block)
{
    for (unsigned k = 0; k < KEY_BLOCKS; k++) {
        if (purpose_of(k) == (unsigned)purpose) {
            if (block != NULL) {
                *block = (esp_efuse_block_t)(EFUSE_BLK_KEY0 + (int)k);
            }
            return true;
        }
    }
    return false;
}

esp_efuse_block_t esp_efuse_find_unused_key_block(void)
{
    for (unsigned k = 0; k < KEY_BLOCKS; k++) {
        if (key_unused(k)) {
            return (esp_efuse_block_t)(EFUSE_BLK_KEY0 + (int)k);
        }
    }
    return EFUSE_BLK_KEY_MAX;
}

/* As ESP-IDF's esp_efuse_write_key: the key, its purpose, read protection
 * for every purpose but USER, and write protection of key and purpose. */
esp_err_t esp_efuse_write_key(esp_efuse_block_t block, esp_efuse_purpose_t purpose, const void *key,
                              size_t key_size_bytes)
{
    int                     k = key_index(block);
    uint8_t                 p = (uint8_t)purpose;
    esp_efuse_desc_t        pd;
    const esp_efuse_desc_t *pf[2] = {&pd, NULL};
    const esp_efuse_desc_t *kf[2];
    esp_err_t               err;

    if (k < 0 || key == NULL || key_size_bytes == 0u || key_size_bytes > 32u || (unsigned)purpose > 15u) {
        return ESP_ERR_INVALID_ARG;
    }
    if (!key_unused((unsigned)k)) {
        return ESP_ERR_INVALID_STATE;
    }
    pd    = (esp_efuse_desc_t){EFUSE_BLK0, (uint8_t)(64u + 4u * (unsigned)k), 4, (int8_t)(EFUSE_SIM_WR_DIS_KEY_PURPOSE0 + k)};
    kf[0] = &KEY_D[k];
    kf[1] = NULL;
    err   = esp_efuse_write_field_blob(kf, key, key_size_bytes * 8u);
    if (err == ESP_OK && p != 0u) {
        err = esp_efuse_write_field_blob(pf, &p, 4);
    }
    if (err == ESP_OK && purpose != ESP_EFUSE_KEY_PURPOSE_USER) {
        uint8_t                 one = 1;
        const esp_efuse_desc_t  rd  = {EFUSE_BLK0, (uint8_t)(32u + (unsigned)k), 1, EFUSE_SIM_WR_DIS_RD_DIS};
        const esp_efuse_desc_t *rf[2] = {&rd, NULL};
        err = esp_efuse_write_field_blob(rf, &one, 1);
    }
    if (err == ESP_OK) {
        err = efuse_sim_write_disable((unsigned)(EFUSE_SIM_WR_DIS_KEY0 + k));
    }
    if (err == ESP_OK) {
        err = efuse_sim_write_disable((unsigned)(EFUSE_SIM_WR_DIS_KEY_PURPOSE0 + k));
    }
    return err;
}

bool esp_efuse_get_key_dis_read(esp_efuse_block_t block)
{
    int k = key_index(block);
    return k >= 0 && get_bit(EFUSE_BLK0, 32u + (unsigned)k);
}

bool esp_efuse_get_key_dis_write(esp_efuse_block_t block)
{
    int k = key_index(block);
    return k >= 0 && get_bit(EFUSE_BLK0, (unsigned)(EFUSE_SIM_WR_DIS_KEY0 + k));
}

void efuse_sim_reset(void)
{
    memset(bits, 0, sizeof bits);
}

esp_err_t efuse_sim_write_disable(unsigned wr_dis_bit)
{
    if (wr_dis_bit >= 32u) {
        return ESP_ERR_INVALID_ARG;
    }
    if (!get_bit(EFUSE_BLK0, wr_dis_bit)) {
        set_bit(EFUSE_BLK0, wr_dis_bit);
    }
    return ESP_OK;
}
