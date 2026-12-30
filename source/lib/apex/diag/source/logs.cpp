/* Project ApexHEN - diagnostics log helpers implementation. */
#include "apex/diag/logs.hpp"

#include <cstdio>
#include <string>
#include <string_view>
#include <sys/stat.h>
#include <utility>

std::string tail_text(std::string_view text, std::size_t max_lines,
                      std::size_t max_bytes) {
  std::string_view view = text;
  bool trimmed_newline = false;
  if (!view.empty() && view.back() == '\n') {
    view.remove_suffix(1);
    trimmed_newline = true;
  }
  if (max_bytes > 0 && view.size() > max_bytes) {
    const std::size_t cut = view.size() - max_bytes;
    const std::size_t nl = view.find('\n', cut);
    view = nl == std::string_view::npos ? std::string_view() : view.substr(nl + 1);
  }
  if (max_lines > 0) {
    std::size_t lines = 1;
    std::size_t pos = view.size();
    while (pos > 0) {
      const std::size_t nl = view.rfind('\n', pos - 1);
      if (nl == std::string_view::npos)
        break;
      ++lines;
      if (lines > max_lines) {
        view = view.substr(nl + 1);
        break;
      }
      pos = nl;
    }
  }
  std::string out(view);
  if (trimmed_newline && !out.empty())
    out += '\n';
  return out;
}

std::string sanitize_text(std::string_view text) {
  std::string out;
  out.reserve(text.size());
  for (const char c : text) {
    const unsigned char u = static_cast<unsigned char>(c);
    if (c == '\n' || c == '\r' || c == '\t' || (u >= 0x20 && u < 0x7f))
      out += c;
    else
      out += '?';
  }
  return out;
}

ReportInfo parse_report(std::string_view text) {
  ReportInfo info;
  std::size_t start = 0;
  bool in_body = false;
  while (start < text.size()) {
    const std::size_t pos = text.find('\n', start);
    std::string_view line = pos == std::string_view::npos
                                ? text.substr(start)
                                : text.substr(start, pos - start);
    start = pos == std::string_view::npos ? text.size() : pos + 1;
    if (!line.empty() && line.back() == '\r')
      line.remove_suffix(1);
    if (in_body) {
      info.body += line;
      info.body += "\n";
      continue;
    }
    if (line == "---") {
      in_body = true;
      continue;
    }
    const std::size_t colon = line.find(':');
    if (colon == std::string_view::npos)
      continue;
    const std::string_view key = line.substr(0, colon);
    std::string_view value = line.substr(colon + 1);
    while (!value.empty() && value.front() == ' ')
      value.remove_prefix(1);
    if (key == "kind")
      info.kind = std::string(value);
    else if (key == "build")
      info.build = std::string(value);
    else if (key == "time")
      info.time_text = std::string(value);
  }
  if (!info.body.empty() && info.body.back() == '\n')
    info.body.pop_back();
  return info;
}

bool file_size_at(const std::string &path, std::uint64_t *size) {
  struct stat st {};
  if (stat(path.c_str(), &st) != 0 || !S_ISREG(st.st_mode))
    return false;
  if (size != nullptr)
    *size = static_cast<std::uint64_t>(st.st_size);
  return true;
}

bool read_file_head(const std::string &path, std::size_t max_bytes,
                    std::string *out, std::uint64_t *size_out) {
  if (out == nullptr)
    return false;
  std::uint64_t size = 0;
  if (!file_size_at(path, &size))
    return false;
  if (size_out != nullptr)
    *size_out = size;
  FILE *file = std::fopen(path.c_str(), "rb");
  if (!file)
    return false;
  std::string text;
  text.resize(static_cast<std::size_t>(size < max_bytes ? size : max_bytes));
  const std::size_t got =
      text.empty() ? 0 : std::fread(text.data(), 1, text.size(), file);
  std::fclose(file);
  text.resize(got);
  *out = std::move(text);
  return true;
}

bool read_file_tail(const std::string &path, std::size_t max_bytes,
                    std::string *out, std::uint64_t *size_out) {
  if (out == nullptr)
    return false;
  std::uint64_t size = 0;
  if (!file_size_at(path, &size))
    return false;
  if (size_out != nullptr)
    *size_out = size;
  FILE *file = std::fopen(path.c_str(), "rb");
  if (!file)
    return false;
  const std::uint64_t want = max_bytes > 0 ? max_bytes : size;
  const std::uint64_t from = size > want ? size - want : 0;
  if (from > 0 && std::fseek(file, static_cast<long>(from), SEEK_SET) != 0) {
    std::fclose(file);
    return false;
  }
  std::string text;
  text.resize(static_cast<std::size_t>(size - from));
  const std::size_t got =
      text.empty() ? 0 : std::fread(text.data(), 1, text.size(), file);
  std::fclose(file);
  text.resize(got);
  if (from > 0) {
    const std::size_t nl = text.find('\n');
    if (nl != std::string::npos)
      text.erase(0, nl + 1);
    else
      text.clear();
  }
  *out = std::move(text);
  return true;
}
