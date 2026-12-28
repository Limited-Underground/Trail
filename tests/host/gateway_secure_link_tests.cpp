// The secure gateway link's rules (D-465): what a link may carry, when the key
// goes out and how long the board waits. TLS itself: gateway_tls_link_tests.py.

#include "opentrail/gateway_secure_link.hpp"

#include <cstdio>
#include <cstdlib>
#include <string>

using namespace opentrail::gateway;

namespace {

unsigned groups = 0;
// The made-up example of the contract (never use this key).
constexpr const char* kExampleKey = "000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f";

void expect(bool ok, const char* what) {
    if (!ok) {
        std::fprintf(stderr, "FAIL %s\n", what);
        std::exit(1);
    }
}

std::string hello(std::string_view key) {
    char out[kMessageBytes];
    return {out, encode_hello(out, sizeof out, "Barn", "", "0a1b2c3d", true, false, key)};
}

void test_hello() {
    expect(hello(kExampleKey) ==
               R"({"type":"hello","gateway":"Barn","protocol":"dev-1","boot":"0a1b2c3d","positionGroups":true,"key":"000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f"})",
           "the contract's example");
    expect(hello("").find("key") == std::string::npos && !hello("").empty(), "no key, no field");
    std::string wrong = kExampleKey;
    expect(hello(wrong.substr(1)).empty() && hello(wrong + "0").empty(), "exactly 64 characters");
    wrong[63] = 'F';
    expect(hello(wrong).empty(), "lowercase only");
    wrong[63] = 'g';
    expect(hello(wrong).empty(), "hex only");
    char out[kMessageBytes];
    const std::string name(32, '\x01');  // every byte takes six characters
    expect(encode_hello(out, sizeof out, name, std::string(64, 'f'), "0a1b2c3d", true, true, kExampleKey) != 0,
           "the longest hello fits");
    ++groups;
}

ServerMessage read(const std::string& json) {
    ServerMessage message{};
    expect(decode_server(json.data(), json.size(), message), "readable");
    return message;
}

void test_refusal() {
    const auto refused = read(R"({"type":"error","id":null,"code":"key_refused"})");
    expect(refused.type == ServerType::error && refused.key_refused && refused.id_size == 0, "the contract's refusal");
    expect(read(R"({"type":"error","code":"key_refused"})").key_refused, "without the id");
    for (const char* other :
         {R"({"type":"error","id":null,"code":"invalid_json"})", R"({"type":"error","id":"t-1","code":"key_refused"})",
          R"({"type":"error","id":null})", R"({"type":"ack","id":null,"code":"key_refused"})",
          R"({"type":"error","id":null,"code":"key_refused2"})", R"({"type":"welcome","code":"key_refused"})"})
        expect(!read(other).key_refused, other);
    ++groups;
}

void test_guard_with_certificate() {
    LinkGuard guard{true};
    expect(!guard.may_talk() && !guard.takes_commands() && !guard.secure(), "nothing before a link");
    guard.opened(false);
    guard.welcomed();
    expect(!guard.may_talk() && guard.key_for_hello(kExampleKey).empty() && !guard.takes_commands() && !guard.secure(),
           "a link without the certificate carries nothing, whatever the server says");
    static_cast<void>(guard.closed());
    guard.opened(true);
    expect(guard.may_talk() && guard.key_for_hello(kExampleKey) == kExampleKey, "the key goes out inside TLS");
    expect(!guard.secure() && !guard.takes_commands(), "not before welcome");
    guard.welcomed();
    expect(guard.secure() && guard.takes_commands() && guard.certificate_checked(), "certificate and welcome");
    static_cast<void>(guard.closed());
    expect(!guard.secure() && !guard.takes_commands() && !guard.may_talk() &&
               guard.key_for_hello(kExampleKey).empty(),
           "nothing is left after the link");
    guard.opened(true);
    expect(!guard.secure(), "each link needs its own welcome");
    guard.welcomed();
    guard.opened(true);
    expect(!guard.secure() && !guard.takes_commands(), "also when the last one was not reported closed");
    ++groups;
}

void test_guard_plain() {
    LinkGuard guard{false};
    guard.opened(false);
    expect(guard.may_talk() && guard.key_for_hello(kExampleKey).empty() && !guard.takes_commands(),
           "the plain link talks, without a key");
    guard.welcomed();
    expect(guard.takes_commands() && !guard.secure() && !guard.certificate_checked(), "commands, never secure");
    ++groups;
}

void test_waits() {
    LinkGuard guard{true};
    for (const std::uint32_t wait : {5000u, 10000u, 20000u, 40000u, 60000u, 60000u})
        expect(guard.closed() == wait, "5 s, backing off to 60 s");
    guard.opened(true);
    expect(guard.closed() == 5000 && guard.closed() == 10000, "an open link starts over");
    guard.opened(true);
    guard.key_refused();
    expect(!guard.secure() && !guard.takes_commands(), "refused");
    expect(guard.closed() == 60000, "60 s after a refused key");
    guard.opened(true);
    expect(guard.closed() == 60000 && guard.closed() == 60000, "before each new try, until the server takes the key");
    guard.opened(true);
    guard.welcomed();
    expect(guard.closed() == 5000, "taken: as before");
    guard.opened(true);
    guard.welcomed();
    guard.key_refused();
    expect(!guard.secure() && !guard.takes_commands() && guard.closed() == 60000, "a key withdrawn on an open link");
    ++groups;
}

class Script final : public LinkStream {
public:
    explicit Script(std::string answer, int end = kClosed) : answer_(std::move(answer)), end_(end) {}
    bool send(const std::uint8_t* data, std::size_t size) override {
        sent.append(reinterpret_cast<const char*>(data), size);
        return takes;
    }
    int receive(std::uint8_t* out, std::size_t capacity) override {
        if (at_ == answer_.size()) return end_;
        const auto n = std::min(capacity, answer_.size() - at_);
        std::memcpy(out, answer_.data() + at_, n);
        at_ += n;
        return static_cast<int>(n);
    }
    [[nodiscard]] std::string rest() const { return answer_.substr(at_); }
    std::string sent;
    bool takes{true};

private:
    const std::string answer_;
    std::size_t at_{0};
    const int end_;
};

void test_websocket() {
    const std::array<std::uint8_t, 16> key{1, 2, 3};
    const auto open = [&](Script& link) { return open_websocket(link, "ts-002.lan", 8443, "/api/gateway/link", key); };
    Script good{"HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\n\r\n\x81\x02{}"};
    expect(open(good) && good.rest() == "\x81\x02{}", "no byte after the head is taken");
    expect(good.sent.find("GET /api/gateway/link HTTP/1.1\r\nHost: ts-002.lan:8443\r\n") == 0, "the request");
    Script refused{"HTTP/1.1 404 Not Found\r\n\r\n"}, cut{"HTTP/1.1 101 Switching Protocols\r\n"},
        silent{"", LinkStream::kNothingYet}, endless{std::string(5000, 'x')};
    expect(!open(refused) && !open(cut) && !open(silent) && !open(endless), "anything else is refused");
    Script broken{"HTTP/1.1 101 Switching Protocols\r\n\r\n"};
    broken.takes = false;
    expect(!open(broken), "the request did not go out");
    ++groups;
}

}  // namespace

int main() {
    test_hello();
    test_refusal();
    test_guard_with_certificate();
    test_guard_plain();
    test_waits();
    test_websocket();
    std::printf("PASS: %u secure gateway link groups\n", groups);
    return 0;
}
