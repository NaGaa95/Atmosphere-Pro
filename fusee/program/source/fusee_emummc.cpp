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
#include <exosphere.hpp>
#include "fusee_emummc.hpp"
#include "fusee_ini.hpp"
#include "fusee_mmc.hpp"
#include "fusee_sd_card.hpp"
#include "fusee_fatal.hpp"
#include "fusee_malloc.hpp"
#include "fs/fusee_fs_api.hpp"
#include "fs/fusee_fs_storage.hpp"

namespace ams::nxboot {

    namespace {

        class SdCardStorage : public fs::IStorage {
            public:
                virtual Result Read(s64 offset, void *buffer, size_t size) override {
                    if (!util::IsAligned(offset, sdmmc::SectorSize) || !util::IsAligned(size, sdmmc::SectorSize)) {
                        ShowFatalError("SdCard: unaligned access to %" PRIx64 ", size=%" PRIx64"\n", static_cast<u64>(offset), static_cast<u64>(size));
                    }

                    R_RETURN(ReadSdCard(buffer, size, offset / sdmmc::SectorSize, size / sdmmc::SectorSize));
                }

                virtual Result Flush() override {
                    R_SUCCEED();
                }

                virtual Result GetSize(s64 *out) override {
                    u32 num_sectors;
                    R_TRY(GetSdCardMemoryCapacity(std::addressof(num_sectors)));

                    *out = static_cast<s64>(num_sectors) * static_cast<s64>(sdmmc::SectorSize);
                    R_SUCCEED();
                }

                virtual Result Write(s64 offset, const void *buffer, size_t size) override {
                    if (!util::IsAligned(offset, sdmmc::SectorSize) || !util::IsAligned(size, sdmmc::SectorSize)) {
                        ShowFatalError("SdCard: unaligned access to %" PRIx64 ", size=%" PRIx64"\n", static_cast<u64>(offset), static_cast<u64>(size));
                    }

                    R_RETURN(WriteSdCard(offset / sdmmc::SectorSize, size / sdmmc::SectorSize, buffer, size));
                }

                virtual Result SetSize(s64 size) override {
                    R_THROW(fs::ResultUnsupportedOperation());
                }
        };

        template<sdmmc::MmcPartition Partition>
        class MmcPartitionStorage : public fs::IStorage {
            public:
                constexpr MmcPartitionStorage() { /* ... */ }

                virtual Result Read(s64 offset, void *buffer, size_t size) override {
                    if (!util::IsAligned(offset, sdmmc::SectorSize) || !util::IsAligned(size, sdmmc::SectorSize)) {
                        ShowFatalError("Mmc: unaligned access to %" PRIx64 ", size=%" PRIx64"\n", static_cast<u64>(offset), static_cast<u64>(size));
                    }

                    R_RETURN(ReadMmc(buffer, size, Partition, offset / sdmmc::SectorSize, size / sdmmc::SectorSize));
                }

                virtual Result Flush() override {
                    R_SUCCEED();
                }

                virtual Result GetSize(s64 *out) override {
                    u32 num_sectors;
                    R_TRY(GetMmcMemoryCapacity(std::addressof(num_sectors), Partition));

                    *out = static_cast<s64>(num_sectors) * static_cast<s64>(sdmmc::SectorSize);
                    R_SUCCEED();
                }

                virtual Result Write(s64 offset, const void *buffer, size_t size) override {
                    if (!util::IsAligned(offset, sdmmc::SectorSize) || !util::IsAligned(size, sdmmc::SectorSize)) {
                        ShowFatalError("Mmc: unaligned access to %" PRIx64 ", size=%" PRIx64"\n", static_cast<u64>(offset), static_cast<u64>(size));
                    }

                    R_RETURN(WriteMmc(Partition, offset / sdmmc::SectorSize, size / sdmmc::SectorSize, buffer, size));
                }

                virtual Result SetSize(s64 size) override {
                    R_THROW(fs::ResultUnsupportedOperation());
                }
        };

        using MmcBoot0Storage = MmcPartitionStorage<sdmmc::MmcPartition_BootPartition1>;
        using MmcBoot1Storage = MmcPartitionStorage<sdmmc::MmcPartition_BootPartition2>;
        using MmcUserStorage  = MmcPartitionStorage<sdmmc::MmcPartition_UserData>;

