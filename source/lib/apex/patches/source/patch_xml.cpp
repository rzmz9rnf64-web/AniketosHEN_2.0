/* Project ApexHEN — minimal XML reader for GoldHEN / ps-patch-system patch
 * documents. Self-contained (no tinyxml2 dependency) so the same code runs in
 * the HEN build and in the host test suite. */
#include "apex/patches/patch_xml.hpp"

#include "apex/patches/patch_lines.hpp"

#include <cctype>
#include <cstddef>

namespace apex::patches {
namespace {

struct XmlNode {
  std::string name;
  std::vector<std::pair<std::string, std::string>> attrs;
  std::string text;
  std::vector<XmlNode> children;
};

struct XmlReader {
  const std::string &text;
  std::size_t pos = 0;
  std::vector<ParseIssue> &issues;
  std::string source;
  int depth = 0;

  bool eof() const { return pos >= text.size(); }
  char peek() const { return pos < text.size() ? text[pos] : '\0'; }

  static bool name_start(char c) {
    return std::isalpha(static_cast<unsigned char>(c)) || c == '_' || c == ':';
  }
  static bool name_char(char c) {
    return name_start(c) || std::isdigit(static_cast<unsigned char>(c)) ||
           c == '-' || c == '.';
  }
  static bool space(char c) {
    return c == ' ' || c == '\t' || c == '\r' || c == '\n';
  }

  void skip_space() {
    while (!eof() && space(peek()))
      ++pos;
  }

  void issue(const std::string &message) {
    if (issues.size() < 64)
      issues.push_back({source, message});
  }

  static void append_utf8(std::string &out, unsigned long cp) {
    if (cp <= 0x7f) {
      out += static_cast<char>(cp);
    } else if (cp <= 0x7ff) {
      out += static_cast<char>(0xc0 | (cp >> 6));
      out += static_cast<char>(0x80 | (cp & 0x3f));
    } else if (cp <= 0xffff) {
      out += static_cast<char>(0xe0 | (cp >> 12));
      out += static_cast<char>(0x80 | ((cp >> 6) & 0x3f));
      out += static_cast<char>(0x80 | (cp & 0x3f));
    } else {
      out += static_cast<char>(0xf0 | (cp >> 18));
      out += static_cast<char>(0x80 | ((cp >> 12) & 0x3f));
      out += static_cast<char>(0x80 | ((cp >> 6) & 0x3f));
      out += static_cast<char>(0x80 | (cp & 0x3f));
    }
  }

  std::string decode_entities(const std::string &in) {
    std::string out;
    out.reserve(in.size());
    for (std::size_t i = 0; i < in.size(); ++i) {
      if (in[i] != '&') {
        out += in[i];
        continue;
      }
      const std::size_t semi = in.find(';', i + 1);
      if (semi == std::string::npos || semi - i > 12) {
        out += in[i];
        continue;
      }
      const std::string ent = in.substr(i + 1, semi - i - 1);
      if (ent == "amp")
        out += '&';
      else if (ent == "lt")
        out += '<';
      else if (ent == "gt")
        out += '>';
      else if (ent == "quot")
        out += '"';
      else if (ent == "apos")
        out += '\'';
      else if (ent.size() > 2 && ent[0] == '#') {
        const bool hex = ent[1] == 'x' || ent[1] == 'X';
        unsigned long cp = 0;
        std::size_t k = hex ? 2 : 1;
        bool ok = k < ent.size();
        for (; ok && k < ent.size(); ++k) {
          const char c = ent[k];
          unsigned long d = 0;
          if (c >= '0' && c <= '9')
            d = static_cast<unsigned long>(c - '0');
          else if (hex && c >= 'a' && c <= 'f')
            d = static_cast<unsigned long>(c - 'a' + 10);
          else if (hex && c >= 'A' && c <= 'F')
            d = static_cast<unsigned long>(c - 'A' + 10);
          else
            ok = false;
          if (ok)
            cp = cp * (hex ? 16u : 10u) + d;
          if (cp > 0x10ffff)
            ok = false;
        }
        if (ok && cp != 0)
          append_utf8(out, cp);
        else
          out += in.substr(i, semi - i + 1);
      } else {
        out += in.substr(i, semi - i + 1);
      }
      i = semi;
    }
    return out;
  }

