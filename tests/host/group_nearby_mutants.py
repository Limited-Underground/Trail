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


def run(directory, build, workers=1):
    """build(original, mutated, name) -> the test program with that one file
    replaced. Returns the scenario each removed check broke."""
    directory.mkdir(parents=True, exist_ok=True)

    def one(mutant):
        name, path, check, without = mutant
        text = (ROOT / path).read_text(encoding="utf-8")
        if text.count(check) != 1:
            raise RuntimeError(f"mutant_out_of_date: {name}")
        mutated = directory / (name + ".cpp")
        mutated.write_text(text.replace(check, without), encoding="utf-8", newline="\n")
        done = subprocess.run([str(build(ROOT / path, mutated, name))], capture_output=True, text=True, timeout=60)
        # A failed CHECK, not a crash or a program that did not run.
        if done.returncode != 1 or not done.stderr.startswith("FAIL "):
            raise RuntimeError(f"check_not_covered: {name}: {done.returncode} {done.stdout}{done.stderr}")
        return name, done.stderr.strip()

    with ThreadPoolExecutor(workers) as pool:
        return dict(pool.map(one, MUTANTS))
