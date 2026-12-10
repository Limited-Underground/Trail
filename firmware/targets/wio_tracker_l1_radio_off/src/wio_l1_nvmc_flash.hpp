#pragma once

// FlashPort for the Wio's internal flash region (0xED000-0xF4000) through the
// nRF52840 NVMC. Used only while the SoftDevice is disabled: with it enabled
// the SoftDevice owns the NVMC and flash work must go through its flash API
// (sd_flash_page_erase / sd_flash_write with their completion events), which
// the Bluetooth step adds. Until then every erase or program is refused while
// the SoftDevice runs, before anything changes.

#include "wio_l1_flash_journal.hpp"

namespace opentrail::wio_l1::storage {

class NvmcFlashPort final : public FlashPort {
public:
    [[nodiscard]] std::uint32_t page_count() const override { return kRegionPages; }
    [[nodiscard]] FlashResult read(std::uint32_t offset, std::uint8_t* out, std::size_t size) override;
    [[nodiscard]] FlashResult erase_page(std::uint32_t page) override;
    [[nodiscard]] FlashResult program_word(std::uint32_t offset, std::uint32_t word) override;
};

}  // namespace opentrail::wio_l1::storage
