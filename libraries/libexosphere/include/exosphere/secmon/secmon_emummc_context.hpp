/*
 * Copyright (c) Atmosphère-NX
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
#pragma once
#include <vapours.hpp>

namespace ams::secmon {

    enum EmummcType : u32 {
        EmummcType_None          = 0,

        /* Stored on the SD card. */
        EmummcType_Partition     = 1,
        EmummcType_File          = 2,

        /* Stored on the eMMC. */
        EmummcType_EmmcPartition = 3,
        EmummcType_EmmcFile      = 4,
    };

    enum EmummcMmc {
        EmummcMmc_Nand = 0,
        EmummcMmc_Sd   = 1,
        EmummcMmc_Gc   = 2,
    };

    constexpr inline size_t EmummcFilePathLengthMax = 0x80;

    struct EmummcFilePath {
        char str[EmummcFilePathLengthMax];
    };
    static_assert(util::is_pod<EmummcFilePath>::value);
    static_assert(sizeof(EmummcFilePath) == EmummcFilePathLengthMax);

    struct EmummcBaseConfiguration {
        static constexpr u32 Magic = util::FourCC<'E','F','S','0'>::Code;

        u32 magic;
        EmummcType type;
        u32 id;
        u32 fs_version;

        constexpr bool IsValid() const {
            return this->magic == Magic;
        }

        constexpr bool IsActive() const {
            return this->IsValid() && this->type != EmummcType_None;
        }

        constexpr bool IsPartition() const {
            return this->type == EmummcType_Partition || this->type == EmummcType_EmmcPartition;
        }

        constexpr bool IsStoredOnEmmc() const {
            return this->type == EmummcType_EmmcPartition || this->type == EmummcType_EmmcFile;
        }
    };
    static_assert(util::is_pod<EmummcBaseConfiguration>::value);
    static_assert(sizeof(EmummcBaseConfiguration) == 0x10);

    struct EmummcPartitionConfiguration {
        u64 start_sector;
    };
    static_assert(util::is_pod<EmummcPartitionConfiguration>::value);

    struct EmummcFileConfiguration {
        EmummcFilePath path;
    };
    static_assert(util::is_pod<EmummcFileConfiguration>::value);

    struct EmummcStorageConfiguration {
        EmummcBaseConfiguration base_cfg;
        union {
            EmummcPartitionConfiguration partition_cfg;
            EmummcFileConfiguration file_cfg;
        };

        constexpr bool IsValid() const {
            return this->base_cfg.IsValid();
        }

        constexpr bool IsActive() const {
            return this->base_cfg.IsActive();
        }
    };
    static_assert(util::is_pod<EmummcStorageConfiguration>::value);
    static_assert(sizeof(EmummcStorageConfiguration) == 0x90);

    struct EmummcConfiguration {
        /* Redirection of the eMMC (emummc). */
        EmummcStorageConfiguration emmc_cfg;
        EmummcFilePath emu_dir_path;

        /* Redirection of the SD card (emusd). */
        EmummcStorageConfiguration sd_cfg;

        constexpr bool IsEmummcActive() const {
            return this->emmc_cfg.IsActive();
        }

        constexpr bool IsEmusdActive() const {
            return this->sd_cfg.IsActive();
        }
    };
    static_assert(util::is_pod<EmummcConfiguration>::value);
    static_assert(AMS_OFFSETOF(EmummcConfiguration, sd_cfg) == 0x110);
    static_assert(sizeof(EmummcConfiguration) == 0x1A0);

}