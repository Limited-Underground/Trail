#pragma once

#include "board_messaging_runtime.hpp"
#include "companion_nimble_gatt.hpp"
#include "companion_phone_text_gatt.hpp"

#include <array>

#include "esp_log.h"

namespace opentrail::target::heltec_v4_bench {

class BoardPhoneTextBackend final : public CompanionPhoneTextBackend,
                                    private companion::PhoneTextTrial::Port {
    using Trial = companion::PhoneTextTrial;

public:
    explicit BoardPhoneTextBackend(BoardMessagingRuntime& board) : board_(board), trial_(*this) {}

    std::size_t command(const companion::DeviceNameContext& link, radio::ByteView input,
                        radio::MutableByteView output, std::uint64_t now_ms) override {
        if constexpr (phone_text_gatt::target_payload == phone_text_gatt::Payload::quick_status) {
            std::array<std::uint8_t, phone_text_gatt::authority_query_bytes> carrier{};
            if (!phone_text_gatt::normalize_quick_status_command(input, {carrier.data(), carrier.size()})) return 0;
            const auto size = trial_.command(link, {carrier.data(), input.size}, {output.data, output.size}, now_ms);
            if (!phone_text_gatt::mark_quick_status_output({output.data, size})) return 0;
            log_outcome({output.data, size});
            return size;
        }
        const auto size = trial_.command(link, {input.data, input.size}, {output.data, output.size}, now_ms);
        log_outcome({output.data, size});
        return size;
    }
    std::size_t next_event(const companion::DeviceNameContext& link, radio::MutableByteView output,
                           std::uint64_t now_ms) override {
        const auto size = trial_.next_event(link, {output.data, output.size}, now_ms);
        if constexpr (phone_text_gatt::target_payload == phone_text_gatt::Payload::quick_status) {
            return phone_text_gatt::mark_quick_status_output({output.data, size}) ? size : 0;
        }
        return size;
    }
    void retire(const companion::DeviceNameContext& link) override { trial_.retire(link); }

private:
    // I-257: one line per phone send, so a bench log shows whether the phone got "refused"
    // (disposition 2), which the app shows as "Your device refused to send it.". The trial
    // admits one send per board arm; a second send in the same arm is refused.
    static void log_outcome(radio::ByteView output) {
        const auto outcome = phone_text_gatt::send_outcome(output);
        if (!outcome.valid) return;
        ESP_LOGI("phone_text", "phone send answered exchange=%lu disposition=%u reason=%u",
                 static_cast<unsigned long>(outcome.exchange), static_cast<unsigned>(outcome.disposition),
                 static_cast<unsigned>(outcome.reason));
    }

    bool owner_current(const companion::DeviceNameContext& link) override {
        return companion_phone_text_link_current(link);
    }
    bool observe(std::uint64_t now_ms, Trial::Pair& out) override {
        return board_.observe_phone_text_pair(now_ms, out);
    }
    Trial::Submission submit(const companion::DeviceNameContext& link, std::uint64_t lease,
                             Trial::View text, std::uint64_t now_ms, std::uint64_t proof_deadline) override {
        return board_.submit_phone_text(link, lease, text, now_ms, proof_deadline);
    }
    Trial::Progress outgoing(std::uint64_t lease) override { return board_.phone_text_outgoing(lease); }
    Trial::Inbound incoming(std::uint64_t lease) override { return board_.phone_text_incoming(lease); }

    BoardMessagingRuntime& board_;
    Trial trial_;
};

} // namespace opentrail::target::heltec_v4_bench