  void skip_misc() {
    for (;;) {
      while (!eof() && space(peek()))
        ++pos;
      if (pos + 3 < text.size() && text.compare(pos, 4, "<!--") == 0) {
        const std::size_t end = text.find("-->", pos + 4);
        if (end == std::string::npos) {
          issue("unterminated comment");
          pos = text.size();
          return;
        }
        pos = end + 3;
      } else if (pos + 1 < text.size() &&
                 text.compare(pos, 2, "<?") == 0) {
        const std::size_t end = text.find("?>", pos + 2);
        if (end == std::string::npos) {
          issue("unterminated processing instruction");
          pos = text.size();
          return;
        }
        pos = end + 2;
      } else if (pos + 1 < text.size() &&
                 text.compare(pos, 2, "<!") == 0) {
        const std::size_t end = text.find('>', pos + 2);
        if (end == std::string::npos) {
          pos = text.size();
          return;
        }
        pos = end + 1;
      } else {
        return;
      }
    }
  }

  std::string read_name() {
    std::string out;
    if (!name_start(peek()))
      return out;
    while (!eof() && name_char(peek()))
      out += text[pos++];
    return out;
  }

  bool parse_attrs(XmlNode &node) {
    for (;;) {
      skip_space();
      if (eof()) {
        issue("unexpected end of file inside a tag");
        return false;
      }
      if (peek() == '>' || peek() == '/')
        return true;
      std::string key = read_name();
      if (key.empty()) {
        issue("unexpected character in tag attributes");
        return false;
      }
      skip_space();
      if (peek() != '=') {
        issue("attribute without '='");
        return false;
      }
      ++pos;
      skip_space();
      const char quote = peek();
      if (quote != '"' && quote != '\'') {
        issue("attribute value is not quoted");
        return false;
      }
      ++pos;
      const std::size_t start = pos;
      while (!eof() && peek() != quote)
        ++pos;
      if (eof()) {
        issue("unterminated attribute value");
        return false;
      }
      node.attrs.emplace_back(key, decode_entities(text.substr(start, pos - start)));
      ++pos;
    }
  }

