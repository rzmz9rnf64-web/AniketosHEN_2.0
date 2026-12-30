/* Project ApexHEN - host-side unit tests for the per-game settings core.
 * Build: g++ -std=c++17 -Wall -Wextra -Werror -I source/lib/apex/games/include \
 *        tests/host/apex_games_test.cpp \
 *        source/lib/apex/games/source/game_settings.cpp \
 *        source/lib/apex/games/source/session_tracker.cpp -o apex_games_test */
#include "apex/games/game_settings.hpp"
#include "apex/games/session_tracker.hpp"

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

using namespace apex::games;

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

static void test_normalize_title_id() {
  CHECK(normalize_title_id(" ppsa04609 ") == "PPSA04609");
  CHECK(normalize_title_id("\tPPSA99021\r\n") == "PPSA99021");
  CHECK(normalize_title_id("").empty());
}

static void test_serialize_parse_roundtrip() {
  GameSettingsStore store;
  GameSettings &a = store.upsert("ppsa04609");
  a.name = "Elden Ring";
  a.allow_120hz = true;
  a.plugin_profile = "performance";
  a.playtime_seconds = 3725;
  a.last_played_unix = 1798000000ull;
  a.launches = 3;
  GameSettings &b = store.upsert("PPSA99021");
  b.name = "Line1\nLine2\tTab";
  b.allow_120hz = false;
  GameSettings &c = store.upsert("PPSA00001");
  c.plugin_profile = "profile a";

  const std::string text = serialize_game_settings(store);
  CHECK(text.rfind("# apexhen game settings v1\n", 0) == 0);
  const GameSettingsStore parsed = parse_game_settings(text);
  CHECK(parsed.entries.size() == 3);
  const GameSettings *pa = parsed.find("PPSA04609");
  CHECK(pa != nullptr);
  if (pa != nullptr) {
    CHECK(pa->name == "Elden Ring");
    CHECK(pa->allow_120hz);
    CHECK(pa->plugin_profile == "performance");
    CHECK(pa->playtime_seconds == 3725);
    CHECK(pa->last_played_unix == 1798000000ull);
    CHECK(pa->launches == 3);
  }
  const GameSettings *pb = parsed.find("ppsa99021");
  CHECK(pb != nullptr);
  if (pb != nullptr) {
    CHECK(pb->name == "Line1 Line2 Tab");
    CHECK(!pb->allow_120hz);
  }
  const GameSettings *pc = parsed.find("PPSA00001");
  CHECK(pc != nullptr);
  if (pc != nullptr) {
    CHECK(pc->plugin_profile == "profile a");
    CHECK(pc->playtime_seconds == 0);
  }
}

static void test_parse_lenient() {
  const std::string text =
      "# comment\r\n"
      "\r\n"
      "\t\n"
      " ppsa11111 \tGame One\t1\tfast\t90\t1700000000\t2\r\n"
      "PPSA22222\n"
      "PPSA33333\tGame Three\tmaybe\tp\tnope\t123\tbad\n"
      "PPSA11111\tGame One Renamed\t0\t\t100\n"
      "PPSA44444\ttrue\ttrue\t\t\t\t\n";
  const GameSettingsStore parsed = parse_game_settings(text);
  CHECK(parsed.entries.size() == 4);
  const GameSettings *one = parsed.find("PPSA11111");
  CHECK(one != nullptr);
  if (one != nullptr) {
    // Second line for the same id overrides the columns it carries.
    CHECK(one->name == "Game One Renamed");
    CHECK(!one->allow_120hz);
    CHECK(one->plugin_profile.empty());
    CHECK(one->playtime_seconds == 100);
    CHECK(one->launches == 2);
  }
  const GameSettings *two = parsed.find("PPSA22222");
  CHECK(two != nullptr);
  if (two != nullptr) {
    CHECK(two->name.empty());
    CHECK(two->playtime_seconds == 0);
  }
  const GameSettings *three = parsed.find("PPSA33333");
  CHECK(three != nullptr);
  if (three != nullptr) {
    CHECK(!three->allow_120hz);       // "maybe" is not a boolean
    CHECK(three->playtime_seconds == 0); // "nope" is not a number
    CHECK(three->last_played_unix == 123);
    CHECK(three->launches == 0);      // "bad" is not a number
  }
  const GameSettings *four = parsed.find("PPSA44444");
  CHECK(four != nullptr);
  if (four != nullptr) {
    CHECK(four->name == "true");
    CHECK(four->allow_120hz);
    CHECK(four->plugin_profile.empty());
  }
}

