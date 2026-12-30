/* Project ApexHEN - play session tracker (pure state machine, host-testable).
 * The util game hook feeds it the running big app every poll and credits the
 * ended sessions' seconds to the per-game settings store. */
#pragma once

#include <cstdint>
#include <string>

namespace apex::games {

struct SessionEvent {
  bool started = false;
  bool ended = false;
  // Ended session (valid when ended is true).
  std::string ended_title_id;
  int ended_pid = 0;
  uint64_t ended_seconds = 0;
  // Started session (valid when started is true).
  std::string title_id;
  int pid = 0;
  uint64_t started_unix = 0;
};

class SessionTracker {
public:
  /* Feeds one poll. A switch to another title/pid without an idle poll in
   * between reports ended (old) and started (new) in the same event. */
  SessionEvent observe(bool active, const std::string &title_id, int pid,
                       uint64_t now_unix);
  bool in_session() const { return in_session_; }
  const std::string &title_id() const { return title_id_; }
  int pid() const { return pid_; }
  uint64_t started_unix() const { return started_unix_; }
  /* Seconds since the session started; 0 when idle or the clock went back. */
  uint64_t elapsed(uint64_t now_unix) const;

private:
  bool in_session_ = false;
  std::string title_id_;
  int pid_ = 0;
  uint64_t started_unix_ = 0;
};

} // namespace apex::games