  bool parse_element(XmlNode &out) {
    skip_misc();
    if (eof() || peek() != '<')
      return false;
    ++pos;
    if (peek() == '/') {
      issue("unexpected closing tag");
      return false;
    }
    out.name = read_name();
    if (out.name.empty()) {
      issue("missing element name");
      return false;
    }
    if (!parse_attrs(out)) {
      // best effort: skip to the end of this tag
      const std::size_t end = text.find('>', pos);
      pos = end == std::string::npos ? text.size() : end + 1;
      return false;
    }
    if (peek() == '/') {
      ++pos;
      if (peek() == '>')
        ++pos;
      return true;
    }
    if (peek() != '>') {
      issue("expected '>' after attributes");
      return false;
    }
    ++pos;
    if (++depth > 64) {
      issue("XML nesting is too deep");
      return false;
    }
    for (;;) {
      if (eof()) {
        issue("unexpected end of file inside <" + out.name + ">");
        return false;
      }
      if (text.compare(pos, 4, "<!--") == 0) {
        const std::size_t end = text.find("-->", pos + 4);
        pos = end == std::string::npos ? text.size() : end + 3;
        continue;
      }
      if (peek() == '<') {
        if (pos + 1 < text.size() && text[pos + 1] == '/') {
          pos += 2;
          const std::string closing = read_name();
          const std::size_t end = text.find('>', pos);
          pos = end == std::string::npos ? text.size() : end + 1;
          if (closing != out.name) {
            issue("mismatched closing tag </" + closing + "> for <" + out.name + ">");
            return false;
          }
          --depth;
          return true;
        }
        XmlNode child;
        if (!parse_element(child))
          return false; // anything after a broken subtree is untrusted
        out.children.push_back(std::move(child));
      } else {
        const std::size_t start = pos;
        while (!eof() && peek() != '<')
          ++pos;
        out.text += decode_entities(text.substr(start, pos - start));
      }
    }
  }
};

const std::string *attr(const XmlNode &node, const char *name) {
  for (const auto &kv : node.attrs)
    if (kv.first == name)
      return &kv.second;
  return nullptr;
}

std::string attr_or(const XmlNode &node, const char *name) {
  const std::string *value = attr(node, name);
  return value ? trim_ascii(*value) : std::string();
}

const XmlNode *child(const XmlNode &node, const char *name) {
  for (const auto &c : node.children)
    if (c.name == name)
      return &c;
  return nullptr;
}

} // namespace

std::vector<PatchEntry>
parse_patch_xml(const std::string &text, const std::string &source,
                std::vector<ParseIssue> &issues) {
  std::vector<PatchEntry> entries;
  std::string body = text;
  if (body.size() >= 3 && static_cast<unsigned char>(body[0]) == 0xef &&
      static_cast<unsigned char>(body[1]) == 0xbb &&
      static_cast<unsigned char>(body[2]) == 0xbf)
    body.erase(0, 3);

  XmlReader reader{body, 0, issues, source};
  XmlNode root;
  if (!reader.parse_element(root)) {
    if (issues.empty())
      issues.push_back({source, "not a valid XML document"});
    return entries;
  }
  if (root.name != "Patch") {
    issues.push_back({source, "root element is <" + root.name + ">, expected <Patch>"});
    return entries;
  }

  std::vector<std::string> title_ids;
  if (const XmlNode *ids = child(root, "TitleID")) {
    for (const auto &c : ids->children) {
      if (c.name != "ID")
        continue;
      const std::string id = trim_ascii(c.text);
      if (!id.empty())
        title_ids.push_back(id);
    }
  }
  if (title_ids.empty())
    issues.push_back({source, "<Patch> has no <TitleID><ID> entries"});

  bool any_metadata = false;
  for (const auto &meta : root.children) {
    if (meta.name != "Metadata")
      continue;
    any_metadata = true;
    PatchEntry entry;
    entry.title = attr_or(meta, "Title");
    entry.name = attr_or(meta, "Name");
    entry.note = attr_or(meta, "Note");
    entry.author = attr_or(meta, "Author");
    entry.app_ver = attr_or(meta, "AppVer");
    entry.app_elf = attr_or(meta, "AppElf");
    entry.image_base = attr_or(meta, "ImageBase");
    entry.title_ids = title_ids;
    entry.source = source;

    if (const XmlNode *list = child(meta, "PatchList")) {
      for (const auto &c : list->children) {
        if (c.name != "Line")
          continue;
        PatchLine line;
        line.type = attr_or(c, "Type");
        line.address = attr_or(c, "Address");
        line.value = attr_or(c, "Value");
        line.offset = attr_or(c, "Offset");
        line.size = attr_or(c, "Size");
        line.target = attr_or(c, "Target");
        entry.lines.push_back(std::move(line));
      }
    }

    if (entry.name.empty()) {
      issues.push_back({source, "<Metadata> without a Name was skipped"});
      continue;
    }
    if (entry.lines.empty()) {
      issues.push_back({source, "patch '" + entry.name + "' has no <Line> entries and was skipped"});
      continue;
    }
    entries.push_back(std::move(entry));
  }

  if (!any_metadata)
    issues.push_back({source, "<Patch> has no <Metadata> entries"});
  return entries;
}

} // namespace apex::patches
