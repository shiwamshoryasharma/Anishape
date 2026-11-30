// Minimal JSON value, strict parser (depth/size limited) and deterministic serializer. Platform-free.
#pragma once
#include <charconv>
#include <cstdio>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <map>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace anishape::core {

class Json {
 public:
  using Array = std::vector<Json>;
  using Object = std::map<std::string, Json>;  // sorted keys => deterministic output

  Json() = default;
  Json(std::nullptr_t) {}
  Json(bool b) : v_(b) {}
  Json(double d) : v_(d) {}
  Json(int d) : v_(static_cast<double>(d)) {}
  Json(uint32_t d) : v_(static_cast<double>(d)) {}
  Json(int64_t d) : v_(static_cast<double>(d)) {}
  Json(uint64_t d) : v_(static_cast<double>(d)) {}
  Json(const char* s) : v_(std::string(s)) {}
  Json(std::string s) : v_(std::move(s)) {}
  Json(Array a) : v_(std::move(a)) {}
  Json(Object o) : v_(std::move(o)) {}

  static Json MakeArray() { return Json(Array{}); }
  static Json MakeObject() { return Json(Object{}); }

  bool IsNull() const { return std::holds_alternative<std::monostate>(v_); }
  bool IsBool() const { return std::holds_alternative<bool>(v_); }
  bool IsNumber() const { return std::holds_alternative<double>(v_); }
  bool IsString() const { return std::holds_alternative<std::string>(v_); }
  bool IsArray() const { return std::holds_alternative<Array>(v_); }
  bool IsObject() const { return std::holds_alternative<Object>(v_); }

  bool AsBool(bool d = false) const { return IsBool() ? std::get<bool>(v_) : d; }
  double AsNumber(double d = 0) const { return IsNumber() ? std::get<double>(v_) : d; }
  const std::string& AsString() const { static const std::string e; return IsString() ? std::get<std::string>(v_) : e; }
  const Array& AsArray() const { static const Array e; return IsArray() ? std::get<Array>(v_) : e; }
  const Object& AsObject() const { static const Object e; return IsObject() ? std::get<Object>(v_) : e; }
  Array& MutArray() { if (!IsArray()) v_ = Array{}; return std::get<Array>(v_); }
  Object& MutObject() { if (!IsObject()) v_ = Object{}; return std::get<Object>(v_); }

  /// Object member or a shared null.
  const Json& operator[](const std::string& k) const {
    static const Json nul;
    if (!IsObject()) return nul;
    auto it = std::get<Object>(v_).find(k);
    return it == std::get<Object>(v_).end() ? nul : it->second;
  }
  bool Has(const std::string& k) const { return IsObject() && std::get<Object>(v_).count(k) != 0; }
  Json& Set(const std::string& k, Json v) { MutObject()[k] = std::move(v); return *this; }
  Json& Push(Json v) { MutArray().push_back(std::move(v)); return *this; }

  std::string Dump() const { std::string o; Write(o); return o; }

  /// Strict parse. Returns null Json and sets *err on failure. Limits: depth 64, 64 MiB input.
  static Json Parse(std::string_view text, std::string* err) {
    if (text.size() > (64u << 20)) { if (err) *err = "JSON too large"; return {}; }
    P p{text, 0, err};
    Json v = p.Value(0);
    if (p.failed) return {};
    p.Ws();
    if (p.i != text.size()) { p.Fail("trailing characters"); return {}; }
    return v;
  }

