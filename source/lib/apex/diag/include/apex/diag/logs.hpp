/* Project ApexHEN - diagnostics log helpers: line tailing, text cleanup and
 * boot-unfinished report summaries. */
#pragma once

#include <cstdint>
#include <string>
#include <string_view>

std::string tail_text(std::string_view text, std::size_t max_lines,
                      std::size_t max_bytes);
std::string sanitize_text(std::string_view text);

struct ReportInfo {
  std::string file_name;
  std::string kind;
  std::string build;
  std::string time_text;
  std::string body;
};

ReportInfo parse_report(std::string_view text);

bool file_size_at(const std::string &path, std::uint64_t *size);
bool read_file_head(const std::string &path, std::size_t max_bytes,
                    std::string *out, std::uint64_t *size_out);
bool read_file_tail(const std::string &path, std::size_t max_bytes,
                    std::string *out, std::uint64_t *size_out);
