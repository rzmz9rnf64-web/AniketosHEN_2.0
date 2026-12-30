/* Project ApexHEN — patch line validation and value encoding.
 * Mirrors the line types accepted by ps-patch-system / nexHEN so the same
 * community XML patch files validate identically. */
#include "apex/patches/patch_lines.hpp"

#include <cctype>
#include <cerrno>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace apex::patches {
namespace {

int hex_digit(char c) {
  if (c >= '0' && c <= '9')
    return c - '0';
  if (c >= 'a' && c <= 'f')
    return c - 'a' + 10;
  if (c >= 'A' && c <= 'F')
    return c - 'A' + 10;
  return -1;
}

void append_le(std::vector<uint8_t> &out, uint64_t value, std::size_t width) {
  for (std::size_t i = 0; i < width; ++i)
    out.push_back(static_cast<uint8_t>((value >> (8 * i)) & 0xff));
}

bool hex_bytes(const std::string &value, std::vector<uint8_t> &bytes) {
  bytes.clear();
  const std::string text = trim_ascii(value);
  if (text.empty())
    return false;
  if (text.size() >= 2 && text[0] == '0' && (text[1] == 'x' || text[1] == 'X')) {
    // single hex blob: 0xAABBCC
    std::string digits;
    for (std::size_t i = 2; i < text.size(); ++i)
      if (!std::isspace(static_cast<unsigned char>(text[i])))
        digits += text[i];
    if (digits.empty() || digits.size() % 2 != 0)
      return false;
    for (std::size_t i = 0; i < digits.size(); i += 2) {
      const int hi = hex_digit(digits[i]);
      const int lo = hex_digit(digits[i + 1]);
      if (hi < 0 || lo < 0)
        return false;
      bytes.push_back(static_cast<uint8_t>((hi << 4) | lo));
    }
    return true;
  }
  // spaced or unspaced byte tokens: "DE AD BE EF" or "DEADBEEF"
  std::string digits;
  for (char c : text) {
    if (std::isspace(static_cast<unsigned char>(c)))
      continue;
    if (hex_digit(c) < 0)
      return false;
    digits += c;
  }
  if (digits.empty() || digits.size() % 2 != 0)
    return false;
  for (std::size_t i = 0; i < digits.size(); i += 2) {
    const int hi = hex_digit(digits[i]);
    const int lo = hex_digit(digits[i + 1]);
    if (hi < 0 || lo < 0)
      return false;
    bytes.push_back(static_cast<uint8_t>((hi << 4) | lo));
  }
  return true;
}

std::string unescaped(const std::string &value) {
  std::string out;
  out.reserve(value.size());
  for (std::size_t i = 0; i < value.size(); ++i) {
    if (value[i] != '\\' || i + 1 >= value.size()) {
      out += value[i];
      continue;
    }
    const char c = value[++i];
    switch (c) {
    case 'n': out += '\n'; break;
    case 'r': out += '\r'; break;
    case 't': out += '\t'; break;
    case '0': out += '\0'; break;
    case '\\': out += '\\'; break;
    case '"': out += '"'; break;
    case '\'': out += '\''; break;
    default: out += c; break;
    }
  }
  return out;
}

void utf16_bytes(const std::string &text, std::vector<uint8_t> &out) {
  for (std::size_t i = 0; i < text.size();) {
    const unsigned char c = static_cast<unsigned char>(text[i]);
    uint32_t cp = 0;
    if (c < 0x80) {
      cp = c;
      i += 1;
    } else if ((c & 0xe0) == 0xc0 && i + 1 < text.size()) {
      cp = ((c & 0x1f) << 6) | (static_cast<unsigned char>(text[i + 1]) & 0x3f);
      i += 2;
    } else if ((c & 0xf0) == 0xe0 && i + 2 < text.size()) {
      cp = ((c & 0x0f) << 12) |
           ((static_cast<unsigned char>(text[i + 1]) & 0x3f) << 6) |
           (static_cast<unsigned char>(text[i + 2]) & 0x3f);
      i += 3;
    } else if ((c & 0xf8) == 0xf0 && i + 3 < text.size()) {
      cp = ((c & 0x07) << 18) |
           ((static_cast<unsigned char>(text[i + 1]) & 0x3f) << 12) |
           ((static_cast<unsigned char>(text[i + 2]) & 0x3f) << 6) |
           (static_cast<unsigned char>(text[i + 3]) & 0x3f);
      i += 4;
    } else {
      cp = 0xfffd;
      i += 1;
    }
    if (cp <= 0xffff) {
      out.push_back(static_cast<uint8_t>(cp & 0xff));
      out.push_back(static_cast<uint8_t>((cp >> 8) & 0xff));
    } else {
      cp -= 0x10000;
      const uint16_t hi = static_cast<uint16_t>(0xd800 + (cp >> 10));
      const uint16_t lo = static_cast<uint16_t>(0xdc00 + (cp & 0x3ff));
      out.push_back(static_cast<uint8_t>(hi & 0xff));
      out.push_back(static_cast<uint8_t>((hi >> 8) & 0xff));
      out.push_back(static_cast<uint8_t>(lo & 0xff));
      out.push_back(static_cast<uint8_t>((lo >> 8) & 0xff));
    }
  }
}

} // namespace

