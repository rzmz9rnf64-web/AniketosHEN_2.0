/* Project ApexHEN — launch plan: turns enabled patch entries into ordered
 * write operations ready for the launch applier (Milestone 2). Pure logic, no
 * platform calls, unit-tested on the host.
 *
 * Address semantics mirror ps-patch-system:
 *   resolved = map_base + (Address - ImageBase)
 * ImageBase defaults to 0x400000 (NO_ASLR_ADDR) when the Metadata omits it.
 */
#pragma once

#include "apex/patches/patch_registry.hpp"
#include "apex/patches/patch_types.hpp"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace apex::patches {

constexpr uint64_t kDefaultImageBase = 0x400000ull;
constexpr uint32_t kDefaultJumpSize = 5;

enum class PlanOpKind {
  Write = 0,       // byte/bytes16/32/64/float32/64/utf8/utf16/bytes
  MaskWrite = 1,   // scan Address pattern, write Value bytes at found + Offset
  MaskJump32 = 2,  // scan Address pattern, write Value at cave (Target pattern),
                   // then jump patch (E9 rel32) back to found + Offset
};

inline const char *plan_op_kind_name(PlanOpKind kind) {
  switch (kind) {
  case PlanOpKind::Write:
    return "write";
  case PlanOpKind::MaskWrite:
    return "mask";
  case PlanOpKind::MaskJump32:
    return "mask_jump32";
  }
  return "unknown";
}

struct PlannedOp {
  std::string patch_key;
  std::size_t line_index = 0;
  PlanOpKind kind = PlanOpKind::Write;
  uint64_t address = 0;      // raw Address (Write)
  uint64_t image_base = kDefaultImageBase;
  std::vector<uint8_t> bytes;
  std::vector<int> pattern;      // -1 wildcard, 0..255 literal
  std::vector<int> jump_target;  // MaskJump32 Target pattern
  int64_t offset = 0;            // MaskWrite / MaskJump32 signed Offset
  uint32_t jump_size = kDefaultJumpSize;

  /* resolved address for a running module with the given map base. */
  uint64_t resolved(uint64_t map_base) const {
    return map_base + (address - image_base);
  }
};

struct PlanIssue {
  std::string patch_key;
  std::size_t line_index = 0;
  std::string message;
};

struct LaunchPlan {
  std::string title_id;
  std::string app_ver;
  std::vector<PlannedOp> ops;
  std::vector<PlanIssue> issues;
  std::vector<std::string> applied_keys; // keys that produced >= 1 op
  std::vector<std::string> skipped_keys; // enabled but unusable
};

/* Addresses: 0x/#/$ = hex, leading 0 = octal, otherwise decimal (stoull base 0
 * behaviour as in ps-patch-system), with a hex fallback for bare a-f digits. */
bool parse_patch_address(const std::string &text, uint64_t *out);
bool parse_signed_offset(const std::string &text, int64_t *out);

/* Builds the ordered operation list for the enabled, compatible patches of
 * one game. An entry with any invalid line is skipped entirely (issue
 * recorded) so a half-applied patch cannot corrupt memory. */
LaunchPlan build_launch_plan(const PatchRegistry &registry, const GameInfo &game);

} // namespace apex::patches
