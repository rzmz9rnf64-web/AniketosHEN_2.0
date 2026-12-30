/* Project ApexHEN - play session tracker implementation. */
#include "apex/games/session_tracker.hpp"

namespace apex::games {
namespace {

uint64_t since(uint64_t now_unix, uint64_t start_unix) {
  return now_unix > start_unix ? now_unix - start_unix : 0;
}

} // namespace

SessionEvent SessionTracker::observe(bool active, const std::string &title_id,
                                     int pid, uint64_t now_unix) {
  SessionEvent event;
  const bool running = active && !title_id.empty() && pid > 0;
  if (running && in_session_ && title_id_ == title_id && pid_ == pid)
    return event;
  if (in_session_) {
    event.ended = true;
    event.ended_title_id = title_id_;
    event.ended_pid = pid_;
    event.ended_seconds = since(now_unix, started_unix_);
    in_session_ = false;
    title_id_.clear();
    pid_ = 0;
    started_unix_ = 0;
  }
  if (running) {
    in_session_ = true;
    title_id_ = title_id;
    pid_ = pid;
    started_unix_ = now_unix;
    event.started = true;
    event.title_id = title_id;
    event.pid = pid;
    event.started_unix = now_unix;
  }
  return event;
}

uint64_t SessionTracker::elapsed(uint64_t now_unix) const {
  return in_session_ ? since(now_unix, started_unix_) : 0;
}

} // namespace apex::games
