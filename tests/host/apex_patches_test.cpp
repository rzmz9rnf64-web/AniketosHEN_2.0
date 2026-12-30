/* Project ApexHEN — host-side unit tests for the game patch manager core.
 * Build: g++ -std=c++17 -Wall -Wextra -Werror -I source/lib/apex/patches/include \
 *        tests/host/apex_patches_test.cpp <four .cpp files> -o apex_patches_test */
#include "apex/patches/patch_lines.hpp"
#include "apex/patches/patch_plan.hpp"
#include "apex/patches/patch_registry.hpp"
#include "apex/patches/patch_store.hpp"
#include "apex/patches/patch_xml.hpp"

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <initializer_list>
#include <string>
#include <vector>

#ifdef _WIN32
#include <direct.h>
#else
#include <sys/stat.h>
#include <unistd.h>
#endif

using namespace apex::patches;

static int g_failures = 0;
static int g_checks = 0;

#define CHECK(cond)                                                            \
  do {                                                                         \
    ++g_checks;                                                                \
    if (!(cond)) {                                                             \
      ++g_failures;                                                            \
      std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);             \
    }                                                                          \
  } while (0)

static const char *kValidXml = R"XML(<?xml version="1.0" encoding="utf-8"?>
<!-- sample patch document -->
<Patch>
  <TitleID>
    <ID>PPSA04609</ID>
    <ID>PPSA04610</ID>
  </TitleID>
  <Metadata Title="Elden Ring" Name="Unlock 60 FPS &amp; skip intro" Note="test note"
            Author="apex-fixture" AppVer="01.017.000" AppElf="eboot.bin" ImageBase="0x0">
    <PatchList>
      <Line Type="byte" Address="0x0012A4" Value="0x90"/>
      <Line Type="bytes16" Address="123456" Value="0x1234"/>
      <Line Type="bytes32" Address="123460" Value="1"/>
      <Line Type="bytes64" Address="123464" Value="0x1122334455667788"/>
      <Line Type="float32" Address="123470" Value="1.5"/>
      <Line Type="bytes" Address="123480" Value="DE AD BE EF"/>
      <Line Type="utf8" Address="123490" Value="Hello\n"/>
      <Line Type="mask" Address="48 8B ?? ?? 89" Value="0x9090909090"/>
    </PatchList>
  </Metadata>
  <Metadata Title="Elden Ring" Name="Any-version patch" Author="apex-fixture" AppElf="eboot.bin">
    <PatchList>
      <Line Type="bytes32" Address="0x100" Value="2"/>
    </PatchList>
  </Metadata>
</Patch>
)XML";

static const char *kSecondXml = R"XML(<Patch>
  <TitleID><ID>PPSA00001</ID></TitleID>
  <Metadata Title="Other" Name="Other patch" AppVer="1.0">
    <PatchList>
      <Line Type="byte" Address="10" Value="1"/>
    </PatchList>
  </Metadata>
</Patch>)XML";

static void test_xml_parse() {
  std::vector<ParseIssue> issues;
  const auto entries = parse_patch_xml(kValidXml, "valid.xml", issues);
  CHECK(issues.empty());
  CHECK(entries.size() == 2);
  if (entries.size() != 2)
    return;
  CHECK(entries[0].name == "Unlock 60 FPS & skip intro");
  CHECK(entries[0].title == "Elden Ring");
  CHECK(entries[0].author == "apex-fixture");
  CHECK(entries[0].app_ver == "01.017.000");
  CHECK(entries[0].app_elf == "eboot.bin");
  CHECK(entries[0].title_ids.size() == 2);
  CHECK(entries[0].title_ids[0] == "PPSA04609");
  CHECK(entries[0].title_ids[1] == "PPSA04610");
  CHECK(entries[0].lines.size() == 8);
  CHECK(entries[0].lines[0].type == "byte");
  CHECK(entries[0].lines[7].size.empty());
  CHECK(entries[1].name == "Any-version patch");
  CHECK(entries[1].app_ver.empty());
  CHECK(entries[1].lines.size() == 1);
}

static void test_xml_malformed() {
  std::vector<ParseIssue> issues;
  CHECK(parse_patch_xml("<Patch><Metadata Name=\"x\"", "broken.xml", issues).empty());
  CHECK(!issues.empty());

  issues.clear();
  CHECK(parse_patch_xml("not xml at all", "junk.xml", issues).empty());
  CHECK(!issues.empty());

  issues.clear();
  CHECK(parse_patch_xml("<Other><Metadata Name=\"x\"/></Other>", "root.xml", issues).empty());
  CHECK(!issues.empty());

  // Missing lines -> skipped with an issue, other entry still parsed.
  issues.clear();
  const auto partial = parse_patch_xml(
      "<Patch><TitleID><ID>PPSA1</ID></TitleID>"
      "<Metadata Name=\"no lines\"/>"
      "<Metadata Name=\"ok\"><PatchList><Line Type=\"byte\" Address=\"1\" Value=\"1\"/></PatchList></Metadata>"
      "</Patch>",
      "partial.xml", issues);
  CHECK(partial.size() == 1);
  CHECK(partial.size() == 1 && partial[0].name == "ok");
  CHECK(issues.size() == 1);
}

