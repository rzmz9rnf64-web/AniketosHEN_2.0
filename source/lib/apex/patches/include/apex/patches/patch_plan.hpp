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
/* Default scanner window (bytes past the module base) used when the caller
 * does not know the module extent. */
constexpr uint64_t kDefaultScanLimit = 64ull * 1024ull * 1024ull;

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
  std::string module; // AppElf of the first applied patch ("eboot.bin" default)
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

/* ---- Execution (util launch hook; host-tested with a flat memory mock) --- */

/* Memory view the applier works on. On the console the launch hook wraps the
 * cheat IMemoryBackend (copyin/copyout); host tests back it with a buffer. */
class PlanMemory {
public:
  virtual ~PlanMemory() = default;
  virtual bool read(uint64_t address, void *buffer, std::size_t length) = 0;
  virtual bool write(uint64_t address, const void *buffer, std::size_t length) = 0;
};

/* Scans [start, start + limit) for the first match of pattern (-1 is a
 * wildcard). Returns the match address, or 0 when none was found. */
uint64_t find_mask(PlanMemory &memory, uint64_t start, uint64_t limit,
                   const std::vector<int> &pattern,
                   std::size_t chunk = 64u * 1024u);

/* "E9 rel32" jump instruction from source to destination (the instruction
 * ends at source + 5). Returns false when the displacement does not fit in
 * int32 or out is null. */
bool encode_jump32(uint64_t source, uint64_t destination,
                   std::vector<uint8_t> *out);

enum class OpStatus {
  Applied = 0,
  PatternNotFound = 1, // mask pattern not found in the module
  TargetNotFound = 2,  // mask_jump32 cave Target not found
  ReadFailed = 3,
  WriteFailed = 4,
  JumpOutOfRange = 5, // E9 rel32 displacement does not fit in int32
};

inline const char *op_status_name(OpStatus status) {
  switch (status) {
  case OpStatus::Applied:
    return "applied";
  case OpStatus::PatternNotFound:
    return "pattern_not_found";
  case OpStatus::TargetNotFound:
    return "target_not_found";
  case OpStatus::ReadFailed:
    return "read_failed";
  case OpStatus::WriteFailed:
    return "write_failed";
  case OpStatus::JumpOutOfRange:
    return "jump_out_of_range";
  }
  return "unknown";
}

struct OpResult {
  std::string patch_key;
  std::size_t line_index = 0;
  PlanOpKind kind = PlanOpKind::Write;
  OpStatus status = OpStatus::Applied;
  uint64_t site = 0; // address patched (found + offset for masks); 0 on miss
};

struct PatchApplyReport {
  std::string title_id;
  std::string app_ver;
  std::size_t ops_applied = 0;
  std::size_t ops_failed = 0;
  std::vector<OpResult> results;
  std::vector<std::string> applied_keys; // every line of the patch applied
  std::vector<std::string> failed_keys;  // first failing line skipped the rest
};

/* Applies one launch plan against a module mapped at map_base.
 * Write:        write bytes at resolved(map_base).
 * MaskWrite:    scan for pattern in [map_base, map_base + scan_limit), then
 *               write bytes at found + offset.
 * MaskJump32:   scan the site like MaskWrite, scan Target for the cave, write
 *               the cave bytes, append an E9 jump back to site + jump_size at
 *               cave + bytes.size(), and an E9 jump into the cave at site
 *               padded with 0x90 to jump_size bytes.
 * The first failed line of a patch skips that patch's remaining lines (they
 * do not appear in results); other patches still run. */
PatchApplyReport apply_launch_plan(const LaunchPlan &plan, PlanMemory &memory,
                                   uint64_t map_base,
                                   uint64_t scan_limit = kDefaultScanLimit);

} // namespace apex::patches
