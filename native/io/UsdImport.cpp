#include "UsdImport.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <string_view>

#include "MeshImport.h"

namespace fs = std::filesystem;

namespace anishape::io {

using core::Json;
using core::Quat;
using core::Vec3;

namespace {

constexpr double kPi = 3.14159265358979323846;

// ---------------------------------------------------------------- generic USDA values / prims
struct UVal {
  enum K : uint8_t { None, Str, Asset, Path, Nums, List, Dict } k = None;
  std::string s, s2;                       // Str / Asset / Path text; Asset: s2 = prim path after the file, `src` = layer that authored it
  std::string src;
  std::vector<double> nums;                // flat numbers (a scalar, a tuple or an array of tuples)
  int arity = 1;
  bool array = false;
  std::vector<UVal> list;                  // arrays of strings / paths / assets
  std::vector<std::pair<std::string, UVal>> dict;
};

struct UAttr {
  std::string name;
  bool rel = false;
  UVal v;
  bool hasV = false;
};

struct UPrim {
  std::string spec = "def", type, name;
  bool defined = false, expanded = false;
  std::map<std::string, UVal> meta;
  std::vector<UAttr> attrs;
  std::vector<UPrim> kids;
  std::map<std::string, std::map<std::string, UPrim>> variants;
};

const UAttr* FindAttr(const UPrim& p, const std::string& name) {
  for (const auto& a : p.attrs) if (a.name == name) return &a;
  return nullptr;
}
const UVal* Val(const UPrim& p, const std::string& name) {
  const UAttr* a = FindAttr(p, name);
  return a && a->hasV ? &a->v : nullptr;
}
std::string Tok(const UPrim& p, const std::string& name, const std::string& def = "") {
  const UVal* v = Val(p, name);
  return v && v->k == UVal::Str ? v->s : def;
}
bool Num1(const UPrim& p, const std::string& name, double* out) {
  const UVal* v = Val(p, name);
  if (!v || v->k != UVal::Nums || v->nums.empty() || !std::isfinite(v->nums[0])) return false;
  *out = v->nums[0];
  return true;
}
bool Vec3Of(const UVal* v, double* o) {
  if (!v || v->k != UVal::Nums || v->nums.size() < 3) return false;
  for (int i = 0; i < 3; ++i) { if (!std::isfinite(v->nums[(size_t)i])) return false; o[i] = v->nums[(size_t)i]; }
  return true;
}
bool BoolOf(const UVal* v, bool def) {
  if (!v) return def;
  if (v->k == UVal::Str) return v->s == "true" || v->s == "1";
  if (v->k == UVal::Nums && !v->nums.empty()) return v->nums[0] != 0;
  return def;
}
std::string ListContains(const UVal& v, const char* what) {  // apiSchemas, relationship targets: a Str / Path list or a single value
  if (v.k == UVal::List) { for (const auto& e : v.list) if (e.s == what) return what; }
  else if (v.s == what) return what;
  return "";
}

// ---------------------------------------------------------------- lexer
struct Lexer {
  enum T { End, Ident, Num, Str, Asset, Path, Punct };
  struct Token {
    T type = End;
    std::string_view sv;
    std::string str;
    double num = 0;
    char p = 0;
  };
  const std::string& t;
  size_t pos = 0;
  explicit Lexer(const std::string& text) : t(text) {}

  static bool IdStart(char c) { return std::isalpha((unsigned char)c) || c == '_'; }
  static bool IdChar(char c) { return std::isalnum((unsigned char)c) || c == '_' || c == ':' || c == '.'; }
  void Skip() {
    while (pos < t.size()) {
      const char c = t[pos];
      if (c == '#') { while (pos < t.size() && t[pos] != '\n') ++pos; }
      else if (c == ' ' || c == '\t' || c == '\r' || c == '\n') ++pos;
      else break;
    }
  }
  size_t Line() const { return (size_t)std::count(t.begin(), t.begin() + (std::ptrdiff_t)std::min(pos, t.size()), '\n') + 1; }
  Token Peek() { const size_t s = pos; Token k = Next(); pos = s; return k; }
  Token Next() {
    Token k;
    Skip();
    if (pos >= t.size()) return k;
    const char c = t[pos];
    if (c == '"' || c == '\'') {
      const bool triple = pos + 2 < t.size() && t[pos + 1] == c && t[pos + 2] == c;
      pos += triple ? 3 : 1;
      std::string s;
      while (pos < t.size()) {
        if (t[pos] == '\\' && pos + 1 < t.size()) {
          const char e = t[pos + 1];
          s += e == 'n' ? '\n' : e == 't' ? '\t' : e;
          pos += 2;
          continue;
        }
        if (t[pos] == c) {
          if (!triple) { ++pos; break; }
          if (pos + 2 < t.size() + 0 && t[pos + 1] == c && t[pos + 2] == c) { pos += 3; break; }
        }
        s += t[pos++];
      }
      k.type = Str;
      k.str = std::move(s);
      return k;
    }
    if (c == '@') {
      const bool triple = pos + 2 < t.size() && t[pos + 1] == '@' && t[pos + 2] == '@';
      const size_t b = pos + (triple ? 3 : 1);
      size_t e = triple ? t.find("@@@", b) : t.find('@', b);
      if (e == std::string::npos) e = t.size();
      k.type = Asset;
      k.sv = std::string_view(t).substr(b, e - b);
      pos = std::min(t.size(), e + (triple ? 3 : 1));
      return k;
    }
    if (c == '<') {
      const size_t e = t.find('>', pos + 1);
      k.type = Path;
      k.sv = std::string_view(t).substr(pos + 1, (e == std::string::npos ? t.size() : e) - pos - 1);
      pos = e == std::string::npos ? t.size() : e + 1;
      return k;
    }
    const bool signedNum = (c == '-' || c == '+') && pos + 1 < t.size() && (std::isdigit((unsigned char)t[pos + 1]) || t[pos + 1] == '.' || t[pos + 1] == 'i' || t[pos + 1] == 'n');
    if (std::isdigit((unsigned char)c) || (c == '.' && pos + 1 < t.size() && std::isdigit((unsigned char)t[pos + 1])) || signedNum) {
      char* end = nullptr;
      k.num = std::strtod(t.c_str() + pos, &end);
      const size_t n = (size_t)(end - (t.c_str() + pos));
      k.type = Num;
      pos += n > 0 ? n : 1;
      return k;
    }
    if (IdStart(c)) {
      const size_t b = pos;
      while (pos < t.size() && IdChar(t[pos])) ++pos;
      k.type = Ident;
      k.sv = std::string_view(t).substr(b, pos - b);
      return k;
    }
    k.type = Punct;
    k.p = c;
    ++pos;
    return k;
  }
};

bool IsListOp(std::string_view s) { return s == "prepend" || s == "append" || s == "add" || s == "delete" || s == "reorder"; }

struct Parser {
  Lexer lx;
  std::string layerPath, err;
  explicit Parser(const std::string& text, std::string path) : lx(text), layerPath(std::move(path)) {}

  bool Fail(const std::string& m) {
    if (err.empty()) err = m + " (line " + std::to_string(lx.Line()) + ")";
    return false;
  }
  bool Expect(char c) {
    const auto k = lx.Next();
    if (k.type == Lexer::Punct && k.p == c) return true;
    return Fail(std::string("expected '") + c + "'");
  }
  bool PeekPunct(char c) { const auto k = lx.Peek(); return k.type == Lexer::Punct && k.p == c; }

  static void PushScalarList(UVal& dst, const UVal& e) {  // used to merge a tuple's numbers
    dst.nums.insert(dst.nums.end(), e.nums.begin(), e.nums.end());
  }

  bool ParseTupleNums(std::vector<double>* out) {  // after '(' was consumed; numbers only
    for (;;) {
      auto k = lx.Next();
      if (k.type == Lexer::Punct && k.p == ')') return true;
      if (k.type == Lexer::Punct && k.p == ',') continue;
      if (k.type == Lexer::Num) { out->push_back(k.num); continue; }
      if (k.type == Lexer::Ident && (k.sv == "inf" || k.sv == "nan")) { out->push_back(k.sv == "inf" ? INFINITY : NAN); continue; }
      return Fail("unexpected token in a tuple");
    }
  }