static void test_line_encoding() {
  std::vector<uint8_t> bytes;
  std::string error;

  PatchLine line;
  line.type = "byte";
  line.address = "0x10";
  line.value = "0x90";
  CHECK(build_line_bytes(line, bytes, error));
  CHECK(bytes.size() == 1 && bytes[0] == 0x90);

  line.type = "bytes16";
  line.value = "0x1234";
  CHECK(build_line_bytes(line, bytes, error));
  CHECK(bytes.size() == 2 && bytes[0] == 0x34 && bytes[1] == 0x12);

  line.type = "bytes32";
  line.value = "0x11223344";
  CHECK(build_line_bytes(line, bytes, error));
  CHECK(bytes.size() == 4 && bytes[0] == 0x44 && bytes[3] == 0x11);

  line.type = "bytes64";
  line.value = "0x0102030405060708";
  CHECK(build_line_bytes(line, bytes, error));
  CHECK(bytes.size() == 8 && bytes[0] == 0x08 && bytes[7] == 0x01);

  line.type = "float32";
  line.value = "1.5";
  CHECK(build_line_bytes(line, bytes, error));
  CHECK(bytes.size() == 4 && bytes[0] == 0x00 && bytes[1] == 0x00 &&
        bytes[2] == 0xc0 && bytes[3] == 0x3f);

  line.type = "float64";
  line.value = "1.5";
  CHECK(build_line_bytes(line, bytes, error));
  CHECK(bytes.size() == 8 && bytes[0] == 0x00 && bytes[7] == 0x3f);

  line.type = "bytes";
  line.value = "DE AD BE EF";
  CHECK(build_line_bytes(line, bytes, error));
  CHECK(bytes.size() == 4 && bytes[0] == 0xde && bytes[3] == 0xef);
  line.value = "0xDEAD";
  CHECK(build_line_bytes(line, bytes, error));
  CHECK(bytes.size() == 2 && bytes[0] == 0xde && bytes[1] == 0xad);
  line.value = "DEA";
  CHECK(!build_line_bytes(line, bytes, error));

  line.type = "utf8";
  line.value = "AB\\n";
  CHECK(build_line_bytes(line, bytes, error));
  CHECK(bytes.size() == 3 && bytes[0] == 'A' && bytes[1] == 'B' && bytes[2] == '\n');

  line.type = "utf16";
  line.value = "AB";
  CHECK(build_line_bytes(line, bytes, error));
  CHECK(bytes.size() == 4 && bytes[0] == 'A' && bytes[2] == 'B');

  line.type = "mask";
  line.address = "48 8B ?? ?? 89";
  line.value = "0x9090909090";
  CHECK(build_line_bytes(line, bytes, error));
  CHECK(bytes.size() == 5 && bytes[2] == 0x90);
  std::vector<int> tokens;
  CHECK(parse_mask("48 8B ?? ?? 89", tokens));
  CHECK(tokens.size() == 5 && tokens[0] == 0x48 && tokens[2] == -1);
  CHECK(!parse_mask("48 8B ZZ", tokens));
  CHECK(!parse_mask("", tokens));

  line.type = "mask_jump32";
  line.address = "48 8B ?? ?? 89";
  line.value = "0xE9";
  line.size = "5";
  CHECK(build_line_bytes(line, bytes, error));
  line.size = "4";
  CHECK(!build_line_bytes(line, bytes, error));

  line.type = "not_a_type";
  CHECK(!is_supported_line_type(line.type));
  CHECK(!build_line_bytes(line, bytes, error));
  CHECK(!error.empty());

  // validate_line rejects missing addresses and unknown types.
  PatchLine bad;
  bad.type = "byte";
  bad.value = "1";
  CHECK(!validate_line(bad, error));
  bad.address = "0x100";
  CHECK(validate_line(bad, error));
  bad.address = "+0x20";
  CHECK(validate_line(bad, error));
}

