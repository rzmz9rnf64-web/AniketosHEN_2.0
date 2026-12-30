/* Project ApexHEN — launch plan builder implementation. */
#include "apex/patches/patch_plan.hpp"

#include "apex/patches/patch_lines.hpp"

#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>

namespace apex::patches {
namespace {

bool digits_only(const std::string &s, int base) {
  if (s.empty())
    return false;
  for (char ch : s) {
    const unsigned char c = static_cast<unsigned char>(ch);
    if (base == 8 && (c < '0' || c > '7'))
      return false;
    if (base == 10 && !std::isdigit(c))
      return false;
    if (base == 16 && !std::isxdigit(c))
      return false;
  }
  return true;
}

bool parse_uint(const std::string &digits, int base, uint64_t *out) {
  if (!digits_only(digits, base))
    return false;
  uint64_t value = 0;
  for (char ch : digits) {
    const unsigned char c = static_cast<unsigned char>(ch);
    uint64_t digit = 0;
    if (c >= '0' && c <= '9')
      digit = c - '0';
    else if (c >= 'a' && c <= 'f')
      digit = 10 + (c - 'a');
    else if (c >= 'A' && c <= 'F')
      digit = 10 + (c - 'A');
    else
      return false;
    if (digit >= static_cast<uint64_t>(base))
      return false;
    if (value > (std::numeric_limits<uint64_t>::max() - digit) /
                    static_cast<uint64_t>(base))
      return false;
    value = value * static_cast<uint64_t>(base) + digit;
  }
  *out = value;
  return true;
}

} // namespace

bool parse_patch_address(const std::string &text, uint64_t *out) {
  std::string s = trim_ascii(text);
  if (s.empty())
    return false;
  if (s[0] == '+')
    s.erase(0, 1);
  if (s.size() >= 2 && s[0] == '0' && (s[1] == 'x' || s[1] == 'X'))
    return parse_uint(s.substr(2), 16, out);
  if (s.size() >= 2 && (s[0] == '#' || s[0] == '$'))
    return parse_uint(s.substr(1), 16, out);
  if (s.size() > 1 && s[0] == '0' && digits_only(s, 8))
    return parse_uint(s, 8, out);
  if (digits_only(s, 10))
    return parse_uint(s, 10, out);
  if (digits_only(s, 16))
    return parse_uint(s, 16, out);
  return false;
}

bool parse_signed_offset(const std::string &text, int64_t *out) {
  std::string s = trim_ascii(text);
  if (s.empty()) {
    *out = 0;
    return true;
  }
  bool negative = false;
  if (s[0] == '+' || s[0] == '-') {
    negative = s[0] == '-';
    s.erase(0, 1);
  }
  uint64_t magnitude = 0;
  if (!parse_patch_address(s, &magnitude))
    return false;
  if (magnitude > static_cast<uint64_t>(std::numeric_limits<int64_t>::max()))
    return false;
  *out = negative ? -static_cast<int64_t>(magnitude)
                  : static_cast<int64_t>(magnitude);
  return true;
}

LaunchPlan build_launch_plan(const PatchRegistry &registry,
                             const GameInfo &game) {
  LaunchPlan plan;
  plan.title_id = game.title_id;
  plan.app_ver = game.app_ver;

  const std::vector<PatchView> views = registry.list_for_game(game);
  for (const PatchView &view : views) {
    if (!registry.is_enabled(view.key))
      continue;

    if (!view.compatible) {
      plan.skipped_keys.push_back(view.key);
      std::string reason = !view.valid
                               ? "skipped: " + view.problem
                               : std::string("skipped: ") +
                                     compatibility_name(view.compatibility);
      plan.issues.push_back({view.key, 0, reason});
      continue;
    }

    uint64_t image_base = kDefaultImageBase;
    if (!trim_ascii(view.entry.image_base).empty()) {
      if (!parse_patch_address(view.entry.image_base, &image_base)) {
        plan.skipped_keys.push_back(view.key);
        plan.issues.push_back({view.key, 0,
                               "skipped: ImageBase is not a number"});
        continue;
      }
    }

    std::vector<PlannedOp> patch_ops;
    std::vector<PlanIssue> patch_issues;
    bool ok = true;
    for (std::size_t i = 0; i < view.entry.lines.size(); ++i) {
      const PatchLine &line = view.entry.lines[i];
      std::string error;
      if (!validate_line(line, error)) {
        patch_issues.push_back({view.key, i, error});
        ok = false;
        break;
      }
      const std::string type = lowercase_ascii(trim_ascii(line.type));
      PlannedOp op;
      op.patch_key = view.key;
      op.line_index = i;
      op.image_base = image_base;
      if (type == "mask" || type == "mask_jump32") {
        op.kind = type == "mask" ? PlanOpKind::MaskWrite : PlanOpKind::MaskJump32;
        if (!parse_mask(line.address, op.pattern)) {
          patch_issues.push_back({view.key, i, "address is not a valid mask pattern"});
          ok = false;
          break;
        }
        std::string byte_error;
        if (!build_line_bytes(line, op.bytes, byte_error)) {
          patch_issues.push_back({view.key, i, byte_error});
          ok = false;
          break;
        }
        if (!parse_signed_offset(line.offset, &op.offset)) {
          patch_issues.push_back({view.key, i, "Offset is not a number"});
          ok = false;
          break;
        }
        if (op.kind == PlanOpKind::MaskJump32) {
          if (!parse_mask(line.target, op.jump_target)) {
            patch_issues.push_back({view.key, i, "Target is not a valid mask pattern"});
            ok = false;
            break;
          }
          if (!trim_ascii(line.size).empty()) {
            uint64_t size_value = 0;
            if (!parse_patch_address(line.size, &size_value) ||
                size_value < kDefaultJumpSize || size_value > 64) {
              patch_issues.push_back({view.key, i, "Size must be between 5 and 64"});
              ok = false;
              break;
            }
            op.jump_size = static_cast<uint32_t>(size_value);
          }
        }
      } else {
        op.kind = PlanOpKind::Write;
        uint64_t address = 0;
        if (!parse_patch_address(line.address, &address)) {
          patch_issues.push_back({view.key, i, "Address is not a number"});
          ok = false;
          break;
        }
        op.address = address;
        std::string byte_error;
        if (!build_line_bytes(line, op.bytes, byte_error)) {
          patch_issues.push_back({view.key, i, byte_error});
          ok = false;
          break;
        }
      }
      patch_ops.push_back(std::move(op));
    }

    if (!ok || patch_ops.empty()) {
      plan.skipped_keys.push_back(view.key);
      if (patch_issues.empty())
        patch_issues.push_back({view.key, 0, "patch has no usable lines"});
      plan.issues.insert(plan.issues.end(), patch_issues.begin(),
                         patch_issues.end());
      continue;
    }

    plan.applied_keys.push_back(view.key);
    if (plan.module.empty()) {
      const std::string elf = trim_ascii(view.entry.app_elf);
      if (!elf.empty())
        plan.module = elf;
    }
    plan.ops.insert(plan.ops.end(), patch_ops.begin(), patch_ops.end());
  }
  if (plan.module.empty())
    plan.module = "eboot.bin";
  return plan;
}

bool encode_jump32(uint64_t source, uint64_t destination,
                   std::vector<uint8_t> *out) {
  if (out == nullptr)
    return false;
  const int64_t delta =
      static_cast<int64_t>(destination) - static_cast<int64_t>(source + 5);
  if (delta < std::numeric_limits<int32_t>::min() ||
      delta > std::numeric_limits<int32_t>::max())
    return false;
  out->assign(5, 0);
  (*out)[0] = 0xE9;
  const int32_t rel = static_cast<int32_t>(delta);
  std::memcpy(out->data() + 1, &rel, sizeof(rel));
  return true;
}

uint64_t find_mask(PlanMemory &memory, uint64_t start, uint64_t limit,
                   const std::vector<int> &pattern, std::size_t chunk) {
  const std::size_t length = pattern.size();
  if (length == 0 || limit < length)
    return 0;
  if (chunk < length)
    chunk = length;
  std::vector<uint8_t> buffer(chunk + length - 1);
  uint64_t offset = 0;
  while (offset + length <= limit) {
    const uint64_t remaining = limit - offset;
    const std::size_t wanted = static_cast<std::size_t>(
        remaining < buffer.size() ? remaining : buffer.size());
    if (wanted < length)
      break;
    if (!memory.read(start + offset, buffer.data(), wanted)) {
      offset += chunk;
      continue;
    }
    for (std::size_t at = 0; at + length <= wanted; ++at) {
      bool matched = true;
      for (std::size_t i = 0; i < length; ++i) {
        if (pattern[i] >= 0 &&
            buffer[at + i] != static_cast<uint8_t>(pattern[i])) {
          matched = false;
          break;
        }
      }
      if (matched)
        return start + offset + at;
    }
    if (wanted < buffer.size())
      break;
    offset += chunk;
  }
  return 0;
}

namespace {

bool write_bytes(PlanMemory &memory, uint64_t address,
                 const std::vector<uint8_t> &bytes) {
  if (bytes.empty())
    return true;
  return memory.write(address, bytes.data(), bytes.size());
}

uint64_t shifted_site(uint64_t found, int64_t offset) {
  if (offset >= 0)
    return found + static_cast<uint64_t>(offset);
  const uint64_t back =
      static_cast<uint64_t>(-(offset + 1)) + 1; // safe for INT64_MIN
  return back > found ? 0 : found - back;
}

OpResult apply_one_op(const PlannedOp &op, PlanMemory &memory,
                      uint64_t map_base, uint64_t scan_limit) {
  OpResult result;
  result.patch_key = op.patch_key;
  result.line_index = op.line_index;
  result.kind = op.kind;

  if (op.kind == PlanOpKind::Write) {
    const uint64_t site = op.resolved(map_base);
    result.site = site;
    result.status =
        write_bytes(memory, site, op.bytes) ? OpStatus::Applied
                                            : OpStatus::WriteFailed;
    return result;
  }

  const uint64_t found = find_mask(memory, map_base, scan_limit, op.pattern);
  if (found == 0) {
    result.status = OpStatus::PatternNotFound;
    return result;
  }
  const uint64_t site = shifted_site(found, op.offset);
  if (site == 0) {
    result.status = OpStatus::WriteFailed;
    return result;
  }
  result.site = site;

  if (op.kind == PlanOpKind::MaskWrite) {
    result.status =
        write_bytes(memory, site, op.bytes) ? OpStatus::Applied
                                            : OpStatus::WriteFailed;
    return result;
  }

  const uint64_t cave = find_mask(memory, map_base, scan_limit, op.jump_target);
  if (cave == 0) {
    result.status = OpStatus::TargetNotFound;
    return result;
  }
  const uint64_t cave_end = cave + op.bytes.size();
  std::vector<uint8_t> jump_back;
  if (op.jump_size < kDefaultJumpSize ||
      !encode_jump32(cave_end, site + op.jump_size, &jump_back)) {
    result.status = OpStatus::JumpOutOfRange;
    return result;
  }
  std::vector<uint8_t> jump_in_raw;
  if (!encode_jump32(site, cave, &jump_in_raw)) {
    result.status = OpStatus::JumpOutOfRange;
    return result;
  }
  std::vector<uint8_t> jump_in(op.jump_size, 0x90);
  std::memcpy(jump_in.data(), jump_in_raw.data(), jump_in_raw.size());

  if (!write_bytes(memory, cave, op.bytes) ||
      !write_bytes(memory, cave_end, jump_back) ||
      !write_bytes(memory, site, jump_in)) {
    result.status = OpStatus::WriteFailed;
    return result;
  }
  result.status = OpStatus::Applied;
  return result;
}

} // namespace

PatchApplyReport apply_launch_plan(const LaunchPlan &plan, PlanMemory &memory,
                                   uint64_t map_base, uint64_t scan_limit) {
  PatchApplyReport report;
  report.title_id = plan.title_id;
  report.app_ver = plan.app_ver;

  std::size_t index = 0;
  while (index < plan.ops.size()) {
    const std::string patch_key = plan.ops[index].patch_key;
    bool patch_ok = true;
    while (index < plan.ops.size() && plan.ops[index].patch_key == patch_key) {
      if (patch_ok) {
        const OpResult result =
            apply_one_op(plan.ops[index], memory, map_base, scan_limit);
        report.results.push_back(result);
        if (result.status == OpStatus::Applied)
          ++report.ops_applied;
        else {
          ++report.ops_failed;
          patch_ok = false;
        }
      }
      ++index;
    }
    if (patch_ok)
      report.applied_keys.push_back(patch_key);
    else
      report.failed_keys.push_back(patch_key);
  }
  return report;
}

} // namespace apex::patches