static void test_upsert_and_find() {
  GameSettingsStore store;
  CHECK(store.find("PPSA00001") == nullptr);
  GameSettings &first = store.upsert("ppsa00001");
  first.name = "First";
  GameSettings &again = store.upsert("PPSA00001");
  CHECK(&first == &again);
  CHECK(store.entries.size() == 1);
  CHECK(store.find(" PPSA00001 ") != nullptr);
  const GameSettingsStore &const_store = store;
  const GameSettings *found = const_store.find("ppsa00001");
  CHECK(found != nullptr && found->name == "First");
  CHECK(store.find("") == nullptr);
}

static void test_playtime_and_launch() {
  GameSettingsStore store;
  add_playtime(&store, "ppsa99021", 120, 1700000000);
  CHECK(store.entries.size() == 1);
  const GameSettings *entry = store.find("PPSA99021");
  CHECK(entry != nullptr);
  if (entry != nullptr) {
    CHECK(entry->playtime_seconds == 120);
    CHECK(entry->last_played_unix == 1700000000);
    CHECK(entry->launches == 0);
  }
  add_playtime(&store, "PPSA99021", 60, 1690000000); // older timestamp
  entry = store.find("PPSA99021");
  CHECK(entry != nullptr && entry->playtime_seconds == 180);
  CHECK(entry != nullptr && entry->last_played_unix == 1700000000);
  add_playtime(&store, "PPSA99021", 0, 1700000500);
  record_launch(&store, "ppsa99021", 1700000100);
  record_launch(&store, "PPSA99021", 1700000600);
  entry = store.find("PPSA99021");
  CHECK(entry != nullptr && entry->launches == 2);
  CHECK(entry != nullptr && entry->last_played_unix == 1700000600);
  CHECK(entry != nullptr && entry->playtime_seconds == 180);
  add_playtime(&store, "", 10, 1);
  record_launch(nullptr, "PPSA99021", 1);
  CHECK(store.entries.size() == 1);
}

static void test_format_playtime() {
  CHECK(format_playtime(0) == "0s");
  CHECK(format_playtime(59) == "59s");
  CHECK(format_playtime(60) == "1m");
  CHECK(format_playtime(3599) == "59m");
  CHECK(format_playtime(3600) == "1h 0m");
  CHECK(format_playtime(3725) == "1h 2m");
  CHECK(format_playtime(86399) == "23h 59m");
  CHECK(format_playtime(86400) == "1d 0h");
  CHECK(format_playtime(90061) == "1d 1h");
}

static void test_file_roundtrip() {
  const char *dir = "apex_games_test_tmp";
#ifdef _WIN32
  (void)_mkdir(dir);
#else
  (void)mkdir(dir, 0755);
#endif
  const std::string path = std::string(dir) + "/game_settings.tsv";
  std::remove(path.c_str());

  GameSettingsStore missing;
  missing.entries.push_back(GameSettings{});
  CHECK(!load_game_settings(path.c_str(), &missing));
  CHECK(missing.entries.size() == 1); // untouched on failure

  GameSettingsStore store;
  GameSettings &entry = store.upsert("PPSA13427");
  entry.name = "Horizon";
  entry.allow_120hz = true;
  entry.plugin_profile = "boost";
  entry.playtime_seconds = 5400;
  entry.last_played_unix = 1798001234ull;
  entry.launches = 4;
  CHECK(save_game_settings(path.c_str(), store));

  GameSettingsStore loaded;
  CHECK(load_game_settings(path.c_str(), &loaded));
  CHECK(loaded.entries.size() == 1);
  const GameSettings *got = loaded.find("PPSA13427");
  CHECK(got != nullptr);
  if (got != nullptr) {
    CHECK(got->name == "Horizon");
    CHECK(got->allow_120hz);
    CHECK(got->plugin_profile == "boost");
    CHECK(got->playtime_seconds == 5400);
    CHECK(got->last_played_unix == 1798001234ull);
    CHECK(got->launches == 4);
  }
  CHECK(!save_game_settings(nullptr, store));
  CHECK(!load_game_settings(nullptr, &loaded));
  CHECK(!load_game_settings(path.c_str(), nullptr));

  std::remove(path.c_str());
#ifdef _WIN32
  (void)_rmdir(dir);
#else
  (void)rmdir(dir);
#endif
}

