1	/* Project ApexHEN — host-side unit tests for the game patch manager core.
2	 * Build: g++ -std=c++17 -Wall -Wextra -Werror -I source/lib/apex/patches/include \
3	 *        tests/host/apex_patches_test.cpp <three .cpp files> -o apex_patches_test */
4	#include "apex/patches/patch_lines.hpp"
#include "apex/patches/patch_plan.hpp"
5	#include "apex/patches/patch_registry.hpp"
6	#include "apex/patches/patch_xml.hpp"
7	
8	#include <cstdio>
9	#include <cstring>
10	#include <string>
11	#include <vector>
12	
13	using namespace apex::patches;
14	
15	static int g_failures = 0;
16	static int g_checks = 0;
17	
18	#define CHECK(cond)                                                            \
19	  do {                                                                         \
20	    ++g_checks;                                                                \
21	    if (!(cond)) {                                                             \
22	      ++g_failures;                                                            \
23	      std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);             \
24	    }                                                                          \
25	  } while (0)
26	
27	static const char *kValidXml = R"XML(<?xml version="1.0" encoding="utf-8"?>
28	<!-- sample patch document -->
29	<Patch>
30	  <TitleID>
31	    <ID>PPSA04609</ID>
32	    <ID>PPSA04610</ID>
33	  </TitleID>
34	  <Metadata Title="Elden Ring" Name="Unlock 60 FPS &amp; skip intro" Note="test note"
35	            Author="apex-fixture" AppVer="01.017.000" AppElf="eboot.bin" ImageBase="0x0">
36	    <PatchList>
37	      <Line Type="byte" Address="0x0012A4" Value="0x90"/>
38	      <Line Type="bytes16" Address="123456" Value="0x1234"/>
39	      <Line Type="bytes32" Address="123460" Value="1"/>
40	      <Line Type="bytes64" Address="123464" Value="0x1122334455667788"/>
41	      <Line Type="float32" Address="123470" Value="1.5"/>
42	      <Line Type="bytes" Address="123480" Value="DE AD BE EF"/>
43	      <Line Type="utf8" Address="123490" Value="Hello\n"/>
44	      <Line Type="mask" Address="48 8B ?? ?? 89" Value="0x9090909090"/>
45	    </PatchList>
46	  </Metadata>
47	  <Metadata Title="Elden Ring" Name="Any-version patch" Author="apex-fixture" AppElf="eboot.bin">
48	    <PatchList>
49	      <Line Type="bytes32" Address="0x100" Value="2"/>
50	    </PatchList>
51	  </Metadata>
52	</Patch>
53	)XML";
54	
55	static const char *kSecondXml = R"XML(<Patch>
56	  <TitleID><ID>PPSA00001</ID></TitleID>
57	  <Metadata Title="Other" Name="Other patch" AppVer="1.0">
58	    <PatchList>
59	      <Line Type="byte" Address="10" Value="1"/>
60	    </PatchList>
61	  </Metadata>
62	</Patch>)XML";
63	
64	static void test_xml_parse() {
65	  std::vector<ParseIssue> issues;
66	  const auto entries = parse_patch_xml(kValidXml, "valid.xml", issues);
67	  CHECK(issues.empty());
68	  CHECK(entries.size() == 2);
69	  if (entries.size() != 2)
70	    return;
71	  CHECK(entries[0].name == "Unlock 60 FPS & skip intro");
72	  CHECK(entries[0].title == "Elden Ring");
73	  CHECK(entries[0].author == "apex-fixture");
74	  CHECK(entries[0].app_ver == "01.017.000");
75	  CHECK(entries[0].app_elf == "eboot.bin");
76	  CHECK(entries[0].title_ids.size() == 2);
77	  CHECK(entries[0].title_ids[0] == "PPSA04609");
78	  CHECK(entries[0].title_ids[1] == "PPSA04610");
79	  CHECK(entries[0].lines.size() == 8);
80	  CHECK(entries[0].lines[0].type == "byte");
81	  CHECK(entries[0].lines[7].size.empty());
82	  CHECK(entries[1].name == "Any-version patch");
83	  CHECK(entries[1].app_ver.empty());
84	  CHECK(entries[1].lines.size() == 1);
85	}
86	
87	static void test_xml_malformed() {
88	  std::vector<ParseIssue> issues;
89	  CHECK(parse_patch_xml("<Patch><Metadata Name=\"x\"", "broken.xml", issues).empty());
90	  CHECK(!issues.empty());
91	
92	  issues.clear();
93	  CHECK(parse_patch_xml("not xml at all", "junk.xml", issues).empty());
94	  CHECK(!issues.empty());
95	
96	  issues.clear();
97	  CHECK(parse_patch_xml("<Other><Metadata Name=\"x\"/></Other>", "root.xml", issues).empty());
98	  CHECK(!issues.empty());
99	
100	  // Missing lines -> skipped with an issue, other entry still parsed.
101	  issues.clear();
102	  const auto partial = parse_patch_xml(
103	      "<Patch><TitleID><ID>PPSA1</ID></TitleID>"
104	      "<Metadata Name=\"no lines\"/>"
105	      "<Metadata Name=\"ok\"><PatchList><Line Type=\"byte\" Address=\"1\" Value=\"1\"/></PatchList></Metadata>"
106	      "</Patch>",
107	      "partial.xml", issues);
108	  CHECK(partial.size() == 1);
109	  CHECK(partial.size() == 1 && partial[0].name == "ok");
110	  CHECK(issues.size() == 1);
111	}
112	
113	static void test_line_encoding() {
114	  std::vector<uint8_t> bytes;
115	  std::string error;
116	
117	  PatchLine line;
118	  line.type = "byte";
119	  line.address = "0x10";
120	  line.value = "0x90";
121	  CHECK(build_line_bytes(line, bytes, error));
122	  CHECK(bytes.size() == 1 && bytes[0] == 0x90);
123	
124	  line.type = "bytes16";
125	  line.value = "0x1234";
126	  CHECK(build_line_bytes(line, bytes, error));
127	  CHECK(bytes.size() == 2 && bytes[0] == 0x34 && bytes[1] == 0x12);
128	
129	  line.type = "bytes32";
130	  line.value = "0x11223344";
131	  CHECK(build_line_bytes(line, bytes, error));
132	  CHECK(bytes.size() == 4 && bytes[0] == 0x44 && bytes[3] == 0x11);
133	
134	  line.type = "bytes64";
135	  line.value = "0x0102030405060708";
136	  CHECK(build_line_bytes(line, bytes, error));
137	  CHECK(bytes.size() == 8 && bytes[0] == 0x08 && bytes[7] == 0x01);
138	
139	  line.type = "float32";
140	  line.value = "1.5";
141	  CHECK(build_line_bytes(line, bytes, error));
142	  CHECK(bytes.size() == 4 && bytes[0] == 0x00 && bytes[1] == 0x00 &&
143	        bytes[2] == 0xc0 && bytes[3] == 0x3f);
144	
145	  line.type = "float64";
146	  line.value = "1.5";
147	  CHECK(build_line_bytes(line, bytes, error));
148	  CHECK(bytes.size() == 8 && bytes[0] == 0x00 && bytes[7] == 0x3f);
149	
150	  line.type = "bytes";
151	  line.value = "DE AD BE EF";
152	  CHECK(build_line_bytes(line, bytes, error));
153	  CHECK(bytes.size() == 4 && bytes[0] == 0xde && bytes[3] == 0xef);
154	  line.value = "0xDEAD";
155	  CHECK(build_line_bytes(line, bytes, error));
156	  CHECK(bytes.size() == 2 && bytes[0] == 0xde && bytes[1] == 0xad);
157	  line.value = "DEA";
158	  CHECK(!build_line_bytes(line, bytes, error));
159	
160	  line.type = "utf8";
161	  line.value = "AB\\n";
162	  CHECK(build_line_bytes(line, bytes, error));
163	  CHECK(bytes.size() == 3 && bytes[0] == 'A' && bytes[1] == 'B' && bytes[2] == '\n');
164	
165	  line.type = "utf16";
166	  line.value = "AB";
167	  CHECK(build_line_bytes(line, bytes, error));
168	  CHECK(bytes.size() == 4 && bytes[0] == 'A' && bytes[2] == 'B');
169	
170	  line.type = "mask";
171	  line.address = "48 8B ?? ?? 89";
172	  line.value = "0x9090909090";
173	  CHECK(build_line_bytes(line, bytes, error));
174	  CHECK(bytes.size() == 5 && bytes[2] == 0x90);
175	  std::vector<int> tokens;
176	  CHECK(parse_mask("48 8B ?? ?? 89", tokens));
177	  CHECK(tokens.size() == 5 && tokens[0] == 0x48 && tokens[2] == -1);
178	  CHECK(!parse_mask("48 8B ZZ", tokens));
179	  CHECK(!parse_mask("", tokens));
180	
181	  line.type = "mask_jump32";
182	  line.address = "48 8B ?? ?? 89";
183	  line.value = "0xE9";
184	  line.size = "5";
185	  CHECK(build_line_bytes(line, bytes, error));
186	  line.size = "4";
187	  CHECK(!build_line_bytes(line, bytes, error));
188	
189	  line.type = "not_a_type";
190	  CHECK(!is_supported_line_type(line.type));
191	  CHECK(!build_line_bytes(line, bytes, error));
192	  CHECK(!error.empty());
193	
194	  // validate_line rejects missing addresses and unknown types.
195	  PatchLine bad;
196	  bad.type = "byte";
197	  bad.value = "1";
198	  CHECK(!validate_line(bad, error));
199	  bad.address = "0x100";
200	  CHECK(validate_line(bad, error));
201	  bad.address = "+0x20";
202	  CHECK(validate_line(bad, error));
203	}
204	
205	static void test_versions() {
206	  CHECK(versions_compatible("", "01.017.000"));
207	  CHECK(versions_compatible("01.017.000", "1.17"));
208	  CHECK(versions_compatible("1.17.0", "01.017.000"));
209	  CHECK(versions_compatible("1.0", "1.0.0"));
210	  CHECK(!versions_compatible("01.017.000", "01.018.001"));
211	  CHECK(!versions_compatible("01.017.000", ""));
212	  CHECK(!versions_compatible("abc", "01.017.000"));
213	  std::vector<uint32_t> parts;
214	  CHECK(normalize_version("01.017.000", parts));
215	  CHECK(parts.size() == 3 && parts[1] == 17);
216	  CHECK(!normalize_version("1..2", parts));
217	}
218	
219	static void test_registry() {
220	  PatchRegistry registry;
221	  std::vector<ParseIssue> issues;
222	  const auto a = parse_patch_xml(kValidXml, "valid.xml", issues);
223	  const auto b = parse_patch_xml(kSecondXml, "second.xml", issues);
224	  registry.add_entries(a);
225	  registry.add_entries(b);
226	  registry.add_entries(b); // duplicate file: must not duplicate entries
227	  CHECK(registry.size() == 3);
228	
229	  GameInfo game{"PPSA04609", "Elden Ring", "01.017.000"};
230	  auto views = registry.list_for_game(game);
231	  CHECK(views.size() == 2);
232	  if (views.size() != 2)
233	    return;
234	  CHECK(views[0].compatible);
235	  CHECK(views[0].valid);
236	  CHECK(views[0].line_count == 8);
237	  CHECK(views[0].entry.name == "Unlock 60 FPS & skip intro");
238	  CHECK(views[1].compatible);
239	  CHECK(views[1].entry.name == "Any-version patch");
240	
241	  // Different installed version: the versioned patch is incompatible, the
242	  // versionless one still matches.
243	  GameInfo newer{"PPSA04609", "Elden Ring", "01.018.001"};
244	  views = registry.list_for_game(newer);
245	  CHECK(views.size() == 2);
246	  CHECK(views[0].compatibility == Compatibility::VersionMismatch);
247	  CHECK(!views[0].compatible);
248	  CHECK(views[1].compatible);
249	
250	  // Enabling a mismatched patch is stored but reported disabled; enabling a
251	  // compatible one works.
252	  const std::string key0 = views[0].key;
253	  const std::string key1 = views[1].key;
254	  CHECK(registry.set_enabled(key0, true));
255	  CHECK(registry.set_enabled(key1, true));
256	  views = registry.list_for_game(newer);
257	  CHECK(!views[0].enabled);
258	  CHECK(views[1].enabled);
259	  views = registry.list_for_game(game);
260	  CHECK(views[0].enabled);
261	  CHECK(views[1].enabled);
262	  CHECK(registry.enabled_keys().size() == 2);
263	  CHECK(!registry.set_enabled("deadbeefdeadbeef", true));
264	
265	  // State round-trip.
266	  const std::string state = registry.serialize_state();
267	  PatchRegistry loaded;
268	  loaded.add_entries(a);
269	  loaded.add_entries(b);
270	  loaded.load_state(state);
271	  CHECK(loaded.enabled_keys().size() == 2);
272	  const auto loaded_views = loaded.list_for_game(game);
273	  CHECK(loaded_views[0].enabled && loaded_views[1].enabled);
274	
275	  // Unknown/stale keys and malformed lines are dropped on load.
276	  PatchRegistry stale;
277	  stale.add_entries(a);
278	  stale.load_state("PPSA04609\tdeadbeefdeadbeef\t1\nbad line\n# comment\nPPSA04609\t" +
279	                   key0 + "\t0\n");
280	  CHECK(stale.enabled_keys().empty());
281	
282	  // Reset a title.
283	  CHECK(registry.reset_title("ppsa04609") == 2);
284	  CHECK(registry.enabled_keys().empty());
285	
286	  // Other titles see no patches.
287	  GameInfo other{"PPSA00001", "Other", "1.0"};
288	  const auto other_views = registry.list_for_game(other);
289	  CHECK(other_views.size() == 1);
290	  CHECK(other_views[0].key == patch_key("PPSA00001", other_views[0].entry));
291	  CHECK(other_views[0].compatible);
292	
293	  // Key stability.
294	  CHECK(patch_key("PPSA04609", a[0]) == patch_key("PPSA04609", a[0]));
295	  CHECK(patch_key("PPSA04609", a[0]) != patch_key("PPSA04610", a[0]));
296	  CHECK(patch_key("PPSA04609", a[0]).size() == 16);
297	
298	  // Invalid line makes the patch incompatible.
299	  PatchEntry broken = a[0];
300	  broken.name = "broken";
301	  broken.lines[0].type = "bogus";
302	  PatchRegistry bad;
303	  bad.add_entries({broken});
304	  const auto bad_views = bad.list_for_game(game);
305	  CHECK(bad_views.size() == 1);
306	  CHECK(!bad_views[0].valid);
307	  CHECK(!bad_views[0].compatible);
308	  CHECK(!bad_views[0].problem.empty());
309	}
310	
311	static void test_title_match_case_insensitive() {
312	  PatchRegistry registry;
313	  std::vector<ParseIssue> issues;
314	  const auto a = parse_patch_xml(
315	      "<Patch><TitleID><ID>ppsa04609</ID></TitleID>"
316	      "<Metadata Name=\"p\"><PatchList><Line Type=\"byte\" Address=\"1\" Value=\"1\"/>"
317	      "</PatchList></Metadata></Patch>",
318	      "case.xml", issues);
319	  registry.add_entries(a);
320	  const auto views = registry.list_for_game({"PPSA04609", "", "1.0"});
321	  CHECK(views.size() == 1);
322	  CHECK(views[0].compatible);
323	}
324	
325	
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
    CHECK(text.resolved(0x200000) == 0x201000);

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

int main() {
326	  test_xml_parse();
327	  test_xml_malformed();
328	  test_line_encoding();
329	  test_versions();
330	  test_registry();
331	  test_title_match_case_insensitive();
  test_plan_addresses();
  test_launch_plan();
  test_plan_mask_jump32_size_rules();
332	  std::printf("%d checks, %d failures\n", g_checks, g_failures);
333	  return g_failures == 0 ? 0 : 1;
334	}