static void test_versions() {
  CHECK(versions_compatible("", "01.017.000"));
  CHECK(versions_compatible("01.017.000", "1.17"));
  CHECK(versions_compatible("1.17.0", "01.017.000"));
  CHECK(versions_compatible("1.0", "1.0.0"));
  CHECK(!versions_compatible("01.017.000", "01.018.001"));
  CHECK(!versions_compatible("01.017.000", ""));
  CHECK(!versions_compatible("abc", "01.017.000"));
  std::vector<uint32_t> parts;
  CHECK(normalize_version("01.017.000", parts));
  CHECK(parts.size() == 3 && parts[1] == 17);
  CHECK(!normalize_version("1..2", parts));
}

static void test_registry() {
  PatchRegistry registry;
  std::vector<ParseIssue> issues;
  const auto a = parse_patch_xml(kValidXml, "valid.xml", issues);
  const auto b = parse_patch_xml(kSecondXml, "second.xml", issues);
  registry.add_entries(a);
  registry.add_entries(b);
  registry.add_entries(b); // duplicate file: must not duplicate entries
  CHECK(registry.size() == 3);

  GameInfo game{"PPSA04609", "Elden Ring", "01.017.000"};
  auto views = registry.list_for_game(game);
  CHECK(views.size() == 2);
  if (views.size() != 2)
    return;
  CHECK(views[0].compatible);
  CHECK(views[0].valid);
  CHECK(views[0].line_count == 8);
  CHECK(views[0].entry.name == "Unlock 60 FPS & skip intro");
  CHECK(views[1].compatible);
  CHECK(views[1].entry.name == "Any-version patch");

  // Different installed version: the versioned patch is incompatible, the
  // versionless one still matches.
  GameInfo newer{"PPSA04609", "Elden Ring", "01.018.001"};
  views = registry.list_for_game(newer);
  CHECK(views.size() == 2);
  CHECK(views[0].compatibility == Compatibility::VersionMismatch);
  CHECK(!views[0].compatible);
  CHECK(views[1].compatible);

  // Enabling a mismatched patch is stored but reported disabled; enabling a
  // compatible one works.
  const std::string key0 = views[0].key;
  const std::string key1 = views[1].key;
  CHECK(registry.set_enabled(key0, true));
  CHECK(registry.set_enabled(key1, true));
  views = registry.list_for_game(newer);
  CHECK(!views[0].enabled);
  CHECK(views[1].enabled);
  views = registry.list_for_game(game);
  CHECK(views[0].enabled);
  CHECK(views[1].enabled);
  CHECK(registry.enabled_keys().size() == 2);
  CHECK(!registry.set_enabled("deadbeefdeadbeef", true));

  // State round-trip.
  const std::string state = registry.serialize_state();
  PatchRegistry loaded;
  loaded.add_entries(a);
  loaded.add_entries(b);
  loaded.load_state(state);
  CHECK(loaded.enabled_keys().size() == 2);
  const auto loaded_views = loaded.list_for_game(game);
  CHECK(loaded_views[0].enabled && loaded_views[1].enabled);

  // Unknown/stale keys and malformed lines are dropped on load.
  PatchRegistry stale;
  stale.add_entries(a);
  stale.load_state("PPSA04609\tdeadbeefdeadbeef\t1\nbad line\n# comment\nPPSA04609\t" +
                   key0 + "\t0\n");
  CHECK(stale.enabled_keys().empty());

  // Reset a title.
  CHECK(registry.reset_title("ppsa04609") == 2);
  CHECK(registry.enabled_keys().empty());

  // Other titles see no patches.
  GameInfo other{"PPSA00001", "Other", "1.0"};
  const auto other_views = registry.list_for_game(other);
  CHECK(other_views.size() == 1);
  CHECK(other_views[0].key == patch_key("PPSA00001", other_views[0].entry));
  CHECK(other_views[0].compatible);

  // Key stability.
  CHECK(patch_key("PPSA04609", a[0]) == patch_key("PPSA04609", a[0]));
  CHECK(patch_key("PPSA04609", a[0]) != patch_key("PPSA04610", a[0]));
  CHECK(patch_key("PPSA04609", a[0]).size() == 16);

  // Invalid line makes the patch incompatible.
  PatchEntry broken = a[0];
  broken.name = "broken";
  broken.lines[0].type = "bogus";
  PatchRegistry bad;
  bad.add_entries({broken});
  const auto bad_views = bad.list_for_game(game);
  CHECK(bad_views.size() == 1);
  CHECK(!bad_views[0].valid);
  CHECK(!bad_views[0].compatible);
  CHECK(!bad_views[0].problem.empty());
}

