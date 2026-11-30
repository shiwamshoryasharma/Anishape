// Small non-validating XML reader for COLLADA (.dae). Zero-copy: names, attribute values and text are views into the
// caller's buffer, which must outlive the document. Hostile-input policy: DOCTYPE with an internal subset (entity
// declarations -> billion-laughs / XXE) is refused, depth and node counts are bounded, nothing is fetched from outside.
#pragma once
#include <cstdint>
#include <cstdlib>
#include <deque>
#include <string>
#include <string_view>
#include <vector>

namespace anishape::io {

struct XNode {
  std::string_view name;  // local name (namespace prefix removed)
  std::vector<std::pair<std::string_view, std::string_view>> attrs;
  std::vector<XNode*> children;
  std::string_view text;  // concatenated-first text segment, trimmed (leaf elements only matter)
  XNode* parent = nullptr;

  std::string Attr(std::string_view key) const {
    for (const auto& a : attrs) if (a.first == key) return Decode(a.second);
    return {};
  }
  bool HasAttr(std::string_view key) const { for (const auto& a : attrs) if (a.first == key) return true; return false; }
  const XNode* Child(std::string_view n) const { for (auto* c : children) if (c->name == n) return c; return nullptr; }
  std::vector<const XNode*> Children(std::string_view n) const {
    std::vector<const XNode*> r;
    for (auto* c : children) if (c->name == n) r.push_back(c);
    return r;
  }
  static std::string Decode(std::string_view s) {
    std::string o;
    o.reserve(s.size());
    for (size_t i = 0; i < s.size(); ++i) {
      if (s[i] != '&') { o += s[i]; continue; }
      const size_t e = s.find(';', i);
      if (e == std::string_view::npos || e - i > 10) { o += s[i]; continue; }
      std::string_view ent = s.substr(i + 1, e - i - 1);
      if (ent == "amp") o += '&';
      else if (ent == "lt") o += '<';
      else if (ent == "gt") o += '>';
      else if (ent == "quot") o += '"';
      else if (ent == "apos") o += '\'';
      else if (!ent.empty() && ent[0] == '#') {
        unsigned long cp = ent.size() > 1 && (ent[1] == 'x' || ent[1] == 'X') ? strtoul(std::string(ent.substr(2)).c_str(), nullptr, 16) : strtoul(std::string(ent.substr(1)).c_str(), nullptr, 10);
        if (cp < 0x80) o += (char)cp;
        else if (cp < 0x800) { o += (char)(0xC0 | (cp >> 6)); o += (char)(0x80 | (cp & 0x3F)); }
        else if (cp < 0x10000) { o += (char)(0xE0 | (cp >> 12)); o += (char)(0x80 | ((cp >> 6) & 0x3F)); o += (char)(0x80 | (cp & 0x3F)); }
        else if (cp < 0x110000) { o += (char)(0xF0 | (cp >> 18)); o += (char)(0x80 | ((cp >> 12) & 0x3F)); o += (char)(0x80 | ((cp >> 6) & 0x3F)); o += (char)(0x80 | (cp & 0x3F)); }
      } else { o += s[i]; continue; }
      i = e;
    }
    return o;
  }
};

class XmlDoc {
 public:
  XNode* root = nullptr;
  /// Parses `data`; returns false with a message (and approximate line) on malformed or refused input.
  bool Parse(std::string_view data, std::string* err) {
    auto fail = [&](const std::string& m, size_t pos) {
      size_t line = 1;
      for (size_t i = 0; i < pos && i < data.size(); ++i) line += data[i] == '\n';
      if (err) *err = "XML: " + m + " (line " + std::to_string(line) + ")";
      return false;
    };
    constexpr size_t kMaxDepth = 512, kMaxNodes = 8'000'000;
    size_t i = 0;
    const size_t n = data.size();
    XNode* cur = nullptr;
    auto isName = [](char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == ':' || c == '-' || c == '.' || (unsigned char)c >= 0x80; };
    auto ws = [](char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r'; };
    size_t depth = 0;
    while (i < n) {
      if (data[i] != '<') {  // text
        size_t e = data.find('<', i);
        if (e == std::string_view::npos) e = n;
        if (cur && cur->text.empty()) {
          size_t a = i, b = e;
          while (a < b && ws(data[a])) ++a;
          while (b > a && ws(data[b - 1])) --b;
          cur->text = data.substr(a, b - a);
        }
        i = e;
        continue;
      }
      if (data.compare(i, 4, "<!--") == 0) {
        size_t e = data.find("-->", i + 4);
        if (e == std::string_view::npos) return fail("unterminated comment", i);
        i = e + 3;
      } else if (data.compare(i, 9, "<![CDATA[") == 0) {
        size_t e = data.find("]]>", i + 9);
        if (e == std::string_view::npos) return fail("unterminated CDATA", i);
        if (cur && cur->text.empty()) cur->text = data.substr(i + 9, e - i - 9);
        i = e + 3;
      } else if (data.compare(i, 2, "<?") == 0) {
        size_t e = data.find("?>", i + 2);
        if (e == std::string_view::npos) return fail("unterminated processing instruction", i);
        i = e + 2;
      } else if (data.compare(i, 9, "<!DOCTYPE") == 0) {
        size_t j = i + 9;
        while (j < n && data[j] != '>' && data[j] != '[') ++j;
        if (j >= n) return fail("unterminated DOCTYPE", i);
        if (data[j] == '[') return fail("DOCTYPE with an internal subset (entity declarations) is refused", i);
        i = j + 1;
      } else if (data.compare(i, 2, "</") == 0) {
        size_t e = data.find('>', i);
        if (e == std::string_view::npos || !cur) return fail("unexpected closing tag", i);
        std::string_view nm = data.substr(i + 2, e - i - 2);
        while (!nm.empty() && ws(nm.back())) nm.remove_suffix(1);
        if (size_t c = nm.find(':'); c != std::string_view::npos) nm = nm.substr(c + 1);
        if (nm != cur->name) return fail("mismatched closing tag </" + std::string(nm) + "> for <" + std::string(cur->name) + ">", i);
        cur = cur->parent;
        --depth;
        i = e + 1;
      } else {  // start tag
        size_t j = i + 1;
        size_t s = j;
        while (j < n && isName(data[j])) ++j;
        if (j == s) return fail("malformed tag", i);
        std::string_view nm = data.substr(s, j - s);
        if (size_t c = nm.find(':'); c != std::string_view::npos) nm = nm.substr(c + 1);
        if (nodes_.size() >= kMaxNodes) return fail("too many elements", i);
        nodes_.emplace_back();
        XNode* node = &nodes_.back();
        node->name = nm;
        node->parent = cur;
        for (;;) {
          while (j < n && ws(data[j])) ++j;
          if (j >= n) return fail("unterminated tag", i);
          if (data[j] == '>' || data[j] == '/') break;
          size_t as = j;
          while (j < n && isName(data[j])) ++j;
          if (j == as) return fail("malformed attribute", j);
          std::string_view an = data.substr(as, j - as);
          if (size_t c = an.find(':'); c != std::string_view::npos && an.substr(0, c) != "xml") an = an.substr(c + 1);
          while (j < n && ws(data[j])) ++j;
          if (j >= n || data[j] != '=') return fail("attribute without value", j);
          ++j;
          while (j < n && ws(data[j])) ++j;
          if (j >= n || (data[j] != '"' && data[j] != '\'')) return fail("unquoted attribute value", j);
          const char q = data[j++];
          size_t ve = data.find(q, j);
          if (ve == std::string_view::npos) return fail("unterminated attribute value", j);
          node->attrs.emplace_back(an, data.substr(j, ve - j));
          j = ve + 1;
        }
        if (cur) cur->children.push_back(node);
        else if (!root) root = node;
        else return fail("more than one root element", i);
        if (data[j] == '/') {
          if (j + 1 >= n || data[j + 1] != '>') return fail("malformed empty tag", j);
          i = j + 2;
        } else {
          i = j + 1;
          cur = node;
          if (++depth > kMaxDepth) return fail("elements nested too deeply", i);
        }
      }
    }
    if (cur) return fail("unclosed element <" + std::string(cur->name) + ">", n);
    if (!root) return fail("no root element", 0);
    return true;
  }

 private:
  std::deque<XNode> nodes_;
};

}  // namespace anishape::io