static void test_session_tracker() {
  SessionTracker tracker;
  CHECK(!tracker.in_session());
  CHECK(tracker.elapsed(1000) == 0);

  // Idle polls report nothing.
  SessionEvent ev = tracker.observe(false, "", 0, 1000);
  CHECK(!ev.started && !ev.ended);

  // Launch starts the session.
  ev = tracker.observe(true, "PPSA99021", 101, 1000);
  CHECK(ev.started && !ev.ended);
  CHECK(ev.title_id == "PPSA99021");
  CHECK(ev.pid == 101);
  CHECK(ev.started_unix == 1000);
  CHECK(tracker.in_session());
  CHECK(tracker.title_id() == "PPSA99021");
  CHECK(tracker.pid() == 101);
  CHECK(tracker.elapsed(1015) == 15);

  // Same session on later polls is silent and must not reset the start time.
  ev = tracker.observe(true, "PPSA99021", 101, 1040);
  CHECK(!ev.started && !ev.ended);
  CHECK(tracker.started_unix() == 1000);

  // A new pid for the same title is a new session (restart of the app).
  ev = tracker.observe(true, "PPSA99021", 102, 1100);
  CHECK(ev.ended && ev.started);
  CHECK(ev.ended_title_id == "PPSA99021");
  CHECK(ev.ended_pid == 101);
  CHECK(ev.ended_seconds == 100);
  CHECK(ev.title_id == "PPSA99021");
  CHECK(ev.pid == 102);
  CHECK(ev.started_unix == 1100);

  // Switching straight to another title without an idle poll.
  ev = tracker.observe(true, "PPSA04609", 205, 1150);
  CHECK(ev.ended && ev.started);
  CHECK(ev.ended_title_id == "PPSA99021");
  CHECK(ev.ended_pid == 102);
  CHECK(ev.ended_seconds == 50);
  CHECK(ev.title_id == "PPSA04609");
  CHECK(ev.started_unix == 1150);

  // Clock going backwards yields 0 seconds and never negative.
  ev = tracker.observe(false, "", 0, 1100);
  CHECK(ev.ended && !ev.started);
  CHECK(ev.ended_title_id == "PPSA04609");
  CHECK(ev.ended_pid == 205);
  CHECK(ev.ended_seconds == 0);
  CHECK(!tracker.in_session());
  CHECK(tracker.elapsed(2000) == 0);

  // Idle after the end stays silent.
  ev = tracker.observe(false, "", 0, 1200);
  CHECK(!ev.started && !ev.ended);

  // Missing identity (empty title / zero pid) is not a session.
  ev = tracker.observe(true, "", 5, 1300);
  CHECK(!ev.started && !ev.ended);
  ev = tracker.observe(true, "PPSA00001", 0, 1300);
  CHECK(!ev.started && !ev.ended);
  CHECK(!tracker.in_session());
}