static void test_title_match_case_insensitive() {
  PatchRegistry registry;
  std::vector<ParseIssue> issues;
  const auto a = parse_patch_xml(
      "<Patch><TitleID><ID>ppsa04609</ID></TitleID>"
      "<Metadata Name=\"p\"><PatchList><Line Type=\"byte\" Address=\"1\" Value=\"1\"/>"
      "</PatchList></Metadata></Patch>",
      "case.xml", issues);
  registry.add_entries(a);
  const auto views = registry.list_for_game({"PPSA04609", "", "1.0"});
  CHECK(views.size() == 1);
  CHECK(views[0].compatible);
}


static const char *kPlanXml = R"XML(<Patch>
  <TitleID><ID>PPSA04609</ID></TitleID>
  <Metadata Title="Plan" Name="Plan A" AppVer="01.017.000" ImageBase="0x100000">
    <PatchList>
      <Line Type="bytes32" Address="0x1000" Value="0x11223344"/>
      <Line Type="mask" Address="48 8B ?? ?? 89" Value="0x9090909090" Offset="-4"/>
      <Line Type="utf8" Address="0x2000" Value="hi"/>
    </PatchList>
  </Metadata>
  <Metadata Title="Plan" Name="Plan B no base" AppVer="1.17">
    <PatchList>
      <Line Type="byte" Address="0x400100" Value="0x90"/>
      <Line Type="mask_jump32" Address="E8 ?? ?? ?? ??" Value="0xCCCCCCCC" Target="DE AD BE EF 00" Size="8" Offset="16"/>
    </PatchList>
  </Metadata>
  <Metadata Title="Plan" Name="Plan other version" AppVer="2.0">
    <PatchList><Line Type="byte" Address="0x10" Value="1"/></PatchList>
  </Metadata>
  <Metadata Title="Plan" Name="Plan broken" AppVer="01.017.000">
    <PatchList>
      <Line Type="byte" Address="0x10" Value="1"/>
      <Line Type="byte" Address="0x11" Value="zz"/>
    </PatchList>
  </Metadata>
</Patch>)XML";

static void test_plan_addresses() {
  uint64_t value = 0;
  CHECK(parse_patch_address("0x400000", &value) && value == 0x400000);
  CHECK(parse_patch_address("400000", &value) && value == 400000);
  CHECK(parse_patch_address("$1000", &value) && value == 0x1000);
  CHECK(parse_patch_address("#ff", &value) && value == 0xff);
  CHECK(parse_patch_address("+0x20", &value) && value == 0x20);
  CHECK(parse_patch_address("0xDEAD", &value) && value == 0xDEAD);
  CHECK(!parse_patch_address("", &value));
  CHECK(!parse_patch_address("0x", &value));
  CHECK(!parse_patch_address("not-a-number", &value));
  int64_t offset = 0;
  CHECK(parse_signed_offset("", &offset) && offset == 0);
  CHECK(parse_signed_offset("-4", &offset) && offset == -4);
  CHECK(parse_signed_offset("+16", &offset) && offset == 16);
  CHECK(parse_signed_offset("0x20", &offset) && offset == 0x20);
  CHECK(!parse_signed_offset("xyz", &offset));
}

