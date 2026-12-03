// SPDX-License-Identifier: MIT
// Exact-image runtime profile catalog. No compiled profile fallback in the
// shipped DLL.
#pragma once
#include "identity.h"
#include "kiln_api.h"
#include <deque>
#include <filesystem>
#include <string>
#include <vector>

namespace kiln::engine {
class ProfileCatalog {
  public:
    // Startup only. Returned profile, leaves, strings and reason live until the
    // next load or destruction. A candidate whose identity cannot be read, or
    // that names this image and is invalid, holds the catalog: it must not
    // conceal a second exact match. A readable profile of another exe cannot be
    // one, so it is not validated further. `label` names the folder in reasons.
    Selection load(const std::filesystem::path& side_directory, const ImageFacts& image,
                   const std::string& label = "the engine profile folder");
    Selection load(const KilnApi* api, const ImageFacts& image);

  private:
    std::deque<std::string> strings_;
    std::vector<std::vector<Leaf>> leaves_;
    std::vector<Profile> profiles_;
    std::string error_;
    const char* keep(std::string value);
};
} // namespace kiln::engine
