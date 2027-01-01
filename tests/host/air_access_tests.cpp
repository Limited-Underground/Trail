// The waits before the air (I-633): the rules, and several boards on one
// simulated channel, with the way it was before and as it is now.
//
// The channel is a model, not a measurement. Assumed: a check misses 5 % of the
// frames on the air, half of the overlapping frames are still read, 1 % of the
// others are lost, boards start to send 3 ms after a check, and boards of one
// group hear each other. A check ends the reception of a frame on its way in;
// now none is made once that frame's header (6 ms) was read. Each board handles one frame per pass of its loop.

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <deque>
#include <random>
#include <vector>

#include "opentrail/air_access.hpp"
#include "opentrail/lora_airtime.hpp"

#define CHECK(x) \
    do { \
        if (!(x)) { \
            std::fprintf(stderr, "failed at line %d: %s\n", __LINE__, #x); \
            std::exit(1); \
        } \
    } while (false)

namespace {
using opentrail::radio::AirAccess;
using opentrail::radio::AirPriority;

unsigned groups = 0;

void rules() {
    // Every wait of "Need assistance" ends before the first of a routine frame
    // or a location can, and a confirmation goes at once.
    const auto prompt = AirAccess::waits(AirPriority::prompt), urgent = AirAccess::waits(AirPriority::urgent),
               normal = AirAccess::waits(AirPriority::normal), background = AirAccess::waits(AirPriority::background);
    CHECK(prompt.first_to == 0);
    CHECK(urgent.first_to <= normal.first_from && normal.first_from < background.first_from);
    CHECK(urgent.busy_to <= normal.busy_from && normal.busy_from < background.busy_from);

    std::mt19937 random(1);
    for (const auto p : {AirPriority::prompt, AirPriority::urgent, AirPriority::normal, AirPriority::background}) {
        const auto w = AirAccess::waits(p);
        std::uint64_t shortest = UINT64_MAX, longest = 0;
        for (int i = 0; i < 2000; ++i) {
            AirAccess a;
            a.queued(p, 1000, random());
            CHECK(a.try_ms() >= 1000U + w.first_from && a.try_ms() <= 1000U + w.first_to);
            CHECK(!a.may_try(a.try_ms() - 1) && a.may_try(a.try_ms()));
            // A busy channel: it stays until its time is over, however often.
            auto now = a.try_ms();
            unsigned tries = 1;
            while (a.busy(now, random())) {
                CHECK(a.try_ms() >= now + w.busy_from && a.try_ms() <= now + w.busy_most);
                now = a.try_ms();
                ++tries;
            }
            CHECK(now < 1000 + AirAccess::kLimitMs && now + w.busy_most >= 1000 + AirAccess::kLimitMs);
            CHECK(tries >= 3);
            shortest = std::min<std::uint64_t>(shortest, tries);
            longest = std::max<std::uint64_t>(longest, tries);
        }
        CHECK(shortest < longest);
    }

    // A waiting location with "Need assistance" behind it.
    AirAccess a;
    a.queued(AirPriority::background, 1000, 240);
    CHECK(a.try_ms() == 1300);
    a.raise(AirPriority::urgent, 1050, 7);
    CHECK(a.priority() == AirPriority::urgent && a.try_ms() == 1057);
    a.raise(AirPriority::normal, 1051, 0);
    CHECK(a.priority() == AirPriority::urgent && a.try_ms() == 1057);
    while (a.busy(a.try_ms(), 50)) {}
    CHECK(a.try_ms() >= 1000 + AirAccess::kLimitMs && a.try_ms() < 1000 + AirAccess::kLimitMs + 300);
    ++groups;
}

std::uint64_t airtime_ms(std::size_t bytes) {
    static const opentrail::radio::LoRaAirtimeSettings settings{500000, 8, 7, 5, true, true, false};
    return (opentrail::radio::calculate_lora_airtime(settings, bytes).airtime_us + 999) / 1000;
}

struct Case {
    unsigned boards;
    double text_every_s;    // each board's routine group text
    double hidden_percent;  // of the pairs of boards in different groups
};
struct Result {
    double urgent_median_s{0}, urgent_p95_s{0}, urgent_reached{0};
    double routine_median_s{0}, routine_reached{0};
    double air{0};
    unsigned given_up{0}, lists{0};
};

enum class Kind : std::uint8_t { text, urgent, location, list, answer };
struct Frame {
    Kind kind{};
    unsigned from{}, to{}, message{}, job{};
    std::size_t bytes{};
};
struct Job {
    Kind kind{};
    unsigned to{}, message{}, id{};
    std::size_t bytes{};
    unsigned attempts{0};
    std::uint64_t next_ms{0};
};
struct Message {
    Kind kind{};
    std::uint64_t at{}, all_at{0};
    unsigned to{0}, reached{0};
};
struct Board {
    std::deque<Job> waiting;
    std::vector<Job> flying;  // at most three, one per member
    std::deque<Frame> answers, heard;
    std::vector<unsigned> seen;
    std::array<unsigned, 6> missed{};  // unanswered rounds in a row, by member
    bool queued{false};
    Frame frame{};
    AirAccess access{};
    unsigned backoffs{0};
    std::uint64_t retry_ms{0}, sending_until{0}, pass_at{0}, pause_from{0};
};
struct Air {
    Frame frame{};
    std::uint64_t from{}, until{};
    std::uint64_t cut{0};  // boards whose own check ended its reception
};

Result simulate(const Case& c, bool now_rules, unsigned seed, std::uint64_t length_ms) {
    std::mt19937 rng(seed);
    const auto chance = [&](double p) { return std::uniform_real_distribution<>(0, 1)(rng) < p; };
    const auto between = [&](std::uint64_t a, std::uint64_t b) { return a + rng() % (b - a + 1); };
    const unsigned n = c.boards;
    std::vector<std::vector<bool>> hears(n, std::vector<bool>(n, true));
    for (unsigned i = 0; i < n; ++i)
        for (unsigned j = 0; j < i; ++j)
            if (i / 6 != j / 6 && chance(c.hidden_percent / 100)) hears[i][j] = hears[j][i] = false;
    std::vector<Board> boards(n);
    std::vector<Message> messages;
    std::vector<Air> air;
    std::vector<std::uint64_t> next_text(n), next_place(n);
    std::uint64_t next_urgent = 20000, air_ms = 0;
    Result result{};
    unsigned jobs = 0;
    const auto text_gap = [&] {
        return static_cast<std::uint64_t>(std::exponential_distribution<>(1 / c.text_every_s)(rng) * 1000);
    };
    for (unsigned i = 0; i < n; ++i) {
        next_text[i] = text_gap();
        next_place[i] = between(0, 300000);
        boards[i].pass_at = between(0, 200);
    }
    const auto add = [&](unsigned from, Kind kind, std::size_t bytes, std::uint64_t t) {
        messages.push_back({kind, t});
        for (unsigned to = from / 6 * 6; to < std::min(n, from / 6 * 6 + 6); ++to) {
            if (to == from) continue;
            ++messages.back().to;
            boards[from].waiting.push_back(
                {kind, to, static_cast<unsigned>(messages.size() - 1), ++jobs, bytes});
        }
    };
    const auto finish = [&](Board& b, unsigned self, const Job& job, bool answered) {
        const bool text = job.kind == Kind::text || job.kind == Kind::urgent;
        auto& missed = b.missed[job.to % 6];
        if (answered && text) missed = 0;
        if (answered || !text) return;
        ++missed;
        // The administrator's member list: before, after every unanswered text.
        if (self % 6 == 0 && (!now_rules || missed == 2)) {
            missed = 0;
            for (int piece = 0; piece < 3; ++piece)
                b.waiting.push_front({Kind::list, job.to, job.message, ++jobs, 163});
            result.lists += 1;
        }
    };
    const auto priority = [](Kind kind) {
        return kind == Kind::answer     ? AirPriority::prompt
               : kind == Kind::urgent   ? AirPriority::urgent
               : kind == Kind::location ? AirPriority::background
                                        : AirPriority::normal;
    };
    const auto launch = [&](unsigned self, std::uint64_t t) {
        auto& b = boards[self];
        if (!b.queued || t < b.sending_until || !b.heard.empty()) return;
        if (now_rules ? !b.access.may_try(t) : t < b.retry_ms) return;
        const auto bit = std::uint64_t{1} << self;
        const auto here = [&](const Air& a) {
            return a.from <= t && t < a.until && a.frame.from != self && hears[self][a.frame.from];
        };
        bool busy = now_rules && std::any_of(air.begin(), air.end(), [&](const Air& a) {
            return here(a) && t >= a.from + 6 && !(a.cut & bit);
        });
        if (!busy)
            for (auto& a : air)
                if (here(a)) {
                    a.cut |= bit;
                    if (!chance(0.05)) busy = true;
                }
        if (!busy) {
            b.queued = false;
            const auto ms = airtime_ms(b.frame.bytes);
            air.push_back({b.frame, t + 3, t + 3 + ms});
            b.sending_until = t + 3 + ms;
            air_ms += ms;
            return;
        }
        if (now_rules) {
            if (b.access.busy(t, rng())) return;
        } else if (b.backoffs < 3) {
            ++b.backoffs;
            b.retry_ms = t + airtime_ms(b.frame.bytes) * between(1, 3);
            return;
        }
        b.queued = false;
        ++result.given_up;
        if (now_rules)  // its attempt is given back
            for (auto& job : b.flying)
                if (b.frame.kind != Kind::answer && job.id == b.frame.job) {
                    --job.attempts;
                    job.next_ms = t;
                }
    };
    const auto load = [&](unsigned self, std::uint64_t t) {
        auto& b = boards[self];
        // Work on hand moves into the free places, "Need assistance" first.
        for (std::size_t i = 0; i < b.flying.size();) {
            if (t >= b.flying[i].next_ms && b.flying[i].attempts == 4) {
                const auto job = b.flying[i];
                b.flying.erase(b.flying.begin() + static_cast<std::ptrdiff_t>(i));
                finish(b, self, job, false);
            } else ++i;
        }
        for (const bool urgent : {true, false})
            for (std::size_t i = 0; i < b.waiting.size() && b.flying.size() < 3;) {
                const auto& job = b.waiting[i];
                const bool free = std::none_of(b.flying.begin(), b.flying.end(),
                                               [&](const Job& f) { return f.to == job.to; });
                if (free && (!urgent || job.kind == Kind::urgent)) {
                    b.flying.push_back(job);
                    b.waiting.erase(b.waiting.begin() + static_cast<std::ptrdiff_t>(i));
                } else ++i;
            }
        const bool urgent_waits =
            std::any_of(b.waiting.begin(), b.waiting.end(), [](const Job& j) { return j.kind == Kind::urgent; }) ||
            std::any_of(b.flying.begin(), b.flying.end(),
                        [&](const Job& j) { return j.kind == Kind::urgent && t >= j.next_ms; });
        if (b.queued && now_rules && urgent_waits) b.access.raise(AirPriority::urgent, t, rng());
        if (b.queued || t < b.sending_until) return;
        if (!b.answers.empty()) {
            b.frame = b.answers.front();
            b.answers.pop_front();
        } else {
            Job* next = nullptr;
            for (auto& job : b.flying)
                if (t >= job.next_ms && (!next || (job.kind == Kind::urgent && next->kind != Kind::urgent))) next = &job;
            if (!next) return;
            ++next->attempts;
            next->next_ms = t + 5000;
            b.frame = {next->kind, self, next->to, next->message, next->id, next->bytes};
        }
        b.queued = true;
        b.backoffs = 0;
        b.retry_ms = t;
        b.access.queued(priority(b.frame.kind), t, rng());
    };

    for (std::uint64_t t = 0; t < length_ms; ++t) {
        if (t >= next_urgent) {
            add(between(0, n - 1), Kind::urgent, 125, t);
            next_urgent += 30000;
        }
        for (unsigned i = 0; i < n; ++i) {
            if (t >= next_text[i]) {
                add(i, Kind::text, 115, t);
                next_text[i] = t + text_gap();
            }
            if (t >= next_place[i]) {
                add(i, Kind::location, 125, t);
                next_place[i] += 300000;
            }
        }
        for (std::size_t k = 0; k < air.size(); ++k) {
            const auto a = air[k];
            if (a.until != t) continue;
            for (unsigned r = 0; r < n; ++r) {
                if (r == a.frame.from || !hears[r][a.frame.from]) continue;
                bool read = !chance(0.01) && !(a.cut & (std::uint64_t{1} << r));
                for (const auto& o : air) {
                    if (o.from == a.from && o.frame.from == a.frame.from) continue;
                    if (o.from >= a.until || o.until <= a.from) continue;
                    if (o.frame.from == r || (hears[r][o.frame.from] && chance(0.5))) read = false;
                }
                if (read && boards[r].heard.size() < 4) boards[r].heard.push_back(a.frame);
            }
        }
        if (t % 1000 == 0)
            air.erase(std::remove_if(air.begin(), air.end(), [&](const Air& a) { return a.until + 300 < t; }), air.end());
        for (unsigned i = 0; i < n; ++i) {
            auto& b = boards[i];
            if (t == b.pass_at) {
                const bool took = !b.heard.empty();
                if (took) {
                    const auto f = b.heard.front();
                    b.heard.pop_front();
                    if (f.to == i && f.kind == Kind::answer) {
                        for (std::size_t k = 0; k < b.flying.size(); ++k)
                            if (b.flying[k].id == f.job) {
                                const auto job = b.flying[k];
                                b.flying.erase(b.flying.begin() + static_cast<std::ptrdiff_t>(k));
                                finish(b, i, job, true);
                                break;
                            }
                    } else if (f.to == i) {
                        b.answers.push_back({Kind::answer, i, f.from, f.message, f.job, 68});
                        if (std::find(b.seen.begin(), b.seen.end(), f.job) == b.seen.end()) {
                            b.seen.push_back(f.job);
                            auto& m = messages[f.message];
                            if (f.kind == m.kind && ++m.reached == m.to) m.all_at = t;
                        }
                    }
                } else launch(i, t);
                b.pause_from = t + between(10, 60);
                b.pass_at = b.pause_from + 100;
            } else if (t == b.pause_from) {
                load(i, t);
            } else if (now_rules && t > b.pause_from && (t - b.pause_from) % 10 == 0) {
                launch(i, t);
            }
        }
    }
    const auto measure = [&](Kind kind, double& median, double* p95, double& reached) {
        std::vector<double> times;
        unsigned to = 0, got = 0;
        for (const auto& m : messages) {
            if (m.kind != kind || m.at + 30000 > length_ms) continue;
            to += m.to;
            got += m.reached;
            times.push_back(m.all_at ? static_cast<double>(m.all_at - m.at) / 1000 : 999);
        }
        std::sort(times.begin(), times.end());
        if (times.empty()) return;
        median = times[times.size() / 2];
        if (p95) *p95 = times[times.size() * 95 / 100];
        reached = 100.0 * got / to;
    };
    measure(Kind::urgent, result.urgent_median_s, &result.urgent_p95_s, result.urgent_reached);
    measure(Kind::text, result.routine_median_s, nullptr, result.routine_reached);
    result.air = 100.0 * static_cast<double>(air_ms) / static_cast<double>(length_ms);
    return result;
}

void several_boards(bool long_run) {
    const std::array<Case, 7> cases{{{6, 300, 0}, {12, 60, 0}, {12, 60, 30}, {20, 60, 0}, {20, 60, 30}, {50, 60, 0},
                                     {50, 60, 30}}};
    std::printf("boards text/s hidden | rules  | urgent median  p95  reached | routine median reached | air   given up lists\n");
    for (const auto& c : cases) {
        if (!long_run && c.boards > 20) continue;
        std::array<Result, 2> sum{};
        const unsigned seeds = long_run ? 6 : 3;
        for (unsigned way = 0; way < 2; ++way) {
            for (unsigned seed = 1; seed <= seeds; ++seed) {
                const auto r = simulate(c, way == 1, seed, 900000);
                sum[way].urgent_median_s += r.urgent_median_s / seeds;
                sum[way].urgent_p95_s += r.urgent_p95_s / seeds;
                sum[way].urgent_reached += r.urgent_reached / seeds;
                sum[way].routine_median_s += r.routine_median_s / seeds;
                sum[way].routine_reached += r.routine_reached / seeds;
                sum[way].air += r.air / seeds;
                sum[way].given_up += r.given_up;
                sum[way].lists += r.lists;
            }
            const auto& r = sum[way];
            std::printf("%6u %6.0f %5.0f%% | %s | %8.2f s %6.2f s %6.1f%% | %8.2f s %8.1f%% | %4.1f%% %7u %5u\n", c.boards,
                        c.text_every_s, c.hidden_percent, way ? "now   " : "before", r.urgent_median_s, r.urgent_p95_s,
                        r.urgent_reached, r.routine_median_s, r.routine_reached, r.air, r.given_up, r.lists);
        }
        CHECK(sum[1].urgent_median_s < sum[0].urgent_median_s && sum[1].urgent_p95_s <= sum[0].urgent_p95_s);
        CHECK(sum[1].urgent_reached + 0.5 >= sum[0].urgent_reached);
        if (c.boards > 20) continue;  // more than the channel and the loops carry, either way
        CHECK(sum[1].routine_reached + 0.5 >= sum[0].routine_reached);
        CHECK(sum[1].routine_median_s <= sum[0].routine_median_s * 1.05);
        CHECK(sum[1].given_up <= sum[0].given_up);
    }
    ++groups;
}

// Two boards ask for help in the same moment, on a channel others use.
void two_urgent_senders() {
    std::mt19937 rng(7);
    unsigned again = 0;
    for (int round = 0; round < 1000; ++round) {
        AirAccess a, b;
        a.queued(AirPriority::urgent, 0, rng());
        b.queued(AirPriority::urgent, 0, rng());
        // Both found the channel busy; how often do they then start within 3 ms?
        for (int tries = 0; tries < 3; ++tries) {
            const auto t = std::max(a.try_ms(), b.try_ms());
            CHECK(a.busy(t, rng()) && b.busy(t, rng()));
        }
        const auto apart = a.try_ms() > b.try_ms() ? a.try_ms() - b.try_ms() : b.try_ms() - a.try_ms();
        if (apart <= 3) ++again;
    }
    std::printf("two urgent senders after three busy checks: %u of 1000 start together\n", again);
    CHECK(again < 60);
    ++groups;
}
}  // namespace

int main(int argc, char**) {
    rules();
    two_urgent_senders();
    several_boards(argc > 1);
    std::printf("PASS %u air access groups\n", groups);
}
