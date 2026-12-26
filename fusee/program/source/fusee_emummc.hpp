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
#include <exosphere/secmon/secmon_emummc_context.hpp>

namespace ams::nxboot {

    void ReadEmummcConfiguration();
    const secmon::EmummcConfiguration &GetEmummcConfiguration();

    void InitializeEmusd(const secmon::EmummcConfiguration &emummc_cfg);
    void InitializeEmummc(bool emummc_enabled, const secmon::EmummcConfiguration &emummc_cfg);

    Result ReadBootStorage(void *dst, size_t size, size_t sector_index, size_t sector_count);

    Result ReadEmusd(void *dst, size_t size, size_t sector_index, size_t sector_count);
    Result WriteEmusd(size_t sector_index, size_t sector_count, const void *src, size_t size);

    Result ReadBoot0(s64 offset, void *dst, size_t size);
    Result ReadPackage2(s64 offset, void *dst, size_t size);
    Result ReadSystem(s64 offset, void *dst, size_t size);

}