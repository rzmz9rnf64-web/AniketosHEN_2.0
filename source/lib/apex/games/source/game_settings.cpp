/* Project ApexHEN - per-game settings store implementation. */
#include "apex/games/game_settings.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <utility>
#include <vector>

namespace apex::games {
namespace {

constexpr std::size_t kMaxSettingsFileSize = 4u * 1024u * 1024u;

std::string sanitize_field(const std::string &value) {
  std::string out = value;
  for (char &c : out)
    if (c == '\t' || c == '\r' || c == '\n')
      c = ' ';
  return out;
}

std::vector<std::string> split_tabs(const std::string &line) {
  std::vector<std::string> cols;
  std::size_t start = 0;
  for (;;) {
    const std::size_t pos = line.find('\t', start);
    if (pos == std::string::npos) {
      cols.push_back(line.substr(start));
      break;
    }
    cols.push_back(line.substr(start, pos - start));
    start = pos + 1;
  }
  return cols;
}

uint64_t parse_u64(const std::string &text) {
  if (text.empty())
    return 0;
  char *end = nullptr;
  const unsigned long long value = std::strtoull(text.c_str(), &end, 10);
  if (end == text.c_str() || *end != '\0')
    return 0;
  return static_cast<uint64_t>(value);
}

bool parse_bool(const std::string &text) {
  return text == "1" || text == "true" || text == "TRUE" || text == "yes";
}

std::string trim(const std::string &value) {
  std::size_t begin = 0;
  std::size_t end = value.size();
  while (begin < end && std::isspace(static_cast<unsigned char>(value[begin])))
    ++begin;
  while (end > begin &&
         std::isspace(static_cast<unsigned char>(value[end - 1])))
    --end;
  return value.substr(begin, end - begin);
}

} // namespace

std::string normalize_title_id(const std::string &id) {
  std::string out = trim(id);
  for (char &c : out)
    c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
  return out;
}

const GameSettings *GameSettingsStore::find(const std::string &title_id) const {
  const std::string id = normalize_title_id(title_id);
  if (id.empty())
    return nullptr;
  for (const GameSettings &entry : entries)
    if (entry.title_id == id)
      return &entry;
  return nullptr;
}

GameSettings *GameSettingsStore::find(const std::string &title_id) {
  const std::string id = normalize_title_id(title_id);
  if (id.empty())
    return nullptr;
  for (GameSettings &entry : entries)
    if (entry.title_id == id)
      return &entry;
  return nullptr;
}

GameSettings &GameSettingsStore::upsert(const std::string &title_id) {
  const std::string id = normalize_title_id(title_id);
  if (GameSettings *existing = find(id))
    return *existing;
  GameSettings fresh;
  fresh.title_id = id;
  entries.push_back(std::move(fresh));
  return entries.back();
}

GameSettingsStore parse_game_settings(const std::string &text) {
  GameSettingsStore store;
  std::size_t start = 0;
  while (start <= text.size()) {
    const std::size_t pos = text.find('\n', start);
    std::string line = pos == std::string::npos
                           ? text.substr(start)
                           : text.substr(start, pos - start);
    start = pos == std::string::npos ? text.size() + 1 : pos + 1;
    if (!line.empty() && line.back() == '\r')
      line.pop_back();
    if (line.empty() || line[0] == '#')
      continue;
    const std::vector<std::string> cols = split_tabs(line);
    const std::string id = normalize_title_id(cols[0]);
    if (id.empty())
      continue;
    if (store.find(id) == nullptr && store.entries.size() >= kMaxGameEntries)
      continue;
    GameSettings &entry = store.upsert(id);
    if (cols.size() > 1)
      entry.name = cols[1];
    if (cols.size() > 2)
      entry.allow_120hz = parse_bool(cols[2]);
    if (cols.size() > 3)
      entry.plugin_profile = cols[3];
    if (cols.size() > 4)
      entry.playtime_seconds = parse_u64(cols[4]);
    if (cols.size() > 5)
      entry.last_played_unix = parse_u64(cols[5]);
    if (cols.size() > 6)
      entry.launches = parse_u64(cols[6]);
  }
  return store;
}

std::string serialize_game_settings(const GameSettingsStore &store) {
  std::string out = "# apexhen game settings v1\n";
  for (const GameSettings &entry : store.entries) {
    if (entry.title_id.empty())
      continue;
    out += entry.title_id;
    out.push_back('\t');
    out += sanitize_field(entry.name);
    out.push_back('\t');
    out += entry.allow_120hz ? "1" : "0";
    out.push_back('\t');
    out += sanitize_field(entry.plugin_profile);
    out.push_back('\t');
    out += std::to_string(entry.playtime_seconds);
    out.push_back('\t');
    out += std::to_string(entry.last_played_unix);
    out.push_back('\t');
    out += std::to_string(entry.launches);
    out.push_back('\n');
  }
  return out;
}

bool load_game_settings(const char *path, GameSettingsStore *out) {
  if (path == nullptr || out == nullptr)
    return false;
  FILE *file = std::fopen(path, "rb");
  if (file == nullptr)
    return false;
  std::string data;
  char buffer[8192];
  for (;;) {
    const std::size_t got = std::fread(buffer, 1, sizeof(buffer), file);
    if (got == 0)
      break;
    data.append(buffer, got);
    if (data.size() > kMaxSettingsFileSize) {
      std::fclose(file);
      return false;
    }
  }
  std::fclose(file);
  *out = parse_game_settings(data);
  return true;
}

bool save_game_settings(const char *path, const GameSettingsStore &store) {
  if (path == nullptr)
    return false;
  const std::string data = serialize_game_settings(store);
  FILE *file = std::fopen(path, "wb");
  if (file == nullptr)
    return false;
  const bool ok = data.empty() ||
                  std::fwrite(data.data(), 1, data.size(), file) == data.size();
  std::fclose(file);
  return ok;
}

void add_playtime(GameSettingsStore *store, const std::string &title_id,
                  uint64_t seconds, uint64_t now_unix) {
  if (store == nullptr || normalize_title_id(title_id).empty())
    return;
  GameSettings &entry = store->upsert(title_id);
  entry.playtime_seconds += seconds;
  if (now_unix > entry.last_played_unix)
    entry.last_played_unix = now_unix;
}

void record_launch(GameSettingsStore *store, const std::string &title_id,
                   uint64_t now_unix) {
  if (store == nullptr || normalize_title_id(title_id).empty())
    return;
  GameSettings &entry = store->upsert(title_id);
  entry.launches += 1;
  if (now_unix > entry.last_played_unix)
    entry.last_played_unix = now_unix;
}

std::string format_playtime(uint64_t seconds) {
  if (seconds < 60)
    return std::to_string(seconds) + "s";
  const uint64_t minutes = seconds / 60;
  if (minutes < 60)
    return std::to_string(minutes) + "m";
  const uint64_t hours = minutes / 60;
  if (hours < 24)
    return std::to_string(hours) + "h " + std::to_string(minutes % 60) + "m";
  return std::to_string(hours / 24) + "d " + std::to_string(hours % 24) + "h";
}

void reset_stats(GameSettingsStore *store, const std::string &title_id) {
  if (store == nullptr)
    return;
  GameSettings *entry = store->find(title_id);
  if (entry == nullptr)
    return;
  entry->playtime_seconds = 0;
  entry->launches = 0;
}

std::vector<const GameSettings *>
sorted_for_display(const GameSettingsStore &store) {
  std::vector<const GameSettings *> out;
  out.reserve(store.entries.size());
  for (const GameSettings &entry : store.entries)
    if (!entry.title_id.empty())
      out.push_back(&entry);
  std::stable_sort(out.begin(), out.end(),
                   [](const GameSettings *a, const GameSettings *b) {
                     if (a->last_played_unix != b->last_played_unix)
                       return a->last_played_unix > b->last_played_unix;
                     return a->title_id < b->title_id;
                   });
  return out;
}

Hz120Result classify_120hz(bool requested, int supported, int hook_result,
                           bool display_has_120hz) {
  if (!requested)
    return Hz120Result::NotRequested;
  if (hook_result == 1)
    return Hz120Result::On;
  if (supported <= 0 && !display_has_120hz)
    return Hz120Result::DisplayUnsupported;
  return Hz120Result::GameUnsupported;
}

const char *hz120_result_name(Hz120Result result) {
  switch (result) {
  case Hz120Result::NotRequested:
    return "not-requested";
  case Hz120Result::On:
    return "on";
  case Hz120Result::DisplayUnsupported:
    return "display-unsupported";
  case Hz120Result::GameUnsupported:
    return "game-unsupported";
  }
  return "unknown";
}

bool should_apply_120hz(const GameSettings *entry) {
  return entry != nullptr && entry->allow_120hz;
}

} // namespace apex::games
