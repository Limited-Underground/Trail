#include "opentrail/server_direct_areas.hpp"

#include <array>
#include <cstring>

namespace opentrail::delivery {
namespace {

using KvError = persistence::PersistentKvBackendError;
constexpr auto& kPartition = persistence::kPersistentKvPartitionLabel;

static_assert(kServerDirectInbox.record_bytes <= kServerDirectMostRecordBytes &&
              kServerDirectOutbox.record_bytes <= kServerDirectMostRecordBytes &&
              kServerDirectState.record_bytes <= kServerDirectMostRecordBytes);

std::uint32_t crc32(const std::uint8_t* data, std::size_t size) {
    std::uint32_t crc = 0xFFFFFFFFU;
    for (std::size_t i = 0; i < size; ++i) {
        crc ^= data[i];
        for (int bit = 0; bit < 8; ++bit) crc = (crc >> 1) ^ (0xEDB88320U & (0U - (crc & 1U)));
    }
    return ~crc;
}

void put_be(std::uint8_t* out, std::size_t size, std::uint64_t value) {
    for (std::size_t i = size; i > 0; --i) {
        out[i - 1] = static_cast<std::uint8_t>(value);
        value >>= 8U;
    }
}

std::uint64_t get_be(const std::uint8_t* in, std::size_t size) {
    std::uint64_t value = 0;
    for (std::size_t i = 0; i < size; ++i) value = (value << 8U) | in[i];
    return value;
}

}  // namespace

void server_direct_key(const ServerDirectArea& area, std::size_t index, ServerDirectKey& key) {
    key[0] = area.letter;
    key[1] = static_cast<char>('0' + index / 10 % 10);
    key[2] = static_cast<char>('0' + index % 10);
    key[3] = '\0';
}

std::size_t server_direct_key_index(const ServerDirectArea& area, const char* key) {
    if (key == nullptr || key[0] != area.letter || std::strlen(key) != 3) return area.records;
    const auto tens = static_cast<unsigned>(key[1] - '0'), ones = static_cast<unsigned>(key[2] - '0');
    if (tens > 9 || ones > 9) return area.records;
    const std::size_t index = tens * 10 + ones;
    return index < area.records ? index : area.records;
}

void server_direct_seal(const ServerDirectArea& area, std::uint8_t version, std::uint64_t group, std::uint8_t* record) {
    record[0] = 'O';
    record[1] = 'T';
    record[2] = static_cast<std::uint8_t>(area.letter);
    record[kServerDirectVersionAt] = version;
    put_be(record + kServerDirectGroupAt, 8, group);
    const auto end = area.record_bytes - kServerDirectCrcBytes;
    put_be(record + end, kServerDirectCrcBytes, crc32(record, end));
}

bool server_direct_check(const ServerDirectArea& area, const std::uint8_t* record, std::size_t size,
                         std::uint64_t& group) {
    group = 0;
    if (record == nullptr || size != area.record_bytes || record[0] != 'O' || record[1] != 'T' ||
        record[2] != static_cast<std::uint8_t>(area.letter))
        return false;
    const auto end = area.record_bytes - kServerDirectCrcBytes;
    if (get_be(record + end, kServerDirectCrcBytes) != crc32(record, end)) return false;
    group = get_be(record + kServerDirectGroupAt, 8);
    return true;
}

bool forget_server_direct(persistence::PersistentKvBackend& backend, const ServerDirectArea& area,
                          std::uint64_t group) {
    if (group == 0) return false;
    std::array<std::uint8_t, kServerDirectMostRecordBytes> record{};
    bool gone = true;
    for (std::size_t i = 0; gone && i < area.records; ++i) {
        ServerDirectKey key{};
        server_direct_key(area, i, key);
        std::size_t size = 0;
        const auto read = backend.read_blob(kPartition, area.name, key, record.data(), record.size(), size);
        if (read == KvError::not_found) continue;
        std::uint64_t owner = 0;
        if (read != KvError::none) {
            gone = false;
        } else if (!server_direct_check(area, record.data(), size, owner) || owner == group) {
            gone = backend.erase_key(kPartition, area.name, key) == KvError::none &&
                   backend.commit(kPartition, area.name) == KvError::none &&
                   backend.read_blob(kPartition, area.name, key, record.data(), record.size(), size) ==
                       KvError::not_found;
        }
    }
    volatile auto* wipe = record.data();
    for (std::size_t i = 0; i < record.size(); ++i) wipe[i] = 0;
    return gone;
}

}  // namespace opentrail::delivery
