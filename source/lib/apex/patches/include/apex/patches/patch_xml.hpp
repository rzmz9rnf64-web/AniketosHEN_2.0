/* Project ApexHEN — XML patch document parser. */
#pragma once

#include "apex/patches/patch_types.hpp"

#include <string>
#include <vector>

namespace apex::patches {

/* Parses a GoldHEN / ps-patch-system style <Patch> document. Never throws.
 * Malformed input is reported through issues and yields whatever complete
 * Metadata entries could be recovered (usually none). The key of each entry
 * is left empty until a game title id is matched (see patch_registry). */
std::vector<PatchEntry>
parse_patch_xml(const std::string &text, const std::string &source,
                std::vector<ParseIssue> &issues);

} // namespace apex::patches
