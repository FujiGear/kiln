// SPDX-License-Identifier: MIT
// client-offline-harness <request.json> <proof.json>: the offline client proof (client_offline_host.h) with the generated schema.
// kilnctl regproof (client_offline.rs) writes the request and builds this with client_offline_harness.sh; Linux only, no game process.
// Exit 0: the proof was written (its samples say what was proven); 1: refused (an identity does not hold, an input is missing);
// 2: usage.
#include <cstdio>
#include <fstream>
#include <sstream>

#include "../registry/schema_ir.h"
#include "client_offline_host.h"

int main(int argc, char** argv) {
    if (argc != 3) {
        std::fprintf(stderr, "usage: client-offline-harness <request.json> <proof.json>\n");
        return 2;
    }
    std::ifstream in(argv[1], std::ios::binary);
    std::ostringstream text;
    text << in.rdbuf();
    const kc::registry::json req = kc::registry::json::parse(text.str(), nullptr, false);
    std::string why;
    const kc::registry::Schema schema = kc::registry::generated_schema();
    const kc::registry::json proof = kc::registry::clientoffline::run_request(req, schema, &why);
    if (proof.is_null()) {
        std::fprintf(stderr, "client-offline-harness: refused: %s\n", why.c_str());
        return 1;
    }
    std::ofstream out(argv[2], std::ios::binary | std::ios::trunc);
    out << proof.dump(1) << "\n";
    if (!out.flush()) {
        std::fprintf(stderr, "client-offline-harness: %s cannot be written\n", argv[2]);
        return 1;
    }
    std::printf("client-offline-harness: %zu sample(s), %zu row(s) not sampled -> %s\n", proof["samples"].size(), proof["unsampled"].size(), argv[2]);
    return 0;
}
