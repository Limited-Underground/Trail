#include "wio_l1_nvmc_flash.hpp"

#include <cstring>

#include "nrf.h"
#include "nrf_sdm.h"

namespace opentrail::wio_l1::storage {
namespace {

constexpr std::uint32_t kRegionBytes = kRegionPages * kPageBytes;

bool softdevice_enabled()
{
    std::uint8_t enabled = 0;
    // A failed query counts as enabled: refuse rather than race the SoftDevice.
    return sd_softdevice_is_enabled(&enabled) != NRF_SUCCESS || enabled != 0;
}

void wait_ready()
{
    while (NRF_NVMC->READY == NVMC_READY_READY_Busy) {
    }
}

}  // namespace

FlashResult NvmcFlashPort::read(std::uint32_t offset, std::uint8_t* out, std::size_t size)
{
    if (out == nullptr || offset > kRegionBytes || size > kRegionBytes - offset) {
        return FlashResult::refused;
    }
    std::memcpy(out, reinterpret_cast<const void*>(kRegionStart + offset), size);
    return FlashResult::ok;
}

FlashResult NvmcFlashPort::erase_page(std::uint32_t page)
{
    if (page >= kRegionPages || softdevice_enabled()) {
        return FlashResult::refused;
    }
    // Page erase: up to 85 ms (nRF52840 Product Specification, tERASEPAGE);
    // the CPU stalls while code runs from flash.
    NRF_NVMC->CONFIG = NVMC_CONFIG_WEN_Een << NVMC_CONFIG_WEN_Pos;
    wait_ready();
    NRF_NVMC->ERASEPAGE = kRegionStart + page * kPageBytes;
    wait_ready();
    NRF_NVMC->CONFIG = NVMC_CONFIG_WEN_Ren << NVMC_CONFIG_WEN_Pos;
    wait_ready();
    return FlashResult::ok;
}

FlashResult NvmcFlashPort::program_word(std::uint32_t offset, std::uint32_t word)
{
    if ((offset % kWordBytes) != 0 || offset >= kRegionBytes || softdevice_enabled()) {
        return FlashResult::refused;
    }
    // Word write: up to 41 us (tWRITE).
    NRF_NVMC->CONFIG = NVMC_CONFIG_WEN_Wen << NVMC_CONFIG_WEN_Pos;
    wait_ready();
    *reinterpret_cast<volatile std::uint32_t*>(kRegionStart + offset) = word;
    wait_ready();
    NRF_NVMC->CONFIG = NVMC_CONFIG_WEN_Ren << NVMC_CONFIG_WEN_Pos;
    wait_ready();
    return FlashResult::ok;
}

}  // namespace opentrail::wio_l1::storage