  bool ParseValue(UVal& v) {
    auto k = lx.Next();
    switch (k.type) {
      case Lexer::Num: v.k = UVal::Nums; v.nums = {k.num}; v.arity = 1; return true;
      case Lexer::Str: v.k = UVal::Str; v.s = std::move(k.str); return true;
      case Lexer::Asset: {
        v.k = UVal::Asset; v.s = std::string(k.sv); v.src = layerPath;
        if (lx.Peek().type == Lexer::Path) v.s2 = std::string(lx.Next().sv);
        return true;
      }
      case Lexer::Path: v.k = UVal::Path; v.s = std::string(k.sv); return true;
      case Lexer::Ident:
        if (k.sv == "None") { v.k = UVal::None; return true; }
        if (k.sv == "inf" || k.sv == "nan") { v.k = UVal::Nums; v.nums = {k.sv == "inf" ? (double)INFINITY : (double)NAN}; return true; }
        v.k = UVal::Str; v.s = std::string(k.sv);
        return true;
      case Lexer::Punct:
        if (k.p == '(') {  // tuple: numbers (the common case) or a list of other values
          const size_t save = lx.pos;
          std::vector<double> n;
          if (ParseTupleNums(&n)) { v.k = UVal::Nums; v.nums = std::move(n); v.arity = (int)v.nums.size(); return true; }
          err.clear();
          lx.pos = save;
          v.k = UVal::List;
          for (;;) {
            if (PeekPunct(')')) { lx.Next(); return true; }
            if (PeekPunct(',')) { lx.Next(); continue; }
            UVal e;
            if (!ParseValue(e)) return false;
            v.list.push_back(std::move(e));
          }
        }
        if (k.p == '[') return ParseArray(v);
        if (k.p == '{') return ParseDict(v);
        return Fail(std::string("unexpected '") + k.p + "' in a value");
      default: return Fail("unexpected end of file in a value");
    }
  }

  bool ParseArray(UVal& v) {  // after '['
    v.array = true;
    auto k = lx.Peek();
    if (k.type == Lexer::Punct && k.p == ']') { lx.Next(); v.k = UVal::Nums; return true; }
    if (k.type == Lexer::Num || (k.type == Lexer::Ident && (k.sv == "inf" || k.sv == "nan"))) {  // flat numbers
      v.k = UVal::Nums;
      for (;;) {
        auto t = lx.Next();
        if (t.type == Lexer::Punct && t.p == ']') return true;
        if (t.type == Lexer::Punct && t.p == ',') continue;
        if (t.type == Lexer::Num) v.nums.push_back(t.num);
        else if (t.type == Lexer::Ident && (t.sv == "inf" || t.sv == "nan")) v.nums.push_back(t.sv == "inf" ? INFINITY : NAN);
        else return Fail("unexpected token in a number array");
      }
    }
    if (k.type == Lexer::Punct && k.p == '(') {  // tuples of numbers
      const size_t save = lx.pos;
      v.k = UVal::Nums;
      bool ok = true;
      int arity = 0;
      for (;;) {
        auto t = lx.Next();
        if (t.type == Lexer::Punct && t.p == ']') break;
        if (t.type == Lexer::Punct && t.p == ',') continue;
        if (!(t.type == Lexer::Punct && t.p == '(')) { ok = false; break; }
        const size_t before = v.nums.size();
        if (!ParseTupleNums(&v.nums)) { ok = false; break; }
        const int n = (int)(v.nums.size() - before);
        if (arity == 0) arity = n;
        if (n != arity) { ok = false; break; }
      }
      if (ok) { v.arity = std::max(1, arity); return true; }
      err.clear();
      lx.pos = save;
      v = UVal{};
      v.array = true;
    }
    v.k = UVal::List;
    for (;;) {
      if (PeekPunct(']')) { lx.Next(); return true; }
      if (PeekPunct(',')) { lx.Next(); continue; }
      UVal e;
      if (!ParseValue(e)) return false;
      v.list.push_back(std::move(e));
    }
  }

  bool ParseDict(UVal& v) {  // after '{'
    v.k = UVal::Dict;
    for (;;) {
      auto k = lx.Peek();
      if (k.type == Lexer::Punct && (k.p == ',' || k.p == ';')) { lx.Next(); continue; }
      if (k.type == Lexer::Punct && k.p == '}') { lx.Next(); return true; }
      if (k.type == Lexer::Num) {  // timeSamples: time : value
        lx.Next();
        if (!Expect(':')) return false;
        UVal e;
        if (!ParseValue(e)) return false;
        v.dict.emplace_back("t" + std::to_string(k.num), std::move(e));
        continue;
      }
      if (k.type != Lexer::Ident) return Fail("unexpected token in a dictionary");
      lx.Next();  // the value type
      if (PeekPunct('[')) { lx.Next(); if (!Expect(']')) return false; }
      auto name = lx.Next();
      if (name.type != Lexer::Ident && name.type != Lexer::Str) return Fail("dictionary entry needs a name");
      if (!Expect('=')) return false;
      UVal e;
      if (!ParseValue(e)) return false;
      v.dict.emplace_back(name.type == Lexer::Str ? name.str : std::string(name.sv), std::move(e));
    }
  }

  static void StoreMeta(std::map<std::string, UVal>& m, const std::string& key, UVal&& v) {
    const bool arc = key == "references" || key == "payload" || key == "subLayers" || key == "apiSchemas";
    if (arc) {
      UVal l;
      if (v.k == UVal::List) l = std::move(v); else { l.k = UVal::List; if (v.k != UVal::None) l.list.push_back(std::move(v)); }
      auto it = m.find(key);
      if (it == m.end()) m.emplace(key, std::move(l));
      else for (auto& e : l.list) it->second.list.push_back(std::move(e));
      return;
    }
    m[key] = std::move(v);
  }

  bool ParseMeta(std::map<std::string, UVal>& m) {  // after '('
    for (;;) {
      auto k = lx.Next();
      if (k.type == Lexer::Punct && k.p == ')') return true;
      if (k.type == Lexer::Str) continue;  // doc string
      if (k.type != Lexer::Ident) return Fail("unexpected token in metadata");
      bool del = false;
      auto key = k;
      while (IsListOp(key.sv)) {
        del = del || key.sv == "delete";
        key = lx.Next();
        if (key.type != Lexer::Ident) return Fail("metadata key expected");
      }
      if (!Expect('=')) return false;
      UVal v;
      if (!ParseValue(v)) return false;
      if (!del) StoreMeta(m, std::string(key.sv), std::move(v));
    }
  }

  bool ParseProperty(UPrim& p) {
    auto t = lx.Next();
    while (t.type == Lexer::Ident && (IsListOp(t.sv) || t.sv == "custom" || t.sv == "uniform" || t.sv == "varying" || t.sv == "config")) t = lx.Next();
    if (t.type != Lexer::Ident) return Fail("a property or prim was expected");
    UAttr a;
    if (t.sv == "rel") {
      a.rel = true;
      auto n = lx.Next();
      if (n.type != Lexer::Ident) return Fail("relationship name expected");
      a.name = std::string(n.sv);
    } else {
      if (PeekPunct('[')) { lx.Next(); if (!Expect(']')) return false; }
      auto n = lx.Next();
      if (n.type != Lexer::Ident) return Fail("attribute name expected");
      a.name = std::string(n.sv);
    }
    if (PeekPunct('=')) {
      lx.Next();
      if (!ParseValue(a.v)) return false;
      a.hasV = a.v.k != UVal::None;
    }
    if (PeekPunct('(')) { lx.Next(); std::map<std::string, UVal> ignored; if (!ParseMeta(ignored)) return false; }
    static const std::string kTs = ".timeSamples";
    if (a.name.size() > kTs.size() && a.name.compare(a.name.size() - kTs.size(), kTs.size(), kTs) == 0) {
      a.name.resize(a.name.size() - kTs.size());
      if (a.v.k == UVal::Dict && !a.v.dict.empty()) { UVal first = std::move(a.v.dict.front().second); a.v = std::move(first); a.hasV = true; }
      else a.hasV = false;
      if (FindAttr(p, a.name)) return true;  // an authored default wins over the first time sample
    }
    for (auto& e : p.attrs) if (e.name == a.name) { e = std::move(a); return true; }
    p.attrs.push_back(std::move(a));
    return true;
  }

