#include "wio_l1_journal_kv.hpp"

#include <cstring>

namespace opentrail::wio_l1::storage {
namespace {

using persistence::PersistentKvBackendError;

bool valid_name(const char* name, std::size_t& length)
{
    length = 0;
    if (name == nullptr) {
        return false;
    }
    while (name[length] != '\0') {
        const char c = name[length];
        if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_') || length >= kMaxNameBytes) {
            return false;
        }
        ++length;
    }
    return length > 0;
}

bool copy_name(const char* name, std::array<char, kMaxNameBytes + 1>& out)
{
    std::size_t length = 0;
    if (!valid_name(name, length)) {
        return false;
    }
    out.fill('\0');
    std::memcpy(out.data(), name, length);
    return true;
}

PersistentKvBackendError map_status(JournalStatus status)
{
    switch (status) {
    case JournalStatus::ok:
        return PersistentKvBackendError::none;
    case JournalStatus::not_found:
        return PersistentKvBackendError::not_found;
    case JournalStatus::invalid_argument:
        return PersistentKvBackendError::invalid_argument;
    case JournalStatus::no_space:
    case JournalStatus::not_ready:
    case JournalStatus::uncertain:
        break;
    }
    return PersistentKvBackendError::io_failure;
}

}  // namespace

bool scrubbed_namespace(const char* namespace_name)
{
    if (namespace_name == nullptr) {
        return false;
    }
    for (const char* name : kScrubbedNamespaces) {
        if (std::strcmp(name, namespace_name) == 0) {
            return true;
        }
    }
    return false;
}

JournalKvBackend::JournalKvBackend(FlashJournal& journal) : journal_(journal) {}

JournalKvBackend::~JournalKvBackend()
{
    clear_pending();
}

void JournalKvBackend::clear_pending()
{
    pending_ = Pending::none;
    secure_wipe(pending_key_.data(), pending_key_.size());
    secure_wipe(pending_partition_.data(), pending_partition_.size());
    secure_wipe(pending_namespace_.data(), pending_namespace_.size());
    secure_wipe(pending_value_.data(), pending_value_.size());
    secure_wipe(&pending_size_, sizeof(pending_size_));
}

bool JournalKvBackend::pending_clear() const
{
    if (pending_ != Pending::none || pending_size_ != 0) {
        return false;
    }
    for (const auto byte : pending_value_) {
        if (byte != 0) {
            return false;
        }
    }
    for (const auto c : pending_key_) {
        if (c != '\0') {
            return false;
        }
    }
    return true;
}

bool JournalKvBackend::compose_key(const char* partition_label, const char* namespace_name, const char* key,
                                   std::array<char, kMaxKeyBytes + 1>& out)
{
    std::size_t lengths[3]{};
    const char* parts[3] = {partition_label, namespace_name, key};
    for (int index = 0; index < 3; ++index) {
        if (!valid_name(parts[index], lengths[index])) {
            return false;
        }
    }
    out.fill('\0');
    std::size_t at = 0;
    for (int index = 0; index < 3; ++index) {
        if (index != 0) {
            out[at++] = '/';
        }
        std::memcpy(out.data() + at, parts[index], lengths[index]);
        at += lengths[index];
    }
    return true;
}

PersistentKvBackendError JournalKvBackend::read_blob(const char* partition_label, const char* namespace_name,
                                                     const char* key, std::uint8_t* output, std::size_t capacity,
                                                     std::size_t& actual_size)
{
    actual_size = 0;
    std::array<char, kMaxKeyBytes + 1> full{};
    const ScopedWipe wipe_full(full.data(), full.size());
    if (!compose_key(partition_label, namespace_name, key, full) || (output == nullptr && capacity != 0)) {
        return PersistentKvBackendError::invalid_argument;
    }
    // Reads see durable values only; a staged mutation is not visible.
    return map_status(journal_.read(full.data(), output, capacity, actual_size));
}

PersistentKvBackendError JournalKvBackend::write_blob(const char* partition_label, const char* namespace_name,
                                                      const char* key, const std::uint8_t* data, std::size_t size)
{
    std::array<char, kMaxKeyBytes + 1> full{};
    const ScopedWipe wipe_full(full.data(), full.size());
    if (pending_ != Pending::none || !compose_key(partition_label, namespace_name, key, full) ||
        size > kMaxValueBytes || (data == nullptr && size != 0)) {
        return PersistentKvBackendError::invalid_argument;
    }
    static_cast<void>(copy_name(partition_label, pending_partition_));
    static_cast<void>(copy_name(namespace_name, pending_namespace_));
    pending_key_ = full;
    if (size != 0) {
        std::memcpy(pending_value_.data(), data, size);
    }
    pending_size_ = size;
    pending_ = Pending::write;
    return PersistentKvBackendError::none;
}

PersistentKvBackendError JournalKvBackend::erase_key(const char* partition_label, const char* namespace_name,
                                                     const char* key)
{
    std::array<char, kMaxKeyBytes + 1> full{};
    const ScopedWipe wipe_full(full.data(), full.size());
    if (pending_ != Pending::none || !compose_key(partition_label, namespace_name, key, full)) {
        return PersistentKvBackendError::invalid_argument;
    }
    const auto present = journal_.contains(full.data());
    if (present != JournalStatus::ok) {
        return map_status(present);
    }
    static_cast<void>(copy_name(partition_label, pending_partition_));
    static_cast<void>(copy_name(namespace_name, pending_namespace_));
    pending_key_ = full;
    pending_size_ = 0;
    pending_ = Pending::erase;
    return PersistentKvBackendError::none;
}

PersistentKvBackendError JournalKvBackend::commit(const char* partition_label, const char* namespace_name)
{
    std::array<char, kMaxNameBytes + 1> partition{};
    std::array<char, kMaxNameBytes + 1> name_space{};
    const ScopedWipe wipe_partition(partition.data(), partition.size());
    const ScopedWipe wipe_namespace(name_space.data(), name_space.size());
    if (!copy_name(partition_label, partition) || !copy_name(namespace_name, name_space)) {
        return PersistentKvBackendError::invalid_argument;
    }
    if (pending_ == Pending::none) {
        return PersistentKvBackendError::none;
    }
    const auto kind = pending_;
    // The staged copy is wiped on every way out of this commit.
    struct Wipe {
        JournalKvBackend& backend;
        ~Wipe() { backend.clear_pending(); }
    } const wipe{*this};
    if (partition != pending_partition_ || name_space != pending_namespace_) {
        // A commit for another namespace never applies this one's mutation.
        return PersistentKvBackendError::invalid_argument;
    }
    const auto retention = scrubbed_namespace(pending_namespace_.data()) ? Retention::scrub : Retention::keep;
    const auto status = kind == Pending::write
                            ? journal_.write(pending_key_.data(), pending_value_.data(), pending_size_, retention)
                            : journal_.erase(pending_key_.data(), retention);
    if (kind == Pending::erase && status == JournalStatus::not_found) {
        return PersistentKvBackendError::none;  // already absent: the wanted state holds
    }
    return map_status(status);
}

}  // namespace opentrail::wio_l1::storage