std::string trim_ascii(const std::string &text) {
  std::size_t begin = 0;
  std::size_t end = text.size();
  while (begin < end && std::isspace(static_cast<unsigned char>(text[begin])))
    ++begin;
  while (end > begin && std::isspace(static_cast<unsigned char>(text[end - 1])))
    --end;
  return text.substr(begin, end - begin);
}

std::string lowercase_ascii(const std::string &text) {
  std::string out;
  out.reserve(text.size());
  for (char c : text)
    out += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return out;
}

bool parse_u64(const std::string &text, uint64_t *out) {
  if (!out)
    return false;
  const std::string trimmed = trim_ascii(text);
  if (trimmed.empty())
    return false;
  std::size_t i = 0;
  bool neg = false;
  if (trimmed[i] == '+' || trimmed[i] == '-') {
    neg = trimmed[i] == '-';
    if (++i >= trimmed.size())
      return false;
  }
  int base = 10;
  if (i + 1 < trimmed.size() && trimmed[i] == '0' &&
      (trimmed[i + 1] == 'x' || trimmed[i + 1] == 'X')) {
    base = 16;
    i += 2;
  }
  if (i >= trimmed.size())
    return false;
  uint64_t value = 0;
  for (; i < trimmed.size(); ++i) {
    const int d = base == 16 ? hex_digit(trimmed[i])
                             : (trimmed[i] >= '0' && trimmed[i] <= '9'
                                    ? trimmed[i] - '0'
                                    : -1);
    if (d < 0 || d >= base)
      return false;
    if (value > (UINT64_MAX - static_cast<uint64_t>(d)) /
                    static_cast<uint64_t>(base))
      return false;
    value = value * static_cast<uint64_t>(base) + static_cast<uint64_t>(d);
  }
  if (neg)
    value = static_cast<uint64_t>(0) - value;
  *out = value;
  return true;
}

bool parse_f64(const std::string &text, double *out) {
  if (!out)
    return false;
  const std::string trimmed = trim_ascii(text);
  if (trimmed.empty())
    return false;
  errno = 0;
  char *end = nullptr;
  const double value = std::strtod(trimmed.c_str(), &end);
  if (end == trimmed.c_str() || *end != '\0' || errno == ERANGE ||
      !std::isfinite(value))
    return false;
  *out = value;
  return true;
}

bool is_supported_line_type(const std::string &type) {
  const std::string t = lowercase_ascii(trim_ascii(type));
  return t == "byte" || t == "bytes16" || t == "bytes32" || t == "bytes64" ||
         t == "float32" || t == "float64" || t == "utf8" || t == "utf16" ||
         t == "bytes" || t == "mask" || t == "mask_jump32";
}