static void test_launch_plan() {
  std::vector<ParseIssue> issues;
  const auto entries = parse_patch_xml(kPlanXml, "plan.xml", issues);
  CHECK(issues.empty());
  CHECK(entries.size() == 4);
  if (entries.size() != 4)
    return;

  PatchRegistry registry;
  registry.add_entries(entries);
  const GameInfo game{"PPSA04609", "Plan", "01.017.000"};
  const auto views = registry.list_for_game(game);
  CHECK(views.size() == 4);

  std::string keyA, keyB, keyOther, keyBroken;
  for (const auto &view : views) {
    if (view.entry.name == "Plan A")
      keyA = view.key;
    else if (view.entry.name == "Plan B no base")
      keyB = view.key;
    else if (view.entry.name == "Plan other version")
      keyOther = view.key;
    else if (view.entry.name == "Plan broken")
      keyBroken = view.key;
  }
  CHECK(!keyA.empty() && !keyB.empty() && !keyOther.empty() && !keyBroken.empty());

  // Only enabled patches appear.
  CHECK(registry.set_enabled(keyA, true));
  CHECK(registry.set_enabled(keyB, true));
  CHECK(registry.set_enabled(keyOther, true));
  CHECK(registry.set_enabled(keyBroken, true));

  const LaunchPlan plan = build_launch_plan(registry, game);
  CHECK(plan.title_id == "PPSA04609");
  CHECK(plan.app_ver == "01.017.000");
  CHECK(plan.module == "eboot.bin");
  CHECK(plan.applied_keys.size() == 2);
  CHECK(plan.skipped_keys.size() == 2);
  CHECK(plan.ops.size() == 5);
  if (plan.ops.size() == 5) {
    // Plan A: ImageBase 0x100000 -> resolved = map_base + (addr - 0x100000).
    const PlannedOp &write = plan.ops[0];
    CHECK(write.kind == PlanOpKind::Write);
    CHECK(write.patch_key == keyA);
    CHECK(write.line_index == 0);
    CHECK(write.address == 0x1000);
    CHECK(write.image_base == 0x100000);
    CHECK(write.resolved(0x200000) == 0x101000);
    CHECK(write.bytes.size() == 4);
    CHECK(write.bytes[0] == 0x44 && write.bytes[3] == 0x11);

    const PlannedOp &mask = plan.ops[1];
    CHECK(mask.kind == PlanOpKind::MaskWrite);
    CHECK(mask.pattern.size() == 5);
    CHECK(mask.pattern[0] == 0x48 && mask.pattern[2] == -1);
    CHECK(mask.bytes.size() == 5 && mask.bytes[0] == 0x90);
    CHECK(mask.offset == -4);
    CHECK(std::string(plan_op_kind_name(mask.kind)) == "mask");

    const PlannedOp &text = plan.ops[2];
    CHECK(text.kind == PlanOpKind::Write);
    CHECK(text.address == 0x2000);
    CHECK(text.bytes.size() == 2 && text.bytes[0] == 'h');
    CHECK(text.resolved(0x200000) == 0x102000);

    // Plan B: no ImageBase -> default 0x400000.
    const PlannedOp &plain = plan.ops[3];
    CHECK(plain.patch_key == keyB);
    CHECK(plain.kind == PlanOpKind::Write);
    CHECK(plain.image_base == 0x400000);
    CHECK(plain.address == 0x400100);
    CHECK(plain.resolved(0x900000) == 0x900100);

    const PlannedOp &jump = plan.ops[4];
    CHECK(jump.kind == PlanOpKind::MaskJump32);
    CHECK(jump.pattern.size() == 5 && jump.pattern[0] == 0xE8);
    CHECK(jump.jump_target.size() == 5 && jump.jump_target[0] == 0xDE);
    CHECK(jump.jump_size == 8);
    CHECK(jump.offset == 16);
    CHECK(jump.bytes.size() == 4 && jump.bytes[0] == 0xCC);
    CHECK(std::string(plan_op_kind_name(jump.kind)) == "mask_jump32");
  }
  CHECK(std::string(plan_op_kind_name(PlanOpKind::Write)) == "write");
  bool skipped_other = false, skipped_broken = false;
  bool issue_broken = false;
  bool issue_other = false;
  for (const std::string &key : plan.skipped_keys) {
    if (key == keyOther)
      skipped_other = true;
    if (key == keyBroken)
      skipped_broken = true;
  }
  for (const PlanIssue &issue : plan.issues) {
    if (issue.patch_key == keyOther &&
        issue.message.find("version_mismatch") != std::string::npos)
      issue_other = true;
    if (issue.patch_key == keyBroken &&
        issue.message.find("line 2") != std::string::npos)
      issue_broken = true;
  }
  CHECK(skipped_other);
  CHECK(skipped_broken);
  CHECK(issue_broken);
  CHECK(issue_other);

  // Disabled patches produce no ops.
  CHECK(registry.set_enabled(keyA, false));
  const LaunchPlan partial = build_launch_plan(registry, game);
  CHECK(partial.applied_keys.size() == 1);
  CHECK(partial.ops.size() == 2);
  CHECK(partial.ops[0].patch_key == keyB);

  // Disabling everything yields an empty plan.
  CHECK(registry.reset_title("PPSA04609") == 3);
  const LaunchPlan empty = build_launch_plan(registry, game);
  CHECK(empty.ops.empty());
  CHECK(empty.applied_keys.empty());

  // Bad ImageBase value skips the entry instead of producing bogus ops.
  PatchEntry bad_base = entries[0];
  bad_base.name = "Bad base";
  bad_base.image_base = "nope";
  bad_base.title_ids = {"PPSA00002"};
  PatchRegistry base_reg;
  base_reg.add_entries({bad_base});
  base_reg.set_enabled(patch_key("PPSA00002", bad_base), true);
  const LaunchPlan base_plan =
      build_launch_plan(base_reg, {"PPSA00002", "x", "01.017.000"});
  CHECK(base_plan.ops.empty());
  CHECK(base_plan.skipped_keys.size() == 1);
  CHECK(!base_plan.issues.empty());
}

