// SPDX-License-Identifier: MIT
// Linux driver for ShroudForge's static profile rebase (adapted from ShroudForge, MIT, Copyright (c) 2026 bonsaibauer:
// modules/game-profile-discovery/tools/profile_rebase_report.cpp, main, without the live-evidence option). A local
// analysis tool: it reads two exe files and a profile, runs nothing.
// usage: sfrebase <source.exe> <target.exe> <baseline.json> <candidate-id> <report.json> <target-kfc-file>
#include "game-profile-discovery/rebase_profile_contract.h"
#include <array>
#include <fstream>
#include <iostream>
namespace fs = std::filesystem;
using json = nlohmann::json;
using namespace GameProfileDiscovery::Detail;
static json identity_json(const GameProfileDiscovery::ImageIdentity& i) {
    return {{"target", i.target}, {"sha256", i.sha256}, {"timestamp", i.timestamp}, {"size", i.size}, {"kfcFormat", i.kfc_format}};
}
int main(int argc, char** argv) try {
    if (argc != 7) { std::cerr << "usage: sfrebase <source.exe> <target.exe> <baseline.json> <id> <report.json> <target.kfc>\n"; return 64; }
    std::ifstream ps(argv[3], std::ios::binary);
    const auto baseline = json::parse(ps);
    auto source = ReadImage(argv[1], false);
    auto target = ReadImage(argv[2], false);
    {
        std::ifstream kfc(argv[6], std::ios::binary);
        std::array<char, 4> h{};
        if (!kfc.read(h.data(), 4) || h[0] != 'K' || h[1] != 'F' || h[2] != 'C' || (h[3] != '3' && h[3] != '4'))
            throw std::runtime_error("target-kfc-format-unavailable");
        target.identity.kfc_format = static_cast<std::uint8_t>(h[3] - '0');
    }
    const auto& bi = baseline.at("image");
    if (source.identity.sha256 != bi.at("sha256").get<std::string>() || source.identity.timestamp != bi.at("timestamp").get<std::uint32_t>() ||
        source.identity.size != bi.at("size").get<std::uint32_t>())
        throw std::runtime_error("cached-source-does-not-match-baseline-profile");
    source.identity.target = baseline.at("target").get<std::string>();
    if (target.identity.target != source.identity.target || target.identity.kfc_format != baseline.at("kfcFormat").get<std::uint8_t>())
        throw std::runtime_error("target-executable-or-kfc-format-does-not-match-baseline");
    json rebased, evidence;
    const bool complete = RebaseProfile(source, target, baseline, rebased, evidence);
    if (complete) {
        rebased["id"] = std::string(argv[4]);
        rebased["image"]["sha256"] = target.identity.sha256;
        rebased["image"]["timestamp"] = target.identity.timestamp;
        rebased["image"]["size"] = target.identity.size;
    }
    json report{{"schemaVersion", 1}, {"complete", complete}, {"staticComplete", complete}, {"source", identity_json(source.identity)},
        {"target", identity_json(target.identity)}, {"evidence", std::move(evidence)}};
    if (complete) report["candidateProfile"] = std::move(rebased);
    else if (!rebased.is_null()) report["partialProfile"] = std::move(rebased);
    std::ofstream out(argv[5], std::ios::binary | std::ios::trunc);
    out << report.dump(2) << "\n";
    std::cout << (complete ? "profile contract resolved" : "profile contract unresolved") << "; report: " << argv[5] << '\n';
    return complete ? 0 : 2;
} catch (const std::exception& e) {
    std::cerr << "profile rebase report failed: " << e.what() << '\n';
    return 1;
}