bool parse_mask(const std::string &pattern, std::vector<int> &tokens) {
  tokens.clear();
  const std::string text = trim_ascii(pattern);
  if (text.empty())
    return false;
  std::size_t i = 0;
  while (i < text.size()) {
    while (i < text.size() && std::isspace(static_cast<unsigned char>(text[i])))
      ++i;
    if (i >= text.size())
      break;
    std::size_t j = i;
    while (j < text.size() && !std::isspace(static_cast<unsigned char>(text[j])))
      ++j;
    const std::string token = text.substr(i, j - i);
    if (token == "??" || token == "?" || token == "**" || token == "*" ||
        token == "..") {
      tokens.push_back(-1);
    } else {
      if (token.size() != 2)
        return false;
      const int hi = hex_digit(token[0]);
      const int lo = hex_digit(token[1]);
      if (hi < 0 || lo < 0)
        return false;
      tokens.push_back((hi << 4) | lo);
    }
    i = j;
  }
  return !tokens.empty();
}

bool build_line_bytes(const PatchLine &line, std::vector<uint8_t> &bytes,
                      std::string &error) {
  bytes.clear();
  const std::string type = lowercase_ascii(trim_ascii(line.type));
  const std::string value = trim_ascii(line.value);

  if (type == "byte" || type == "bytes16" || type == "bytes32" ||
      type == "bytes64") {
    uint64_t number = 0;
    if (!parse_u64(value, &number)) {
      error = "value is not a number";
      return false;
    }
    const std::size_t width = type == "byte"   ? 1
                              : type == "bytes16" ? 2
                              : type == "bytes32" ? 4
                                                  : 8;
    append_le(bytes, number, width);
    return true;
  }
  if (type == "float32") {
    double number = 0;
    if (!parse_f64(value, &number)) {
      error = "value is not a float";
      return false;
    }
    const float f = static_cast<float>(number);
    uint32_t bits = 0;
    std::memcpy(&bits, &f, sizeof(bits));
    append_le(bytes, bits, 4);
    return true;
  }
  if (type == "float64") {
    double number = 0;
    if (!parse_f64(value, &number)) {
      error = "value is not a float";
      return false;
    }
    uint64_t bits = 0;
    std::memcpy(&bits, &number, sizeof(bits));
    append_le(bytes, bits, 8);
    return true;
  }
  if (type == "utf8") {
    const std::string decoded = unescaped(line.value);
    if (decoded.empty()) {
      error = "text is empty";
      return false;
    }
    bytes.assign(decoded.begin(), decoded.end());
    return true;
  }
  if (type == "utf16") {
    utf16_bytes(unescaped(line.value), bytes);
    if (bytes.empty()) {
      error = "text is empty";
      return false;
    }
    return true;
  }
  if (type == "bytes") {
    if (!hex_bytes(value, bytes)) {
      error = "value is not an even-length hex byte string";
      return false;
    }
    return true;
  }
  if (type == "mask" || type == "mask_jump32") {
    std::vector<int> tokens;
    if (!parse_mask(line.address, tokens)) {
      error = "address is not a valid mask pattern";
      return false;
    }
    std::vector<uint8_t> pattern_bytes;
    for (int t : tokens)
      pattern_bytes.push_back(static_cast<uint8_t>(t < 0 ? 0 : t));
    if (value.empty()) {
      error = "value is empty";
      return false;
    }
    if (type == "mask" || (value.size() >= 2 && value[0] == '0' &&
                           (value[1] == 'x' || value[1] == 'X'))) {
      if (!hex_bytes(value, bytes)) {
        error = "value is not hex";
        return false;
      }
    } else {
      bytes = pattern_bytes;
    }
    if (type == "mask_jump32") {
      const std::string size_text = trim_ascii(line.size);
      if (!size_text.empty()) {
        uint64_t size_value = 0;
        if (!parse_u64(size_text, &size_value) || size_value < 5 ||
            size_value > 64) {
          error = "size must be between 5 and 64";
          return false;
        }
      }
    }
    return true;
  }
  error = "unsupported line type '" + line.type + "'";
  return false;
}

