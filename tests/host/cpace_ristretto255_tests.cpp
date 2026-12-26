// I-539: CPace over ristretto255 with SHA-512 against the published test
// vectors of draft-irtf-cfrg-cpace-21, appendix B.3, and the behaviour of one
// exchange between two parties.
#include "opentrail/cpace_ristretto255.hpp"

#include <algorithm>
#include <cstdlib>
#include <iostream>
#include <random>
#include <string>
#include <vector>

namespace cpace = opentrail::security_evaluation::cpace;

#define CHECK(x) do { if (!(x)) { std::cerr << "FAIL line " << __LINE__ << ": " #x "\n"; std::exit(1); } } while (0)

namespace {
std::vector<std::uint8_t> hex(const std::string& text) {
    std::vector<std::uint8_t> out;
    for (std::size_t i = 0; i < text.size(); i += 2)
        out.push_back(static_cast<std::uint8_t>(std::stoul(text.substr(i, 2), nullptr, 16)));
    return out;
}
template <class Array> Array array(const std::string& text) {
    const auto bytes = hex(text);
    Array out{};
    CHECK(bytes.size() == out.size());
    std::copy(bytes.begin(), bytes.end(), out.begin());
    return out;
}
cpace::View view(const std::vector<std::uint8_t>& bytes) { return {bytes.data(), bytes.size()}; }

void published_vectors() {
    // B.3.1
    const auto prs = hex("50617373776f7264");
    const auto ci = hex("0b415f696e69746961746f720b425f726573706f6e646572");
    const auto sid = hex("7e4b4791d6a8ef019b936c79fb7f2c57");
    cpace::Point g{};
    CHECK(cpace::calculate_generator(view(prs), view(ci), view(sid), g));
    CHECK(g == array<cpace::Point>("222b6b195fe84b1652badb6f6a3ae3d24341e7306967f0b8115b40d5698c7e56"));
    // B.3.2, B.3.3
    const auto ya = array<cpace::Scalar>("da3d23700a9e5699258aef94dc060dfda5ebb61f02a5ea77fad53f4ff0976d08");
    const auto yb = array<cpace::Scalar>("d2316b454718c35362d83d69df6320f38578ed5984651435e2949762d900b80d");
    cpace::Point share_a{}, share_b{};
    CHECK(cpace::scalar_mult_vfy(ya, g, share_a) && cpace::scalar_mult_vfy(yb, g, share_b));
    CHECK(share_a == array<cpace::Point>("d6bac480f2c386c394efc7c47adb9925dcd2630b64f240c50f8d0eec482b9157"));
    CHECK(share_b == array<cpace::Point>("3ea7e0b19560d7c0b0f5734f63b955286dfa8232b5ebe63324e2d9e7433f7258"));
    // B.3.4
    cpace::Point k_a{}, k_b{};
    CHECK(cpace::scalar_mult_vfy(ya, share_b, k_a) && cpace::scalar_mult_vfy(yb, share_a, k_b) && k_a == k_b);
    CHECK(k_a == array<cpace::Point>("80b69a8a76457ab6a4d7f887a4bf6b55a2f80ac19c333f917a05fc9887c8b40f"));
    // B.3.5
    const auto ad_a = hex("414461"), ad_b = hex("414462");
    cpace::Hash isk{};
    CHECK(cpace::intermediate_key(view(sid), k_a, share_a, view(ad_a), share_b, view(ad_b), isk));
    CHECK(isk == array<cpace::Hash>("b69effbf61b51d56401c0f65601abe428de8206feaaf0e32198896dcae7b35cd"
                                    "2b38950a39dfd5d4a79164614c2984f7daa460b588c1e80c3fa2068af7900447"));
    // B.3.10
    const auto s = array<cpace::Scalar>("7cd0e075fa7955ba52c02759a6c90dbbfc10e6d40aea8d283e407d88cf538a05");
    cpace::Point out{};
    CHECK(cpace::scalar_mult_vfy(
        s, array<cpace::Point>("2c3c6b8c4f3800e7aef6864025b4ed79bd599117e427c41bd47d93d654b4a51c"), out));
    CHECK(out == array<cpace::Point>("7c13645fe790a468f62c39beb7388e541d8405d1ade69d1778c5fe3e7f6b600e"));
    // B.3.11: both invalid inputs must abort.
    CHECK(!cpace::scalar_mult_vfy(
        s, array<cpace::Point>("2b3c6b8c4f3800e7aef6864025b4ed79bd599117e427c41bd47d93d654b4a51c"), out));
    CHECK(out == cpace::Point{});
    CHECK(!cpace::scalar_mult_vfy(s, cpace::Point{}, out) && out == cpace::Point{});
    // The draft publishes no vector for section 10.4. This tag is the same
    // formula with libsodium's one-shot functions.
    std::vector<std::uint8_t> input{'C', 'P', 'a', 'c', 'e', 'M', 'a', 'c'};
    input.insert(input.end(), sid.begin(), sid.end());
    input.insert(input.end(), isk.begin(), isk.end());
    std::array<std::uint8_t, 64> key{};
    crypto_hash_sha512(key.data(), input.data(), input.size());
    std::vector<std::uint8_t> message{32};
    message.insert(message.end(), share_a.begin(), share_a.end());
    message.push_back(3);
    message.insert(message.end(), ad_a.begin(), ad_a.end());
    cpace::Tag expected{}, tag{};
    crypto_auth_hmacsha512_state mac{};
    crypto_auth_hmacsha512_init(&mac, key.data(), key.size());
    crypto_auth_hmacsha512_update(&mac, message.data(), message.size());
    crypto_auth_hmacsha512_final(&mac, expected.data());
    CHECK(cpace::confirmation_tag(view(sid), isk, share_a, view(ad_a), tag) && tag == expected);
}

struct Side {
    std::string code{"123456"};
    std::string channel{"boards A and B"};
    std::array<std::uint8_t, 32> sid{};
};
// Both sides' result of one exchange.
std::pair<bool, bool> exchange(const Side& sa, const Side& sb) {
    const auto bytes = [](const std::string& s) {
        return cpace::View{reinterpret_cast<const std::uint8_t*>(s.data()), s.size()};
    };
    cpace::WideRandom ra{}, rb{};
    static std::mt19937 engine{539};  // repeatable test input, not a secret
    for (auto& byte : ra) byte = static_cast<std::uint8_t>(engine());
    for (auto& byte : rb) byte = static_cast<std::uint8_t>(engine());
    cpace::Party a, b;
    CHECK(a.begin(true, bytes(sa.code), bytes(sa.channel), sa.sid, ra));
    CHECK(b.begin(false, bytes(sb.code), bytes(sb.channel), sb.sid, rb));
    cpace::Tag ta{}, tb{};
    CHECK(!a.tag(ta));  // nothing to show before the other share
    CHECK(b.receive(a.share()) && a.receive(b.share()) && a.tag(ta) && b.tag(tb) && ta != tb);
    const bool a_ok = a.verify(tb), b_ok = b.verify(ta);
    CHECK(!a.receive(b.share()) && !b.receive(a.share()));  // single use
    return {a_ok, b_ok};
}

void parties() {
    const Side same{};
    CHECK(exchange(same, same) == std::make_pair(true, true));
    Side code = same, channel = same, session = same;
    code.code = "123457";
    channel.channel = "boards A and C";
    session.sid[31] = 1;
    for (const auto& other : {code, channel, session}) CHECK(exchange(same, other) == std::make_pair(false, false));

    // Its own share and tag sent back never pass, and an unusable share ends it.
    cpace::WideRandom random{};
    random.fill(7);
    const std::array<std::uint8_t, 6> digits{'1', '2', '3', '4', '5', '6'};
    cpace::Party reflected;
    CHECK(reflected.begin(true, cpace::view(digits), {}, same.sid, random) && reflected.receive(reflected.share()));
    cpace::Party bad;
    CHECK(bad.begin(true, cpace::view(digits), {}, same.sid, random) && !bad.receive(cpace::Point{}));
    cpace::Tag tag{};
    CHECK(!bad.tag(tag) && !bad.verify(tag));
    // A second try after a wrong tag is refused, also with the right one.
    cpace::Party a, b;
    cpace::WideRandom other{};
    other.fill(9);
    CHECK(a.begin(true, cpace::view(digits), {}, same.sid, random) &&
          b.begin(false, cpace::view(digits), {}, same.sid, other) && a.receive(b.share()) && b.receive(a.share()));
    CHECK(b.tag(tag) && !a.verify(cpace::Tag{}) && !a.verify(tag));
    // No randomness, no exchange.
    cpace::Party none;
    CHECK(!none.begin(true, cpace::view(digits), {}, same.sid, cpace::WideRandom{}));
}
}  // namespace

int main() {
    published_vectors();
    parties();
    std::cout << "PASS 2 CPace groups\n";
}