        constinit char g_emummc_path[0x100];

        class EmummcFileStorage : public fs::IStorage {
            private:
                s64 m_file_size;
                fs::FileHandle m_handles[64];
                bool m_open[64];
                int m_open_mode;
                int m_file_path_ofs;
                char m_file_path[sizeof(g_emummc_path)];
            private:
                void EnsureFile(size_t id) {
                    if (id >= util::size(m_handles)) {
                        ShowFatalError("Access outside of the files in %s!\n", m_file_path);
                    }

                    if (!m_open[id]) {
                        /* Update path. */
                        m_file_path[m_file_path_ofs + 1] = '0' + (id % 10);
                        m_file_path[m_file_path_ofs + 0] = '0' + (id / 10);

                        /* Open new file. */
                        const Result result = fs::OpenFile(m_handles + id, m_file_path, m_open_mode);
                        if (R_FAILED(result)) {
                            ShowFatalError("Failed to open %s: 0x%08" PRIx32 "!\n", m_file_path, result.GetValue());
                        }

                        m_open[id] = true;
                    }
                }
            public:
                /* NOTE: The path has to end with the number of the first file. */
                EmummcFileStorage(const char *file_path, int open_mode) : m_open_mode(open_mode), m_file_path_ofs(std::strlen(file_path) - 2) {
                    std::strncpy(m_file_path, file_path, sizeof(m_file_path) - 1);
                    m_file_path[sizeof(m_file_path) - 1] = '\x00';

                    for (size_t i = 0; i < util::size(m_handles); ++i) {
                        m_open[i] = false;
                    }

                    this->EnsureFile(0);

                    const Result result = fs::GetFileSize(std::addressof(m_file_size), m_handles[0]);
                    if (R_FAILED(result) || m_file_size == 0) {
                        ShowFatalError("Failed to get size of %s: 0x%08" PRIx32 "!\n", m_file_path, result.GetValue());
                    }
                }

                virtual Result Read(s64 offset, void *buffer, size_t size) override {
                    size_t file = offset / m_file_size;
                    s64 subofs  = offset % m_file_size;

                    u8 *cur_dst = static_cast<u8 *>(buffer);

                    for (/* ... */; size > 0; ++file) {
                        /* Ensure the current file is open. */
                        EnsureFile(file);

                        /* Perform the current read. */
                        const size_t cur_size = std::min<size_t>(m_file_size - subofs, size);
                        R_TRY(fs::ReadFile(m_handles[file], subofs, cur_dst, cur_size));

                        /* Advance. */
                        cur_dst += cur_size;
                        size -= cur_size;
                        subofs = 0;
                    }

                    R_SUCCEED();
                }

                virtual Result Flush() override {
                    R_THROW(fs::ResultUnsupportedOperation());
                }

                virtual Result GetSize(s64 *out) override {
                    R_THROW(fs::ResultUnsupportedOperation());
                }

                virtual Result Write(s64 offset, const void *buffer, size_t size) override {
                    size_t file = offset / m_file_size;
                    s64 subofs  = offset % m_file_size;

                    const u8 *cur_src = static_cast<const u8 *>(buffer);

                    for (/* ... */; size > 0; ++file) {
                        /* Ensure the current file is open. */
                        EnsureFile(file);

                        /* Perform the current write. */
                        const size_t cur_size = std::min<size_t>(m_file_size - subofs, size);
                        R_TRY(fs::WriteFile(m_handles[file], subofs, cur_src, cur_size, fs::WriteOption::Flush));

                        /* Advance. */
                        cur_src += cur_size;
                        size -= cur_size;
                        subofs = 0;
                    }

                    R_SUCCEED();
                }

                virtual Result SetSize(s64 size) override {
                    R_THROW(fs::ResultUnsupportedOperation());
                }
        };

        constinit secmon::EmummcConfiguration g_emummc_cfg = {};

        constinit SdCardStorage g_sd_card_storage;

        constinit MmcBoot0Storage g_mmc_boot0_storage;
        constinit MmcBoot1Storage g_mmc_boot1_storage;
        constinit MmcUserStorage g_mmc_user_storage;

        constinit fs::IStorage *g_boot_storage  = nullptr;
        constinit fs::IStorage *g_emusd_storage = nullptr;