 private:
  struct P {
    std::string_view s;
    size_t i;
    std::string* err;
    bool failed = false;
    void Fail(const char* m) { if (!failed && err) *err = std::string(m) + " at offset " + std::to_string(i); failed = true; }
    void Ws() { while (i < s.size() && (s[i] == ' ' || s[i] == '\t' || s[i] == '\n' || s[i] == '\r')) ++i; }
    bool Lit(const char* l) { size_t n = std::char_traits<char>::length(l); if (s.compare(i, n, l) == 0) { i += n; return true; } return false; }
    Json Value(int depth) {
      if (depth > 64) { Fail("nesting too deep"); return {}; }
      Ws();
      if (i >= s.size()) { Fail("unexpected end"); return {}; }
      char c = s[i];
      if (c == '{') {
        ++i;
        Object o;
        Ws();
        if (i < s.size() && s[i] == '}') { ++i; return Json(std::move(o)); }
        for (;;) {
          Ws();
          if (i >= s.size() || s[i] != '"') { Fail("expected key"); return {}; }
          std::string k = Str();
          if (failed) return {};
          Ws();
          if (i >= s.size() || s[i] != ':') { Fail("expected ':'"); return {}; }
          ++i;
          if (o.count(k)) { Fail("duplicate key"); return {}; }
          Json v = Value(depth + 1);
          if (failed) return {};
          o.emplace(std::move(k), std::move(v));
          Ws();
          if (i < s.size() && s[i] == ',') { ++i; continue; }
          if (i < s.size() && s[i] == '}') { ++i; break; }
          Fail("expected ',' or '}'");
          return {};
        }
        return Json(std::move(o));
      }
      if (c == '[') {
        ++i;
        Array a;
        Ws();
        if (i < s.size() && s[i] == ']') { ++i; return Json(std::move(a)); }
        for (;;) {
          a.push_back(Value(depth + 1));
          if (failed) return {};
          Ws();
          if (i < s.size() && s[i] == ',') { ++i; continue; }
          if (i < s.size() && s[i] == ']') { ++i; break; }
          Fail("expected ',' or ']'");
          return {};
        }
        return Json(std::move(a));
      }
      if (c == '"') return Json(Str());
      if (Lit("true")) return Json(true);
      if (Lit("false")) return Json(false);
      if (Lit("null")) return Json();
      return Num();
    }
    Json Num() {
      size_t st = i;
      if (i < s.size() && s[i] == '-') ++i;
      while (i < s.size() && ((s[i] >= '0' && s[i] <= '9') || s[i] == '.' || s[i] == 'e' || s[i] == 'E' || s[i] == '+' || s[i] == '-')) ++i;
      if (st == i) { Fail("unexpected character"); return {}; }
      double d = 0;
      auto r = std::from_chars(s.data() + st, s.data() + i, d);
      if (r.ec != std::errc() || r.ptr != s.data() + i || !std::isfinite(d)) { i = st; Fail("bad number"); return {}; }
      return Json(d);
    }
    std::string Str() {
      ++i;  // opening quote
      std::string o;
      while (i < s.size()) {
        char c = s[i++];
        if (c == '"') return o;
        if (static_cast<unsigned char>(c) < 0x20) { Fail("control character in string"); return {}; }
        if (c != '\\') { o += c; continue; }
        if (i >= s.size()) break;
        char e = s[i++];
        switch (e) {
          case '"': o += '"'; break;
          case '\\': o += '\\'; break;
          case '/': o += '/'; break;
          case 'b': o += '\b'; break;
          case 'f': o += '\f'; break;
          case 'n': o += '\n'; break;
          case 'r': o += '\r'; break;
          case 't': o += '\t'; break;
          case 'u': {
            if (i + 4 > s.size()) { Fail("bad \\u escape"); return {}; }
            unsigned cp = 0;
            for (int k = 0; k < 4; ++k) {
              char h = s[i++];
              cp <<= 4;
              if (h >= '0' && h <= '9') cp |= h - '0';
              else if (h >= 'a' && h <= 'f') cp |= h - 'a' + 10;
              else if (h >= 'A' && h <= 'F') cp |= h - 'A' + 10;
              else { Fail("bad \\u escape"); return {}; }
            }
            if (cp < 0x80) o += (char)cp;
            else if (cp < 0x800) { o += (char)(0xC0 | (cp >> 6)); o += (char)(0x80 | (cp & 0x3F)); }
            else { o += (char)(0xE0 | (cp >> 12)); o += (char)(0x80 | ((cp >> 6) & 0x3F)); o += (char)(0x80 | (cp & 0x3F)); }
            break;
          }
          default: Fail("bad escape"); return {};
        }
      }
      Fail("unterminated string");
      return {};
    }
  };

  static void WriteStr(std::string& o, const std::string& s) {
    o += '"';
    for (unsigned char c : s) {
      switch (c) {
        case '"': o += "\\\""; break;
        case '\\': o += "\\\\"; break;
        case '\n': o += "\\n"; break;
        case '\r': o += "\\r"; break;
        case '\t': o += "\\t"; break;
        default:
          if (c < 0x20) { char b[8]; snprintf(b, sizeof(b), "\\u%04x", c); o += b; }
          else o += (char)c;
      }
    }
    o += '"';
  }

  void Write(std::string& o) const {
    if (IsNull()) o += "null";
    else if (IsBool()) o += std::get<bool>(v_) ? "true" : "false";
    else if (IsNumber()) {
      double d = std::get<double>(v_);
      if (!std::isfinite(d)) { o += "null"; return; }  // never emit NaN/Inf
      char b[40];
      auto r = std::to_chars(b, b + sizeof(b), d);  // shortest round-trip representation
      o.append(b, r.ptr);
    } else if (IsString()) WriteStr(o, std::get<std::string>(v_));
    else if (IsArray()) {
      o += '[';
      bool first = true;
      for (const auto& e : std::get<Array>(v_)) { if (!first) o += ','; first = false; e.Write(o); }
      o += ']';
    } else {
      o += '{';
      bool first = true;
      for (const auto& [k, e] : std::get<Object>(v_)) { if (!first) o += ','; first = false; WriteStr(o, k); o += ':'; e.Write(o); }
      o += '}';
    }
  }

  std::variant<std::monostate, bool, double, std::string, Array, Object> v_;
};

}  // namespace anishape::core
