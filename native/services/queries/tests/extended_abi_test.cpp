// SPDX-License-Identifier: MIT
#include <cstdio>
#include "services/kiln_queries.h"
int main() {
    int failed = 0;
    if (sizeof(KilnQueriesApi) < 120) { std::puts("FAIL: native path submit_ex / poll_ex slots are absent"); ++failed; }
    if (offsetof(KilnQueriesApi,path_submit_ex)!=104 || offsetof(KilnQueriesApi,path_poll_ex)!=112) {
        std::puts("FAIL: extended path slots were not appended after the old table"); ++failed;
    }
    std::printf("extended_abi_test: 2 checks, %d failures\n", failed);
    return failed ? 1 : 0;
}
