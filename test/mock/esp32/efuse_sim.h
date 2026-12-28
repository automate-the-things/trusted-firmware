/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SPDX-License-Identifier: commercial */
/*
 * The host eFuse simulation tier (#618 slice 11, owner ruling 1881 TF-3/TF-4:
 * no fuse burn and no permanent lock on any board until the v1 release
 * candidate, after a fuse simulation tier). It stands behind the esp_efuse.h
 * the build puts first on its include path (test/mock/esp32/esp_efuse.h, or
 * test/mock/esp32/prov/esp_efuse.h for src/hal/esp32/prov_uds.c), so the
 * production code runs over it unchanged.
 *
 * The rules are the silicon's: a bit is programmed once and only ORs in, a
 * 1 never returns to 0; burning a bit already 1 is refused
 * (ESP_ERR_EFUSE_REPEATED_PROG); the secure version is unary, each advance
 * sets the next bit up; a burn wider than its field, or a count past the
 * bits left, is refused; a WR_DIS bit refuses every later burn of the fields
 * it guards. A refused burn changes nothing.
 *
 * The bit layout is the simulation's own, not a chip's: block 0 holds WR_DIS
 * (bits 0-31), RD_DIS (32-38), KEY_PURPOSE_0..5 (64-87, 4 bits each) and
 * SECURE_VERSION (96-111); key block n holds its 256-bit key.
 */
#ifndef TFW_MOCK_ESP32_EFUSE_SIM_H
#define TFW_MOCK_ESP32_EFUSE_SIM_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
/* Angle brackets: the build's include path picks the stand-in, never this
 * directory's copy by default. */
#include <esp_err.h>
#include <esp_efuse.h>

/* ESP-IDF's codes (components/efuse/include/esp_efuse.h, esp_err.h). */
#ifndef ESP_ERR_INVALID_ARG
#define ESP_ERR_INVALID_ARG 0x102
#endif
#ifndef ESP_ERR_INVALID_STATE
#define ESP_ERR_INVALID_STATE 0x103
#endif
#ifndef ESP_ERR_EFUSE
#define ESP_ERR_EFUSE 0x1600
#endif
#ifndef ESP_ERR_EFUSE_CNT_IS_FULL
#define ESP_ERR_EFUSE_CNT_IS_FULL 0x1602
#endif
#ifndef ESP_ERR_EFUSE_REPEATED_PROG
#define ESP_ERR_EFUSE_REPEATED_PROG 0x1603
#endif

/* ESP-IDF's field descriptor, with the WR_DIS bit guarding it (-1: none). */
typedef struct {
    esp_efuse_block_t efuse_block;
    uint8_t           bit_start;
    uint16_t          bit_count;
    int8_t            wr_dis;
} esp_efuse_desc_t;

#define EFUSE_SIM_BLOCKS                11u
#define EFUSE_SIM_BLOCK_BITS            256u
#define EFUSE_SIM_SECURE_VERSION_BITS   16u
#define EFUSE_SIM_WR_DIS_RD_DIS         0
#define EFUSE_SIM_WR_DIS_SECURE_VERSION 7
#define EFUSE_SIM_WR_DIS_KEY_PURPOSE0   8  /* + n for KEY_PURPOSE_n */
#define EFUSE_SIM_WR_DIS_KEY0           23 /* + n for KEYn */

/* The fields, each a NULL-terminated list as ESP-IDF's tables are. */
extern const esp_efuse_desc_t *ESP_EFUSE_WR_DIS[];
extern const esp_efuse_desc_t *ESP_EFUSE_RD_DIS[];
extern const esp_efuse_desc_t *ESP_EFUSE_SECURE_VERSION[];
extern const esp_efuse_desc_t *ESP_EFUSE_KEY0[];

/* ESP-IDF's field calls. */
esp_err_t esp_efuse_read_field_blob(const esp_efuse_desc_t *field[], void *dst, size_t dst_size_bits);
esp_err_t esp_efuse_read_field_cnt(const esp_efuse_desc_t *field[], size_t *out_cnt);
esp_err_t esp_efuse_write_field_blob(const esp_efuse_desc_t *field[], const void *src, size_t src_size_bits);
esp_err_t esp_efuse_write_field_cnt(const esp_efuse_desc_t *field[], size_t cnt);

/* ESP-IDF's secure version (anti-rollback) calls. */
uint32_t  esp_efuse_read_secure_version(void);
bool      esp_efuse_check_secure_version(uint32_t secure_version);
esp_err_t esp_efuse_update_secure_version(uint32_t secure_version);

/* ESP-IDF's key block calls. */
bool              esp_efuse_find_purpose(esp_efuse_purpose_t purpose, esp_efuse_block_t *block);
esp_efuse_block_t esp_efuse_find_unused_key_block(void);
esp_err_t         esp_efuse_write_key(esp_efuse_block_t block, esp_efuse_purpose_t purpose, const void *key,
                                      size_t key_size_bytes);
bool              esp_efuse_get_key_dis_read(esp_efuse_block_t block);
bool              esp_efuse_get_key_dis_write(esp_efuse_block_t block);

/* The simulation's own: a blank part, and one WR_DIS bit burned (0..31). */
void      efuse_sim_reset(void);
esp_err_t efuse_sim_write_disable(unsigned wr_dis_bit);

#endif