static void test_plan_mask_jump32_size_rules() {
  std::vector<ParseIssue> issues;
  PatchRegistry registry;
  const auto small = parse_patch_xml(
      "<Patch><TitleID><ID>PPSA00003</ID></TitleID>"
      "<Metadata Name=\"small\" AppVer=\"1.0\"><PatchList>"
      "<Line Type=\"mask_jump32\" Address=\"E8 ??\" Value=\"0xCC\" Target=\"DE AD\" Size=\"4\"/>"
      "</PatchList></Metadata></Patch>",
      "small.xml", issues);
  registry.add_entries(small);
  CHECK(small.size() == 1);
  if (small.empty())
    return;
  CHECK(registry.set_enabled(patch_key("PPSA00003", small[0]), true));
  const LaunchPlan plan = build_launch_plan(registry, {"PPSA00003", "s", "1.0"});
  CHECK(plan.ops.empty());
  CHECK(plan.skipped_keys.size() == 1);
}


/* ---- launch applier (executor) ----------------------------------------- */

class FlatMemory final : public PlanMemory {
public:
  FlatMemory(uint64_t base, std::size_t size) : base_(base), bytes_(size, 0) {}

  bool read(uint64_t address, void *buffer, std::size_t length) override {
    if (!in_range(address, length))
      return false;
    std::memcpy(buffer, bytes_.data() + (address - base_), length);
    return true;
  }

  bool write(uint64_t address, const void *buffer, std::size_t length) override {
    if (!in_range(address, length))
      return false;
    std::memcpy(bytes_.data() + (address - base_), buffer, length);
    return true;
  }

  void place(uint64_t address, std::initializer_list<uint8_t> data) {
    std::size_t i = 0;
    for (uint8_t value : data)
      bytes_[address - base_ + i++] = value;
  }

  uint8_t byte(uint64_t address) const { return bytes_[address - base_]; }
  const uint8_t *data(uint64_t address) const {
    return bytes_.data() + (address - base_);
  }

private:
  bool in_range(uint64_t address, std::size_t length) const {
    if (address < base_ || address - base_ > bytes_.size())
      return false;
    return length <= bytes_.size() - (address - base_);
  }

  uint64_t base_;
  std::vector<uint8_t> bytes_;
};

static void test_find_mask_and_jump_encoding() {
  FlatMemory memory(0x10000000, 0x200);
  memory.place(0x10000010, {0x48, 0x8B, 0x11, 0x22, 0x89});
  const std::vector<int> pattern = {0x48, 0x8B, -1, -1, 0x89};
  CHECK(find_mask(memory, 0x10000000, 0x200, pattern) == 0x10000010);
  // A tiny chunk forces the overlap path (chunk 4, pattern 5).
  CHECK(find_mask(memory, 0x10000000, 0x200, pattern, 4) == 0x10000010);
  const std::vector<int> missing = {0x48, 0x8B, -1, -1, 0x8A};
  CHECK(find_mask(memory, 0x10000000, 0x200, missing) == 0);
  CHECK(find_mask(memory, 0x10000000, 0x200, std::vector<int>()) == 0);
  // A window that ends before the pattern does not find it.
  CHECK(find_mask(memory, 0x10000000, 0x10, pattern) == 0);

  std::vector<uint8_t> jump;
  CHECK(encode_jump32(0x1000, 0x2000, &jump));
  CHECK(jump.size() == 5);
  CHECK(jump[0] == 0xE9);
  int32_t rel = 0;
  std::memcpy(&rel, jump.data() + 1, 4);
  CHECK(rel == 0xFFB);
  CHECK(encode_jump32(0x1000, 0x1005, &jump));
  std::memcpy(&rel, jump.data() + 1, 4);
  CHECK(rel == 0);
  CHECK(!encode_jump32(0x1000, 0x80002000ull, &jump));
  CHECK(!encode_jump32(0x1000, 0x1000, nullptr));
}

static const char *kApplyXml = R"XML(<Patch>
  <TitleID><ID>PPSA04609</ID></TitleID>
  <Metadata Title="Apply" Name="Apply A" AppVer="1.0" AppElf="eboot-custom.elf" ImageBase="0x10000000">
    <PatchList>
      <Line Type="bytes32" Address="0x10000200" Value="0x11223344"/>
      <Line Type="mask" Address="48 8B ?? ?? 89" Value="0x9090909090" Offset="-4"/>
      <Line Type="mask_jump32" Address="E8 ?? ?? ?? ??" Value="0xCCCCCCCC" Target="DE AD BE EF 00" Offset="16" Size="8"/>
    </PatchList>
  </Metadata>
  <Metadata Title="Apply" Name="Apply fail skip" AppVer="1.0" AppElf="eboot.bin">
    <PatchList>
      <Line Type="mask" Address="AA BB CC DD EE" Value="0x90"/>
      <Line Type="bytes32" Address="0x10000300" Value="0x99"/>
    </PatchList>
  </Metadata>
  <Metadata Title="Apply" Name="Apply after" AppVer="1.0" AppElf="eboot.bin" ImageBase="0x10000000">
    <PatchList>
      <Line Type="byte" Address="0x10000310" Value="0x77"/>
    </PatchList>
  </Metadata>