        constinit fs::IStorage *g_boot0_storage = nullptr;
        constinit fs::IStorage *g_user_storage  = nullptr;

        constinit fs::SubStorage *g_package2_storage = nullptr;

        struct MbrPartitionEntry {
            u8 status;
            u8 first_chs[3];
            u8 type;
            u8 last_chs[3];
            u32 start_sector;
            u32 num_sectors;
        };
        static_assert(sizeof(MbrPartitionEntry) == 0x10);

        struct __attribute__((packed)) Mbr {
            static constexpr u16 BootSignature = 0xAA55;

            u8 boot_code[0x1BE];
            MbrPartitionEntry entries[4];
            u16 boot_signature;
        };
        static_assert(sizeof(Mbr) == sdmmc::SectorSize);

        struct Guid {
            u32 data1;
            u16 data2;
            u16 data3;
            u8 data4[8];
        };
        static_assert(sizeof(Guid) == 0x10);

        struct GptHeader {
            char signature[8];
            u32 revision;
            u32 header_size;
            u32 header_crc32;
            u32 reserved0;
            u64 my_lba;
            u64 alt_lba;
            u64 first_usable_lba;
            u64 last_usable_lba;
            Guid disk_guid;
            u64 partition_entry_lba;
            u32 number_of_partition_entries;
            u32 size_of_partition_entry;
            u32 partition_entry_array_crc32;
            u32 reserved1;
        };
        static_assert(sizeof(GptHeader) == 0x60);

        struct GptPartitionEntry {
            Guid partition_type_guid;
            Guid unique_partition_guid;
            u64 starting_lba;
            u64 ending_lba;
            u64 attributes;
            char partition_name[0x48];
        };
        static_assert(sizeof(GptPartitionEntry) == 0x80);

        struct Gpt {
            GptHeader header;
            u8 padding[0x1A0];
            GptPartitionEntry entries[128];
        };
        static_assert(sizeof(Gpt) == 16_KB + 0x200);

        constexpr const u16 Package2PartitionName[] = {
            'B', 'C', 'P', 'K', 'G', '2', '-', '1', '-', 'N', 'o', 'r', 'm', 'a', 'l', '-', 'M', 'a', 'i', 'n', 0
        };

        bool MountBootStorage(fs::IStorage *storage) {
            g_boot_storage = storage;

            /* A storage with this file on it isn't meant to be used. */
            fs::DirectoryEntryType entry_type;
            bool is_archive;
            if (fs::MountBootStorage() && R_FAILED(fs::GetEntryType(std::addressof(entry_type), std::addressof(is_archive), "boot:/.no_boot_storage"))) {
                return true;
            }

            fs::UnmountBootStorage();
            return false;
        }

        void FindBootStorage() {
            /* Prefer BOOT1 (at an offset of 1MB, or its start), then a FAT partition on the eMMC. */
            if (R_SUCCEEDED(InitializeMmc())) {
                if (MountBootStorage(AllocateObject<fs::SubStorage>(g_mmc_boot1_storage, 1_MB, 3_MB)) || MountBootStorage(std::addressof(g_mmc_boot1_storage)) || MountBootStorage(std::addressof(g_mmc_user_storage))) {
                    return;
                }

                FinalizeMmc();
            }

            /* Otherwise, it has to be the SD card. */
            if (const Result result = InitializeSdCard(); R_FAILED(result)) {
                ShowFatalError("Failed to initialize the SD card: 0x%08" PRIx32 "\n", result.GetValue());
            }
            if (!MountBootStorage(std::addressof(g_sd_card_storage))) {
                ShowFatalError("Failed to find a boot storage.\n");
            }
        }

        void SetStorageConfiguration(secmon::EmummcStorageConfiguration &cfg, const char *enabled, u32 sector, const char *path, const char *name) {
            cfg.base_cfg.magic = secmon::EmummcBaseConfiguration::Magic;

            if (enabled[0] == '0') {
                cfg.base_cfg.type = secmon::EmummcType_None;
                return;
            }

            /* NOTE: On the SD card, this is the number of the partition. Or 1, for files. */
            const bool is_stored_on_emmc = std::strcmp(enabled, "4") == 0;

            if (sector > 0) {
                cfg.base_cfg.type = is_stored_on_emmc ? secmon::EmummcType_EmmcPartition : secmon::EmummcType_Partition;
                cfg.partition_cfg.start_sector = sector;
            } else if (path[0] != '\x00') {
                cfg.base_cfg.type = is_stored_on_emmc ? secmon::EmummcType_EmmcFile : secmon::EmummcType_File;

                std::strncpy(cfg.file_cfg.path.str, path, sizeof(cfg.file_cfg.path.str));
                cfg.file_cfg.path.str[sizeof(cfg.file_cfg.path.str) - 1] = '\x00';
            } else {
                ShowFatalError("Invalid %s setting!\n", name);
            }
        }

