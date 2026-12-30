/* Project ApexHEN — host-side unit tests for the game patch manager core.
 * Build: g++ -std=c++17 -Wall -Wextra -Werror -I source/lib/apex/patches/include \
 *        tests/host/apex_patches_test.cpp <three .cpp files> -o apex_patches_test */
#include "apex/patches/patch_lines.hpp"
#include "apex/patches/patch_registry.hpp"
#include "apex/patches/patch_xml.hpp"

#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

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

int main() {
  test_xml_parse();
  test_xml_malformed();
  test_line_encoding();
  test_versions();
  test_registry();
  test_title_match_case_insensitive();
  std::printf("%d checks, %d failures\n", g_checks, g_failures);
  return g_failures == 0 ? 0 : 1;
}