  bool ParseBody(UPrim& p) {  // after '{'
    for (;;) {
      auto k = lx.Peek();
      if (k.type == Lexer::End) return Fail("unexpected end of file inside a prim");
      if (k.type == Lexer::Punct && k.p == '}') { lx.Next(); return true; }
      if (k.type == Lexer::Punct && k.p == ';') { lx.Next(); continue; }
      if (k.type != Lexer::Ident) return Fail("a property or prim was expected");
      if (k.sv == "def" || k.sv == "over" || k.sv == "class") {
        const std::string spec(lx.Next().sv);
        p.kids.emplace_back();
        if (!ParsePrim(p.kids.back(), spec)) return false;
      } else if (k.sv == "variantSet") {
        lx.Next();
        auto name = lx.Next();
        if (name.type != Lexer::Str) return Fail("variant set name expected");
        if (!Expect('=') || !Expect('{')) return false;
        for (;;) {
          auto v = lx.Next();
          if (v.type == Lexer::Punct && v.p == '}') break;
          if (v.type != Lexer::Str) return Fail("variant name expected");
          UPrim body;
          body.spec = "over";
          if (PeekPunct('(')) { lx.Next(); if (!ParseMeta(body.meta)) return false; }
          if (!Expect('{') || !ParseBody(body)) return false;
          p.variants[name.str][v.str] = std::move(body);
        }
      } else if (!ParseProperty(p)) return false;
    }
  }

  bool ParsePrim(UPrim& p, const std::string& spec) {  // after def / over / class
    p.spec = spec;
    p.defined = spec != "over";
    auto k = lx.Next();
    if (k.type == Lexer::Ident) { p.type = std::string(k.sv); k = lx.Next(); }
    if (k.type != Lexer::Str) return Fail("prim name expected");
    p.name = std::move(k.str);
    if (PeekPunct('(')) { lx.Next(); if (!ParseMeta(p.meta)) return false; }
    if (!Expect('{')) return false;
    return ParseBody(p);
  }

  bool ParseLayer(UPrim& root, std::map<std::string, UVal>& meta) {
    const auto head = lx.Peek();
    if (head.type == Lexer::Punct && head.p == '(') { lx.Next(); if (!ParseMeta(meta)) return false; }
    for (;;) {
      auto k = lx.Peek();
      if (k.type == Lexer::End) return true;
      if (k.type != Lexer::Ident) return Fail("a prim was expected at the top level");
      if (k.sv == "def" || k.sv == "over" || k.sv == "class") {
        const std::string spec(lx.Next().sv);
        root.kids.emplace_back();
        if (!ParsePrim(root.kids.back(), spec)) return false;
      } else if (k.sv == "reorder") {  // reorder rootPrims = [...]
        lx.Next(); lx.Next();
        if (!Expect('=')) return false;
        UVal skip;
        if (!ParseValue(skip)) return false;
      } else return Fail("unexpected '" + std::string(k.sv) + "' at the top level");
    }
  }
};

// ---------------------------------------------------------------- composition
bool IsArcKey(const std::string& k) { return k == "references" || k == "payload"; }

void Merge(UPrim& dst, const UPrim& src) {  // src is the stronger opinion
  if (!src.type.empty()) dst.type = src.type;
  if (src.defined) dst.defined = true;
  dst.expanded = dst.expanded && src.expanded;
  for (const auto& [k, v] : src.meta) {
    if (k == "references" || k == "payload" || k == "apiSchemas") {
      auto& d = dst.meta[k];
      d.k = UVal::List;
      d.list.insert(d.list.end(), v.list.begin(), v.list.end());
    } else dst.meta[k] = v;
  }
  for (const auto& a : src.attrs) {
    bool done = false;
    for (auto& e : dst.attrs) if (e.name == a.name) { if (a.hasV || !e.hasV) e = a; done = true; break; }
    if (!done) dst.attrs.push_back(a);
  }
  for (const auto& kid : src.kids) {
    UPrim* d = nullptr;
    for (auto& e : dst.kids) if (e.name == kid.name) { d = &e; break; }
    if (d) Merge(*d, kid); else dst.kids.push_back(kid);
  }
  for (const auto& [set, vs] : src.variants) for (const auto& [name, body] : vs) {
    auto& d = dst.variants[set][name];
    Merge(d, body);
  }
}

const UPrim* FindPrim(const UPrim& root, const std::string& path) {
  const UPrim* cur = &root;
  size_t i = 0;
  while (i < path.size()) {
    if (path[i] == '/') { ++i; continue; }
    const size_t e = path.find('/', i);
    const std::string name = path.substr(i, e == std::string::npos ? std::string::npos : e - i);
    const UPrim* next = nullptr;
    for (const auto& k : cur->kids) if (k.name == name) { next = &k; break; }
    if (!next) return nullptr;
    cur = next;
    if (e == std::string::npos) break;
    i = e + 1;
  }
  return cur;
}

void RemapPath(std::string& s, const std::string& from, const std::string& to) {
  if (s == from) { s = to; return; }
  if (s.size() > from.size() && s.compare(0, from.size(), from) == 0 && (s[from.size()] == '/' || s[from.size()] == '.')) s = to + s.substr(from.size());
}
void RemapVal(UVal& v, const std::string& from, const std::string& to) {
  if (v.k == UVal::Path) RemapPath(v.s, from, to);
  for (auto& e : v.list) RemapVal(e, from, to);
}
void RemapTargets(UPrim& p, const std::string& from, const std::string& to) {
  for (auto& a : p.attrs) {
    const bool conn = a.name.size() > 8 && a.name.compare(a.name.size() - 8, 8, ".connect") == 0;
    if (a.rel || conn) RemapVal(a.v, from, to);
  }
  for (auto& k : p.kids) RemapTargets(k, from, to);
}

std::string NormalizeVirtual(const std::string& p) {
  std::vector<std::string> parts;
  size_t i = 0;
  while (i <= p.size()) {
    const size_t e = std::min(p.find('/', i), p.size());
    const std::string seg = p.substr(i, e - i);
    if (seg == "..") { if (!parts.empty()) parts.pop_back(); }
    else if (!seg.empty() && seg != ".") parts.push_back(seg);
    i = e + 1;
  }
  std::string o;
  for (const auto& s : parts) o += (o.empty() ? "" : "/") + s;
  return o;
}

struct Layer {
  UPrim root;
  std::map<std::string, UVal> meta;
  std::string path;
};

struct Composer {
  const UsdOptions& opt;
  StagedRobot* out;
  fs::path rootFile;
  bool zipMode = false;
  std::map<std::string, std::string> zip;  // usdz: normalised entry name -> bytes (stored entries only)
  std::map<std::string, std::shared_ptr<Layer>> layers;
  std::map<std::string, std::shared_ptr<UPrim>> flat;
  size_t budget = 0;
  bool crate = false;
  const UPrim* stage = nullptr;  // flattened root layer stack: target of internal references

  void Diag(const char* sev, const char* code, const char* stage_, std::string msg, std::string entity = "", std::string uri = "", std::string remedy = "") {
    out->diags.push_back({sev, code, stage_, std::move(msg), std::move(entity), std::move(uri), "", std::move(remedy)});
  }

  std::string Resolve(const std::string& fromLayer, const std::string& asset, bool* blocked) {
    *blocked = false;
    if (asset.empty()) return "";
    const bool url = asset.find("://") != std::string::npos;
    const bool absolute = asset[0] == '/' || (asset.size() > 2 && asset[1] == ':' && (asset[2] == '/' || asset[2] == '\\')) || (asset.size() > 1 && asset[0] == '\\');
    if (zipMode) {
      if (url) { *blocked = true; return ""; }
      std::string a = asset;
      std::replace(a.begin(), a.end(), '\\', '/');
      const size_t slash = fromLayer.rfind('/');
      return NormalizeVirtual(absolute ? a : (slash == std::string::npos ? "" : fromLayer.substr(0, slash + 1)) + a);
    }
    if (url || (absolute && !opt.allowAbsolute)) { *blocked = true; return ""; }
    fs::path p = fs::path(std::u8string(asset.begin(), asset.end()));
    if (!absolute) p = fs::path(std::u8string(fromLayer.begin(), fromLayer.end())).parent_path() / p;
    std::error_code ec;
    p = fs::weakly_canonical(p, ec);
    const auto u8 = p.u8string();
    return std::string(u8.begin(), u8.end());
  }

