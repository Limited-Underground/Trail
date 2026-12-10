#pragma once

// Wio Tracker L1 Pro internal-flash storage: a small page journal written to
// the nRF52840's own flash rules. Portable C++ (no Arduino, no SoftDevice);
// the board's flash is reached only through FlashPort, so host tests run the
// same code against a fake that refuses what the real part refuses.
//
// Why not the core's InternalFS (LittleFS): the core emulates 128-byte blocks
// on 4 KB pages through one RAM page cache, so each flush erases and rewrites a
// whole 4 KB page. A power cut between that erase and the rewrite loses every
// block on the page, including unrelated files, so LittleFS's power-loss
// guarantee does not hold there. This journal only ever erases a page whose
// contents are already safe elsewhere.
//
// Layout of each 4 KB page in the region:
//   header  16 B: magic, generation, ~generation, seal word (0 = sealed)
//   entries     : w0 = key_len | flags << 8 | value_len << 16, w1 = ~w0,
//                 w2 = CRC-32 of (w0, key, value), key and value bytes padded
//                 with 0xFF to a word, then a commit word 0x00000000.
// Exactly one sealed page is authoritative (the highest generation). Writes
// append to it; when it is full, the live entries are copied to the next page
// of the ring, that page is sealed, and only then is the old page erased.
// Every word is programmed at most once between erases.

#include <array>
#include <cstddef>
#include <cstdint>

namespace opentrail::wio_l1::storage {

inline constexpr std::uint32_t kPageBytes = 4096;
inline constexpr std::uint32_t kWordBytes = 4;
// The seven pages below Seeed's bootloader (0xF4000) that the nRF52 core
// reserves as application data, outside the linked image (FLASH ends 0xED000).
inline constexpr std::uint32_t kRegionStart = 0xED000;
inline constexpr std::uint32_t kRegionPages = 7;
inline constexpr std::uint32_t kRegionEnd = kRegionStart + kRegionPages * kPageBytes;
static_assert(kRegionEnd == 0xF4000, "region must end at the bootloader start");

inline constexpr std::size_t kMaxKeyBytes = 47;      // partition/namespace/key, 15 each
inline constexpr std::size_t kMaxValueBytes = 512;
inline constexpr std::size_t kMaxLiveBytes = 2048;   // sum of live entry footprints
inline constexpr std::uint32_t kPageHeaderBytes = 16;
inline constexpr std::uint32_t kEntryOverheadBytes = 16;  // w0, w1, crc, commit
inline constexpr std::uint32_t kPageMagic = 0x314A5457U;   // "WTJ1"

[[nodiscard]] constexpr std::uint32_t entry_footprint(std::size_t key_bytes, std::size_t value_bytes)
{
    return kEntryOverheadBytes +
           static_cast<std::uint32_t>((key_bytes + value_bytes + kWordBytes - 1) / kWordBytes * kWordBytes);
}

// Smallest entry is 20 bytes, so at most 102 live keys fit the live limit.
inline constexpr std::size_t kMaxLiveKeys = kMaxLiveBytes / entry_footprint(1, 0);
static_assert(kMaxLiveKeys == 102);

// The live set plus the largest new entry must always fit one fresh page.
static_assert(kPageHeaderBytes + kMaxLiveBytes + entry_footprint(kMaxKeyBytes, kMaxValueBytes) <= kPageBytes);

enum class FlashResult : std::uint8_t {
    ok = 0,
    refused,  // nothing was changed (for example the SoftDevice owns the flash)
    failed,   // the operation may have changed flash
};

// Board flash seen as kPageBytes pages, offsets relative to the region start.
// program_word() follows the nRF52840 rules: word aligned, bits only go 1 -> 0,
// at most two writes per word between erases (this journal uses one).
class FlashPort {
public:
    virtual ~FlashPort() = default;
    [[nodiscard]] virtual std::uint32_t page_count() const = 0;
    [[nodiscard]] virtual FlashResult read(std::uint32_t offset, std::uint8_t* out, std::size_t size) = 0;
    [[nodiscard]] virtual FlashResult erase_page(std::uint32_t page) = 0;
    [[nodiscard]] virtual FlashResult program_word(std::uint32_t offset, std::uint32_t word) = 0;
};

enum class JournalStatus : std::uint8_t {
    ok = 0,
    not_found,
    invalid_argument,
    no_space,    // refused before any change: the live set would exceed kMaxLiveBytes
    not_ready,   // not opened, foreign region, read-only, or the flash refused
    uncertain,   // flash may have changed; the journal latches closed until reopened
};

enum class RegionState : std::uint8_t {
    unread = 0,
    blank,        // erased (or an unfinished format): safe to format
    journal,      // a sealed journal page exists
    foreign,      // other content and no journal: never formatted automatically
    unreadable,
};

struct RegionReport {
    RegionState state{RegionState::unread};
    std::uint32_t generation{0};
    std::uint32_t authoritative_page{0};
    std::uint32_t live_keys{0};
    std::uint32_t live_bytes{0};
    std::uint32_t free_bytes{0};
    std::uint32_t stale_pages{0};   // non-erased pages that are not authoritative
    bool torn_tail{false};          // an interrupted entry header ends the log
};

// Whether an older value of a key may stay in flash after it is replaced or
// erased. keep: until the page next compacts (like NVS). scrub: the write
// compacts at once, so the page that held the old value is erased before ok.
enum class Retention : std::uint8_t {
    keep = 0,
    scrub,
};

// Overwrites memory in a way the compiler may not drop.
void secure_wipe(void* data, std::size_t size);

// Wipes a buffer when the enclosing scope ends, on every return path.
class ScopedWipe {
public:
    ScopedWipe(void* data, std::size_t size) : data_(data), size_(size) {}
    ~ScopedWipe() { secure_wipe(data_, size_); }
    ScopedWipe(const ScopedWipe&) = delete;
    ScopedWipe& operator=(const ScopedWipe&) = delete;

private:
    void* data_;
    std::size_t size_;
};

[[nodiscard]] const char* region_state_name(RegionState state);
[[nodiscard]] const char* journal_status_name(JournalStatus status);
[[nodiscard]] std::uint32_t crc32(const std::uint8_t* data, std::size_t size, std::uint32_t crc = 0);

class FlashJournal {
public:
    explicit FlashJournal(FlashPort& flash);
    ~FlashJournal();
    FlashJournal(const FlashJournal&) = delete;
    FlashJournal& operator=(const FlashJournal&) = delete;