        fs::IStorage *InitializeStorageDevice(const secmon::EmummcStorageConfiguration &cfg) {
            const bool is_stored_on_emmc = cfg.base_cfg.IsStoredOnEmmc();

            /* Initialize access to the device. */
            if (const Result result = is_stored_on_emmc ? InitializeMmc() : InitializeSdCard(); R_FAILED(result)) {
                ShowFatalError("Failed to initialize %s: 0x%08" PRIx32 "\n", is_stored_on_emmc ? "mmc" : "the SD card", result.GetValue());
            }

            /* Mount it, if we need files from it. */
            if (!cfg.base_cfg.IsPartition() && !(is_stored_on_emmc ? fs::MountSystem() : fs::MountPhysicalSdCard())) {
                ShowFatalError("Failed to mount %s.\n", is_stored_on_emmc ? "mmc" : "the SD card");
            }

            return is_stored_on_emmc ? static_cast<fs::IStorage *>(std::addressof(g_mmc_user_storage)) : static_cast<fs::IStorage *>(std::addressof(g_sd_card_storage));
        }

        s64 GetStorageSize(fs::IStorage *storage) {
            s64 size;
            if (const Result result = storage->GetSize(std::addressof(size)); R_FAILED(result)) {
                ShowFatalError("Failed to get storage size: 0x%08" PRIx32 "!\n", result.GetValue());
            }
            return size;
        }

        /* Sets the path of a file, and returns the length of the part before its name. */
        size_t SetEmummcFilePath(const secmon::EmummcStorageConfiguration &cfg, const char *directory, const char *name) {
            util::TSNPrintf(g_emummc_path, sizeof(g_emummc_path), "%s:/%s/%s/%s", cfg.base_cfg.IsStoredOnEmmc() ? "sys" : "sd", cfg.file_cfg.path.str, directory, name);
            return std::strlen(g_emummc_path) - std::strlen(name);
        }

    }

    void ReadEmummcConfiguration() {
        /* Mount the boot storage. */
        FindBootStorage();

        /* Parse emummc ini. */
        {
            const char *enabled = "0";
            u32 id = 0;
            u32 sector = 0;
            const char *path = "";
            const char *n_path = "";

            IniSectionList sections;
            if (ParseIniSafe(sections, "boot:/emummc/emummc.ini")) {
                for (const auto &section : sections) {
                    /* We only care about the [emummc] section. */
                    if (std::strcmp(section.name, "emummc")) {
                        continue;
                    }

                    /* Handle individual fields. */
                    for (const auto &entry : section.kv_list) {
                        if (std::strcmp(entry.key, "enabled") == 0) {
                            enabled = entry.value;
                        } else if (std::strcmp(entry.key, "id") == 0) {
                            id = ParseHexInteger(entry.value);
                        } else if (std::strcmp(entry.key, "sector") == 0) {
                            sector = ParseHexInteger(entry.value);
                        } else if (std::strcmp(entry.key, "path") == 0) {
                            path = entry.value;
                        } else if (std::strcmp(entry.key, "nintendo_path") == 0) {
                            n_path = entry.value;
                        }
                    }
                }
            }

            /* Set values parsed from config. */
            SetStorageConfiguration(g_emummc_cfg.emmc_cfg, enabled, sector, path, "emummc");
            g_emummc_cfg.emmc_cfg.base_cfg.id = id;
            std::strncpy(g_emummc_cfg.emu_dir_path.str, n_path, sizeof(g_emummc_cfg.emu_dir_path.str));
            g_emummc_cfg.emu_dir_path.str[sizeof(g_emummc_cfg.emu_dir_path.str) - 1] = '\x00';
        }

        /* Parse emusd ini. */
        {
            const char *enabled = "0";
            u32 sector = 0;
            const char *path = "";

            IniSectionList sections;
            if (ParseIniSafe(sections, "boot:/emusd/emusd.ini")) {
                for (const auto &section : sections) {
                    /* We only care about the [emusd] section. */
                    if (std::strcmp(section.name, "emusd")) {
                        continue;
                    }

                    /* Handle individual fields. */
                    for (const auto &entry : section.kv_list) {
                        if (std::strcmp(entry.key, "enabled") == 0) {
                            enabled = entry.value;
                        } else if (std::strcmp(entry.key, "sector") == 0) {
                            sector = ParseHexInteger(entry.value);
                        } else if (std::strcmp(entry.key, "path") == 0) {
                            path = entry.value;
                        }
                    }
                }
            }

            /* Set values parsed from config. */
            SetStorageConfiguration(g_emummc_cfg.sd_cfg, enabled, sector, path, "emusd");
        }

        /* Unmount the boot storage. */
        fs::UnmountBootStorage();
    }