</Patch>)XML";

static void test_apply_launch_plan() {
  std::vector<ParseIssue> issues;
  const auto entries = parse_patch_xml(kApplyXml, "apply.xml", issues);
  CHECK(issues.empty());
  CHECK(entries.size() == 3);
  if (entries.size() != 3)
    return;
  PatchRegistry registry;
  registry.add_entries(entries);
  const GameInfo game{"PPSA04609", "Apply", "1.0"};
  const auto views = registry.list_for_game(game);
  CHECK(views.size() == 3);
  for (const auto &view : views)
    CHECK(registry.set_enabled(view.key, true));

  const LaunchPlan plan = build_launch_plan(registry, game);
  CHECK(plan.module == "eboot-custom.elf");
  CHECK(plan.ops.size() == 6);
  CHECK(plan.applied_keys.size() == 3);

  const uint64_t base = 0x10000000;
  FlatMemory memory(base, 0x1000);
  memory.place(0x10000400, {0xE8, 0x11, 0x22, 0x33, 0x44});
  // mask pattern 48 8B ?? ?? 89 found at 0x10000504; offset -4 -> site 0x10000500
  memory.place(0x10000504, {0x48, 0x8B, 0x00, 0x00, 0x89});
  memory.place(0x10000800, {0xDE, 0xAD, 0xBE, 0xEF, 0x00});

  const PatchApplyReport report = apply_launch_plan(plan, memory, base, 0x1000);
  CHECK(report.title_id == "PPSA04609");
  CHECK(report.ops_applied == 4);
  CHECK(report.ops_failed == 1);
  CHECK(report.applied_keys.size() == 2);
  CHECK(report.failed_keys.size() == 1);
  CHECK(report.results.size() == 5);
  if (report.results.size() == 5) {
    CHECK(report.results[0].status == OpStatus::Applied);
    CHECK(report.results[0].kind == PlanOpKind::Write);
    CHECK(report.results[0].site == 0x10000200);
    CHECK(report.results[1].status == OpStatus::Applied);
    CHECK(report.results[1].kind == PlanOpKind::MaskWrite);
    CHECK(report.results[1].site == 0x10000500);
    CHECK(report.results[2].status == OpStatus::Applied);
    CHECK(report.results[2].kind == PlanOpKind::MaskJump32);
    CHECK(report.results[2].site == 0x10000410);
    CHECK(report.results[3].status == OpStatus::PatternNotFound);
    CHECK(report.results[4].status == OpStatus::Applied);
    CHECK(report.results[4].site == 0x10000310);
  }
  // Write op: bytes32 little-endian.
  CHECK(memory.byte(0x10000200) == 0x44);
  CHECK(memory.byte(0x10000201) == 0x33);
  CHECK(memory.byte(0x10000202) == 0x22);
  CHECK(memory.byte(0x10000203) == 0x11);
  // MaskWrite at found - 4.
  for (int i = 0; i < 5; ++i)
    CHECK(memory.byte(0x10000500 + i) == 0x90);
  CHECK(memory.byte(0x10000504) == 0x90);
  // MaskJump32: E9 into the cave at the site (padded to Size) ...
  CHECK(memory.byte(0x10000410) == 0xE9);
  int32_t into = 0;
  std::memcpy(&into, memory.data(0x10000411), 4);
  CHECK(into == 0x10000800 - (0x10000410 + 5));
  CHECK(memory.byte(0x10000415) == 0x90);
  CHECK(memory.byte(0x10000417) == 0x90);
  // ... cave payload ...
  CHECK(memory.byte(0x10000800) == 0xCC);
  CHECK(memory.byte(0x10000803) == 0xCC);
  // ... then the E9 back to site + Size right after the cave payload.
  CHECK(memory.byte(0x10000804) == 0xE9);
  int32_t back = 0;
  std::memcpy(&back, memory.data(0x10000805), 4);
  CHECK(back == static_cast<int32_t>((0x10000410 + 8) - (0x10000804 + 5)));
  // The failed patch's second line was skipped; the next patch still ran.
  CHECK(memory.byte(0x10000310) == 0x77);
}

