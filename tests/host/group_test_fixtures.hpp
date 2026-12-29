#pragma once
// Shared host fixtures for the F8 member message tests: an in-memory KV
// backend with fault injection and a radio that keeps what was sent.

#include <array>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <map>
#include <string>
#include <vector>

#include "opentrail/persistent_storage_kv.hpp"
#include "opentrail/radio_transport.hpp"

namespace group_test {

inline void expect(bool condition, const char* detail) {
    if (!condition) {
        std::cerr << "FAIL " << detail << '\n';
        std::exit(1);
    }
}

// Blob store keyed by namespace and key. Writes are staged until commit, as
// on the board; a failing step leaves the committed bytes unchanged.
class MemoryKv final : public opentrail::persistence::PersistentKvBackend {
public:
    using Error = opentrail::persistence::PersistentKvBackendError;
    std::map<std::string, std::vector<std::uint8_t>> committed;
    std::map<std::string, std::vector<std::uint8_t>> staged;
    unsigned writes{0}, commits{0};
    std::map<std::string, unsigned> reads;  // per space, tried reads included
    bool fail_writes{false}, fail_reads{false};
    unsigned fail_after_writes{~0U};
    std::string lose_commit_answer;  // commits to this space land, but report a failure

    static std::string name(const char* space, const char* key) { return std::string(space) + "/" + key; }

    Error read_blob(const char*, const char* space, const char* key, std::uint8_t* out, std::size_t capacity,
                    std::size_t& actual) override {
        ++reads[space];
        if (fail_reads) return Error::io_failure;
        const auto found = committed.find(name(space, key));
        if (found == committed.end()) return Error::not_found;
        actual = found->second.size();
        if (capacity < actual) return Error::invalid_argument;
        std::memcpy(out, found->second.data(), actual);
        return Error::none;
    }
    Error write_blob(const char*, const char* space, const char* key, const std::uint8_t* in,
                     std::size_t size) override {
        if (fail_writes || writes >= fail_after_writes) return Error::io_failure;
        ++writes;
        staged[name(space, key)] = std::vector<std::uint8_t>(in, in + size);
        return Error::none;
    }
    Error erase_key(const char*, const char* space, const char* key) override {
        committed.erase(name(space, key));
        return Error::none;
    }
    Error commit(const char*, const char* space) override {
        if (fail_writes) return Error::io_failure;
        ++commits;
        const std::string prefix = std::string(space) + "/";
        for (auto it = staged.begin(); it != staged.end();) {
            if (it->first.compare(0, prefix.size(), prefix) == 0) {
                committed[it->first] = it->second;
                it = staged.erase(it);
            } else {
                ++it;
            }
        }
        return space == lose_commit_answer ? Error::io_failure : Error::none;
    }
    std::size_t count(const char* space) const {
        std::size_t n = 0;
        const std::string prefix = std::string(space) + "/";
        for (const auto& entry : committed) n += entry.first.compare(0, prefix.size(), prefix) == 0;
        return n;
    }
};

// Keeps every accepted frame; `busy` refuses as a full queue would.
class Air final : public opentrail::radio::RadioTransport {
public:
    std::vector<std::vector<std::uint8_t>> sent;
    bool busy{false};
    // Called for each accepted frame, as the board's radio tells its owner.
    void (*on_send)(void*, const std::uint8_t*, std::size_t){nullptr};
    void* on_send_context{nullptr};

    std::size_t mtu() const override { return 255; }
    opentrail::radio::TransportStatus status() const override {
        opentrail::radio::TransportStatus s{};
        s.state = opentrail::radio::RadioState::idle;
        s.mtu_bytes = 255;
        return s;
    }
    opentrail::radio::SendResult send(opentrail::radio::ByteView frame, std::uint64_t) override {
        if (busy) return {opentrail::radio::RadioError::busy, 0};
        sent.emplace_back(frame.data, frame.data + frame.size);
        if (on_send) on_send(on_send_context, frame.data, frame.size);
        return {opentrail::radio::RadioError::none, frame.size};
    }
    opentrail::radio::ReceiveResult receive(opentrail::radio::MutableByteView) override { return {}; }
    void service(std::uint64_t) override {}
    std::vector<std::vector<std::uint8_t>> take() {
        auto out = std::move(sent);
        sent.clear();
        return out;
    }
};

}  // namespace group_test
