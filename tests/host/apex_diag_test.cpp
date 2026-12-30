/* Project ApexHEN - host-side unit tests for the diagnostics core.
 * Build: g++ -std=c++17 -Wall -Wextra -Werror -I source/lib/apex/diag/include \
 *        tests/host/apex_diag_test.cpp \
 *        source/lib/apex/diag/source/boot_state.cpp \
 *        source/lib/apex/diag/source/backup.cpp \
 *        source/lib/apex/diag/source/logs.cpp -o apex_diag_test */
#include "apex/diag/backup.hpp"
#include "apex/diag/boot_state.hpp"
#include "apex/diag/logs.hpp"

#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

#ifdef _WIN32
#include <direct.h>
#else
#include <sys/stat.h>
#include <unistd.h>
#endif

static int g_failures = 0;
static int g_checks = 0;

#define CHECK(cond)                                                            \
  do {                                                                         \
    ++g_checks;                                                                \
    if (!(cond)) {                                                             \
      ++g_failures;                                                            \
      std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);            \
    }                                                                          \
  } while (0)

static void make_dir(const char *path) {
#ifdef _WIN32
  (void)_mkdir(path);
#else
  (void)mkdir(path, 0755);
#endif
}

static void write_file(const std::string &path, const std::string &text) {
  FILE *file = std::fopen(path.c_str(), "wb");
  if (file) {
    (void)std::fwrite(text.data(), 1, text.size(), file);
    std::fclose(file);
  }
}

static std::string read_file(const std::string &path) {
  FILE *file = std::fopen(path.c_str(), "rb");
  if (!file)
    return {};
  std::string text;
  char buffer[1024];
  std::size_t got = 0;
  while ((got = std::fread(buffer, 1, sizeof(buffer), file)) > 0)
    text.append(buffer, got);
  std::fclose(file);
  return text;
}

static void test_boot_state_parse() {
  const BootState running = parse_boot_state("level=0\nphase=running\n");
  CHECK(running.present);
  CHECK(running.level == 0);
  CHECK(running.phase == "running");
  CHECK(boot_state_running(running));
  CHECK(!boot_state_ended(running));
  CHECK(!boot_state_unfinished(running));

  const BootState starting = parse_boot_state(
      "level=1\r\nphase=starting\r\nbegan_uptime=42\r\nbegan_time=1798000000\r\n"
      "step=toolbox wait\r\nstep_uptime=43\r\n");
  CHECK(starting.present);
  CHECK(starting.level == 1);
  CHECK(starting.phase == "starting");
  CHECK(!boot_state_running(starting));
  CHECK(boot_state_unfinished(starting));
  CHECK(starting.began_uptime == 42);
  CHECK(starting.began_time == 1798000000);
  CHECK(starting.step == "toolbox wait");
  CHECK(starting.step_uptime == 43);

  const BootState ended = parse_boot_state("level=2\nphase=ended\n");
  CHECK(ended.present);
  CHECK(boot_state_ended(ended));
  CHECK(!boot_state_unfinished(ended));

  const BootState empty = parse_boot_state("");
  CHECK(!empty.present);
  CHECK(!boot_state_unfinished(empty));

  const BootState garbage = parse_boot_state("level=abc\nphase=starting\n");
  CHECK(!garbage.present);

  const BootState clamped = parse_boot_state("level=99\nphase=running\n");
  CHECK(clamped.present);
  CHECK(clamped.level == 3);
  CHECK(std::string(boot_level_name(0)) == "normal");
  CHECK(std::string(boot_level_name(1)) == "safe");
  CHECK(std::string(boot_level_name(2)) == "minimal");
  CHECK(std::string(boot_level_name(3)) == "recovery");
  CHECK(std::string(boot_level_name(7)) == "recovery");
}

static void test_boot_state_format() {
  BootState state;
  state.present = true;
  state.level = 1;
  state.phase = "starting";
  state.began_uptime = 100;
  state.began_time = 1798000123;
  state.step = "kstuff load";
  state.step_uptime = 101;
  const std::string text = format_boot_state(state);
  const BootState again = parse_boot_state(text);
  CHECK(again.present);
  CHECK(again.level == 1);
  CHECK(again.phase == "starting");
  CHECK(again.began_uptime == 100);
  CHECK(again.began_time == 1798000123);
  CHECK(again.step == "kstuff load");
  CHECK(again.step_uptime == 101);

  const std::string cleared = format_boot_state_cleared(state);
  CHECK(cleared == "level=0\nphase=ended\n");
  const BootState cleared_state = parse_boot_state(cleared);
  CHECK(cleared_state.present);
  CHECK(cleared_state.level == 0);
  CHECK(boot_state_ended(cleared_state));
}