static void test_apply_failure_cases() {
  const uint64_t base = 0x20000000;

  // MaskJump32 with no cave Target in the module.
  FlatMemory memory(base, 0x400);
  memory.place(0x20000040, {0xAA});
  PlannedOp jump;
  jump.patch_key = "k-jump";
  jump.kind = PlanOpKind::MaskJump32;
  jump.pattern = {0xAA};
  jump.jump_target = {0xBB, 0xCC};
  jump.bytes = {0x90};
  jump.offset = 0;
  jump.jump_size = 5;
  LaunchPlan plan;
  plan.ops.push_back(jump);
  const PatchApplyReport missing_cave = apply_launch_plan(plan, memory, base, 0x400);
  CHECK(missing_cave.results.size() == 1);
  CHECK(missing_cave.results[0].status == OpStatus::TargetNotFound);
  CHECK(missing_cave.failed_keys.size() == 1 && missing_cave.failed_keys[0] == "k-jump");
  CHECK(missing_cave.applied_keys.empty());

  // Jump displacement that does not fit in int32.
  FlatMemory small(base, 0x200);
  small.place(0x20000040, {0xAA});
  small.place(0x20000100, {0xBB, 0xCC});
  PlannedOp huge = jump;
  huge.jump_size = 0xFFFFFFFFu;
  plan.ops.clear();
  plan.ops.push_back(huge);
  const PatchApplyReport out_of_range = apply_launch_plan(plan, small, base, 0x200);
  CHECK(out_of_range.results.size() == 1);
  CHECK(out_of_range.results[0].status == OpStatus::JumpOutOfRange);

  // A write outside the module fails, and the rest of that patch is skipped.
  PlannedOp bad_write;
  bad_write.patch_key = "k-write";
  bad_write.kind = PlanOpKind::Write;
  bad_write.address = 0x20000000 + 0x1000;
  bad_write.image_base = 0x20000000;
  bad_write.bytes = {0x01, 0x02};
  PlannedOp skipped;
  skipped.patch_key = "k-write";
  skipped.kind = PlanOpKind::Write;
  skipped.address = 0x20000010;
  skipped.image_base = 0x20000000;
  skipped.bytes = {0x09};
  plan.ops.clear();
  plan.ops.push_back(bad_write);
  plan.ops.push_back(skipped);
  const PatchApplyReport write_failed = apply_launch_plan(plan, small, base, 0x200);
  CHECK(write_failed.results.size() == 1);
  CHECK(write_failed.results[0].status == OpStatus::WriteFailed);
  CHECK(small.byte(0x20000010) == 0);
  CHECK(write_failed.failed_keys.size() == 1);
}

static void test_patch_store_roundtrip() {
  const char *dir = "apex_store_test_dir";
#ifdef _WIN32
  (void)_mkdir(dir);
#else
  (void)mkdir(dir, 0755);
#endif
  const std::string xml_path = std::string(dir) + "/patch1.xml";
  const std::string state_path = std::string(dir) + "/state.tsv";

  FILE *file = std::fopen(xml_path.c_str(), "wb");
  CHECK(file != nullptr);
  if (!file)
    return;
  std::fwrite(kValidXml, 1, std::strlen(kValidXml), file);
  std::fclose(file);

  PatchStorePaths paths;
  paths.primary_dir = dir;
  paths.compat_dir = "apex_store_missing_dir";
  paths.state_path = state_path.c_str();
  LoadedPatchStore loaded = load_patch_store(paths);
  CHECK(loaded.files.size() == 1);
  CHECK(loaded.registry.size() == 2);
  CHECK(loaded.issues.empty());

  std::string key;
  for (const auto &entry : loaded.registry.entries()) {
    if (entry.name == "Unlock 60 FPS & skip intro") {
      key = patch_key("PPSA04609", entry);
      break;
    }
  }
  CHECK(!key.empty());
  CHECK(loaded.registry.set_enabled(key, true));
  CHECK(save_patch_state(state_path.c_str(), loaded.registry));

  LoadedPatchStore reloaded = load_patch_store(paths);
  CHECK(reloaded.registry.is_enabled(key));
  CHECK(reloaded.registry.enabled_keys().size() == 1);
  CHECK(reloaded.registry.reset_title("PPSA04609") == 1);
  CHECK(!reloaded.registry.is_enabled(key));

  std::remove(xml_path.c_str());
  std::remove(state_path.c_str());
#ifdef _WIN32
  (void)_rmdir(dir);
#else
  (void)rmdir(dir);
#endif
}

int main() {
  test_xml_parse();
  test_xml_malformed();
  test_line_encoding();
  test_versions();
  test_registry();
  test_title_match_case_insensitive();
  test_plan_addresses();
  test_launch_plan();
  test_plan_mask_jump32_size_rules();
  test_find_mask_and_jump_encoding();
  test_apply_launch_plan();
  test_apply_failure_cases();
  test_patch_store_roundtrip();
  std::printf("%d checks, %d failures\n", g_checks, g_failures);
  return g_failures == 0 ? 0 : 1;
}