bool validate_line(const PatchLine &line, std::string &error) {
  error.clear();
  if (trim_ascii(line.type).empty()) {
    error = "line has no Type";
    return false;
  }
  if (!is_supported_line_type(line.type)) {
    error = "unsupported line type '" + line.type + "'";
    return false;
  }
  const std::string type = lowercase_ascii(trim_ascii(line.type));
  if (type == "mask" || type == "mask_jump32") {
    if (trim_ascii(line.address).empty()) {
      error = "mask line has no Address pattern";
      return false;
    }
  } else if (trim_ascii(line.address).empty()) {
    error = "line has no Address";
    return false;
  } else {
    uint64_t addr = 0;
    std::string addr_text = trim_ascii(line.address);
    if (!addr_text.empty() && addr_text[0] == '+')
      addr_text.erase(0, 1);
    if (!parse_u64(addr_text, &addr) && addr_text.compare(0, 1, "A") != 0 &&
        addr_text.compare(0, 1, "a") != 0) {
      // Address is normally a hex offset (optionally 0x-prefixed). Accept
      // bare hex digits too; reject anything else.
      bool ok = !addr_text.empty();
      for (char c : addr_text)
        if (!std::isxdigit(static_cast<unsigned char>(c)))
          ok = false;
      if (!ok) {
        error = "address is not a number";
        return false;
      }
    }
  }
  std::vector<uint8_t> bytes;
  return build_line_bytes(line, bytes, error);
}

bool normalize_version(const std::string &text, std::vector<uint32_t> &parts) {
  parts.clear();
  const std::string trimmed = trim_ascii(text);
  if (trimmed.empty())
    return false;
  std::size_t i = 0;
  while (i <= trimmed.size()) {
    std::size_t dot = trimmed.find('.', i);
    if (dot == std::string::npos)
      dot = trimmed.size();
    if (dot == i)
      return false;
    uint64_t value = 0;
    for (std::size_t k = i; k < dot; ++k) {
      if (trimmed[k] < '0' || trimmed[k] > '9')
        return false;
      value = value * 10 + static_cast<uint64_t>(trimmed[k] - '0');
      if (value > 0xffffffffull)
        return false;
    }
    parts.push_back(static_cast<uint32_t>(value));
    if (dot == trimmed.size())
      break;
    i = dot + 1;
  }
  return !parts.empty();
}

bool versions_compatible(const std::string &patch_app_ver,
                         const std::string &installed_app_ver) {
  const std::string patch = trim_ascii(patch_app_ver);
  if (patch.empty())
    return true; // no AppVer: matches any version
  const std::string installed = trim_ascii(installed_app_ver);
  if (installed.empty())
    return false;
  if (lowercase_ascii(patch) == lowercase_ascii(installed))
    return true;
  std::vector<uint32_t> a, b;
  if (!normalize_version(patch, a) || !normalize_version(installed, b))
    return false;
  const std::size_t n = a.size() > b.size() ? a.size() : b.size();
  for (std::size_t i = 0; i < n; ++i) {
    const uint32_t av = i < a.size() ? a[i] : 0;
    const uint32_t bv = i < b.size() ? b[i] : 0;
    if (av != bv)
      return false;
  }
  return true;
}

uint64_t fnv1a64(uint64_t seed, const std::string &text) {
  for (unsigned char c : text)
    seed = (seed ^ c) * 0x100000001b3ull;
  return seed;
}

std::string patch_key(const std::string &title_id, const PatchEntry &entry) {
  uint64_t hash = 0xcbf29ce484222325ull;
  hash = fnv1a64(hash, title_id);
  hash = (hash ^ 0x1f) * 0x100000001b3ull;
  hash = fnv1a64(hash, entry.title);
  hash = (hash ^ 0x1f) * 0x100000001b3ull;
  hash = fnv1a64(hash, entry.name);
  hash = (hash ^ 0x1f) * 0x100000001b3ull;
  hash = fnv1a64(hash, entry.app_ver);
  hash = (hash ^ 0x1f) * 0x100000001b3ull;
  hash = fnv1a64(hash, entry.app_elf);
  char key[17];
  std::snprintf(key, sizeof(key), "%016llx",
                static_cast<unsigned long long>(hash));
  return std::string(key);
}

} // namespace apex::patches
