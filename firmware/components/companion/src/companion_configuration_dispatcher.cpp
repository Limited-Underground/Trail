#include "opentrail/companion_configuration_dispatcher.hpp"
#include "opentrail/companion_semantics.hpp"
#include "opentrail/companion_confirmation_codec.hpp"
#include <algorithm>

namespace opentrail::companion {
namespace {
bool epoch(const DeviceNameContext& c) { return c.device && c.runtime && c.owner && c.owner_generation; }
bool session(const DeviceNameContext& c) { return epoch(c) && c.transport_generation && c.controller && c.session_nonce; }
bool same_epoch(const DeviceNameContext& a,const DeviceNameContext& b) {
    return a.device==b.device && a.runtime==b.runtime && a.owner==b.owner && a.owner_generation==b.owner_generation;
}
time::OledTimeContext time_context(const DeviceNameContext& c) {
    return {c.device,c.runtime,c.owner,c.owner_generation,c.transport_generation,c.controller,c.session_nonce};
}
bool group_result_matches(const GroupConfigurationCommand& command, const GroupConfigurationResult& result) {
    if (result.operation != command.operation) return false;
    if (result.status != GroupConfigurationStatus::ok) return true;
    if (command.operation == GroupConfigurationOperation::stop_trust ||
        command.operation == GroupConfigurationOperation::leave_group ||
        command.operation == GroupConfigurationOperation::forget_group ||
        command.operation == GroupConfigurationOperation::invite) return result.scope == command.scope;
    // End Group returns the ended roster's scope: same group, new digest.
    if (command.operation == GroupConfigurationOperation::end_group)
        return result.scope.admin == command.scope.admin && result.scope.group_id == command.scope.group_id;
    if (command.operation == GroupConfigurationOperation::read_invite)
        return result.invite.invite_id == command.invite.invite_id && result.invite.offset == command.invite.offset;
    if (command.operation == GroupConfigurationOperation::join)
        return result.invite.offset == command.invite.offset &&
            result.invite.total_bytes == command.invite.total_bytes;
    // F8 member messages: the answer names the same group (and number), or a
    // text newer than the phone's last serial.
    if (command.operation == GroupConfigurationOperation::send_group_text)
        return result.delivery.group_id == command.text.group_id;
    if (command.operation == GroupConfigurationOperation::group_delivery)
        return result.delivery.group_id == command.text.group_id && result.delivery.number == command.text.number;
    if (command.operation == GroupConfigurationOperation::read_group_messages)
        return result.message.serial > command.text.after;
    // I-212: the same group and index.
    if (command.operation == GroupConfigurationOperation::read_group_locations)
        return result.location.group_id == command.text.group_id && result.location.index == command.text.after;
    // I-159: the same group (and member).
    if (command.operation == GroupConfigurationOperation::accept_member)
        return result.pairs.group_id == command.text.group_id && result.pairs.entries[0].member == command.text.member;
    if (command.operation == GroupConfigurationOperation::group_pairs ||
        command.operation == GroupConfigurationOperation::group_coming ||
        command.operation == GroupConfigurationOperation::group_admin)
        return result.pairs.group_id == command.text.group_id;
    if (command.operation != GroupConfigurationOperation::read_roster) return true;
    const auto& read = command.read;
    const auto& fragment = result.fragment;
    return fragment.slot == read.slot && fragment.offset == read.offset &&
        (read.offset == 0 || (fragment.state == read.state && result.scope == command.scope));
}
bool direct_result_matches(const DirectConfigurationCommand& command, const DirectConfigurationResult& result) {
    if (result.operation != command.operation) return false;
    if (result.status != DirectConfigurationStatus::ok) return true;
    if (command.operation == DirectConfigurationOperation::read ||
        command.operation == DirectConfigurationOperation::read_blocked) return result.slot == command.slot;
    if (command.operation == DirectConfigurationOperation::received)
        return result.text.slot == command.text.slot && result.text.generation == command.text.generation;
    if (command.operation == DirectConfigurationOperation::delivery)
        return result.text.slot == command.text.slot && result.text.generation == command.text.generation &&
               result.text.message_id == command.text.message_id;
    // Requirement 7: the position of exactly the conversation the phone named.
    if (command.operation == DirectConfigurationOperation::location)
        return result.location.slot == command.text.slot && result.location.generation == command.text.generation;
    return true;
}
ConfigurationDispatchResult status(ConfigurationDispatchCode code) { ConfigurationDispatchResult r{}; r.code=code; return r; }
std::uint8_t time_code(time::OledTimeCode c) {
    using C=time::OledTimeCode;
    switch(c) {
    case C::accepted:return 0;
    case C::unauthorized:case C::wrong_context:case C::stale_lifecycle:return 1;
    case C::busy:return 2;
    case C::no_pending:case C::wrong_challenge:case C::expired:return 3;
    case C::invalid_sample:return 4;
    case C::conflicting_duplicate:return 5;
    case C::exhausted:return 6;
    case C::contained:return 7;
    }
    return 8;
}
}
ConfigurationDispatcher::ConfigurationDispatcher(DeviceNameAuthoritySource& s,DeviceNamePersistence& p,ConfigurationBaseHandler& b,
    RegionPersistence* region,std::uint8_t selected_minor,ConfigurationConfirmationBackend* confirmation,PublicProfilePersistence* public_profile,
    ConfigurationGroupBackend* group, ConfigurationLocationBackend* location, ConfigurationDirectBackend* direct)
    : source_(s),base_(b),confirmation_(confirmation),group_(group),location_(location),direct_(direct),
      name_source_(*this),time_source_(*this),name_owner_(name_source_,p),
      selected_minor_(selected_minor),time_owner_(time_source_) {
    confirmed_name_.kind=DeviceNameKind::snapshot;
    if(region) region_owner_.emplace(name_source_,*region);
    if(public_profile) public_profile_owner_.emplace(name_source_,*public_profile);
    contained_=(selected_minor!=2 && selected_minor!=3 && selected_minor!=kPublicProfileMinor && selected_minor!=kConfirmationEvaluationMinor) ||
        ((selected_minor==3 || selected_minor==kPublicProfileMinor || selected_minor==kConfirmationEvaluationMinor) && !region) ||
        (selected_minor==kConfirmationEvaluationMinor && !confirmation) ||
        (selected_minor!=kConfirmationEvaluationMinor && confirmation) ||
        (selected_minor==kPublicProfileMinor && !public_profile);
}
bool ConfigurationDispatcher::refresh() {
    const auto next=source_.current();
    if(region_owner_ && ((observed_ && !same_epoch(next.context,authority_.context)) ||
        next.phase==DeviceNamePhase::revoked)) region_owner_->clear();
    if(public_profile_owner_ && ((observed_ && next.context!=authority_.context) || next.phase==DeviceNamePhase::revoked)) public_profile_owner_->clear();
    if(observed_ && next.now_ms<authority_.now_ms) contained_=true;
    const bool active=(next.phase==DeviceNamePhase::connected || next.phase==DeviceNamePhase::ready) && session(next.context);
    const bool old_active=(authority_.phase==DeviceNamePhase::connected || authority_.phase==DeviceNamePhase::ready) && session(authority_.context);
    if(old_active && (!active || next.context!=authority_.context) && block_!=Block::owner) {
        block_=Block::session; blocked_context_=authority_.context;
    }
    const bool valid_phase=next.phase==DeviceNamePhase::disconnected || next.phase==DeviceNamePhase::connected ||
        next.phase==DeviceNamePhase::ready || next.phase==DeviceNamePhase::revoked;
    if(valid_phase && epoch(next.context) &&
        ((next.phase!=DeviceNamePhase::ready && next.phase!=DeviceNamePhase::connected) || active)) {
        if(block_!=Block::none && !same_epoch(next.context,blocked_context_)) block_=Block::none;
        if(block_==Block::session && active && next.context!=blocked_context_) block_=Block::none;
        if(next.phase==DeviceNamePhase::revoked) { block_=Block::owner; blocked_context_=next.context; }
    }
    const bool allowed=!contained_ && active &&
        !(block_==Block::session && next.context==blocked_context_) &&
        !(block_==Block::owner && same_epoch(next.context,blocked_context_));
    if(!allowed || (observed_ && next.context!=authority_.context)) {
        ready_=false; pending_=false; holding_time_=false;
        parameters_exchange_=0;
        if (location_exchange_) request_.fill(0);
        // Preserve the last exchange fence even when a response cannot publish.
        if(request_bytes_!=0) { terminal_=true; cached_=status(ConfigurationDispatchCode::no_result); }
    }
    if (parameters_exchange_ != 0 &&
        (next.now_ms < parameters_admitted_ms_ ||
         next.now_ms - parameters_admitted_ms_ >= kConfigurationParametersLifetimeMs)) {
        parameters_exchange_=0;
    }
    authority_=next; observed_=true;
    if(holding_time_ && (next.now_ms<issued_ms_ || next.now_ms-issued_ms_>=time::OledTimeAdmissionOwner::challenge_lifetime_ms)) holding_time_=false;
    return allowed;
}
DeviceNameAuthority ConfigurationDispatcher::NameSource::current() noexcept {
    const bool allowed=owner_.refresh();
    auto a=owner_.authority_;
    if(allowed) a.phase=owner_.ready_ ? DeviceNamePhase::ready : DeviceNamePhase::connected;
    else if(a.phase!=DeviceNamePhase::disconnected && a.phase!=DeviceNamePhase::revoked) a.phase=DeviceNamePhase::unavailable;
    return a;
}
time::OledTimeAuthority ConfigurationDispatcher::TimeSource::current() noexcept {
    const auto a=owner_.name_source_.current();
    time::OledTimePhase phase=time::OledTimePhase::unavailable;
    switch(a.phase) {
    case DeviceNamePhase::connected:phase=time::OledTimePhase::connected;break;
    case DeviceNamePhase::ready:phase=time::OledTimePhase::ready;break;
    case DeviceNamePhase::disconnected:phase=time::OledTimePhase::disconnected;break;
    case DeviceNamePhase::revoked:phase=time::OledTimePhase::revoked;break;
    case DeviceNamePhase::unavailable:break;
    }
    return {phase,time_context(a.context)};
}
void ConfigurationDispatcher::observe() {
    const bool allowed = refresh();
    if (location_) location_->observe(allowed && ready_ ? &authority_.context : nullptr, authority_.now_ms);
    if(confirmation_) confirmation_->observe();
    (void)name_owner_.observe();
    (void)time_owner_.observe(authority_.now_ms);
}
time::OledClockReading ConfigurationDispatcher::clock() {
    observe();
    return time_owner_.observe(authority_.now_ms);
}
bool ConfigurationDispatcher::lifecycle(const DeviceNameContext& expected,DeviceNameLifecycle event) {
    (void)refresh();
    if(expected!=authority_.context || !session(expected)) return false;
    if(event!=DeviceNameLifecycle::disconnected && event!=DeviceNameLifecycle::revoked && event!=DeviceNameLifecycle::reset) return false;
    (void)name_owner_.lifecycle(expected,event);
    time::OledTimeLifecycle te=time::OledTimeLifecycle::disconnected;
    if(event==DeviceNameLifecycle::revoked) te=time::OledTimeLifecycle::revoked;
    if(event==DeviceNameLifecycle::reset) te=time::OledTimeLifecycle::reset;
    (void)time_owner_.lifecycle(time_context(expected),te,authority_.now_ms);
    if(event==DeviceNameLifecycle::disconnected) { if(block_!=Block::owner) block_=Block::session; }
    else block_=Block::owner;
    blocked_context_=expected; ready_=false; holding_time_=false; pending_=false;
    if (location_exchange_) request_.fill(0);
    if (location_) location_->observe(nullptr, authority_.now_ms);
    parameters_exchange_=0;
    terminal_=request_bytes_!=0; cached_=status(ConfigurationDispatchCode::no_result);
    if(event==DeviceNameLifecycle::reset) { confirmed_name_={}; confirmed_name_.kind=DeviceNameKind::snapshot; }
    if(region_owner_ && event!=DeviceNameLifecycle::disconnected) region_owner_->clear();
    return true;
}
ConfigurationDispatchResult ConfigurationDispatcher::submit(const DeviceNameContext& context,const std::uint8_t* bytes,
    std::size_t size,std::size_t capacity,std::optional<std::uint64_t> admitted_ms) {
    observe();
    if(contained_) return status(ConfigurationDispatchCode::contained);
    if(!refresh() || context!=authority_.context) return status(ConfigurationDispatchCode::unauthorized);
    if(capacity<kConfigurationRecordBytes) return status(ConfigurationDispatchCode::output_too_small);
    const auto decoded=decode_configuration_frame(bytes,size,selected_minor_);
    if(!decoded.decoded() || decoded.value.session_nonce!=context.session_nonce) return status(ConfigurationDispatchCode::rejected);
    const auto& frame=decoded.value;
    if(frame.kind!=1 && frame.kind!=2 && frame.kind!=4 && frame.kind!=5 &&
        !(frame.kind==6 && (selected_minor_==3 || selected_minor_==kPublicProfileMinor || selected_minor_==kConfirmationEvaluationMinor) && region_owner_) &&
        !(frame.kind==8 && selected_minor_==kPublicProfileMinor && public_profile_owner_) &&
        !(frame.kind==7 && selected_minor_==kConfirmationEvaluationMinor) &&
        !(frame.kind==kConfigurationParametersRequest && selected_minor_==kPublicProfileMinor) &&
        !(frame.kind==kConfigurationGroupCommandKind && selected_minor_==kPublicProfileMinor) &&
        !(frame.kind==kConfigurationDirectCommandKind && selected_minor_==kPublicProfileMinor) &&
        !(frame.kind==kConfigurationLocationCommandKind && selected_minor_==kPublicProfileMinor && location_) &&
        !(frame.kind==kConfigurationCompatibilityKind && selected_minor_==kPublicProfileMinor)) return status(ConfigurationDispatchCode::rejected);
    if(context==sequence_context_ && frame.exchange_id==last_exchange_) {
        // A timed location command is never retried or cached by exchange.
        if (location_exchange_) return status(pending_ ? ConfigurationDispatchCode::busy : ConfigurationDispatchCode::no_result);
        if (frame.kind == kConfigurationLocationCommandKind) return status(ConfigurationDispatchCode::conflict);
        if(size!=request_bytes_ || !std::equal(bytes,bytes+size,request_.begin())) return status(ConfigurationDispatchCode::conflict);
        if(pending_) return status(ConfigurationDispatchCode::busy);
        // A retry of a time-stamped read starts a new exchange so cached
        // bytes cannot make a measurement appear younger than it is.
        if(!terminal_ || frame.kind==kConfigurationParametersRequest)
            return status(ConfigurationDispatchCode::no_result);
        auto result=cached_;
        if(result.bytes!=0) result.code=ConfigurationDispatchCode::replayed;
        return result;
    }
    if(context==sequence_context_ && frame.exchange_id<last_exchange_) return status(ConfigurationDispatchCode::stale);
    if(pending_) return status(ConfigurationDispatchCode::busy);
    if(!ready_ && frame.kind!=1 && frame.kind!=kConfigurationCompatibilityKind) return status(ConfigurationDispatchCode::unauthorized);
    if(frame.kind==1 &&
        decode_companion_pairing_snapshot_request({frame.payload.data(),frame.payload_bytes}).decoded() &&
        (selected_minor_!=kPublicProfileMinor || !ready_)) return status(ConfigurationDispatchCode::unauthorized);
    if(holding_time_) {
        const auto t=decode_configuration_time_payload(frame.payload.data(),frame.payload_bytes);
        if(frame.kind!=5 || !t.decoded() || t.value.kind!=3 || t.value.challenge_id!=challenge_) return status(ConfigurationDispatchCode::busy);
    }
    sequence_context_=context; request_context_=context; last_exchange_=frame.exchange_id;
    request_admitted_ms_=admitted_ms.value_or(authority_.now_ms);
    location_exchange_ = frame.kind == kConfigurationLocationCommandKind;
    request_bytes_=size; std::copy(bytes,bytes+size,request_.begin());
    terminal_=false; cached_={}; pending_=true;
    if(frame.kind==4) {
        const auto accepted=name_owner_.begin(context,frame.exchange_id,frame.payload.data(),frame.payload_bytes,kDeviceNameMaxPayloadBytes,admitted_ms);
        if(accepted.code!=DeviceNameOwnerCode::accepted) return finish(nullptr);
    }
    return status(ConfigurationDispatchCode::accepted);
}
ConfigurationDispatchResult ConfigurationDispatcher::finish(const ConfigurationFrame* frame) {
    pending_=false; terminal_=true; cached_=status(ConfigurationDispatchCode::no_result);
    if (location_exchange_) request_.fill(0);
    if(!refresh() || authority_.context!=request_context_ || frame==nullptr ||
        frame->minor_version!=selected_minor_) return cached_;
    if((frame->kind==0x8a || frame->kind==kConfigurationGroupResultKind ||
        frame->kind==kConfigurationParametersResponse || frame->kind==kConfigurationLocationResultKind ||
        frame->kind==kConfigurationDirectResultKind) &&
        (authority_.now_ms<request_admitted_ms_ ||
        authority_.now_ms-request_admitted_ms_>=5000)) return cached_;
    const auto encoded=encode_configuration_frame(*frame,cached_.record.data(),cached_.record.size());
    if(encoded.encoded()) { cached_.bytes=encoded.encoded_bytes; cached_.code=ConfigurationDispatchCode::responded; }
    return cached_;
}
ConfigurationDispatchResult ConfigurationDispatcher::execute_parameters(
    const ConfigurationFrame& request, ConfigurationFrame& response) {
    if (authority_.now_ms < request_admitted_ms_ ||
        authority_.now_ms - request_admitted_ms_ >= kConfigurationParametersLifetimeMs) {
        return finish(nullptr);
    }
    const auto first_exchange = configuration_parameters_first_exchange(request);
    std::size_t offset = 0;
    if (first_exchange == 0) {
        parameters_exchange_ = 0;
        if (!base_.read_device_parameters(authority_.now_ms, parameters_record_)) {
            return finish(nullptr);
        }
        parameters_exchange_ = request.exchange_id;
        parameters_admitted_ms_ = request_admitted_ms_;
    } else {
        if (first_exchange != parameters_exchange_) return finish(nullptr);
        offset = kConfigurationParametersFirstPageBytes;
    }
    const auto count = offset == 0 ? kConfigurationParametersFirstPageBytes
        : kConfigurationParametersRecordBytes - offset;
    response.kind = kConfigurationParametersResponse;
    response.payload = {'O', 'T', 'D', 'R', 1, request.payload[5]};
    std::copy_n(parameters_record_.begin() + offset, count,
                response.payload.begin() + kConfigurationParametersHeaderBytes);
    response.payload_bytes = static_cast<std::uint16_t>(kConfigurationParametersHeaderBytes + count);
    const auto result = finish(&response);
    if (offset != 0 || result.code != ConfigurationDispatchCode::responded) {
        parameters_exchange_ = 0;
    }
    return result;
}

ConfigurationDispatchResult ConfigurationDispatcher::execute() {
    observe();
    if(!pending_) return status(ConfigurationDispatchCode::no_pending);
    const auto decoded=decode_configuration_frame(request_.data(),request_bytes_,selected_minor_);
    if(!decoded.decoded() || authority_.context!=request_context_) return finish(nullptr);
    const auto request=decoded.value;
    ConfigurationFrame response{}; response.session_nonce=request.session_nonce; response.exchange_id=request.exchange_id;
    response.minor_version=selected_minor_;
    if(request.kind==1 || request.kind==2) {
        const radio::ByteView input{request.payload.data(),request.payload_bytes};
        const bool pairing_snapshot = request.kind==1 &&
            decode_companion_pairing_snapshot_request(input).decoded();
        if((request.kind==1 && !decode_companion_snapshot_request(input).decoded() &&
            !(pairing_snapshot && selected_minor_==kPublicProfileMinor && ready_)) ||
            (request.kind==2 && !decode_companion_action_request(input).decoded())) return finish(nullptr);
        if(selected_minor_==kConfirmationEvaluationMinor && request.kind==2 &&
            decode_companion_action_request(input).value.kind==CompanionActionKind::factory_reset) return finish(nullptr);
        if(!base_.execute(request_context_,request,response) || response.minor_version!=selected_minor_ || response.session_nonce!=request.session_nonce ||
            response.exchange_id!=request.exchange_id || response.kind!=(request.kind==1 ? 0x81 : 0x82)) return finish(nullptr);
        if(response.payload_bytes>response.payload.size()) return finish(nullptr);
        const radio::ByteView output{response.payload.data(),response.payload_bytes};
        if((request.kind==1 && (pairing_snapshot
                ? !decode_companion_pairing_status_snapshot(output).decoded()
                : !decode_companion_status_snapshot(output).decoded())) ||
            (request.kind==2 && !decode_companion_action_result(output).decoded())) return finish(nullptr);
        if(!refresh() || authority_.context!=request_context_) return finish(nullptr);
        if(request.kind==1 && !pairing_snapshot) ready_=true;
        return finish(&response);
    }
    // D-353: the app's step, oldest device step and features, once per session.
    if (request.kind == kConfigurationCompatibilityKind) {
        CompatibilityRequest app{};
        if (!decode_compatibility_request(request.payload.data(), request.payload_bytes, app)) return finish(nullptr);
        app_ = app;
        app_context_ = request_context_;
        app_known_ = true;
#if OPENTRAIL_SERVER_DIRECT
        // The server hears whether this member's app shows private texts. An
        // app outside the window cannot send them.
        if (server_direct_ != nullptr)
            server_direct_->app_shows(app_in_window() && (app.app_features & feature_bit(Feature::server_direct)) != 0);
#endif
        return compatibility_answer(request, response,
            compatibility_status(app.app_step, app.oldest_device_step, kProtocolStep, oldest_app_step_));
    }
    if(!ready_) return finish(nullptr);
    // D-353: an app outside the window is refused only what this board cannot
    // serve it: groups, chats, location sharing and the public profile.
    // Status, name, time, region, parameters and factory reset keep working,
    // so the person can see what is wrong and reset. An app that has not said
    // its step (a pre-V1 build; none was released) is served as before: the
    // V1 app always says it, and checks the board's Protocol Info itself.
    // I-441: an app outside the window can still collect the texts the board
    // holds for it (group texts, chat texts and the chat "stored" receipt).
    if ((request.kind == kConfigurationLocationCommandKind || request.kind == kConfigurationGroupCommandKind ||
         request.kind == kConfigurationDirectCommandKind || request.kind == 8) && !app_in_window() &&
        !held_text_read(request))
        return compatibility_answer(request, response, CompatibilityStatus::app_update_needed);
    if (request.kind == kConfigurationLocationCommandKind) {
        if (!location_ || authority_.now_ms < request_admitted_ms_ ||
            authority_.now_ms - request_admitted_ms_ >= kConfigurationLocationCommandLifetimeMs) return finish(nullptr);
        const auto decoded_location = decode_configuration_location_command(request.payload.data(), request.payload_bytes);
        if (!decoded_location.decoded()) return finish(nullptr);
        const auto& command = decoded_location.value;
        const auto result = location_->execute(request_context_, command, request_admitted_ms_);
        if (result.operation != command.operation || result.id != command.scope.id ||
            result.generation != command.scope.generation ||
            (result.status == ConfigurationLocationStatus::ok &&
             command.operation == ConfigurationLocationOperation::renew && result.lease != command.lease)) {
            return finish(nullptr);
        }
        response.kind = kConfigurationLocationResultKind;
        const auto encoded = encode_configuration_location_result(result, response.payload.data(), response.payload.size());
        if (!encoded.encoded()) return finish(nullptr);
        response.payload_bytes = static_cast<std::uint16_t>(encoded.encoded_bytes);
        return finish(&response);
    }
    if (request.kind == kConfigurationGroupCommandKind) {
        if (authority_.now_ms < request_admitted_ms_ ||
            authority_.now_ms - request_admitted_ms_ >= 5000) return finish(nullptr);
#if OPENTRAIL_GROUPS_NEARBY
        if (is_group_nearby_payload(request.payload.data(), request.payload_bytes)) {
            const auto nearby = decode_group_nearby_command(request.payload.data(), request.payload_bytes);
            if (!nearby.decoded()) return finish(nullptr);
            GroupNearbyResult answer{nearby.value.operation, GroupNearbyStatus::unavailable};
            if (group_nearby_ != nullptr) {
                if (!refresh() || !ready_ || authority_.context != request_context_ ||
                    authority_.now_ms < request_admitted_ms_ ||
                    authority_.now_ms - request_admitted_ms_ >= 5000) return finish(nullptr);
                answer = group_nearby_->execute(request_context_, nearby.value);
                if (!group_nearby_result_matches(nearby.value, answer)) return finish(nullptr);
            }
            response.kind = kConfigurationGroupResultKind;
            const auto written = encode_group_nearby_result(answer, response.payload.data(), response.payload.size());
            if (!written.encoded()) return finish(nullptr);
            response.payload_bytes = static_cast<std::uint16_t>(written.encoded_bytes);
            return finish(&response);
        }
#endif
#if OPENTRAIL_SERVER_DIRECT
        if (is_server_direct_payload(request.payload.data(), request.payload_bytes)) {
            const auto direct = decode_server_direct_command(request.payload.data(), request.payload_bytes);
            if (!direct.decoded()) return finish(nullptr);
            ServerDirectResult answer{direct.value.operation, ServerDirectStatus::unavailable};
            if (server_direct_ != nullptr) {
                if (!refresh() || !ready_ || authority_.context != request_context_ ||
                    authority_.now_ms < request_admitted_ms_ ||
                    authority_.now_ms - request_admitted_ms_ >= 5000) return finish(nullptr);
                answer = server_direct_->execute(request_context_, direct.value);
                if (!server_direct_result_matches(direct.value, answer)) return finish(nullptr);
            }
            response.kind = kConfigurationGroupResultKind;
            const auto written = encode_server_direct_result(answer, response.payload.data(), response.payload.size());
            if (!written.encoded()) return finish(nullptr);
            response.payload_bytes = static_cast<std::uint16_t>(written.encoded_bytes);
            return finish(&response);
        }
#endif
        const auto command = decode_group_configuration_command(request.payload.data(), request.payload_bytes);
        if (!command.decoded()) return finish(nullptr);

        GroupConfigurationResult result{command.value.operation, GroupConfigurationStatus::unavailable};
        bool group_available = group_ && group_->available();
        if (group_ && !group_available && command.value.operation == GroupConfigurationOperation::discover) {
            if (!refresh() || !ready_ || authority_.context != request_context_ ||
                authority_.now_ms < request_admitted_ms_ ||
                authority_.now_ms - request_admitted_ms_ >= 5000) return finish(nullptr);
            group_->prepare_for_phone(request_context_);
            group_available = group_->available();
        }
        if (group_available) {
            if (command.value.operation == GroupConfigurationOperation::discover) {
                result.status = GroupConfigurationStatus::ok;
            } else {
                if (!refresh() || !ready_ || authority_.context != request_context_ ||
                    authority_.now_ms < request_admitted_ms_ ||
                    authority_.now_ms - request_admitted_ms_ >= 5000) return finish(nullptr);
                result = group_->execute(request_context_, command.value, request_admitted_ms_);
                if (!group_result_matches(command.value, result)) return finish(nullptr);
            }
        }
        response.kind = kConfigurationGroupResultKind;
        const auto encoded = encode_group_configuration_result(result, response.payload.data(), response.payload.size());
        if (!encoded.encoded()) return finish(nullptr);
        response.payload_bytes = static_cast<std::uint16_t>(encoded.encoded_bytes);
        return finish(&response);
    }
    if (request.kind == kConfigurationDirectCommandKind) {
        if (authority_.now_ms < request_admitted_ms_ ||
            authority_.now_ms - request_admitted_ms_ >= 5000) return finish(nullptr);
        const auto command = decode_direct_configuration_command(request.payload.data(), request.payload_bytes);
        if (!command.decoded()) return finish(nullptr);
        DirectConfigurationResult result{command.value.operation, DirectConfigurationStatus::unavailable};
        if (direct_ && direct_->available()) {
            if (!refresh() || !ready_ || authority_.context != request_context_ ||
                authority_.now_ms < request_admitted_ms_ ||
                authority_.now_ms - request_admitted_ms_ >= 5000) return finish(nullptr);
            direct_->app_features(app_known_ && app_context_ == request_context_ ? app_.app_features : 0);
            result = direct_->execute(request_context_, command.value, request_admitted_ms_);
            if (!direct_result_matches(command.value, result)) return finish(nullptr);
        }
        response.kind = kConfigurationDirectResultKind;
        const auto encoded = encode_direct_configuration_result(result, response.payload.data(), response.payload.size());
        if (!encoded.encoded()) return finish(nullptr);
        response.payload_bytes = static_cast<std::uint16_t>(encoded.encoded_bytes);
        return finish(&response);
    }
    if(request.kind==kConfigurationParametersRequest) return execute_parameters(request,response);
    if(request.kind==7) {
        if(authority_.now_ms<request_admitted_ms_ || authority_.now_ms-request_admitted_ms_>=5000) return finish(nullptr);
        if(!confirmation_ || selected_minor_!=kConfirmationEvaluationMinor ||
            !confirmation_->execute(request_context_,request,response) ||
            response.kind!=0x89 || response.minor_version!=selected_minor_ ||
            response.session_nonce!=request.session_nonce || response.exchange_id!=request.exchange_id ||
            response.payload_bytes!=kConfigurationPayloadBytes) return finish(nullptr);
        const auto command=decode_confirmation_payload(request.payload.data(),request.payload_bytes);
        const auto result=decode_confirmation_payload(response.payload.data(),response.payload_bytes);
        if(!command.decoded() || !result.decoded()) return finish(nullptr);
        if(command.value.kind==1) {
            if(result.value.kind!=4 && !(result.value.kind==5 && (result.value.status==4 || result.value.status==5))) return finish(nullptr);
        } else if(result.value.kind!=5 || !same_confirmation_offer(command.value,result.value) ||
            (result.value.status!=3 && result.value.status!=(command.value.kind==2 ? 1 : 2))) return finish(nullptr);
        if(!refresh() || authority_.now_ms<request_admitted_ms_ ||
            authority_.now_ms-request_admitted_ms_>=5000) return finish(nullptr);
        return finish(&response);
    }
    if(request.kind==8) {
        if(selected_minor_!=kPublicProfileMinor || !public_profile_owner_) return finish(nullptr);
        const auto decoded=decode_public_profile_payload(request.payload.data(),request.payload_bytes);
        if(!decoded.decoded()) return finish(nullptr);
        const auto result=public_profile_owner_->execute(decoded.value,request_context_,request_admitted_ms_);
        // I-407: what the phone asked and what came back (no name bytes).
        profile_trace_.count+=1;
        profile_trace_.request=decoded.value.kind;
        profile_trace_.request_visible=decoded.value.visible;
        profile_trace_.request_revision=decoded.value.revision;
        profile_trace_.answered=result.has_payload;
        profile_trace_.result=result.payload.kind;
        profile_trace_.reason=result.payload.reason;
        profile_trace_.result_visible=result.payload.visible;
        profile_trace_.result_revision=result.payload.revision;
        if(!result.has_payload) return finish(nullptr);
        response.kind=0x8a;
        const auto encoded=encode_public_profile_payload(result.payload,response.payload.data(),response.payload.size());
        if(!encoded.encoded()) return finish(nullptr);
        response.payload_bytes=static_cast<std::uint16_t>(encoded.encoded_bytes);
        return finish(&response);
    }
    if(request.kind==6) {
        const auto region=decode_configuration_region_payload(request.payload.data(),request.payload_bytes);
        if(!region.decoded() || !region_owner_) return finish(nullptr);
        const auto result=region_owner_->execute(region.value,request_context_,request_admitted_ms_);
        if(!result.has_payload) return finish(nullptr);
        response.kind=0x88;
        const auto encoded=encode_configuration_region_payload(result.payload,response.payload.data(),response.payload.size());
        if(!encoded.encoded()) return finish(nullptr);
        response.payload_bytes=static_cast<std::uint16_t>(encoded.encoded_bytes);
        return finish(&response);
    }
    if(request.kind==4) {
        const auto result=name_owner_.execute();
        if(!result.has_payload) return finish(nullptr);
        response.kind=0x86;
        const auto encoded=encode_device_name_payload(result.payload,response.payload.data(),response.payload.size());
        if(!encoded.encoded()) return finish(nullptr);
        response.payload_bytes=static_cast<std::uint16_t>(encoded.encoded_bytes);
        if(result.payload.kind==DeviceNameKind::applied || result.payload.kind==DeviceNameKind::snapshot) {
            confirmed_name_=result.payload; confirmed_name_.kind=DeviceNameKind::snapshot;
        }
        return finish(&response);
    }
    const auto t=decode_configuration_time_payload(request.payload.data(),request.payload_bytes);
    if(!t.decoded()) return finish(nullptr);
    ConfigurationTimePayload payload{};
    if(t.value.kind==1) {
        const auto issued=time_owner_.issue(authority_.now_ms);
        payload.kind=issued.code==time::OledTimeCode::accepted ? 2 : 4;
        payload.code=time_code(issued.code); payload.challenge_id=issued.id;
        if(issued.code==time::OledTimeCode::accepted) {
            holding_time_=true; challenge_=issued.id; issued_ms_=authority_.now_ms;
        }
    } else {
        const time::OledTimeResponse sample{time_context(request_context_),t.value.challenge_id,t.value.local_second_of_day,
            t.value.format==1 ? time::OledClockFormat::hour_12 : time::OledClockFormat::hour_24};
        const auto applied=time_owner_.apply(sample,authority_.now_ms);
        payload.kind=4; payload.code=time_code(applied.code); payload.challenge_id=t.value.challenge_id;
        if(t.value.challenge_id==challenge_) holding_time_=false;
    }
    response.kind=0x87;
    const auto encoded=encode_configuration_time_payload(payload,response.payload.data(),response.payload.size());
    if(!encoded.encoded()) return finish(nullptr);
    response.payload_bytes=static_cast<std::uint16_t>(encoded.encoded_bytes);
    return finish(&response);
}
bool ConfigurationDispatcher::held_text_read(const ConfigurationFrame& request) const {
    if (request.kind == kConfigurationGroupCommandKind) {
#if OPENTRAIL_SERVER_DIRECT
        if (is_server_direct_payload(request.payload.data(), request.payload_bytes))
            return request.payload[5] == static_cast<std::uint8_t>(ServerDirectOperation::read);
#endif
        const auto command = decode_group_configuration_command(request.payload.data(), request.payload_bytes);
        return command.decoded() && command.value.operation == GroupConfigurationOperation::read_group_messages;
    }
    if (request.kind == kConfigurationDirectCommandKind) {
        const auto command = decode_direct_configuration_command(request.payload.data(), request.payload_bytes);
        return command.decoded() && (command.value.operation == DirectConfigurationOperation::received ||
                                     command.value.operation == DirectConfigurationOperation::collected);
    }
    return false;
}
bool ConfigurationDispatcher::app_in_window() const {
    if (!app_known_ || !(app_context_ == request_context_)) return true;
    // Only this board's side of the window: a board too old for the app is
    // the app's to say ("Update your device"); the board serves what it can.
    return app_.app_step >= oldest_app_step_;
}
ConfigurationDispatchResult ConfigurationDispatcher::compatibility_answer(const ConfigurationFrame& request,
    ConfigurationFrame& response, CompatibilityStatus status) {
    response.kind = kConfigurationCompatibilityResultKind;
    response.minor_version = request.minor_version;
    response.session_nonce = request.session_nonce;
    response.exchange_id = request.exchange_id;
    const CompatibilityResult result{status, kProtocolStep, oldest_app_step_, device_features_};
    const auto bytes = encode_compatibility_result(result, response.payload.data(), response.payload.size());
    if (bytes == 0) return finish(nullptr);
    response.payload_bytes = static_cast<std::uint16_t>(bytes);
    return finish(&response);
}
} // namespace opentrail::companion
