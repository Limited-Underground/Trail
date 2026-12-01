// OTGC v1 group member messages (operations 10 to 12) against the shared
// vector file the Console simulator tests also read. Wire only.
#include "opentrail/companion_group_configuration.hpp"

#include <algorithm>
#include <array>
#include <cstdio>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

using namespace opentrail::companion;

namespace {
int failures = 0;
void check(bool ok, const std::string& what) {
    if (!ok) { ++failures; std::fprintf(stderr, "FAIL %s\n", what.c_str()); }
}

std::vector<std::uint8_t> hex(const std::string& text) {
    std::vector<std::uint8_t> out;
    for (std::size_t i = 0; i + 1 < text.size(); i += 2)
        out.push_back(static_cast<std::uint8_t>(std::stoul(text.substr(i, 2), nullptr, 16)));
    return out;
}

struct Row { std::string name, type; bool accepted; std::vector<std::uint8_t> bytes; };

std::vector<Row> load(const char* path) {
    std::ifstream in(path);
    std::vector<Row> rows;
    std::string line;
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty() || line[0] == '#') continue;
        std::istringstream fields(line);
        Row row;
        std::string accepted, bytes;
        std::getline(fields, row.name, '\t');
        std::getline(fields, row.type, '\t');
        std::getline(fields, accepted, '\t');
        std::getline(fields, bytes, '\t');
        row.accepted = accepted == "1";
        row.bytes = hex(bytes);
        rows.push_back(row);
    }
    return rows;
}

template<class Decode, class Encode>
void round_trip(const Row& row, Decode decode, Encode encode) {
    const auto decoded = decode(row.bytes.data(), row.bytes.size());
    check(decoded.decoded() == row.accepted, row.name + " acceptance");
    if (!decoded.decoded()) return;
    const auto op = static_cast<std::uint8_t>(decoded.value.operation);
    check(op >= 10 && op <= 12, row.name + " operation");
    std::array<std::uint8_t, kConfigurationPayloadBytes> out{};
    const auto encoded = encode(decoded.value, out.data(), out.size());
    check(encoded.encoded() && encoded.encoded_bytes == row.bytes.size() &&
          std::equal(row.bytes.begin(), row.bytes.end(), out.begin()), row.name + " round trip");
}
}  // namespace

int main(int argc, char** argv) {
    if (argc != 2) { std::fprintf(stderr, "usage: %s vectors.tsv\n", argv[0]); return 2; }
    const auto rows = load(argv[1]);
    check(rows.size() >= 39, "vector count");
    std::size_t commands = 0, results = 0;
    for (const auto& row : rows) {
        if (row.type == "command") {
            ++commands;
            round_trip(row, decode_group_configuration_command, encode_group_configuration_command);
        } else if (row.type == "result") {
            ++results;
            round_trip(row, decode_group_configuration_result, encode_group_configuration_result);
        } else {
            check(false, row.name + " type");
        }
    }
    if (failures) return 1;
    std::printf("PASS %zu group message vectors (%zu command, %zu result)\n", rows.size(), commands, results);
    return 0;
}