    const secmon::EmummcConfiguration &GetEmummcConfiguration() {
        return g_emummc_cfg;
    }

    void InitializeEmusd(const secmon::EmummcConfiguration &emummc_cfg) {
        const auto &cfg = emummc_cfg.sd_cfg;

        if (!cfg.IsActive()) {
            /* Use the SD card itself. */
            if (const Result result = InitializeSdCard(); R_FAILED(result)) {
                ShowFatalError("Failed to initialize the SD card: 0x%08" PRIx32 "\n", result.GetValue());
            }

            g_emusd_storage = std::addressof(g_sd_card_storage);
        } else if (fs::IStorage *storage = InitializeStorageDevice(cfg); cfg.base_cfg.IsPartition()) {
            /* Read the MBR the emusd starts with. */
            const s64 partition_start = cfg.partition_cfg.start_sector * sdmmc::SectorSize;
            Mbr *mbr = static_cast<Mbr *>(AllocateAligned(sizeof(*mbr), sdmmc::SectorSize));
            if (const Result result = storage->Read(partition_start, mbr, sizeof(*mbr)); R_FAILED(result)) {
                ShowFatalError("Failed to read emusd MBR: 0x%08" PRIx32 "!\n", result.GetValue());
            }

            /* It ends with its only partition. */
            const s64 emusd_size = (static_cast<s64>(mbr->entries[0].start_sector) + mbr->entries[0].num_sectors) * sdmmc::SectorSize;
            if (mbr->boot_signature != Mbr::BootSignature || emusd_size == 0 || partition_start + emusd_size > GetStorageSize(storage)) {
                ShowFatalError("Invalid emusd MBR!\n");
            }

            g_emusd_storage = AllocateObject<fs::SubStorage>(*storage, partition_start, emusd_size);
        } else {
            SetEmummcFilePath(cfg, "SD", "00");
            g_emusd_storage = AllocateObject<EmummcFileStorage>(g_emummc_path, fs::OpenMode_ReadWrite);
        }
    }

