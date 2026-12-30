/* Project ApexHEN — in-memory patch registry: compatibility matching,
 * per-game enable/disable state and plain-text state (de)serialization.
 * Contains no platform calls so the same logic is unit-tested on the host. */
#pragma once

#include "apex/patches/patch_types.hpp"

#include <cstddef>
#include <string>
#include <utility>
#include <vector>

namespace apex::patches {

struct PatchView {
  std::string key;
  std::string title_id;
  PatchEntry entry;
  Compatibility compatibility = Compatibility::Compatible;
  bool compatible = false;
  bool valid = true;
  bool enabled = false;
  std::size_t line_count = 0;
  std::string problem; // first validation problem, if any
};

class PatchRegistry {
public:
  void clear();
  void add_entries(const std::vector<PatchEntry> &entries);

  const std::vector<PatchEntry> &entries() const { return entries_; }
  std::size_t size() const { return entries_.size(); }

  bool has_key(const std::string &key) const;
  std::string title_for_key(const std::string &key) const;

  /* Enables or disables one patch key. Returns false if the key is unknown. */
  bool set_enabled(const std::string &key, bool enabled);
  bool is_enabled(const std::string &key) const;
  /* Disables every patch enabled for that title id. Returns count removed. */
  std::size_t reset_title(const std::string &title_id);
  std::vector<std::string> enabled_keys() const;

  /* Views for a game: every entry that lists title_id, with compatibility,
   * validation result and enabled state attached. */
  std::vector<PatchView> list_for_game(const GameInfo &game) const;

  /* State text: one "tid<TAB>key<TAB>1" line per enabled patch. */
  std::string serialize_state() const;
  void load_state(const std::string &text);

private:
  struct EnabledEntry {
    std::string title_id;
    std::string key;
  };

  std::vector<PatchEntry> entries_;
  std::vector<EnabledEntry> enabled_;
};

} // namespace apex::patches
