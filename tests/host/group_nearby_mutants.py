"""Removes each security check of groups nearby, one at a time, and requires
group_nearby_tests to fail (docs/security/GROUPS_NEARBY_V1.md, "Needs attention
in the build"). security_current_source_ci.py runs it after the suite itself.
"""
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
import subprocess

ROOT = Path(__file__).resolve().parents[2]
NEARBY = "firmware/components/companion/src/group_nearby.cpp"
CRYPTO = "firmware/components/companion/src/group_nearby_crypto.cpp"
INVITE = "firmware/components/identity/src/group_qr_invite.cpp"

# name, file, the check, what is left without it
MUTANTS = (
    ("commitment-not-checked", NEARBY,
     "        if (!same_bytes(join_commitment(e.request.target, e.request.own, e.request.own_salt, reveal.key),\n"
     "                        e.request.nonce)) continue;\n", ""),
    ("joiner-takes-another-check", NEARBY,
     "if (status_ != AskStatus::asking || check.joiner",
     "if ((status_ != AskStatus::asking && status_ != AskStatus::code_ready) || check.joiner"),
    ("check-for-another-request", NEARBY,
     " ||\n        !same_bytes(check.request_hash, request_hash(request_sent_))) return;", ") return;"),
    ("second-check-for-a-request", NEARBY, "!same_frame(e.request_sent, sent)) continue;", "true) continue;"),
    ("tries-not-counted-at-the-check", NEARBY, "    *taken = now_ms;\n", ""),
    ("no-limit-on-unrevealed", NEARBY, " ||\n        unrevealed >= limits_.unrevealed_per_group)", ")"),
    ("no-limit-on-waiting", NEARBY, "e.state != State::checked || shown >= kWaitingJoins", "e.state != State::checked"),
    ("start-of-any-device", INVITE,
     "        if (invitation.joiner != nullptr && !approved_joiner_matches(*invitation.joiner, start.joiner, crypto)) continue;\n", ""),
    ("any-route", INVITE, "        p[5] != static_cast<std::uint8_t>(expected) ||", "       "),
    ("approved-invite-without-a-device", INVITE,
     "    if ((descriptor.route == Route::approved) != (joiner != nullptr)) return false;\n", ""),
    ("invite-from-another-admin", NEARBY,
     "    if (!same_bytes(group_token(d.admin, group_.probe, group_.salt, hidden), group_.token)) return false;\n", ""),
    ("another-group-name", NEARBY, " || !(name == group_.name)", ""),
    ("another-location-rule", NEARBY, "static_cast<std::uint8_t>(d.rule) != group_.rule || ", ""),
    ("blocked-admin", NEARBY, " || policy_.blocked_key(d.admin)", ""),
    ("blocked-asker", NEARBY,
     "    if (policy_.blocked(reply->frame.probe, request.own_salt, request.own)) return std::nullopt;\n", ""),
    ("blocked-searcher", NEARBY,
     "    if (probe.has_asker && policy_.blocked(probe.id, probe.asker_salt, probe.asker)) return out;\n", ""),
    ("blocked-while-waiting", NEARBY, "    if (policy_.blocked(e->probe, e->request.own_salt, e->request.own)) {", "    if (false) {"),
    ("approval-not-taken-back", NEARBY,
     "    if (approved) issuer_.withdraw(group);\n}\n\nvoid GroupJoinDesk::blocked_changed()", "}\n\nvoid GroupJoinDesk::blocked_changed()"),
    ("unopened-answer-ends-the-request", NEARBY,
     "if (!open_answer(key_, verdict, answer, body, size)) return;",
     "if (!open_answer(key_, verdict, answer, body, size)) { end(AskStatus::failed); return; }"),
    ("answer-key-kept", NEARBY, "size, e.answer);\n    wipe(e.key);\n", "size, e.answer);\n"),
    ("admin-secret-kept", NEARBY,
     "        const bool ok = join_answer_key(e.secret, reveal.key, transcript, e.key);\n        wipe(e.secret);\n",
     "        const bool ok = join_answer_key(e.secret, reveal.key, transcript, e.key);\n"),
    ("request-ended-while-signing", NEARBY,
     "    e = find(id, State::issuing);\n    if (e == nullptr) {", "    if (false) {"),
    ("old-requests-after-a-new-rule", NEARBY, "g.id == group && g.rule == rule && g.name", "g.id == group && g.name"),
    ("numbered-requests", NEARBY, "    if (!fill(random_, bytes)) return false;\n",
     "    bytes[7] = static_cast<std::uint8_t>(next_order_++);\n"),
    ("reset-gives-new-tries", NEARBY, "    responder_.reset();\n", "    responder_.reset();\n    taken_ = {};\n"),
    ("answered-request-forgotten", NEARBY, "e.state == State::done && now_ms >= e.remembered_ms", "e.state == State::done"),
    ("blocked-device-key-kept", NEARBY, "        retire(e);\n        if (approved)", "        e.state = State::done;\n        if (approved)"),
    ("joiner-clock-steps-back", NEARBY,
     "    latest_ms_ = std::max(latest_ms_, now_ms);\n    if (latest_ms_ >= deadline_ms_) {",
     "    latest_ms_ = now_ms;\n    if (latest_ms_ >= deadline_ms_) {"),
    ("invite-never-runs-out", NEARBY, "        if (status_ == AskStatus::approved) end(AskStatus::failed);\n", ""),
    ("own-group", NEARBY, " || d.admin == identity_) return false;", ") return false;"),
    ("renamed-group-keeps-old-replies", NEARBY,
     "        forget(static_cast<std::size_t>(place - groups_.data()));\n", ""),
    ("two-approvals-on-the-board", NEARBY,
     "        if (other.state == State::approved || other.state == State::issuing) return ApproveStatus::busy;",
     "        (void)other;"),
    ("no-hidden-value", CRYPTO, ".add(salt).add(hidden).first<wire::Token>()", ".add(salt).first<wire::Token>()"),
    ("name-not-in-the-code", CRYPTO, ".add(reply).add(request).add(check)", ".add(reply).add(check)"),
    ("one-nonce-for-both-answers", CRYPTO, "    nonce.back() = static_cast<std::uint8_t>(verdict);\n", "    (void)verdict;\n"),
    ("token-not-authenticated", CRYPTO,
     "    std::copy(joiner.begin(), joiner.end(), out.begin() + wire::kHeaderBytes);\n", "    (void)joiner;\n"),
)

