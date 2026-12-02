// SPDX-License-Identifier: MIT
#include <cassert>
#include <cstdio>
#include <string_view>
#include "../login_diagnostic.h"
int main() {
    using namespace kiln::skills::diagnostic;
    assert(reset_cleared(3, 0));
    assert(!reset_cleared(3, 3));
    assert(!reset_cleared(3, 1));
    assert(!reset_cleared(0, 0));
    assert(!reset_cleared(-1, 0));
    assert(!reset_cleared(3, -1));
    assert(std::string_view(rejection_suffix(false)).find("not observed") != std::string_view::npos);
    assert(std::string_view(rejection_suffix(true)).find("skills/LoginResetCall") != std::string_view::npos);
    std::puts("test_login_diagnostic: 8 PASS, 0 FAIL");
}
