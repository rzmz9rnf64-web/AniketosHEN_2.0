/* Project ApexHEN — patch line validation and value encoding. */
#pragma once

#include "apex/patches/patch_types.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace apex::patches {

std::string trim_ascii(const std::string &text);
std::string lowercase_ascii(const std::string &text);

/* Strict unsigned integer parse: optional +/-, 0x hex prefix or decimal. */
bool parse_u64(const std::string &text, uint64_t *out);
bool parse_f64(const std::string &text, double *out);

bool is_supported_line_type(const std::string &type);

/* Decodes the Value field of a line into bytes according to its Type.
 * mask lines produce the fixed bytes (wildcards are zero) and can be
 * decoded token-by-token with parse_mask(). */
bool build_line_bytes(const PatchLine &line, std::vector<uint8_t> &bytes,
                      std::string &error);

/* mask / mask_jump32 pattern: each token is -1 (wildcard ?? or **) or 0..255. */
bool parse_mask(const std::string &pattern, std::vector<int> &tokens);

/* Full validation of one line; returns false and fills error on failure. */
bool validate_line(const PatchLine &line, std::string &error);

/* Dotted numeric version normalization: "01.017.000" and "1.17" compare
 * equal after padding with zeros. */
bool normalize_version(const std::string &text, std::vector<uint32_t> &parts);
bool versions_compatible(const std::string &patch_app_ver,
                         const std::string &installed_app_ver);

/* FNV-1a 64 key over title id, title, name, app version and app elf. */
uint64_t fnv1a64(uint64_t seed, const std::string &text);
std::string patch_key(const std::string &title_id, const PatchEntry &entry);

} // namespace apex::patches