BOARD = "firmware/components/companion/src/group_nearby_board.cpp"
REMOVED = "firmware/components/companion/src/group_nearby_removed.cpp"
OWNER = "firmware/components/companion/src/companion_group_owner.cpp"
GATEWAY = "firmware/components/gateway/src/gateway_commands.cpp"
# The same for whole boards: group_nearby_board_tests must fail.
BOARD_MUTANTS = (
    ("name-sent-in-the-join-wins", OWNER,
     "    out = approved->name;\n    size = approved->size;\n    return true;",
     "    return qr_join_member_alias(current, sent, out, size);"),
    ("recovered-join-loses-the-name", OWNER,
     "    if (const auto* approved = approved_name(d.invite_id)) alias = {approved->name.data(), approved->size};\n", ""),
    ("taken-name-approved", OWNER,
     "return m.alias_bytes == name.size() &&\n                                      std::equal(name.begin(), name.end(), m.alias.begin());",
     "return m.alias_bytes == 0;"),
    ("odd-name-approved", OWNER, "!protocol::discovery::valid_name(reinterpret_cast<const std::uint8_t*>(name.data()), name.size(),\n"
     "                                                roster::kMaximumAliasBytes) ||", "false ||"),
    ("listed-member-under-another-name", OWNER,
     "        if (name.size() != listed.size || !std::equal(name.begin(), name.end(), listed.bytes.begin()))\n"
     "            return Result::invalid;\n", ""),
    ("card-hides-the-listed-name", BOARD,
     "ports_.member_name(waiting->group, waiting->device, result.name);", "false;"),
    ("approve-into-a-full-group", OWNER, "    if (!rejoin && held.member_count >= roster::kMaximumMembers) return Result::full;\n", ""),
    ("approve-while-a-join-runs", OWNER, "    if (platform_.any_join_running() || pending_join(at) != nullptr) return Result::busy;\n", ""),
    ("qr-code-beside-an-approval", OWNER, "        if (issued.joiner != nullptr) return {operation, Status::refused};\n", ""),
    ("approved-invite-read-out", OWNER, "        if (issued.joiner != nullptr) continue;  // only that device gets it, sealed\n", ""),
    ("approved-invite-pasted", OWNER, "    return accept_invite(&context, admitted_ms, wire, roster::qr::Route::qr, result, signer, slots);",
     "    return accept_invite(&context, admitted_ms, wire, roster::qr::Route::approved, result, signer, slots);"),
    ("approval-stays-after-off", OWNER, "        const auto copy = *issued.issued;\n        (void)issued_.revoke(copy);\n        return;\n",
     "        return;\n"),
    ("full-group-still-shown", BOARD, "choice.shown = !group.has_room ? GroupNearbyShown::group_full", "choice.shown = false ? GroupNearbyShown::group_full"),
    ("group-not-shown-keeps-its-requests", BOARD, "    if (choice.shown != GroupNearbyShown::yes) desk_.group_off(choice.id);\n", ""),
    ("ended-group-kept", BOARD, "    if (gone) (void)save(choices_);\n", ""),
    ("odd-record-taken", BOARD, "    return encode(ids) == record ? ids : std::array<GroupId, kNearbyGroups>{};", "    return ids;"),
    ("off-needs-storage", BOARD, "        if (at != choices_.end()) *at = {};\n        desk_.group_off(command.group);\n        drop_queued();\n"
     "        if (!save(choices_)) return {command.operation, Status::uncertain};",
     "        auto next = choices_;\n        for (auto& c : next) if (c.id == command.group) c = {};\n"
     "        if (!save(next)) return {command.operation, Status::uncertain};\n"
     "        choices_ = next;\n        desk_.group_off(command.group);\n        drop_queued();"),
    ("removed-device-not-marked", REMOVED, "        for (std::size_t n = 0; n < l.count; ++n) if (token_matches(l.keys[n], probe, salt, token)) return true;\n", ""),
    ("removed-from-any-group", REMOVED, "        if (l.group != group) continue;\n        for (std::size_t n", "        for (std::size_t n"),
    ("removed-list-survives-the-group", BOARD, "        if (state == State::not_ours) removed_.forget_group(id);\n", ""),
    ("odd-removed-record-taken", REMOVED,
     "    if (out.group != 0 && encode(out, again) == size && std::equal(again.begin(), again.begin() + size, record.begin()))\n", ""),
    ("unread-list-overwritten", REMOVED, "                lists_ = {};\n                next_ms_ = now_ms + kReadRetryMs;\n                return false;\n", ""),
    ("failed-removal-write-forgotten", REMOVED, "        list.unsaved = !store_.save_removed(place, record_, size);\n",
     "        (void)store_.save_removed(place, record_, size);\n        list.unsaved = false;\n"),
    ("failed-off-forgotten", BOARD, " && (at != choices_.end() || unsaved_)) {", " && at != choices_.end()) {"),
    ("unreadable-moment-drops-requests", BOARD, "    if (state == State::unavailable) return state;\n", ""),
    ("unreadable-group-answers", BOARD, "        if (unread_) return (frame.probe.ask & wire::kAskPeople) == 0;\n", ""),
    ("late-answer-goes", BOARD, "        if (o.size != 0 && now_ms >= o.due_ms + timing_.late_ms) o = {};\n", "        (void)o;\n"),
    ("ended-join-still-waits", OWNER,
     "    if (pending_ && pending_->descriptor.invite_id == invite_id) pending_.reset();\n", "    (void)invite_id;\n"),
    ("next-approval-takes-the-name", OWNER, "    next_approved_name_ = (next_approved_name_ + 1) % approved_names_.size();\n", ""),
    ("stale-frame-goes", BOARD, "void GroupNearbyBoard::drop_queued() {\n    ++epoch_;", "void GroupNearbyBoard::drop_queued() {"),
    ("request-outlives-the-phone", BOARD, " || latest_ms_ - *lost_ms_ >= timing_.phone_grace_ms", ""),
    ("new-owner-sees-the-old-requests", BOARD, "            forget_phone();\n            desk_.reset();\n", ""),
    ("server-joins-on-any-link", GATEWAY, "(!command.secure || !joins_)", "!joins_"),
    ("server-searches-as-the-phone", BOARD, "    case Op::deny: return deny(command);\n    default:",
     "    case Op::deny: return deny(command);\n    case Op::search: return search(command);\n    default:"),
    ("broken-join-counts-as-joined", BOARD, "? JoinState::joined : JoinState::failed;", "? JoinState::joined : JoinState::joined;"),
    ("commands-of-another-session", BOARD, "    if (!had_owner_ || lost_ms_ || !same_owner(context, owner_)) return", "    if (false) return"),
)


def run(directory, build, workers=1, mutants=MUTANTS, env=None):
    """build(original, mutated, name) -> the test program with that one file
    replaced. env is the one the suites run with (the compiler's own runtime
    first). Returns the scenario each removed check broke."""
    directory.mkdir(parents=True, exist_ok=True)

    def one(mutant):
        name, path, check, without = mutant
        text = (ROOT / path).read_text(encoding="utf-8")
        if text.count(check) != 1:
            raise RuntimeError(f"mutant_out_of_date: {name}")
        mutated = directory / (name + ".cpp")
        mutated.write_text(text.replace(check, without), encoding="utf-8", newline="\n")
        done = subprocess.run([str(build(ROOT / path, mutated, name))], capture_output=True, text=True, timeout=60,
                              env=env)
        # A failed CHECK, not a crash or a program that did not run.
        if done.returncode != 1 or not done.stderr.startswith("FAIL "):
            raise RuntimeError(f"check_not_covered: {name}: {done.returncode} {done.stdout}{done.stderr}")
        return name, done.stderr.strip()

    with ThreadPoolExecutor(workers) as pool:
        return dict(pool.map(one, mutants))