  std::shared_ptr<Layer> Load(const std::string& path, const std::string& displayFor) {
    if (auto it = layers.find(path); it != layers.end()) return it->second;
    std::string text;
    if (zipMode) {
      auto it = zip.find(path);
      if (it == zip.end()) { Diag("error", "USD_REFERENCE_MISSING", "Resolving", "The package has no entry '" + path + "'.", displayFor, path); return nullptr; }
      text = it->second;
    } else {
      std::string e;
      if (!LoadFileLimited(fs::path(std::u8string(path.begin(), path.end())), opt.maxFileBytes, &text, &e)) {
        Diag("error", "USD_REFERENCE_MISSING", "Resolving", e, displayFor, path, "Check the file name; references are resolved next to the file that uses them.");
        return nullptr;
      }
    }
    if (text.compare(0, 8, "PXR-USDC") == 0) {
      crate = true;
      Diag("error", "USD_BINARY_UNSUPPORTED", "Reading", "'" + fs::path(path).filename().string() + "' is a binary USD (crate) file; only text USD (.usda) can be read.", displayFor, path,
           "Convert it: usdcat input.usd -o output.usda (OpenUSD tools), or in Isaac Sim / Omniverse use File > Save As and pick the .usda type.");
      return nullptr;
    }
    auto L = std::make_shared<Layer>();
    L->path = path;
    Parser ps(text, path);
    if (!ps.ParseLayer(L->root, L->meta)) {
      Diag("error", "USD_PARSE_ERROR", "Parsing", "Cannot parse '" + fs::path(path).filename().string() + "': " + ps.err, displayFor, path, "Re-export the file as .usda, or send it for analysis.");
      return nullptr;
    }
    layers[path] = L;
    return L;
  }

  std::shared_ptr<UPrim> Flat(const std::string& path, int depth, const std::string& displayFor) {
    if (auto it = flat.find(path); it != flat.end()) return it->second;
    if (depth > 24) { Diag("error", "USD_DEPTH", "Resolving", "Layers are nested too deeply (cycle?).", displayFor, path); return nullptr; }
    auto L = Load(path, displayFor);
    if (!L) return nullptr;
    auto res = std::make_shared<UPrim>();
    res->expanded = false;
    if (auto it = L->meta.find("subLayers"); it != L->meta.end()) {
      for (size_t i = it->second.list.size(); i-- > 0;) {  // weakest first
        const UVal& s = it->second.list[i];
        bool blocked = false;
        const std::string sp = Resolve(path, s.s, &blocked);
        if (blocked) { Diag("warning", "USD_REFERENCE_BLOCKED", "Resolving", "A sublayer outside the allowed locations was skipped: " + s.s, "", s.s, "Allow absolute paths for this import or copy the layer next to the file."); continue; }
        if (auto sub = Flat(sp, depth + 1, s.s)) Merge(*res, *sub);
      }
    }
    Merge(*res, L->root);
    flat[path] = res;
    return res;
  }

  std::string DefaultPrim(const std::string& path) {
    auto it = layers.find(path);
    if (it == layers.end()) return "";
    auto m = it->second->meta.find("defaultPrim");
    return m != it->second->meta.end() && m->second.k == UVal::Str ? m->second.s : "";
  }