static void test_reset_stats() {
  GameSettingsStore store;
  GameSettings &a = store.upsert("PPSA99021");
  a.name = "Mariachii";
  a.allow_120hz = true;
  a.plugin_profile = "performance";
  a.playtime_seconds = 5400;
  a.last_played_unix = 1798000500ull;
  a.launches = 7;

  reset_stats(&store, " ppsa99021 ");
  const GameSettings *pa = store.find("PPSA99021");
  CHECK(pa != nullptr);
  CHECK(pa->playtime_seconds == 0);
  CHECK(pa->launches == 0);
  // Settings and history survive a stats reset.
  CHECK(pa->allow_120hz);
  CHECK(pa->plugin_profile == "performance");
  CHECK(pa->name == "Mariachii");
  CHECK(pa->last_played_unix == 1798000500ull);

  // Unknown titles and null stores are ignored.
  reset_stats(&store, "PPSA00000");
  reset_stats(nullptr, "PPSA99021");
  CHECK(store.entries.size() == 1);
}

static void test_sorted_for_display() {
  GameSettingsStore store;
  GameSettings &old = store.upsert("PPSA00003");
  old.last_played_unix = 100;
  GameSettings &newest = store.upsert("PPSA00001");
  newest.last_played_unix = 300;
  GameSettings &tie_b = store.upsert("PPSA00004");
  tie_b.last_played_unix = 200;
  GameSettings &tie_a = store.upsert("PPSA00002");
  tie_a.last_played_unix = 200;

  const std::vector<const GameSettings *> order =
      sorted_for_display(store);
  CHECK(order.size() == 4);
  if (order.size() == 4) {
    CHECK(order[0]->title_id == "PPSA00001"); // newest first
    CHECK(order[1]->title_id == "PPSA00002"); // ties by title id
    CHECK(order[2]->title_id == "PPSA00004");
    CHECK(order[3]->title_id == "PPSA00003");
  }

  GameSettingsStore empty;
  CHECK(sorted_for_display(empty).empty());
}

static void test_120hz_classify() {
  // Not requested: never On, even when the hook reported success.
  CHECK(classify_120hz(false, 1, 1, true) == Hz120Result::NotRequested);
  CHECK(classify_120hz(false, 1, 0, false) == Hz120Result::NotRequested);

  // hook result 1 means ConfigureOutput went through: 120 Hz is on.
  CHECK(classify_120hz(true, 1, 1, true) == Hz120Result::On);
  CHECK(classify_120hz(true, 0, 1, false) == Hz120Result::On);

  // No 120 Hz capability seen anywhere: the display is the limit.
  CHECK(classify_120hz(true, 0, 2, false) ==
        Hz120Result::DisplayUnsupported);
  CHECK(classify_120hz(true, -1, 2, false) ==
        Hz120Result::DisplayUnsupported);

  // Display is capable but the game/hook did not enable it.
  CHECK(classify_120hz(true, 1, 3, false) == Hz120Result::GameUnsupported);
  CHECK(classify_120hz(true, 0, 2, true) == Hz120Result::GameUnsupported);
  CHECK(classify_120hz(true, 0, 0, true) == Hz120Result::GameUnsupported);

  CHECK(std::string(hz120_result_name(Hz120Result::NotRequested)) ==
        "not-requested");
  CHECK(std::string(hz120_result_name(Hz120Result::On)) == "on");
  CHECK(std::string(hz120_result_name(Hz120Result::DisplayUnsupported)) ==
        "display-unsupported");
  CHECK(std::string(hz120_result_name(Hz120Result::GameUnsupported)) ==
        "game-unsupported");

  GameSettings entry;
  entry.title_id = "PPSA99021";
  CHECK(!should_apply_120hz(nullptr));
  CHECK(!should_apply_120hz(&entry));
  entry.allow_120hz = true;
  CHECK(should_apply_120hz(&entry));
}

int main() {
  test_normalize_title_id();
  test_serialize_parse_roundtrip();
  test_parse_lenient();
  test_upsert_and_find();
  test_playtime_and_launch();
  test_format_playtime();
  test_file_roundtrip();
  test_session_tracker();
  test_reset_stats();
  test_sorted_for_display();
  test_120hz_classify();
  std::printf("%d checks, %d failures\n", g_checks, g_failures);
  return g_failures == 0 ? 0 : 1;
}