    void InitializeEmummc(bool emummc_enabled, const secmon::EmummcConfiguration &emummc_cfg) {
        Result result;
        if (emummc_enabled) {
            const auto &cfg = emummc_cfg.emmc_cfg;

            if (fs::IStorage *storage = InitializeStorageDevice(cfg); cfg.base_cfg.IsPartition()) {
                const s64 partition_start = cfg.partition_cfg.start_sector * sdmmc::SectorSize;
                g_boot0_storage = AllocateObject<fs::SubStorage>(*storage, partition_start, 4_MB);
                g_user_storage  = AllocateObject<fs::SubStorage>(*storage, partition_start + 8_MB, GetStorageSize(storage) - (partition_start + 8_MB));
            } else {
                /* Open boot0. */
                const size_t len = SetEmummcFilePath(cfg, "eMMC", "boot0");
                fs::FileHandle boot0_file;
                if (R_FAILED((result = fs::OpenFile(std::addressof(boot0_file), g_emummc_path, fs::OpenMode_Read)))) {
                    ShowFatalError("Failed to open %s: 0x%08" PRIx32 "!\n", g_emummc_path, result.GetValue());
                }

                /* Open boot1. */
                g_emummc_path[len + 4] = '1';
                {
                    fs::DirectoryEntryType entry_type;
                    bool is_archive;
                    if (R_FAILED((result = fs::GetEntryType(std::addressof(entry_type), std::addressof(is_archive), g_emummc_path)))) {
                        ShowFatalError("Failed to find %s: 0x%08" PRIx32 "!\n", g_emummc_path, result.GetValue());
                    }

                    if (entry_type != fs::DirectoryEntryType_File) {
                        ShowFatalError("emummc boot1 file is not a file!\n");
                    }
                }

                /* Create partitions. */
                std::memcpy(g_emummc_path + len, "00", 3);
                g_boot0_storage = AllocateObject<fs::FileHandleStorage>(boot0_file);
                g_user_storage  = AllocateObject<EmummcFileStorage>(g_emummc_path, fs::OpenMode_Read);
            }
        } else {
            /* Initialize access to mmc. */
            {
                const Result result = InitializeMmc();
                if (R_FAILED(result)) {
                    ShowFatalError("Failed to initialize mmc: 0x%08" PRIx32 "\n", result.GetValue());
                }
            }

            /* Create storages. */
            g_boot0_storage = std::addressof(g_mmc_boot0_storage);
            g_user_storage  = std::addressof(g_mmc_user_storage);
        }
        if (g_boot0_storage == nullptr) {
            ShowFatalError("Failed to initialize BOOT0\n");
        }
        if (g_user_storage == nullptr) {
            ShowFatalError("Failed to initialize Raw EMMC\n");
        }

        /* Read the GPT. */
        Gpt *gpt = static_cast<Gpt *>(AllocateAligned(sizeof(Gpt), 0x200));
        {
            const Result result = g_user_storage->Read(0x200, gpt, sizeof(*gpt));
            if (R_FAILED(result)) {
                ShowFatalError("Failed to read GPT: 0x%08" PRIx32 "\n", result.GetValue());
            }
        }

        /* Check the GPT. */
        if (std::memcmp(gpt->header.signature, "EFI PART", 8) != 0) {
            ShowFatalError("Invalid GPT signature\n");
        }
        if (gpt->header.number_of_partition_entries > util::size(gpt->entries)) {
            ShowFatalError("Too many GPT entries\n");
        }

        /* Create system storage. */
        for (u32 i = 0; i < gpt->header.number_of_partition_entries; ++i) {
            if (gpt->entries[i].starting_lba < gpt->header.first_usable_lba) {
                continue;
            }

            const s64 offset =  INT64_C(0x200) * gpt->entries[i].starting_lba;
            const u64 size   = UINT64_C(0x200) * (gpt->entries[i].ending_lba + 1 - gpt->entries[i].starting_lba);

            if (std::memcmp(gpt->entries[i].partition_name, Package2PartitionName, sizeof(Package2PartitionName)) == 0) {
                g_package2_storage = AllocateObject<fs::SubStorage>(*g_user_storage, offset, size);
            }
        }

        /* Check that we created package2 storage. */
        if (g_package2_storage == nullptr) {
            ShowFatalError("Failed to initialize Package2\n");
        }
    }

    Result ReadBootStorage(void *dst, size_t size, size_t sector_index, size_t sector_count) {
        AMS_UNUSED(sector_count);
        R_RETURN(g_boot_storage->Read(static_cast<s64>(sector_index) * sdmmc::SectorSize, dst, size));
    }

    Result ReadEmusd(void *dst, size_t size, size_t sector_index, size_t sector_count) {
        AMS_UNUSED(sector_count);
        R_RETURN(g_emusd_storage->Read(static_cast<s64>(sector_index) * sdmmc::SectorSize, dst, size));
    }

    Result WriteEmusd(size_t sector_index, size_t sector_count, const void *src, size_t size) {
        AMS_UNUSED(sector_count);
        R_RETURN(g_emusd_storage->Write(static_cast<s64>(sector_index) * sdmmc::SectorSize, src, size));
    }

    Result ReadBoot0(s64 offset, void *dst, size_t size) {
        R_RETURN(g_boot0_storage->Read(offset, dst, size));
    }

    Result ReadPackage2(s64 offset, void *dst, size_t size) {
        R_RETURN(g_package2_storage->Read(offset, dst, size));
    }

}