  void Expand(UPrim& p, const std::string& path, int depth) {
    if (++budget > opt.maxPrims) return;
    if (depth > 24) return;
    std::vector<UVal> refs;
    for (const char* k : {"references", "payload"}) if (auto it = p.meta.find(k); it != p.meta.end()) for (const auto& e : it->second.list) refs.push_back(e);
    UPrim base;
    base.expanded = true;
    for (size_t i = refs.size(); i-- > 0;) {  // listed first = strongest, so merge the weakest first
      const UVal& r = refs[i];
      UPrim copy;
      std::string targetPath;
      if (r.k == UVal::Asset) {
        bool blocked = false;
        const std::string lp = Resolve(r.src, r.s, &blocked);
        if (blocked) { Diag("warning", "USD_REFERENCE_BLOCKED", "Resolving", "A reference outside the allowed locations was skipped: " + r.s, path, r.s, "Omniverse / http addresses are never fetched; for absolute paths allow absolute paths for this import."); continue; }
        auto fl = Flat(lp, depth + 1, r.s);
        if (!fl) continue;
        targetPath = !r.s2.empty() ? r.s2 : "/" + DefaultPrim(lp);
        const UPrim* t = targetPath == "/" ? nullptr : FindPrim(*fl, targetPath);
        if (!t) { Diag("warning", "USD_REFERENCE_TARGET", "Resolving", "The referenced prim '" + targetPath + "' does not exist in " + r.s + ".", path, r.s); continue; }
        copy = *t;
      } else if (r.k == UVal::Path && stage) {  // internal reference
        targetPath = r.s;
        const UPrim* t = FindPrim(*stage, targetPath);
        if (!t || t == &p) continue;
        copy = *t;
      } else continue;
      copy.expanded = false;
      Expand(copy, targetPath, depth + 1);
      RemapTargets(copy, targetPath, path);
      copy.name = p.name;
      Merge(base, copy);
    }
    for (const auto& [set, vs] : p.variants) for (const auto& [name, body] : vs) Merge(base.variants[set][name], body);  // variant sets authored here or in a reference
    {
      std::map<std::string, std::string> pick;  // the stronger (local) selection wins
      for (const UPrim* src : {&base, &p}) {
        auto vs = src->meta.find("variants");
        if (vs == src->meta.end() || vs->second.k != UVal::Dict) continue;
        for (const auto& [set, sel] : vs->second.dict) if (sel.k == UVal::Str) pick[set] = sel.s;
      }
      for (const auto& [set, name] : pick) {
        auto s = base.variants.find(set);
        if (s == base.variants.end()) continue;
        auto v = s->second.find(name);
        if (v == s->second.end()) continue;
        UPrim body = v->second;
        for (const char* k : {"references", "payload"}) body.meta.erase(k);
        Merge(base, body);
      }
    }
    UPrim local = std::move(p);
    for (const char* k : {"references", "payload"}) local.meta.erase(k);
    local.expanded = false;
    Merge(base, local);
    base.name = local.name;
    base.spec = local.spec;
    p = std::move(base);
    p.expanded = true;
    for (auto& kid : p.kids) Expand(kid, path + "/" + kid.name, depth);
  }
};

// ---------------------------------------------------------------- math (column vectors, row-major storage)
struct M4 { double m[16]; };
M4 Identity() { M4 r{}; r.m[0] = r.m[5] = r.m[10] = r.m[15] = 1; return r; }
M4 Mul(const M4& a, const M4& b) {
  M4 r{};
  for (int i = 0; i < 4; ++i) for (int j = 0; j < 4; ++j) { double s = 0; for (int k = 0; k < 4; ++k) s += a.m[i * 4 + k] * b.m[k * 4 + j]; r.m[i * 4 + j] = s; }
  return r;
}
M4 Translate(double x, double y, double z) { M4 r = Identity(); r.m[3] = x; r.m[7] = y; r.m[11] = z; return r; }
M4 ScaleM(double x, double y, double z) { M4 r = Identity(); r.m[0] = x; r.m[5] = y; r.m[10] = z; return r; }
M4 RotAxis(int axis, double deg) {
  const double a = deg * kPi / 180, c = std::cos(a), s = std::sin(a);
  M4 r = Identity();
  if (axis == 0) { r.m[5] = c; r.m[6] = -s; r.m[9] = s; r.m[10] = c; }
  else if (axis == 1) { r.m[0] = c; r.m[2] = s; r.m[8] = -s; r.m[10] = c; }
  else { r.m[0] = c; r.m[1] = -s; r.m[4] = s; r.m[5] = c; }
  return r;
}
M4 FromQuat(double w, double x, double y, double z) {
  const double n = std::sqrt(w * w + x * x + y * y + z * z);
  if (n < 1e-12) return Identity();
  w /= n; x /= n; y /= n; z /= n;
  M4 r = Identity();
  r.m[0] = 1 - 2 * (y * y + z * z); r.m[1] = 2 * (x * y - z * w);     r.m[2] = 2 * (x * z + y * w);
  r.m[4] = 2 * (x * y + z * w);     r.m[5] = 1 - 2 * (x * x + z * z); r.m[6] = 2 * (y * z - x * w);
  r.m[8] = 2 * (x * z - y * w);     r.m[9] = 2 * (y * z + x * w);     r.m[10] = 1 - 2 * (x * x + y * y);
  return r;
}
bool Invert(const M4& a, M4* out) {
  double m[4][8];
  for (int i = 0; i < 4; ++i) for (int j = 0; j < 4; ++j) { m[i][j] = a.m[i * 4 + j]; m[i][4 + j] = i == j; }
  for (int c = 0; c < 4; ++c) {
    int p = c;
    for (int r = c + 1; r < 4; ++r) if (std::fabs(m[r][c]) > std::fabs(m[p][c])) p = r;
    if (std::fabs(m[p][c]) < 1e-14) return false;
    if (p != c) for (int j = 0; j < 8; ++j) std::swap(m[p][j], m[c][j]);
    const double d = m[c][c];
    for (int j = 0; j < 8; ++j) m[c][j] /= d;
    for (int r = 0; r < 4; ++r) if (r != c) { const double f = m[r][c]; for (int j = 0; j < 8; ++j) m[r][j] -= f * m[c][j]; }
  }
  for (int i = 0; i < 4; ++i) for (int j = 0; j < 4; ++j) out->m[i * 4 + j] = m[i][4 + j];
  return true;
}
/// Splits a matrix into translation, rotation and per-axis scale (shear is dropped).
void Decompose(const M4& a, Vec3* t, Quat* q, Vec3* s) {
  double c[3][3], sc[3];
  for (int j = 0; j < 3; ++j) {
    for (int i = 0; i < 3; ++i) c[j][i] = a.m[i * 4 + j];
    sc[j] = std::sqrt(c[j][0] * c[j][0] + c[j][1] * c[j][1] + c[j][2] * c[j][2]);
  }
  const double det = (c[0][1] * c[1][2] - c[0][2] * c[1][1]) * c[2][0] + (c[0][2] * c[1][0] - c[0][0] * c[1][2]) * c[2][1] + (c[0][0] * c[1][1] - c[0][1] * c[1][0]) * c[2][2];
  if (det < 0) sc[0] = -sc[0];
  double r[3][3];  // r[i][j]
  for (int j = 0; j < 3; ++j) for (int i = 0; i < 3; ++i) r[i][j] = std::fabs(sc[j]) > 1e-15 ? c[j][i] / sc[j] : (i == j);
  const double tr = r[0][0] + r[1][1] + r[2][2];
  Quat o;
  if (tr > 0) { const double s2 = std::sqrt(tr + 1) * 2; o.w = s2 / 4; o.x = (r[2][1] - r[1][2]) / s2; o.y = (r[0][2] - r[2][0]) / s2; o.z = (r[1][0] - r[0][1]) / s2; }
  else if (r[0][0] > r[1][1] && r[0][0] > r[2][2]) { const double s2 = std::sqrt(1 + r[0][0] - r[1][1] - r[2][2]) * 2; o.w = (r[2][1] - r[1][2]) / s2; o.x = s2 / 4; o.y = (r[0][1] + r[1][0]) / s2; o.z = (r[0][2] + r[2][0]) / s2; }
  else if (r[1][1] > r[2][2]) { const double s2 = std::sqrt(1 + r[1][1] - r[0][0] - r[2][2]) * 2; o.w = (r[0][2] - r[2][0]) / s2; o.x = (r[0][1] + r[1][0]) / s2; o.y = s2 / 4; o.z = (r[1][2] + r[2][1]) / s2; }
  else { const double s2 = std::sqrt(1 + r[2][2] - r[0][0] - r[1][1]) * 2; o.w = (r[1][0] - r[0][1]) / s2; o.x = (r[0][2] + r[2][0]) / s2; o.y = (r[1][2] + r[2][1]) / s2; o.z = s2 / 4; }
  *q = core::Normalized(o);
  *t = {a.m[3], a.m[7], a.m[11]};
  *s = {sc[0], sc[1], sc[2]};
}

M4 LocalXform(const UPrim& p, bool* warned, bool* reset = nullptr) {
  M4 M = Identity();
  const UVal* ord = Val(p, "xformOpOrder");
  if (!ord) return M;
  for (const UVal& e : ord->list) {
    std::string name = e.s;
    bool inv = false;
    if (name.rfind("!invert!", 0) == 0) { inv = true; name = name.substr(8); }
    if (name == "!resetXformStack!") { if (reset) *reset = true; continue; }
    if (name.rfind("xformOp:", 0) != 0) continue;
    const size_t c2 = name.find(':', 8);
    const std::string type = name.substr(8, c2 == std::string::npos ? std::string::npos : c2 - 8);
    const UVal* v = Val(p, name);
    if (!v || v->k != UVal::Nums) continue;
    const auto& n = v->nums;
    M4 op = Identity();
    if (type == "translate" && n.size() >= 3) op = Translate(n[0], n[1], n[2]);
    else if (type == "scale" && n.size() >= 3) op = ScaleM(n[0], n[1], n[2]);
    else if (type == "scale" && n.size() == 1) op = ScaleM(n[0], n[0], n[0]);
    else if (type == "orient" && n.size() >= 4) op = FromQuat(n[0], n[1], n[2], n[3]);
    else if (type == "transform" && n.size() >= 16) { for (int i = 0; i < 4; ++i) for (int j = 0; j < 4; ++j) op.m[i * 4 + j] = n[(size_t)(j * 4 + i)]; }  // USD stores row vectors
    else if (type == "rotateX" && !n.empty()) op = RotAxis(0, n[0]);
    else if (type == "rotateY" && !n.empty()) op = RotAxis(1, n[0]);
    else if (type == "rotateZ" && !n.empty()) op = RotAxis(2, n[0]);
    else if (type.size() == 9 && type.rfind("rotate", 0) == 0 && n.size() >= 3) {  // rotateXYZ: about X, then Y, then Z
      op = Identity();
      for (int i = 0; i < 3; ++i) { const int ax = type[6 + (size_t)i] - 'X'; op = Mul(RotAxis(ax, n[(size_t)i]), op); }
    } else { if (warned) *warned = true; continue; }
    if (inv && !Invert(op, &op)) continue;
    M = Mul(M, op);
  }
  return M;
}

// ---------------------------------------------------------------- staging
struct SP {
  const UPrim* p = nullptr;
  std::string path;
  int parent = -1;
  std::vector<int> kids;
  M4 world;
  bool skip = false;
  bool body = false;
  int geoBelow = 0;
};

struct JointInfo {
  std::string type = "fixed";
  int body0 = -1, body1 = -1;
  Vec3 axis{1, 0, 0};
  bool limited = false;
  double lower = 0, upper = 0;
  std::string name;
};

bool IsGeomType(const std::string& t) { return t == "Mesh" || t == "Cube" || t == "Sphere" || t == "Cylinder" || t == "Capsule" || t == "Cone"; }
bool IsJointType(const std::string& t) { return t.size() > 12 && t.rfind("Physics", 0) == 0 && t.compare(t.size() - 5, 5, "Joint") == 0; }
bool IsIgnoredType(const std::string& t) {
  return t == "Material" || t == "Shader" || t == "NodeGraph" || t == "PhysicsScene" || t == "Camera" || t == "GeomSubset" || t == "Skeleton" || t == "SkelAnimation" || t == "BlendShape" ||
         t == "RenderSettings" || t == "RenderProduct" || t == "RenderVar" || t == "PhysicsCollisionGroup" || t == "Plane" || t.find("Light") != std::string::npos;
}

struct MatInfo { double c[3] = {0.62, 0.70, 0.86}; double rough = 0.55, metal = 0.0, alpha = 1.0; bool found = false; };

struct Stager {
  const UsdOptions& opt;
  StagedRobot* out;
  Composer& cmp;
  std::vector<SP> sp;
  std::map<std::string, int> byPath;
  std::map<int, JointInfo> jointOf;  // keyed by body1
  std::vector<int> staged;           // sp index -> staged node index
  std::vector<char> inProgress;
  std::vector<std::pair<Vec3, Quat>> nodeWorld;  // rigid world pose per staged node
  M4 wfix = Identity();
  std::map<int, MatInfo> matCache;
  std::set<std::string> texWarned;
  bool warnedXform = false;