static void test_predict_boot() {
  // Normal, finished session: level stays normal.
  BootState running0;
  running0.present = true;
  running0.phase = "running";
  running0.level = 0;
  NextBoot next = predict_boot(running0, true);
  CHECK(next.level == 0);
  CHECK(!next.safe_mode);
  CHECK(!next.previous_unfinished);

  // Previous start finished cleanly.
  BootState ended;
  ended.present = true;
  ended.phase = "ended";
  ended.level = 0;
  next = predict_boot(ended, false);
  CHECK(next.previous_ended);
  CHECK(next.level == 0);
  CHECK(!next.safe_mode);

  // Previous start was cut short and the console restarted: +1 level (safe).
  BootState unfinished;
  unfinished.present = true;
  unfinished.phase = "starting";
  unfinished.level = 0;
  next = predict_boot(unfinished, false);
  CHECK(next.previous_unfinished);
  CHECK(next.previous_rebooted);
  CHECK(next.level == 1);
  CHECK(next.safe_mode);

  // Same session (no reboot) keeps the level.
  next = predict_boot(unfinished, true);
  CHECK(next.previous_unfinished);
  CHECK(!next.previous_rebooted);
  CHECK(next.level == 0);
  CHECK(!next.safe_mode);

  // Safe level 1 finished its start: next boot steps back down to normal.
  BootState running1;
  running1.present = true;
  running1.phase = "running";
  running1.level = 1;
  next = predict_boot(running1, true);
  CHECK(next.level == 0);
  CHECK(!next.safe_mode);

  // Recovery is the ceiling.
  BootState unfinished3;
  unfinished3.present = true;
  unfinished3.phase = "starting";
  unfinished3.level = 3;
  next = predict_boot(unfinished3, false);
  CHECK(next.level == 3);
  CHECK(next.safe_mode);

  // After clearing the marker the next start is normal.
  const BootState cleared = parse_boot_state(format_boot_state_cleared(unfinished));
  next = predict_boot(cleared, false);
  CHECK(next.previous_ended);
  CHECK(next.level == 0);
  CHECK(!next.safe_mode);

  // No state file: plain normal boot.
  next = predict_boot(BootState{}, false);
  CHECK(next.level == 0);
  CHECK(!next.previous_unfinished);
  CHECK(!next.previous_ended);
}

static void test_tail_text() {
  const std::string text = "a\nb\nc\nd\ne\n";
  CHECK(tail_text(text, 2, 0) == "d\ne\n");
  CHECK(tail_text(text, 1, 0) == "e\n");
  CHECK(tail_text(text, 10, 0) == text);
  CHECK(tail_text("a\nb\nc", 2, 0) == "b\nc");
  CHECK(tail_text(text, 0, 0) == text);
  // Byte cap cuts on a line boundary when one is available.
  CHECK(tail_text(text, 0, 4) == "d\ne\n");
  CHECK(tail_text("abcdef", 0, 3) == "");
  CHECK(tail_text("", 5, 5).empty());
  CHECK(tail_text(text, 2, 3) == "e\n");
}

static void test_sanitize_text() {
  CHECK(sanitize_text("hello\nworld\t[ok]\n") == "hello\nworld\t[ok]\n");
  std::string control = "a";
  control.push_back('\x01');
  control += "b";
  control.push_back('\x7f');
  CHECK(sanitize_text(control) == "a?b?");
  const std::string crlf = "line\r\n";
  CHECK(sanitize_text(crlf) == crlf);
}

static void test_parse_report() {
  const std::string text =
      "AniketosHEN report v1\n"
      "kind: boot-unfinished\n"
      "build: 2.1.3\n"
      "time: 1798620356\n"
      "---\n"
      "The previous start (level normal) did not finish.\n"
      "Last step the failed start reached: toolbox wait (at [17044]).\n";
  const ReportInfo info = parse_report(text);
  CHECK(info.kind == "boot-unfinished");
  CHECK(info.build == "2.1.3");
  CHECK(info.time_text == "1798620356");
  CHECK(info.body.find("did not finish") != std::string::npos);
  CHECK(info.body.find("toolbox wait") != std::string::npos);

  const ReportInfo empty = parse_report("");
  CHECK(empty.kind.empty());
  CHECK(empty.body.empty());
}

