/*
 * Copyright (c) 2019 m4xw <m4x@m4xw.net>
 * Copyright (c) 2019 Atmosphere-NX
 *
 * This program is free software; you can redistribute it and/or modify it
 * under the terms and conditions of the GNU General Public License,
 * version 2, as published by the Free Software Foundation.
 *
 * This program is distributed in the hope it will be useful, but WITHOUT
 * ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or
 * FITNESS FOR A PARTICULAR PURPOSE.  See the GNU General Public License for
 * more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <http://www.gnu.org/licenses/>.
 */

#ifndef __EMUMMC_H__
#define __EMUMMC_H__

#ifdef __cplusplus
extern "C" {
#endif

#include <stdlib.h>
#include <stdint.h>
#include <malloc.h>
#include <stdio.h>
#include <string.h>

#include "../emmc/nx_sd.h"
#include "../emmc/nx_emmc.h"
#include "../emmc/sdmmc.h"
#include "../soc/i2c.h"
#include "../soc/gpio.h"
#include "../utils/util.h"
#include "../FS/FS.h"
#include "../libs/fatfs/ff.h"

#define EMUMMC_FILE_MAX_PARTS 32
#define EMUMMC_FP_CLMT_COUNT  1024

#define EMUSD_FILE_MAX_PARTS 16
#define EMUSD_FP_CLMT_COUNT 1024

// FS typedefs
typedef sdmmc_accessor_t *(*_sdmmc_accessor_gc)();
typedef sdmmc_accessor_t *(*_sdmmc_accessor_sd)();
typedef sdmmc_accessor_t *(*_sdmmc_accessor_nand)();
typedef void (*_lock_mutex)(void *mtx);
typedef void (*_unlock_mutex)(void *mtx);

bool sdmmc_initialize_sd(void);
void sdmmc_finalize_sd(void);
int sdmmc_nand_get_active_partition_index();
sdmmc_accessor_t *sdmmc_accessor_get(int mmc_id);

bool sdmmc_initialize_emmc(void);

void mutex_lock_handler(int mmc_id);
void mutex_unlock_handler(int mmc_id);

// Hooks
uint64_t sdmmc_wrapper_controller_open(int mmc_id);
uint64_t sdmmc_wrapper_controller_close(int mmc_id);
uint64_t sdmmc_wrapper_read(void *buf, uint64_t bufSize, int mmc_id, unsigned int sector, unsigned int num_sectors);
uint64_t sdmmc_wrapper_write(int mmc_id, unsigned int sector, unsigned int num_sectors, void *buf, uint64_t bufSize);

extern _sdmmc_accessor_sd   sdmmc_accessor_sd;
extern _sdmmc_accessor_nand sdmmc_accessor_nand;
extern _sdmmc_accessor_gc   sdmmc_accessor_gc;

typedef struct _file_based_ctxt
{
	uint64_t parts;
	uint64_t part_size;
	FIL fp_boot0;
	DWORD clmt_boot0[EMUMMC_FP_CLMT_COUNT];
	FIL fp_boot1;
	DWORD clmt_boot1[EMUMMC_FP_CLMT_COUNT];
	FIL fp_gpp[EMUMMC_FILE_MAX_PARTS];
	DWORD clmt_gpp[EMUMMC_FILE_MAX_PARTS * EMUMMC_FP_CLMT_COUNT];
	uint64_t total_sect;
} file_based_ctxt;

typedef struct _file_based_sd_ctxt
{
	uint64_t parts;
	uint64_t part_size;
	FIL fp[EMUSD_FILE_MAX_PARTS];
	DWORD clmt[EMUSD_FILE_MAX_PARTS][EMUSD_FP_CLMT_COUNT];
	uint64_t total_sct;
}file_based_sd_ctxt;

#ifdef __cplusplus
}
#endif

#endif /* __EMUMMC_H__ */