  void Build(const UPrim& root) {
    std::function<void(const UPrim&, const std::string&, int, bool)> walk = [&](const UPrim& p, const std::string& path, int parent, bool skipped) {
      SP s;
      s.p = &p;
      s.path = path;
      s.parent = parent;
      const std::string t = p.type;
      const bool inactive = p.meta.count("active") && !BoolOf(&p.meta.at("active"), true);
      s.skip = skipped || !p.defined || p.spec == "class" || inactive || IsIgnoredType(t);
      const std::string vis = Tok(p, "visibility"), purpose = Tok(p, "purpose");
      if (vis == "invisible" || purpose == "guide" || purpose == "proxy") s.skip = true;
      if (p.meta.count("apiSchemas") && !ListContains(p.meta.at("apiSchemas"), "PhysicsRigidBodyAPI").empty()) s.body = true;
      bool w = false, reset = false;
      const M4 local = LocalXform(p, &w, &reset);
      warnedXform = warnedXform || w;
      s.world = Mul(parent >= 0 && !reset ? sp[(size_t)parent].world : wfix, local);
      const int idx = (int)sp.size();
      sp.push_back(std::move(s));
      byPath[path] = idx;
      if (parent >= 0) sp[(size_t)parent].kids.push_back(idx);
      for (const auto& k : p.kids) walk(k, path == "/" ? "/" + k.name : path + "/" + k.name, idx, sp[(size_t)idx].skip);
    };
    for (const auto& k : root.kids) walk(k, "/" + k.name, -1, false);
  }

  static bool FirstTarget(const UPrim& p, const char* rel, std::string* out) {
    const UAttr* a = FindAttr(p, rel);
    if (!a || !a->hasV) return false;
    if (a->v.k == UVal::Path) { *out = a->v.s; return !out->empty(); }
    if (a->v.k == UVal::List && !a->v.list.empty() && a->v.list[0].k == UVal::Path) { *out = a->v.list[0].s; return true; }
    return false;
  }

  MatInfo Material(int i) {
    for (int a = i; a >= 0; a = sp[(size_t)a].parent) {
      std::string target;
      if (!FirstTarget(*sp[(size_t)a].p, "material:binding", &target) && !FirstTarget(*sp[(size_t)a].p, "material:binding:preview", &target)) continue;
      auto it = byPath.find(target);
      if (it == byPath.end()) continue;
      if (auto c = matCache.find(it->second); c != matCache.end()) return c->second;
      MatInfo m;
      std::function<void(int, int)> scan = [&](int n, int depth) {
        const UPrim& p = *sp[(size_t)n].p;
        double v3[3], v1;
        if (p.type == "Shader") {
          if (Vec3Of(Val(p, "inputs:diffuseColor"), v3) || Vec3Of(Val(p, "inputs:diffuse_color_constant"), v3)) { m.c[0] = v3[0]; m.c[1] = v3[1]; m.c[2] = v3[2]; m.found = true; }
          if (Num1(p, "inputs:roughness", &v1) || Num1(p, "inputs:reflection_roughness_constant", &v1)) m.rough = std::clamp(v1, 0.0, 1.0);
          if (Num1(p, "inputs:metallic", &v1) || Num1(p, "inputs:metallic_constant", &v1)) m.metal = std::clamp(v1, 0.0, 1.0);
          if (Num1(p, "inputs:opacity", &v1) || Num1(p, "inputs:opacity_constant", &v1)) m.alpha = std::clamp(v1, 0.0, 1.0);
          for (const char* tex : {"inputs:diffuseColor.connect", "inputs:diffuse_texture", "inputs:albedo_texture"})
            if (FindAttr(p, tex) && texWarned.insert(sp[(size_t)it->second].path).second)
              cmp.Diag("info", "USD_TEXTURE_NOT_IMPORTED", "Staging", "Texture images on this material are not imported yet; its constant colour is used.", sp[(size_t)it->second].path);
        }
        if (depth < 4) for (int k : sp[(size_t)n].kids) scan(k, depth + 1);
      };
      scan(it->second, 0);
      matCache[it->second] = m;
      return m;
    }
    return MatInfo{};
  }

  void CollectJoints() {
    for (size_t i = 0; i < sp.size(); ++i) {
      const UPrim& p = *sp[i].p;
      if (!IsJointType(p.type) || !p.defined) continue;
      JointInfo j;
      j.name = p.name;
      std::string b0, b1;
      FirstTarget(p, "physics:body0", &b0);
      FirstTarget(p, "physics:body1", &b1);
      if (b1.empty()) { j.body1 = -1; }
      if (auto it = byPath.find(b0); it != byPath.end()) j.body0 = it->second;
      if (auto it = byPath.find(b1); it != byPath.end()) j.body1 = it->second;
      if (j.body1 < 0 && j.body0 >= 0 && b1.empty()) { cmp.Diag("warning", "USD_JOINT_FREE", "Staging", "A joint has no body1 and is ignored.", sp[i].path); continue; }
      if (j.body1 < 0) { cmp.Diag("warning", "USD_JOINT_BODY", "Staging", "A joint refers to a body that is not in the stage: " + b1, sp[i].path); continue; }
      const std::string ax = Tok(p, "physics:axis", "X");
      j.axis = ax == "Y" ? Vec3{0, 1, 0} : ax == "Z" ? Vec3{0, 0, 1} : Vec3{1, 0, 0};
      double lo = -INFINITY, hi = INFINITY;
      Num1(p, "physics:lowerLimit", &lo);
      Num1(p, "physics:upperLimit", &hi);
      const bool finite = std::isfinite(lo) && std::isfinite(hi);
      if (p.type == "PhysicsRevoluteJoint") {
        j.type = finite ? "revolute" : "continuous";
        j.limited = finite;
        j.lower = lo * kPi / 180; j.upper = hi * kPi / 180;
      } else if (p.type == "PhysicsPrismaticJoint") {
        j.type = "prismatic";
        j.limited = finite;
        const double u = Mpu();
        j.lower = lo * u; j.upper = hi * u;
      } else if (p.type == "PhysicsFixedJoint") j.type = "fixed";
      else cmp.Diag("warning", "USD_JOINT_TYPE", "Staging", "Joint type " + p.type + " is kept fixed: its motion is not implemented.", sp[i].path);
      // the axis is given in the joint frame on body1: rotate it by localRot1
      const UVal* lr = Val(p, "physics:localRot1");
      if (lr && lr->k == UVal::Nums && lr->nums.size() >= 4) j.axis = core::Rotate(core::Normalized(Quat{lr->nums[1], lr->nums[2], lr->nums[3], lr->nums[0]}), j.axis);
      if (jointOf.count(j.body1)) { cmp.Diag("warning", "USD_JOINT_LOOP", "Staging", "A body has more than one parent joint (closed chain); only the first is kept.", sp[i].path); continue; }
      sp[(size_t)j.body1].body = true;
      if (j.body0 < 0) continue;  // anchored to the world: a fixed base, not a link joint
      sp[(size_t)j.body0].body = true;
      jointOf[j.body1] = j;
    }
  }

  double mpu = 1;
  double Mpu() const { return mpu; }

  void CountGeometry() {
    for (size_t i = sp.size(); i-- > 0;) {
      const SP& s = sp[i];
      int n = (!s.skip && IsGeomType(s.p->type)) ? 1 : 0;
      for (int k : s.kids) n += sp[(size_t)k].geoBelow;
      sp[i].geoBelow = n;
    }
  }

  bool IsFrameNeeded(int i) const {
    const SP& s = sp[(size_t)i];
    if (s.skip || IsGeomType(s.p->type) || IsJointType(s.p->type)) return false;
    return s.body || s.geoBelow > 0 || FindAttr(*s.p, "anishape:joint");
  }

  int StageParent(int i, bool geometry) {
    if (!geometry) if (auto it = jointOf.find(i); it != jointOf.end() && it->second.body0 >= 0 && it->second.body0 != i && IsFrameNeeded(it->second.body0)) return it->second.body0;
    int a = sp[(size_t)i].parent;
    while (a >= 0 && !IsFrameNeeded(a)) a = sp[(size_t)a].parent;
    return a;
  }

  static void Rel(const std::pair<Vec3, Quat>& parent, const Vec3& wt, const Quat& wq, Vec3* t, Quat* q) {
    const Quat inv = core::Conjugate(parent.second);
    *t = core::Rotate(inv, {wt.x - parent.first.x, wt.y - parent.first.y, wt.z - parent.first.z});
    *q = core::Normalized(core::Mul(inv, wq));
  }