static void test_files() {
  const char *dir = "apex_diag_test_tmp";
  make_dir(dir);
  const std::string path = std::string(dir) + "/log.txt";
  std::remove(path.c_str());
  CHECK(!read_file_head(path, 100, nullptr, nullptr));
  std::string out;
  CHECK(!read_file_head(path, 100, &out, nullptr));
  CHECK(!read_file_tail(path, 100, &out, nullptr));

  write_file(path, "0123456789\nline2\nline3\n");
  std::uint64_t size = 0;
  CHECK(read_file_head(path, 5, &out, &size));
  CHECK(size == 23);
  CHECK(out == "01234");
  CHECK(read_file_tail(path, 8, &out, &size));
  CHECK(out == "line3\n");
  CHECK(out.find("line2") == std::string::npos);
  CHECK(file_size_at(path, &size));
  CHECK(size == 23);
  CHECK(!file_size_at(std::string(dir) + "/missing", &size));
}

static void test_backup() {
  const std::string base = "apex_diag_test_tmp";
  const std::string src_dir = base + "/src";
  const std::string root = base + "/backups";
  make_dir(base.c_str());
  make_dir(src_dir.c_str());
  std::remove((src_dir + "/hen.ini").c_str());
  std::remove((src_dir + "/state.tsv").c_str());

  write_file(src_dir + "/hen.ini", "[config]\nversion=2\n");
  write_file(src_dir + "/state.tsv", "item\t1\t10\n");

  std::vector<BackupItemSpec> items = {
      {"hen_config", src_dir + "/hen.ini"},
      {"apex_state", src_dir + "/state.tsv"},
      {"missing_file", src_dir + "/does-not-exist"},
      {"bad/key", src_dir + "/hen.ini"},
  };

  CHECK(valid_backup_name("20261230-110000"));
  CHECK(valid_backup_name("backup_1.a"));
  CHECK(!valid_backup_name(""));
  CHECK(!valid_backup_name("."));
  CHECK(!valid_backup_name(".."));
  CHECK(!valid_backup_name("a/b"));
  CHECK(!valid_backup_name("a b"));
  CHECK(!valid_backup_name(std::string(65, 'a')));

  BackupManifest manifest;
  CHECK(create_backup(root, "20261230-110000", 1798000000, items, &manifest));
  CHECK(manifest.name == "20261230-110000");
  CHECK(manifest.created_unix == 1798000000);
  CHECK(manifest.entries.size() == 4);
  CHECK(manifest.entries[0].present);
  CHECK(manifest.entries[0].size == 19);
  CHECK(manifest.entries[1].present);
  CHECK(!manifest.entries[2].present);
  CHECK(!manifest.entries[3].present);
  CHECK(read_file(root + "/20261230-110000/hen_config") ==
        "[config]\nversion=2\n");

  BackupManifest parsed;
  CHECK(read_backup_manifest(root, "20261230-110000", &parsed));
  CHECK(parsed.name == "20261230-110000");
  CHECK(parsed.created_unix == 1798000000);
  CHECK(parsed.entries.size() == 4);
  CHECK(parsed.entries[1].key == "apex_state");
  CHECK(parsed.entries[1].present);
  CHECK(!parsed.entries[2].present);
  CHECK(!read_backup_manifest(root, "nope", &parsed));
  BackupManifest from_text;
  CHECK(parse_backup_manifest(backup_manifest_text(manifest), &from_text));
  CHECK(from_text.entries.size() == 4);
  CHECK(from_text.entries[0].size == 19);

  // A second backup with a newer name sorts first.
  write_file(src_dir + "/hen.ini", "[config]\nversion=3\n");
  BackupManifest newer;
  CHECK(create_backup(root, "20261230-120000", 1798003600, items, &newer));
  const std::vector<std::string> names = list_backup_names(root);
  CHECK(names.size() == 2);
  if (names.size() == 2) {
    CHECK(names[0] == "20261230-120000");
    CHECK(names[1] == "20261230-110000");
  }

  // Restore the older backup over the changed file.
  write_file(src_dir + "/hen.ini", "changed\n");
  int restored = 0;
  int skipped = 0;
  CHECK(restore_backup(root, "20261230-110000", items, &restored, &skipped));
  CHECK(restored == 2);
  CHECK(skipped == 1); // missing_file is absent in the manifest
  CHECK(read_file(src_dir + "/hen.ini") == "[config]\nversion=2\n");
  CHECK(restore_backup(root, "20261230-110000", items, &restored, &skipped));

  // Restoring a backup that is not there fails.
  CHECK(!restore_backup(root, "absent", items, &restored, &skipped));
  CHECK(restored == 0);

  // Invalid backup names never write anything.
  CHECK(!create_backup(root, "../escape", 1, items, &manifest));
  CHECK(!list_backup_names(base + "/no-such-root").size());
}

int main() {
  test_boot_state_parse();
  test_boot_state_format();
  test_predict_boot();
  test_tail_text();
  test_sanitize_text();
  test_parse_report();
  test_files();
  test_backup();
  std::printf("%d checks, %d failures\n", g_checks, g_failures);
  return g_failures == 0 ? 0 : 1;
}
