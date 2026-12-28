#pragma once

// The storage areas of direct messages between a server's board and one member
// (docs/security/SERVER_DIRECT_MESSAGES_V1.md, OT-0708). Every build knows
// them, with that feature or without: a board refuses its whole group and chat
// storage when it finds an area it does not know, so without this a board that
// had used the feature could not go back to a build without it.
//
// FIXED from the first build that carries this file: the names, the keys,
// their number, the record sizes and the bytes named below. A build without
// the feature uses only those: it writes nothing here and erases the records
// of a group with the group, so that no private text stays behind.
//
// Every record, big-endian:
//   0   3  "OT" and the area's letter
//   3   1  layout version (an older build does not read it)
//   4   8  group ID; 0 for the board's own record, which no group takes along
//   12  .  the feature's own fields
//   -4  4  CRC-32 of everything before it
//
// The caller serializes every call; nothing here is thread safe.

#include <cstddef>
#include <cstdint>

#include "opentrail/persistent_storage_kv.hpp"

namespace opentrail::delivery {

struct ServerDirectArea {
    const char* name;
    char letter;  // in the record, and the first character of each key
    std::size_t records;
    std::size_t record_bytes;
};

// Received private texts not collected yet: i00 to i15.
inline constexpr ServerDirectArea kServerDirectInbox{"ot_group_din", 'i', 16, 160};
// Sent private texts: o00 to o15.
inline constexpr ServerDirectArea kServerDirectOutbox{"ot_group_dout", 'o', 16, 160};
// One state record per administrator pair, s00 to s19, and the board's own
// record, s20, at the same size: an area has one record size.
inline constexpr ServerDirectArea kServerDirectState{"ot_group_dst", 's', 21, 96};
inline constexpr const ServerDirectArea* kServerDirectAreas[] = {&kServerDirectInbox, &kServerDirectOutbox,
                                                                 &kServerDirectState};

inline constexpr std::size_t kServerDirectVersionAt = 3;
inline constexpr std::size_t kServerDirectGroupAt = 4;
inline constexpr std::size_t kServerDirectFieldsAt = 12;
inline constexpr std::size_t kServerDirectCrcBytes = 4;
inline constexpr std::size_t kServerDirectMostRecordBytes = 160;

using ServerDirectKey = char[4];
// The key of record `index`, for index below 100.
void server_direct_key(const ServerDirectArea& area, std::size_t index, ServerDirectKey& key);
// The index of `key` in the area, or area.records when it is not one of its keys.
[[nodiscard]] std::size_t server_direct_key_index(const ServerDirectArea& area, const char* key);

// Fills in the fixed bytes of a record of area.record_bytes, the CRC last.
void server_direct_seal(const ServerDirectArea& area, std::uint8_t version, std::uint64_t group, std::uint8_t* record);
// False for a record that is damaged or not of this area.
[[nodiscard]] bool server_direct_check(const ServerDirectArea& area, const std::uint8_t* record, std::size_t size,
                                       std::uint64_t& group);

// Erases every record of that group in one area, and every damaged one: it can
// not be told whose it was, and nothing can read it. Reads each key back
// absent. False when the storage failed; calling it again goes on.
[[nodiscard]] bool forget_server_direct(persistence::PersistentKvBackend& backend, const ServerDirectArea& area,
                                        std::uint64_t group);

}  // namespace opentrail::delivery