    // Reads only: classifies the region and, for a journal, opens it for reads.
    [[nodiscard]] RegionReport open_read_only();
    // Opens for reads and writes: formats a blank region, erases stale pages
    // left by an interrupted compaction. A foreign region stays closed.
    [[nodiscard]] RegionReport open_read_write();
    // Erases every page. Only for an owner-approved first provision or
    // factory reset; nothing in the radio-off image calls it.
    [[nodiscard]] JournalStatus erase_region();

    [[nodiscard]] JournalStatus read(const char* key, std::uint8_t* out, std::size_t capacity,
                                     std::size_t& actual_size);
    [[nodiscard]] JournalStatus contains(const char* key);
    // Durable on ok: programmed and read back. Replaces the key's value.
    [[nodiscard]] JournalStatus write(const char* key, const std::uint8_t* data, std::size_t size,
                                      Retention retention = Retention::keep);
    // Durable on ok. not_found when the key holds no value (nothing written).
    [[nodiscard]] JournalStatus erase(const char* key, Retention retention = Retention::keep);

    [[nodiscard]] RegionReport report() const { return report_; }
    [[nodiscard]] bool writable() const { return open_ && writable_ && !faulted_; }
    // Test hook: no key or value bytes are left in the journal's buffer.
    [[nodiscard]] bool scratch_clear() const;

    [[nodiscard]] static bool valid_key(const char* key, std::size_t& length);

private:
    struct Entry {
        bool valid{false};
        bool tombstone{false};
        std::uint32_t offset{0};      // of w0, relative to the region start
        std::uint8_t key_bytes{0};
        std::uint16_t value_bytes{0};
    };
    // One live key of the authoritative page: where its newest entry is.
    struct Live {
        std::uint16_t offset{0};      // within the page
        std::uint8_t key_bytes{0};
        std::uint16_t value_bytes{0};
    };
    struct PageScan {
        bool torn{false};
        std::uint32_t end{0};         // first free offset, relative to the region start
    };

    // unsealed: our header, complete or cut short while being programmed or
    // erased (see classify_page); other: data that is not ours.
    enum class PageKind : std::uint8_t { erased, sealed, unsealed, other, unreadable };
    struct PageInfo {
        PageKind kind{PageKind::other};
        std::uint32_t generation{0};
    };

    [[nodiscard]] PageInfo classify_page(std::uint32_t page);
    [[nodiscard]] RegionReport classify();
    [[nodiscard]] bool read_word(std::uint32_t offset, std::uint32_t& word);
    [[nodiscard]] bool page_erased(std::uint32_t page, bool& erased);
    // True when everything after the page header is valid entries followed
    // only by erased bytes: the body an unfinished page of ours can have.
    [[nodiscard]] bool page_body_is_entries(std::uint32_t page);
    // Reads the entry at offset; on a valid entry scratch_ holds key and value.
    [[nodiscard]] bool parse_entry(std::uint32_t offset, std::uint32_t page_end, Entry& entry, bool& torn_header);
    // One pass over the page: rebuilds the live index and finds the log end.
    [[nodiscard]] bool build_index(std::uint32_t page, PageScan& scan);
    // 1 when the live key equals key, 0 when not, -1 on a read failure.
    [[nodiscard]] int live_key_equals(const Live& live, const char* key, std::size_t key_length);
    // Index of the live key, live_count_ when absent, or -1 on a read failure.
    [[nodiscard]] int find_live(const char* key, std::size_t key_length);
    [[nodiscard]] std::uint32_t live_bytes_except(int skip) const;
    void index_set(int at, const Live& live);
    void index_remove(int at);
    // Appends one entry whose key and value bytes are in scratch_.
    [[nodiscard]] JournalStatus append(std::uint32_t at, std::size_t key_bytes, std::size_t value_bytes,
                                       bool tombstone, std::uint32_t& next);
    [[nodiscard]] JournalStatus mutate(const char* key, const std::uint8_t* value, std::size_t size, bool tombstone,
                                       Retention retention);
    void wipe_scratch();
    [[nodiscard]] JournalStatus compact();
    [[nodiscard]] JournalStatus format_fresh();
    [[nodiscard]] JournalStatus erase_stale_pages();
    [[nodiscard]] JournalStatus program(std::uint32_t offset, std::uint32_t word);
    [[nodiscard]] JournalStatus write_page_header(std::uint32_t page, std::uint32_t generation);
    [[nodiscard]] JournalStatus fail_uncertain();
    void refresh_report();

    FlashPort& flash_;
    RegionReport report_{};
    bool open_{false};
    bool writable_{false};
    bool faulted_{false};
    bool page_full_{false};
    std::uint32_t page_{0};
    std::uint32_t generation_{0};
    std::uint32_t end_{0};             // first free offset in the authoritative page
    std::array<Live, kMaxLiveKeys> live_{};
    int live_count_{0};
    std::array<std::uint8_t, kMaxKeyBytes + kMaxValueBytes> scratch_{};
};

}  // namespace opentrail::wio_l1::storage
