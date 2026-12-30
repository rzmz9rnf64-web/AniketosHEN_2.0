/* Project ApexHEN — launch plan builder implementation. */
#include "apex/patches/patch_plan.hpp"

#include "apex/patches/patch_lines.hpp"

#include <cctype>
#include <cstdio>
#include <cstdlib>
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
    plan.ops.insert(plan.ops.end(), patch_ops.begin(), patch_ops.end());
  }
  return plan;
}

} // namespace apex::patches