  int StageFrame(int i) {
    if (staged[(size_t)i] >= 0) return staged[(size_t)i];
    if (inProgress[(size_t)i]) return -1;
    inProgress[(size_t)i] = 1;
    int par = StageParent(i, false);
    int parentNode = -1;
    if (par >= 0) {
      parentNode = StageFrame(par);
      if (parentNode < 0 && jointOf.count(i)) {  // joint cycle: fall back to the prim hierarchy
        int a = sp[(size_t)i].parent;
        while (a >= 0 && !IsFrameNeeded(a)) a = sp[(size_t)a].parent;
        parentNode = a >= 0 ? StageFrame(a) : -1;
      }
    }
    inProgress[(size_t)i] = 0;
    const SP& s = sp[(size_t)i];
    Vec3 t, sc;
    Quat q;
    Decompose(s.world, &t, &q, &sc);
    UrdfNode n;
    n.name = Tok(*s.p, "anishape:name", s.p->name);
    n.parent = parentNode;
    n.kind = core::Kind::Frame;
    n.scale = {0.15, 0.15, 0.15};
    if (parentNode >= 0) Rel(nodeWorld[(size_t)parentNode], t, q, &n.translation, &n.rotation);
    else { n.translation = t; n.rotation = q; }
    if (const UVal* aj = Val(*s.p, "anishape:joint"); aj && aj->k == UVal::Str) {
      n.joint = aj->s;
      n.isLink = true;
      ++out->joints;
    } else if (auto it = jointOf.find(i); it != jointOf.end() && parentNode >= 0) {
      const JointInfo& j = it->second;
      Json jj = Json::MakeObject();
      jj.Set("type", j.type);
      jj.Set("axis", Json(Json::Array{j.axis.x, j.axis.y, j.axis.z}));
      jj.Set("limited", j.limited).Set("lower", j.lower).Set("upper", j.upper).Set("effort", 0.0).Set("velocity", 0.0);
      jj.Set("name", j.name);
      jj.Set("origin", Json::MakeObject().Set("t", Json(Json::Array{n.translation.x, n.translation.y, n.translation.z})).Set("q", Json(Json::Array{n.rotation.x, n.rotation.y, n.rotation.z, n.rotation.w})));
      jj.Set("q", 0.0);
      n.joint = jj.Dump();
      ++out->joints;
    }
    if (s.body || !n.joint.empty()) { n.isLink = true; ++out->links; }
    const int idx = (int)out->nodes.size();
    out->nodes.push_back(std::move(n));
    nodeWorld.push_back({t, q});
    staged[(size_t)i] = idx;
    return idx;
  }

  void StageGeometry(int i) {
    const SP& s = sp[(size_t)i];
    const UPrim& p = *s.p;
    const int par = StageParent(i, true);
    const int parentNode = par >= 0 ? StageFrame(par) : -1;
    Vec3 t, sc;
    Quat q;
    Decompose(s.world, &t, &q, &sc);
    UrdfNode n;
    n.name = Tok(p, "anishape:name", p.name);
    n.parent = parentNode;
    n.color = {1, 1, 1};
    const MatInfo mat = Material(i);
    double v;
    auto place = [&](Quat extra) {
      const Quat wq = core::Normalized(core::Mul(q, extra));
      if (parentNode >= 0) Rel(nodeWorld[(size_t)parentNode], t, wq, &n.translation, &n.rotation);
      else { n.translation = t; n.rotation = wq; }
    };
    const std::string type = p.type;
    if (type == "Mesh") {
      std::string why;
      auto a = std::make_shared<core::MeshAsset>();
      if (!BuildMesh(p, mat, a.get(), &why)) {
        ++out->meshesMissing;
        cmp.Diag("error", "USD_MESH_INVALID", "Staging", why, s.path);
        return;
      }
      ++out->meshesDecoded;
      out->triangles += a->TriangleCount();
      n.kind = core::Kind::Mesh;
      n.scale = {std::fabs(sc.x), std::fabs(sc.y), std::fabs(sc.z)};
      n.asset = out->AddAsset(std::move(a));
      place(Quat{});
    } else if (type == "Cube") {
      const double size = Num1(p, "size", &v) ? v : 2.0;
      n.kind = core::Kind::Box;
      n.scale = {size * std::fabs(sc.x), size * std::fabs(sc.y), size * std::fabs(sc.z)};
      n.color = {mat.c[0], mat.c[1], mat.c[2]};
      place(Quat{});
    } else if (type == "Sphere") {
      const double r = Num1(p, "radius", &v) ? v : 1.0;
      n.kind = core::Kind::Sphere;
      n.scale = {2 * r * std::fabs(sc.x), 2 * r * std::fabs(sc.y), 2 * r * std::fabs(sc.z)};
      n.color = {mat.c[0], mat.c[1], mat.c[2]};
      place(Quat{});
    } else if (type == "Cylinder" || type == "Capsule") {
      const double r = Num1(p, "radius", &v) ? v : 1.0;
      const double h = Num1(p, "height", &v) ? v : 2.0;
      const std::string axis = Tok(p, "axis", "Z");
      n.kind = core::Kind::Cylinder;
      n.color = {mat.c[0], mat.c[1], mat.c[2]};
      const double sx = std::fabs(sc.x), sy = std::fabs(sc.y), sz = std::fabs(sc.z);
      if (axis == "X") { n.scale = {2 * r * sz, 2 * r * sy, h * sx}; place(core::FromRpy(0, kPi / 2, 0)); }
      else if (axis == "Y") { n.scale = {2 * r * sx, 2 * r * sz, h * sy}; place(core::FromRpy(-kPi / 2, 0, 0)); }
      else { n.scale = {2 * r * sx, 2 * r * sy, h * sz}; place(Quat{}); }
      if (type == "Capsule") cmp.Diag("warning", "USD_CAPSULE_AS_CYLINDER", "Staging", "A capsule is shown as a plain cylinder (no rounded ends yet).", s.path);
    } else {
      cmp.Diag("warning", "USD_GEOMETRY_UNSUPPORTED", "Staging", type + " is not supported and was skipped.", s.path);
      return;
    }
    ++out->visuals;
    out->nodes.push_back(std::move(n));
    nodeWorld.push_back({t, q});
  }

  bool BuildMesh(const UPrim& p, const MatInfo& mat, core::MeshAsset* a, std::string* err) {
    const UVal* pts = Val(p, "points");
    const UVal* cnt = Val(p, "faceVertexCounts");
    const UVal* idx = Val(p, "faceVertexIndices");
    if (!pts || pts->k != UVal::Nums || pts->nums.size() < 9 || pts->nums.size() % 3) { *err = "the mesh has no valid points"; return false; }
    if (!cnt || !idx || cnt->k != UVal::Nums || idx->k != UVal::Nums) { *err = "the mesh has no faces"; return false; }
    const size_t nv = pts->nums.size() / 3;
    if (nv > core::MeshLimits::kMaxVertices) { *err = "the mesh has too many vertices"; return false; }
    const bool flip = Tok(p, "orientation") == "leftHanded";
    a->name = p.name;
    a->sourceFormat = "usd";
    a->positions.resize(pts->nums.size());
    for (size_t i = 0; i < pts->nums.size(); ++i) {
      if (!std::isfinite(pts->nums[i])) { *err = "the mesh contains a non-finite point"; return false; }
      a->positions[i] = (float)pts->nums[i];
    }
    size_t at = 0;
    for (double cd : cnt->nums) {
      const long n = (long)cd;
      if (n < 3 || at + (size_t)n > idx->nums.size()) { *err = "faceVertexCounts do not match faceVertexIndices"; return false; }
      for (long k = 1; k + 1 < n; ++k) {
        const long tri[3] = {(long)idx->nums[at], (long)idx->nums[at + (size_t)k], (long)idx->nums[at + (size_t)k + 1]};
        for (int c = 0; c < 3; ++c) if (tri[c] < 0 || (size_t)tri[c] >= nv) { *err = "a face index is out of range"; return false; }
        a->indices.push_back((uint32_t)tri[0]);
        a->indices.push_back((uint32_t)(flip ? tri[2] : tri[1]));
        a->indices.push_back((uint32_t)(flip ? tri[1] : tri[2]));
      }
      at += (size_t)n;
    }
    if (a->indices.empty()) { *err = "the mesh has no triangles"; return false; }
    bool authored = false;
    for (const char* nm : {"normals", "primvars:normals"}) {
      const UVal* nrm = Val(p, nm);
      if (nrm && nrm->k == UVal::Nums && nrm->nums.size() == pts->nums.size()) {
        a->normals.resize(nrm->nums.size());
        for (size_t i = 0; i < nrm->nums.size(); ++i) a->normals[i] = (float)nrm->nums[i];
        authored = true;
        break;
      }
    }
    core::MeshMaterial m;
    m.name = "usd";
    m.color[0] = mat.c[0]; m.color[1] = mat.c[1]; m.color[2] = mat.c[2];
    m.alpha = mat.alpha; m.roughness = mat.rough; m.metallic = mat.metal;
    if (!mat.found) {
      const UVal* dc = Val(p, "primvars:displayColor");
      if (dc && dc->k == UVal::Nums && dc->nums.size() >= 3) { m.color[0] = dc->nums[0]; m.color[1] = dc->nums[1]; m.color[2] = dc->nums[2]; }
    }
    a->materials.push_back(m);
    a->submeshes.push_back({0, (uint32_t)a->indices.size(), 0});
    if (!a->Finalize(err)) return false;
    if (!authored && opt.smoothAngleDeg > 0 && a->SmoothNormals(opt.smoothAngleDeg, true) && !a->Finalize(err)) return false;
    return true;
  }

  void Run() {
    staged.assign(sp.size(), -1);
    inProgress.assign(sp.size(), 0);
    CountGeometry();
    CollectJoints();
    for (size_t i = 0; i < sp.size(); ++i) {
      const SP& s = sp[i];
      if (s.skip || IsJointType(s.p->type)) continue;
      if (IsGeomType(s.p->type)) StageGeometry((int)i);
      else if (IsFrameNeeded((int)i)) StageFrame((int)i);
    }
  }
};

struct ZipEntry { std::string name, data; };
bool ReadStoredZip(const std::string& b, std::map<std::string, std::string>* out, std::string* err) {
  size_t p = 0;
  auto u16 = [&](size_t o) { return (uint32_t)(uint8_t)b[o] | ((uint32_t)(uint8_t)b[o + 1] << 8); };
  auto u32 = [&](size_t o) { return u16(o) | (u16(o + 2) << 16); };
  while (p + 30 <= b.size() && u32(p) == 0x04034b50) {
    const uint32_t flags = u16(p + 6), method = u16(p + 8), csize = u32(p + 18), nlen = u16(p + 26), elen = u16(p + 28);
    if (method != 0) { *err = "the package uses compressed entries (USDZ requires stored entries)"; return false; }
    if (flags & 8) { *err = "the package uses data descriptors, which are not supported"; return false; }
    const size_t nameAt = p + 30, dataAt = nameAt + nlen + elen;
    if (dataAt + csize > b.size()) { *err = "the package is truncated"; return false; }
    out->emplace(NormalizeVirtual(b.substr(nameAt, nlen)), b.substr(dataAt, csize));
    p = dataAt + csize;
  }
  return true;
}

}  // namespace

bool IsUsdExtension(const fs::path& p) {
  std::string e = p.extension().string();
  std::transform(e.begin(), e.end(), e.begin(), [](unsigned char c) { return (char)std::tolower(c); });
  return e == ".usd" || e == ".usda" || e == ".usdc" || e == ".usdz";
}

static bool Stage(Composer& cmp, const std::string& rootPath, StagedRobot* out, const UsdOptions& opt) {
  auto root = cmp.Flat(rootPath, 0, "");
  if (!root) { out->status = "failed"; return true; }
  auto L = cmp.layers[rootPath];
  cmp.stage = root.get();      // internal references look at the unexpanded layer stack
  UPrim composed = *root;      // expansion works on a private copy so the cache stays pristine
  for (auto& k : composed.kids) cmp.Expand(k, "/" + k.name, 0);
  if (cmp.budget > opt.maxPrims) cmp.Diag("warning", "USD_PRIM_LIMIT", "Reading", "The stage has more than " + std::to_string(opt.maxPrims) + " prims; the rest was not read.");

  Stager st{opt, out, cmp, {}, {}, {}, {}, {}, {}, Identity(), {}, {}, false};
  double mpu = 1;
  if (auto it = L->meta.find("metersPerUnit"); it != L->meta.end() && it->second.k == UVal::Nums && !it->second.nums.empty() && it->second.nums[0] > 0) mpu = it->second.nums[0];
  std::string up = "Y";
  if (auto it = L->meta.find("upAxis"); it != L->meta.end() && it->second.k == UVal::Str) up = it->second.s;
  st.mpu = mpu;
  M4 w = ScaleM(mpu, mpu, mpu);
  if (up == "Y") w = Mul(RotAxis(0, 90), w);
  st.wfix = w;
  st.Build(composed);
  st.Run();
  if (st.warnedXform) cmp.Diag("warning", "USD_XFORM_OP", "Staging", "Some transform operations are not supported and were ignored.");

  std::string defPrim;
  if (auto it = L->meta.find("defaultPrim"); it != L->meta.end() && it->second.k == UVal::Str) defPrim = it->second.s;
  out->name = !defPrim.empty() && defPrim != "Anishape" ? defPrim : fs::path(rootPath).stem().string();
  if (out->name.empty()) out->name = "USD";
  size_t geo = 0;
  for (const auto& n : out->nodes) geo += n.kind != core::Kind::Frame;
  out->graphValid = true;
  out->renderReady = geo > 0;
  const size_t errs = out->Errors();
  out->status = geo == 0 ? "failed" : errs == 0 ? "ready" : "partial";
  if (geo == 0) cmp.Diag("error", "USD_NO_GEOMETRY", "Staging", "The stage contains no supported geometry (Mesh, Cube, Sphere, Cylinder).", "", "", "Check that the prims are active and visible, or that the file is not only references to files that could not be loaded.");
  if (out->status == "partial") cmp.Diag("warning", "IMPORT_PARTIAL", "Staging", "Some prims could not be loaded; the rest is imported.");
  if (cmp.budget > 0 && out->nodes.size() == 0 && out->status != "failed") out->status = "failed";
  return true;
}

bool ParseUsdText(const std::string& text, const fs::path& file, const UsdOptions& opt, StagedRobot* out) {
  *out = StagedRobot{};
  out->sourceFile = file.filename().string();
  Composer cmp{opt, out, file};
  const auto u8 = file.u8string();
  const std::string path(u8.begin(), u8.end());
  if (text.compare(0, 8, "PXR-USDC") == 0) {
    cmp.Diag("error", "USD_BINARY_UNSUPPORTED", "Reading", "'" + out->sourceFile + "' is a binary USD (crate) file; only text USD (.usda) can be read.", "", path,
             "Convert it: usdcat input.usd -o output.usda (OpenUSD tools), or in Isaac Sim / Omniverse use File > Save As and pick the .usda type.");
    out->status = "failed";
    return true;
  }
  if (text.size() > 4 && text[0] == 'P' && text[1] == 'K') {  // .usdz
    cmp.zipMode = true;
    std::string e;
    if (!ReadStoredZip(text, &cmp.zip, &e)) { cmp.Diag("error", "USD_PACKAGE", "Reading", e); out->status = "failed"; return true; }
    std::string first;
    for (const auto& [name, data] : cmp.zip) {
      std::string lower = name;
      std::transform(lower.begin(), lower.end(), lower.begin(), [](unsigned char c) { return (char)std::tolower(c); });
      if (lower.size() > 5 && (lower.compare(lower.size() - 5, 5, ".usda") == 0 || lower.compare(lower.size() - 4, 4, ".usd") == 0 || lower.compare(lower.size() - 5, 5, ".usdc") == 0)) { first = name; break; }
    }
    if (first.empty()) { cmp.Diag("error", "USD_PACKAGE", "Reading", "The package contains no USD layer."); out->status = "failed"; return true; }
    return Stage(cmp, first, out, opt);
  }
  // the root layer was handed over as text: register it so Flat() finds it
  auto L = std::make_shared<Layer>();
  L->path = path;
  Parser ps(text, path);
  if (!ps.ParseLayer(L->root, L->meta)) {
    cmp.Diag("error", "USD_PARSE_ERROR", "Parsing", "Cannot parse '" + out->sourceFile + "': " + ps.err, "", path, "Re-export the file as .usda, or send it for analysis.");
    out->status = "failed";
    return true;
  }
  cmp.layers[path] = L;
  return Stage(cmp, path, out, opt);
}

bool ImportUsdFile(const fs::path& file, const UsdOptions& opt, StagedRobot* out, std::string* err) {
  std::string text;
  if (!LoadFileLimited(file, opt.maxFileBytes, &text, err)) return false;
  fs::path canon = file;
  std::error_code ec;
  canon = fs::weakly_canonical(file, ec);
  return ParseUsdText(text, ec ? file : canon, opt, out);
}

}  // namespace anishape::io
