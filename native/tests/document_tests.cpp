// Headless tests for the M2 document: commands, revisions, undo/redo, persistence, crash-safe save, hostile input.
#include <windows.h>

#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <random>
#include <set>
#include <string>

#include "../core/DocumentService.h"
#include "../core/Update.h"
#include "../persistence/Archive.h"
#include "../persistence/Project.h"
#include "../bridge/SceneBuild.h"

using namespace anishape::core;
using namespace anishape::persist;
namespace fs = std::filesystem;

static int g_fail = 0, g_pass = 0;
#define CHECK(cond, msg)                                         \
  do {                                                           \
    if (cond) { ++g_pass; printf("  PASS  %s\n", msg); }         \
    else { ++g_fail; printf("  FAIL  %s   (%s:%d)\n", msg, __FILE__, __LINE__); } \
  } while (0)

static Request Req(const DocumentService& s, const char* type, Json payload, int64_t rev = -2) {
  Request r;
  r.requestId = "t";
  r.type = type;
  r.payload = std::move(payload);
  r.expectedRevision = rev == -2 ? (int64_t)s.Revision() : rev;
  return r;
}
static Json V(double a, double b, double c) { return Json(Json::Array{a, b, c}); }
static std::string Create(DocumentService& s, const char* kind, Json extra = Json::MakeObject()) {
  extra.Set("kind", kind);
  auto r = s.Execute(Req(s, "scene.node.create", extra));
  return r.ok ? r.result["id"].AsString() : "";
}

static fs::path TempDir(const char* name) {
  fs::path p = fs::temp_directory_path() / ("anishape-m2-" + std::string(name) + "-" + std::to_string(GetCurrentProcessId()));
  std::error_code ec;
  fs::remove_all(p, ec);
  fs::create_directories(p);
  return p;
}
static std::vector<uint8_t> ReadAll(const fs::path& p) {
  std::ifstream f(p, std::ios::binary);
  return std::vector<uint8_t>((std::istreambuf_iterator<char>(f)), {});
}
static void WriteAll(const fs::path& p, const std::vector<uint8_t>& b) {
  std::ofstream f(p, std::ios::binary);
  f.write((const char*)b.data(), (std::streamsize)b.size());
}
static Document SampleDoc() {
  DocumentService s;
  std::string base = Create(s, "cylinder", Json::MakeObject().Set("name", "base").Set("translation", V(0, 0, 0.1)).Set("scale", V(0.6, 0.6, 0.2)));
  std::string l1 = Create(s, "box", Json::MakeObject().Set("name", "link1").Set("parentId", base).Set("translation", V(0, 0, 0.5)));
  Create(s, "sphere", Json::MakeObject().Set("name", "tip").Set("parentId", l1).Set("translation", V(0, 0, 0.7)).Set("color", V(0.9, 0.2, 0.3)));
  return *s.Snapshot();
}

int main() {
  printf("== json\n");
  {
    std::string e;
    CHECK(Json::Parse("{\"a\":[1,2.5,-3e2,true,null,\"x\\u00e9\\n\"]}", &e)["a"].AsArray().size() == 6 && e.empty(), "parses nested values and escapes");
    Json::Parse("{\"a\":1,\"a\":2}", &e);
    CHECK(!e.empty(), "duplicate keys rejected");
    e.clear();
    Json::Parse("[1,2", &e);
    CHECK(!e.empty(), "truncated input rejected");
    e.clear();
    Json::Parse("1e999", &e);
    CHECK(!e.empty(), "non-finite number rejected");
    e.clear();
    Json::Parse(std::string(200, '[') + std::string(200, ']'), &e);
    CHECK(!e.empty(), "nesting deeper than 64 rejected");
    std::mt19937_64 rng(7);
    bool exact = true;
    for (int i = 0; i < 2000; ++i) {
      double d = std::ldexp((double)(rng() >> 11), (int)(rng() % 200) - 100) * ((rng() & 1) ? 1 : -1);
      std::string en;
      Json back = Json::Parse(Json(d).Dump(), &en);
      if (!en.empty() || back.AsNumber() != d) exact = false;
    }
    CHECK(exact, "2000 random doubles round-trip bit-exactly through Dump/Parse");
  }

  printf("== ids and math\n");
  {
    std::set<std::string> ids;
    bool valid = true;
    for (int i = 0; i < 5000; ++i) { auto u = NewUuid(); valid &= IsUuid(u); ids.insert(u); }
    CHECK(valid && ids.size() == 5000, "5000 UUIDs are valid v4 text and unique");
    Vec3 v = Rotate(FromRpy(0, 0, 1.5707963267948966), {1, 0, 0});
    CHECK(std::abs(v.x) < 1e-12 && std::abs(v.y - 1) < 1e-12, "rpy yaw 90 deg rotates +X to +Y (Z-up, right-handed)");
  }

  printf("== commands, revisions, undo/redo\n");
  {
    DocumentService s;
    std::vector<Event> events;
    s.onEvent = [&](const Event& e) { events.push_back(e); };
    const uint64_t r0 = s.Revision();
    std::string a = Create(s, "box");
    CHECK(!a.empty() && s.Revision() == r0 + 1, "create bumps the revision by one");
    CHECK(!events.empty() && events.front().type == "document.changed", "document.changed event emitted");
    const uint64_t h1 = s.Snapshot()->Hash();
    auto t = s.Execute(Req(s, "scene.node.transform", Json::MakeObject().Set("id", a).Set("translation", V(1, 2, 3)).Set("rpy", V(0, 0, 1))));
    CHECK((t.ok && s.Snapshot()->Find(a)->translation == Vec3{1, 2, 3}), "transform applies translation and rpy");
    const uint64_t h2 = s.Snapshot()->Hash();
    const uint64_t revBefore = s.Revision();
    auto noop = s.Execute(Req(s, "scene.node.transform", Json::MakeObject().Set("id", a).Set("translation", V(1, 2, 3))));
    CHECK(noop.ok && s.Revision() == revBefore && s.UndoDepth() == 2, "no-op transform: no revision bump, no history entry");

    auto stale = s.Execute(Req(s, "scene.node.rename", Json::MakeObject().Set("id", a).Set("name", "X"), (int64_t)s.Revision() - 1));
    CHECK(!stale.ok && stale.errorCode == "REVISION_CONFLICT" && s.Snapshot()->Find(a)->name != "X", "stale expectedRevision -> REVISION_CONFLICT, document unchanged");
    auto missing = s.Execute(Req(s, "scene.node.rename", Json::MakeObject().Set("id", a).Set("name", "X"), -1));
    CHECK(!missing.ok && missing.errorCode == "VALIDATION_ERROR", "missing expectedRevision rejected for mutating command");
    Request wrong = Req(s, "scene.node.rename", Json::MakeObject().Set("id", a).Set("name", "X"));
    wrong.projectId = NewUuid();
    CHECK(!s.Execute(wrong).ok, "request for another projectId rejected");
    CHECK(s.ExecuteJson("{nope").errorCode == "VALIDATION_ERROR", "malformed request JSON -> typed error, no crash");

    auto u = s.Execute(Req(s, "history.undo", Json()));
    CHECK(u.ok && s.Snapshot()->Hash() == h1, "undo restores the exact previous document (hash)");
    auto rd = s.Execute(Req(s, "history.redo", Json()));
    CHECK(rd.ok && s.Snapshot()->Hash() == h2, "redo restores the exact following document (hash)");
    s.Execute(Req(s, "history.undo", Json()));
    s.Execute(Req(s, "history.undo", Json()));
    CHECK(s.Snapshot()->nodes.empty() && s.RedoDepth() == 2, "undo through creation empties the scene; redo stack holds 2");
    CHECK(!s.Execute(Req(s, "history.undo", Json())).ok, "undo with empty history is a typed error");
    Create(s, "sphere");
    CHECK(s.RedoDepth() == 0, "a new edit clears the redo stack");
  }

  printf("== validation leaves the document untouched\n");
  {
    DocumentService s;
    std::string a = Create(s, "box");
    const uint64_t h = s.Snapshot()->Hash(), rev = s.Revision();
    auto bad1 = s.Execute(Req(s, "scene.node.transform", Json::MakeObject().Set("id", a).Set("scale", V(0, 1, 1))));
    auto bad2 = s.Execute(Req(s, "scene.node.transform", Json::MakeObject().Set("id", a).Set("rotation", Json(Json::Array{0, 0, 0, 0}))));
    auto bad3 = s.Execute(Req(s, "scene.node.rename", Json::MakeObject().Set("id", a).Set("name", "")));
    auto bad4 = s.Execute(Req(s, "scene.node.material", Json::MakeObject().Set("id", a).Set("roughness", 7)));
    auto bad5 = s.Execute(Req(s, "scene.node.transform", Json::MakeObject().Set("id", NewUuid()).Set("translation", V(0, 0, 0))));
    auto bad6 = s.Execute(Req(s, "scene.node.create", Json::MakeObject().Set("kind", "teapot")));
    auto bad7 = s.Execute(Req(s, "scene.node.transform", Json::MakeObject().Set("id", a).Set("translation", Json(Json::Array{1, "x", 3}))));
    CHECK(!bad1.ok && !bad2.ok && !bad3.ok && !bad4.ok && !bad5.ok && !bad6.ok && !bad7.ok, "zero scale, zero quaternion, empty name, bad roughness, unknown id/kind, non-number all rejected");
    CHECK(bad5.errorCode == "NOT_FOUND" && s.Snapshot()->Hash() == h && s.Revision() == rev, "document and revision unchanged after rejected commands");
    CHECK(!s.Execute(Req(s, "scene.frobnicate", Json())).ok, "unknown command type -> UNSUPPORTED");
  }

  printf("== hierarchy: cycles, reparent, delete dependencies\n");
  {
    DocumentService s;
    std::string a = Create(s, "box", Json::MakeObject().Set("translation", V(1, 0, 0)));
    std::string b = Create(s, "box", Json::MakeObject().Set("parentId", a).Set("translation", V(0, 1, 0)));
    std::string c = Create(s, "box", Json::MakeObject().Set("parentId", b));
    const uint64_t rev = s.Revision();
    auto cyc = s.Execute(Req(s, "scene.node.reparent", Json::MakeObject().Set("id", a).Set("parentId", c)));
    CHECK(!cyc.ok && cyc.errorCode == "VALIDATION_ERROR" && s.Revision() == rev, "reparenting under a descendant (cycle) is rejected");
    CHECK(!s.Execute(Req(s, "scene.node.reparent", Json::MakeObject().Set("id", a).Set("parentId", a))).ok, "reparenting a node under itself is rejected");
    Transform w0 = s.Snapshot()->WorldOf(c);
    CHECK(s.Execute(Req(s, "scene.node.reparent", Json::MakeObject().Set("id", c).Set("parentId", ""))).ok, "reparent to root");
    Transform w1 = s.Snapshot()->WorldOf(c);
    CHECK(std::abs(w0.t.x - w1.t.x) < 1e-12 && std::abs(w0.t.y - w1.t.y) < 1e-12 && std::abs(w0.t.z - w1.t.z) < 1e-12, "reparent keeps the world transform by default");
    s.Execute(Req(s, "history.undo", Json()));
    CHECK(s.Snapshot()->Find(c)->parent == b, "undo restores the parent");

    const uint64_t h = s.Snapshot()->Hash();
    auto del = s.Execute(Req(s, "scene.node.delete", Json::MakeObject().Set("id", a)));
    CHECK(!del.ok && del.errorCode == "HAS_DEPENDENTS" && del.details["dependentIds"].AsArray().size() == 2, "deleting a node with dependents reports them instead of orphaning");
    auto cas = s.Execute(Req(s, "scene.node.delete", Json::MakeObject().Set("id", a).Set("cascade", true)));
    CHECK(cas.ok && s.Snapshot()->nodes.empty() && cas.changedIds.size() == 3, "cascade delete removes the subtree");
    s.Execute(Req(s, "history.undo", Json()));
    CHECK(s.Snapshot()->Hash() == h && s.Snapshot()->nodes.size() == 3, "undo of cascade delete restores nodes, order and parents exactly");
    s.Execute(Req(s, "history.redo", Json()));
    CHECK(s.Snapshot()->nodes.empty(), "redo deletes again");
    s.Execute(Req(s, "history.undo", Json()));
    CHECK(s.Execute(Req(s, "scene.select", Json::MakeObject().Set("ids", Json(Json::Array{b})))).ok && s.Selection().size() == 1, "selection by stable id");
    s.Execute(Req(s, "scene.node.delete", Json::MakeObject().Set("id", a).Set("cascade", true)));
    CHECK(s.Selection().empty(), "deleting a selected node clears it from the selection");
    CHECK(!s.Execute(Req(s, "scene.select", Json::MakeObject().Set("ids", Json(Json::Array{NewUuid()})))).ok, "selecting an unknown id is rejected");
  }

  printf("== update feed logic\n");
  {
    using namespace anishape::update;
    auto V = [](const char* s) { return ParseVersion(s); };
    CHECK(V("0.1.0-alpha.3").ok && V("v0.1.0-alpha.3").ok && !V("0.1").ok && !V("x.y.z").ok && !V("1.2.3.4").ok, "version strings parse (leading v allowed), junk is rejected");
    CHECK(Compare(V("0.1.0-alpha.2"), V("0.1.0-alpha.3")) < 0 && Compare(V("0.1.0-alpha.10"), V("0.1.0-alpha.9")) > 0, "alpha.10 is newer than alpha.9 (numeric identifiers)");
    CHECK(Compare(V("0.1.0"), V("0.1.0-alpha.9")) > 0 && Compare(V("0.1.0-alpha.9"), V("0.1.0-beta.1")) < 0 && Compare(V("0.2.0-alpha.1"), V("0.1.9")) > 0, "release > pre-release; alpha < beta; minor beats patch");
    CHECK(Compare(V("0.1.0-alpha"), V("0.1.0-alpha.1")) < 0 && Compare(V("1.0.0+build5"), V("1.0.0")) == 0, "shorter pre-release is lower; build metadata is ignored");
    const char* feed = R"([
      {"tag_name":"v0.1.0-alpha.5","draft":true,"prerelease":true,"assets":[{"name":"Anishape-Setup-0.1.0-alpha.5-win-x64.exe","browser_download_url":"https://github.com/o/r/releases/download/v0.1.0-alpha.5/Anishape-Setup-0.1.0-alpha.5-win-x64.exe"}]},
      {"tag_name":"v0.1.0-alpha.4","draft":false,"prerelease":true,"name":"alpha 4","body":"notes","assets":[
        {"name":"Anishape-Setup-0.1.0-alpha.4-win-x64.exe","browser_download_url":"https://github.com/o/r/releases/download/v0.1.0-alpha.4/Anishape-Setup-0.1.0-alpha.4-win-x64.exe"}]},
      {"tag_name":"v0.1.0-alpha.3","draft":false,"prerelease":true,"name":"alpha 3","assets":[
        {"name":"Anishape-Setup-0.1.0-alpha.3-win-x64.exe","browser_download_url":"https://github.com/o/r/releases/download/v0.1.0-alpha.3/Anishape-Setup-0.1.0-alpha.3-win-x64.exe"},
        {"name":"Anishape-Setup-0.1.0-alpha.3-win-x64.exe.sha256","browser_download_url":"https://github.com/o/r/releases/download/v0.1.0-alpha.3/Anishape-Setup-0.1.0-alpha.3-win-x64.exe.sha256"}]},
      {"tag_name":"v0.1.0-alpha.2","draft":false,"prerelease":true,"assets":[{"name":"Anishape-0.1.0-alpha.2-win-x64.zip","browser_download_url":"https://github.com/o/r/releases/download/v0.1.0-alpha.2/x.zip"}]}])";
    std::string e;
    const Json j = Json::Parse(feed, &e);
    Candidate c;
    CHECK(PickRelease(j, "0.1.0-alpha.2", true, &c) && c.version == "0.1.0-alpha.3" && !c.hashUrl.empty(), "picks the newest release that has an installer AND a checksum (skips the draft and the one without a .sha256)");
    CHECK(!PickRelease(j, "0.1.0-alpha.3", true, &c), "nothing to offer when already on the newest installable release");
    CHECK(!PickRelease(j, "0.1.0-alpha.2", false, &c), "pre-releases are not offered when they are excluded");
    const Json evil = Json::Parse(R"([{"tag_name":"v9.0.0","assets":[{"name":"Anishape-Setup-9.0.0-win-x64.exe","browser_download_url":"https://evil.example/Anishape-Setup-9.0.0-win-x64.exe"},{"name":"Anishape-Setup-9.0.0-win-x64.exe.sha256","browser_download_url":"https://evil.example/x"}]}])", &e);
    CHECK(!PickRelease(evil, "0.1.0", true, &c), "assets hosted outside GitHub are never offered");
    CHECK(!TrustedUrl("http://github.com/x") && !TrustedUrl("https://github.com.evil.com/x") && TrustedUrl("https://objects.githubusercontent.com/a"), "only https GitHub hosts are trusted");
    CHECK(ParseSha256File("D2787B18E9E0BDEC3801EEA7EE8402E4F7202603ACAEA1AC149E18161A28739C  file.exe\n") == "d2787b18e9e0bdec3801eea7ee8402e4f7202603acaea1ac149e18161a28739c" && ParseSha256File("xyz").empty() && ParseSha256File(std::string(64, 'g')).empty(), "a .sha256 file is parsed strictly");
  }

  printf("== duplicate and visibility\n");
  {
    DocumentService s;
    std::string a = Create(s, "box");
    std::string b = s.Execute(Req(s, "scene.node.create", Json::MakeObject().Set("kind", "sphere").Set("parentId", a))).result["id"].AsString();
    const size_t depth = s.UndoDepth();
    const uint64_t h0 = s.Snapshot()->Hash();
    auto d = s.Execute(Req(s, "scene.node.duplicate", Json::MakeObject().Set("id", a)));
    const auto snap = s.Snapshot();
    const std::string na = d.result["id"].AsString();
    CHECK(d.ok && snap->nodes.size() == 4 && na != a && snap->Find(na) && snap->Find(na)->name != snap->Find(a)->name, "duplicate copies the node and its child with fresh ids and unique names");
    const Node* ca = snap->Find(na);
    std::string cb;
    for (const auto& n : snap->nodes) if (n.parent == na) cb = n.id;
    CHECK(!cb.empty() && cb != b && ca->translation.x == snap->Find(a)->translation.x + 0.25, "the child is re-parented to the copy; the copy is offset");
    CHECK(s.Selection().size() == 1 && s.Selection()[0] == na, "the copy becomes the selection");
    CHECK(s.UndoDepth() == depth + 1, "duplicate (with children) is one undo step");
    s.Execute(Req(s, "history.undo", Json()));
    CHECK(s.Snapshot()->Hash() == h0, "undo removes the copy exactly");
    CHECK(!s.Execute(Req(s, "scene.node.duplicate", Json::MakeObject().Set("id", NewUuid()))).ok, "duplicating an unknown node is rejected");

    auto hid = s.Execute(Req(s, "scene.node.visibility", Json::MakeObject().Set("id", a).Set("visible", false)));
    CHECK(hid.ok && !s.Snapshot()->Find(a)->visible, "hide a node");
    Document back;
    std::string e;
    CHECK(Document::FromJson(s.Snapshot()->ToJson(), &back, &e) && !back.Find(a)->visible && back.Find(b)->visible, "visibility round-trips through JSON (only the hidden node is marked)");
    CHECK(!s.Execute(Req(s, "scene.node.visibility", Json::MakeObject().Set("id", a))).ok, "visibility needs an explicit true/false");
    s.Execute(Req(s, "history.undo", Json()));
    CHECK(s.Snapshot()->Find(a)->visible, "undo shows it again");
  }

  printf("== transactions and bounded history\n");
  {
    DocumentService s;
    std::string a = Create(s, "box");
    const uint64_t h0 = s.Snapshot()->Hash();
    const size_t depth = s.UndoDepth();
    CHECK(s.Execute(Req(s, "history.begin", Json::MakeObject().Set("label", "drag"))).ok && s.InTransaction(), "begin transaction");
    for (int i = 1; i <= 50; ++i) s.Execute(Req(s, "scene.node.transform", Json::MakeObject().Set("id", a).Set("translation", V(i * 0.01, 0, 0))));
    CHECK(!s.Execute(Req(s, "history.undo", Json())).ok, "undo is refused while a transaction is open");
    CHECK(s.Execute(Req(s, "history.commit", Json())).ok && s.UndoDepth() == depth + 1, "50 preview edits commit as ONE undo step");
    s.Execute(Req(s, "history.undo", Json()));
    CHECK(s.Snapshot()->Hash() == h0, "one undo reverts the whole drag");
    s.Execute(Req(s, "history.begin", Json()));
    s.Execute(Req(s, "scene.node.transform", Json::MakeObject().Set("id", a).Set("translation", V(9, 9, 9))));
    s.Execute(Req(s, "history.rollback", Json()));
    CHECK(s.Snapshot()->Hash() == h0 && !s.InTransaction(), "rollback restores the pre-drag document");

    DocumentService t;
    t.maxUndoEntries = 10;
    std::string id = Create(t, "box");
    for (int i = 0; i < 40; ++i) t.Execute(Req(t, "scene.node.transform", Json::MakeObject().Set("id", id).Set("translation", V(i + 1, 0, 0))));
    CHECK(t.UndoDepth() == 10, "undo history is bounded (40 edits, limit 10 entries)");
  }

  printf("== persistence: save, open, relocate\n");
  const fs::path dir = TempDir("persist");
  Document sample = SampleDoc();
  {
    const fs::path f = dir / "robot.anishape";
    std::string e;
    CHECK(SaveProject(f, sample, &e), "save succeeds");
    Document back;
    CHECK(OpenProject(f, &back, &e) && back == sample && back.Hash() == sample.Hash(), "open returns an identical document (nodes, order, doubles, metadata)");
    fs::create_directories(dir / "moved" / "elsewhere");
    fs::copy_file(f, dir / "moved" / "elsewhere" / "renamed.anishape");
    Document moved;
    CHECK(OpenProject(dir / "moved" / "elsewhere" / "renamed.anishape", &moved, &e) && moved == sample, "project still opens after being moved and renamed");
    DocumentService s(back);
    CHECK(!s.Dirty(), "freshly opened project is clean");
    Create(s, "box");
    CHECK(s.Dirty(), "an edit makes it dirty");
    s.Execute(Req(s, "history.undo", Json()));
    CHECK(!s.Dirty(), "undoing back to the saved state is clean again");
  }

  printf("== crash-safe save\n");
  {
    const fs::path f = dir / "keep.anishape";
    std::string e;
    SaveProject(f, sample, &e);
    const auto original = ReadAll(f);
    DocumentService s(sample);
    Create(s, "box");
    // lock the destination exclusively so the final replace cannot succeed
    HANDLE lock = CreateFileW(f.c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    const bool saved = SaveProject(f, *s.Snapshot(), &e);
    CloseHandle(lock);
    CHECK(!saved && !e.empty(), "save to a locked destination fails with an error message");
    CHECK(ReadAll(f) == original, "previous valid file is byte-identical after the failed save");
    size_t tmpLeft = 0;
    for (auto& x : fs::directory_iterator(dir)) if (x.path().filename().string().find(".tmp-") != std::string::npos) ++tmpLeft;
    CHECK(tmpLeft == 0, "no temporary file is left behind");
    Document bad = *s.Snapshot();
    bad.nodes[0].scale = {0, 1, 1};
    CHECK(!SaveProject(dir / "invalid.anishape", bad, &e) && !fs::exists(dir / "invalid.anishape"), "an invalid document is refused and nothing is written");
    CHECK(SaveProject(f, *s.Snapshot(), &e) && ReadAll(f) != original, "after the lock is released the save succeeds");
  }

  printf("== hostile and corrupt files\n");
  {
    std::string e;
    const auto good = SerializeProject(sample);
    Document d;
    CHECK(OpenProjectBytes(good, &d, &e), "baseline archive opens");
    auto trunc = good;
    trunc.resize(good.size() / 2);
    CHECK(!OpenProjectBytes(trunc, &d, &e), "truncated archive rejected");
    auto flip = good;
    for (size_t i = 40; i < 80 && i < flip.size(); ++i) flip[i] ^= 0xFF;
    CHECK(!OpenProjectBytes(flip, &d, &e), "corrupted data rejected (CRC)");
    CHECK(!OpenProjectBytes(std::vector<uint8_t>{'h', 'e', 'l', 'l', 'o'}, &d, &e), "non-zip input rejected");
    for (const char* name : {"../evil.txt", "/abs/evil.txt", "a\\b.txt", "C:evil", "a/../../b", "a//b"}) {
      auto z = WriteZip({{"manifest.json", {'{', '}'}}, {name, {'x'}}});
      std::vector<ArchiveEntry> out;
      CHECK(!ReadZip(z.data(), z.size(), &out, &e), (std::string("unsafe entry name rejected: ") + name).c_str());
    }
    auto dup = WriteZip({{"a.txt", {'1'}}, {"A.TXT", {'2'}}});
    std::vector<ArchiveEntry> out;
    CHECK(!ReadZip(dup.data(), dup.size(), &out, &e), "duplicate (case-insensitive) entries rejected");
    auto deflate = WriteZip({{"a.txt", {'1'}}});
    for (size_t i = 0; i + 4 < deflate.size(); ++i)
      if (deflate[i] == 'P' && deflate[i + 1] == 'K' && deflate[i + 2] == 1 && deflate[i + 3] == 2) deflate[i + 10] = 8;
    CHECK(!ReadZip(deflate.data(), deflate.size(), &out, &e), "compressed entries refused (no decompression, no zip bombs)");
    ArchiveLimits tiny;
    tiny.maxEntryBytes = 4;
    auto big = WriteZip({{"a.txt", std::vector<uint8_t>(100, 'x')}});
    CHECK(!ReadZip(big.data(), big.size(), &out, &e, tiny), "entry size limit enforced");

    auto mk = [&](const std::string& manifest, const std::string& docJson) {
      return WriteZip({{"manifest.json", std::vector<uint8_t>(manifest.begin(), manifest.end())}, {"document.json", std::vector<uint8_t>(docJson.begin(), docJson.end())}});
    };
    const std::string docJson = sample.ToJson().Dump();
    const std::string pid = sample.meta.projectId;
    auto man = [&](int ver) { return "{\"format\":\"anishape\",\"schemaVersion\":" + std::to_string(ver) + ",\"projectId\":\"" + pid + "\"}"; };
    CHECK(OpenProjectBytes(mk(man(1), docJson), &d, &e), "hand-built v1 archive opens");
    CHECK(!OpenProjectBytes(mk(man(2), docJson), &d, &e) && e.find("newer") != std::string::npos, "newer schema version refused with an actionable message");
    CHECK(!OpenProjectBytes(mk("{\"format\":\"other\",\"schemaVersion\":1}", docJson), &d, &e), "wrong format id refused");
    CHECK(!OpenProjectBytes(mk(man(1), "{\"meta\":{},\"nodes\":[]}"), &d, &e), "document without a project id refused");
    std::string bad = docJson;
    size_t pos = bad.find("\"scale\":[0.6,0.6,0.2]");
    if (pos != std::string::npos) bad.replace(pos, 20, "\"scale\":[0,0.6,0.2]");
    CHECK(!OpenProjectBytes(mk(man(1), bad), &d, &e), "zero scale in a file refused");
    std::string inf = docJson;
    pos = inf.find("0.6,0.6,0.2");
    if (pos != std::string::npos) inf.replace(pos, 11, "1e999,0.6,0.2");
    CHECK(!OpenProjectBytes(mk(man(1), inf), &d, &e), "non-finite number in a file refused");
    Document cyc = sample;
    cyc.nodes[0].parent = cyc.nodes[2].id;  // base -> tip -> link1 -> base
    CHECK(!OpenProjectBytes(mk(man(1), cyc.ToJson().Dump()), &d, &e), "parent cycle in a file refused");
    Document orphan = sample;
    orphan.nodes[1].parent = NewUuid();
    CHECK(!OpenProjectBytes(mk(man(1), orphan.ToJson().Dump()), &d, &e), "missing parent in a file refused");
    Document nq = sample;
    nq.nodes[1].rotation = {0, 0, 0, 2};
    CHECK(!OpenProjectBytes(mk(man(1), nq.ToJson().Dump()), &d, &e), "non-unit quaternion in a file refused");
    CHECK(!OpenProjectBytes(mk("{\"format\":\"anishape\",\"schemaVersion\":1,\"projectId\":\"" + NewUuid() + "\"}", docJson), &d, &e), "manifest/document project id mismatch refused");
  }

  printf("== autosave and recovery\n");
  {
    const fs::path rec = TempDir("recovery");
    std::string e;
    const fs::path user = dir / "user.anishape";
    SaveProject(user, sample, &e);
    const auto userBytes = ReadAll(user);
    DocumentService s(sample);
    Create(s, "box", Json::MakeObject().Set("name", "unsaved work"));
    CHECK(Autosave(*s.Snapshot(), rec, &e), "autosave writes a recovery file");
    CHECK(ReadAll(user) == userBytes, "autosave never touches the user's project file");
    auto items = ListRecovery(rec);
    CHECK(items.size() == 1 && items[0].projectId == sample.meta.projectId, "recovery lists the autosave with its project id");
    Document recovered;
    CHECK(OpenProject(items[0].file, &recovered, &e) && recovered.nodes.size() == sample.nodes.size() + 1, "recovered document contains the unsaved edit");
    WriteAll(rec / "garbage.autosave.anishape", {1, 2, 3, 4});
    CHECK(ListRecovery(rec).size() == 1, "corrupt autosave files are ignored, never offered");
    for (int i = 0; i < 4; ++i) {
      Document other = sample;
      other.meta.projectId = NewUuid();
      Autosave(other, rec, &e);
    }
    PruneRecovery(rec, 3);
    CHECK(ListRecovery(rec).size() == 3, "recovery retention keeps only the newest N autosaves");
  }

  puts("== document to render scene mapping");
  {
    DocumentService s;
    std::string parent = Create(s, "box", Json::MakeObject().Set("translation", V(1, 0, 0)).Set("scale", V(2, 2, 2)));
    s.Execute(Req(s, "scene.node.transform", Json::MakeObject().Set("id", parent).Set("rpy", V(0, 0, 1.5707963267948966))));
    std::string child = Create(s, "sphere", Json::MakeObject().Set("parentId", parent).Set("translation", V(1, 0, 0)));
    auto doc = s.Snapshot();
    auto scene = anishape::bridge::BuildScene(*doc);
    const auto* c = [&]() -> const anishape::render::SceneObject* { for (auto& o : scene) if (o.id == anishape::bridge::RuntimeId(child)) return &o; return nullptr; }();
    CHECK(scene.size() == 2 && c != nullptr, "one render object per node, runtime ids are stable");
    CHECK(c && std::abs(c->position.x - 1.f) < 1e-5f && std::abs(c->position.y - 1.f) < 1e-5f, "child world position follows the rotated parent ((1,0,0) under yaw 90 deg at x=1 -> (1,1,0))");
    CHECK(c && std::abs(c->size.x - 1.f) < 1e-6f, "parent scale does not propagate to the child (geometry-only scale)");
    CHECK(anishape::bridge::UuidOf(anishape::bridge::RuntimeId(child)) == child, "runtime id maps back to the UUID");
    Transform back = anishape::bridge::LocalFromWorld(*doc, parent, doc->WorldOf(child));
    const Node* cn = doc->Find(child);
    CHECK(std::abs(back.t.x - cn->translation.x) < 1e-9 && std::abs(back.t.y - cn->translation.y) < 1e-9 && std::abs(back.q.w - cn->rotation.w) < 1e-9, "world -> local is the exact inverse (gizmo commits land correctly)");
  }

  printf("== mesh import (scene.import): one transaction, assets saved and verified\n");
  {
    // fixtures: a unit-cube binary STL and a two-instance glTF (external .bin)
    static const float cube[8][3] = {{0, 0, 0}, {1, 0, 0}, {1, 1, 0}, {0, 1, 0}, {0, 0, 1}, {1, 0, 1}, {1, 1, 1}, {0, 1, 1}};
    static const int tri[12][3] = {{0, 2, 1}, {0, 3, 2}, {4, 5, 6}, {4, 6, 7}, {0, 1, 5}, {0, 5, 4}, {1, 2, 6}, {1, 6, 5}, {2, 3, 7}, {2, 7, 6}, {3, 0, 4}, {3, 4, 7}};
    std::vector<uint8_t> stl(80, ' ');
    const uint32_t n12 = 12;
    stl.insert(stl.end(), (const uint8_t*)&n12, (const uint8_t*)&n12 + 4);
    for (auto& t : tri) {
      stl.insert(stl.end(), 12, 0);
      for (int k = 0; k < 3; ++k) stl.insert(stl.end(), (const uint8_t*)cube[t[k]], (const uint8_t*)cube[t[k]] + 12);
      stl.insert(stl.end(), 2, 0);
    }
    const fs::path stlPath = dir / "cube.stl";
    WriteAll(stlPath, stl);
    DocumentService s;
    const uint64_t rev0 = s.Revision();
    auto r = s.Execute(Req(s, "scene.import", Json::MakeObject().Set("path", stlPath.string())));
    CHECK(r.ok && s.Snapshot()->nodes.size() == 1 && s.Snapshot()->nodes[0].kind == Kind::Mesh && s.Snapshot()->assets.size() == 1, "importing an STL creates one mesh node and one asset");
    CHECK(r.ok && (int)r.result["triangles"].AsNumber() == 12 && s.UndoDepth() == 1 && s.Revision() == rev0 + 1, "one command, one undo step, one revision");
    CHECK(s.Selection().size() == 1, "the imported node is selected");
    CHECK(s.Execute(Req(s, "history.undo", Json::MakeObject())).ok && s.Snapshot()->nodes.empty(), "undo removes the imported node");
    CHECK(s.Execute(Req(s, "history.redo", Json::MakeObject())).ok && s.Snapshot()->nodes.size() == 1 && s.Snapshot()->assets.count(s.Snapshot()->nodes[0].asset) == 1, "redo restores it with its asset");
    auto r2 = s.Execute(Req(s, "scene.import", Json::MakeObject().Set("path", stlPath.string()).Set("translation", V(5, 0, 0))));
    CHECK(r2.ok && s.Snapshot()->nodes.size() == 2 && s.Snapshot()->assets.size() == 1, "importing the same file again reuses the asset (content-addressed)");
    CHECK(std::abs(s.Snapshot()->nodes[1].translation.x - 5.0) < 1e-9, "translation option places the second copy");

    {  // collision-free placement: "beside" starts the new group just past everything already in the scene
      DocumentService pl;
      Create(pl, "box", Json::MakeObject().Set("name", "existing").Set("scale", V(2, 2, 2)).Set("translation", V(1, 0, 1)));  // spans x in [0, 2]
      auto beside = pl.Execute(Req(pl, "scene.import", Json::MakeObject().Set("path", stlPath.string()).Set("placement", "beside")));
      const auto& nd = pl.Snapshot()->nodes.back();
      const double minX = nd.translation.x + pl.Snapshot()->assets.at(nd.asset)->boundsMin[0];
      CHECK(beside.ok && minX > 2.0 && minX < 2.3, "placement \"beside\" puts the imported mesh past the existing box (10 cm gap), not inside it");
      auto atOrigin = pl.Execute(Req(pl, "scene.import", Json::MakeObject().Set("path", stlPath.string())));
      CHECK(atOrigin.ok && std::abs(pl.Snapshot()->nodes.back().translation.x) < 1e-9, "the default placement is the origin (unchanged behaviour)");
      CHECK(!pl.Execute(Req(pl, "scene.import", Json::MakeObject().Set("path", stlPath.string()).Set("placement", "nowhere"))).ok, "unknown placement refused");
    }
    const auto before = s.Snapshot()->Hash();
    const uint64_t revBefore = s.Revision();
    auto bad = s.Execute(Req(s, "scene.import", Json::MakeObject().Set("path", (dir / "missing.stl").string())));
    CHECK(!bad.ok && bad.errorCode == "IMPORT_FAILED" && s.Snapshot()->Hash() == before && s.Revision() == revBefore, "a failed import leaves the document and revision untouched");
    WriteAll(dir / "junk.stl", {'s', 'o', 'l', 'i', 'd', ' ', 'x', '\n', 'v', 'e', 'r', 't', 'e', 'x', ' ', '1'});
    auto junk = s.Execute(Req(s, "scene.import", Json::MakeObject().Set("path", (dir / "junk.stl").string())));
    CHECK(!junk.ok && s.Snapshot()->Hash() == before, "a malformed file is refused with a message and changes nothing");
    auto stale = s.Execute(Req(s, "scene.import", Json::MakeObject().Set("path", stlPath.string()), (int64_t)revBefore - 1));
    CHECK(!stale.ok && stale.errorCode == "REVISION_CONFLICT", "a stale expectedRevision is rejected for imports too");
    CHECK(!s.Execute(Req(s, "scene.node.create", Json::MakeObject().Set("kind", "mesh"))).ok, "meshes cannot be created without an asset");
    CHECK(!s.Execute(Req(s, "scene.import", Json::MakeObject().Set("path", stlPath.string()).Set("unitScale", -1))).ok, "invalid unitScale refused");

    // two-instance glTF -> root frame + 2 mesh nodes sharing ONE asset, still ONE undo step
    float pos[9] = {0, 0, 0, 1, 0, 0, 0, 1, 0};
    uint16_t ind[3] = {0, 1, 2};
    std::vector<uint8_t> bin((const uint8_t*)pos, (const uint8_t*)pos + 36);
    bin.insert(bin.end(), (const uint8_t*)ind, (const uint8_t*)ind + 6);
    bin.insert(bin.end(), 2, 0);
    WriteAll(dir / "two.bin", bin);
    const std::string gl = R"({"asset":{"version":"2.0"},"scene":0,"scenes":[{"nodes":[0,1]}],"nodes":[{"mesh":0,"name":"left"},{"mesh":0,"name":"right","translation":[2,0,0]}],)"
                           R"("meshes":[{"primitives":[{"attributes":{"POSITION":0},"indices":1}]}],"accessors":[{"bufferView":0,"componentType":5126,"count":3,"type":"VEC3"},{"bufferView":1,"componentType":5123,"count":3,"type":"SCALAR"}],)"
                           R"("bufferViews":[{"buffer":0,"byteOffset":0,"byteLength":36},{"buffer":0,"byteOffset":36,"byteLength":6}],"buffers":[{"byteLength":44,"uri":"two.bin"}]})";
    WriteAll(dir / "two.gltf", std::vector<uint8_t>(gl.begin(), gl.end()));
    DocumentService g;
    auto gr = g.Execute(Req(g, "scene.import", Json::MakeObject().Set("path", (dir / "two.gltf").string())));
    CHECK(gr.ok && g.Snapshot()->nodes.size() == 3 && g.Snapshot()->nodes[0].kind == Kind::Frame && g.Snapshot()->assets.size() == 1, "glTF with two instances -> a root frame, two mesh children, one shared asset");
    CHECK(g.Snapshot()->nodes[1].parent == g.Snapshot()->nodes[0].id && g.Snapshot()->nodes[2].parent == g.Snapshot()->nodes[0].id && g.UndoDepth() == 1, "children hang under the root; the whole import is one undo step");
    CHECK(g.Execute(Req(g, "history.undo", Json::MakeObject())).ok && g.Snapshot()->nodes.empty(), "one undo removes the frame and both meshes");

    // render scene: meshes are shared zero-copy and render ids are stable
    auto scene = anishape::bridge::BuildScene(*s.Snapshot());
    CHECK(scene.size() == 2 && scene[0].shape == anishape::render::Shape::Mesh && scene[0].mesh && scene[0].mesh == scene[1].mesh && scene[0].mesh->indexCount == 36, "both cubes share one render mesh (36 indices)");
    CHECK(scene[0].mesh->positions == s.Snapshot()->assets.begin()->second->positions.data(), "the renderer reads the asset's memory directly (no copy)");

    // save / open: assets are embedded and verified by content hash
    const fs::path proj = dir / "mesh.anishape";
    std::string e;
    CHECK(SaveProject(proj, *s.Snapshot(), &e), "project with meshes saves");
    Document back;
    CHECK(OpenProject(proj, &back, &e) && back.nodes == s.Snapshot()->nodes && back.assets.size() == 1, "reopened project has the same nodes and its asset");
    CHECK(back.assets.begin()->second->id == s.Snapshot()->assets.begin()->second->id && std::abs(back.assets.begin()->second->Volume() - 1.0) < 1e-6, "asset content survives the round trip (id equal, volume 1)");
    std::vector<ArchiveEntry> entries;
    const auto zipBytes = ReadAll(proj);
    CHECK(ReadZip(zipBytes.data(), zipBytes.size(), &entries, &e), "archive reads");
    bool hasAsset = false;
    for (auto& en : entries) hasAsset = hasAsset || en.name.rfind("assets/", 0) == 0;
    CHECK(hasAsset, "the archive contains assets/<sha256>.mesh");
    auto tampered = entries;
    for (auto& en : tampered) if (en.name.rfind("assets/", 0) == 0) en.data[en.data.size() / 2] ^= 0x5A;
    auto tb = WriteZip(tampered);
    Document dd;
    CHECK(!OpenProjectBytes(tb, &dd, &e), "a modified asset is refused (content hash mismatch or invalid data)");
    auto dropped = entries;
    dropped.erase(std::remove_if(dropped.begin(), dropped.end(), [](const ArchiveEntry& a) { return a.name.rfind("assets/", 0) == 0; }), dropped.end());
    auto db = WriteZip(dropped);
    CHECK(!OpenProjectBytes(db, &dd, &e), "an asset listed in the manifest but missing from the archive is refused");
    // unreferenced assets (e.g. after undo) are not written
    DocumentService u;
    u.Execute(Req(u, "scene.import", Json::MakeObject().Set("path", stlPath.string())));
    u.Execute(Req(u, "history.undo", Json::MakeObject()));
    const auto emptyBytes = SerializeProject(*u.Snapshot());
    std::vector<ArchiveEntry> ee;
    ReadZip(emptyBytes.data(), emptyBytes.size(), &ee, &e);
    bool leaked = false;
    for (auto& en : ee) leaked = leaked || en.name.rfind("assets/", 0) == 0;
    CHECK(!leaked && u.Snapshot()->assets.size() == 1, "an asset orphaned by undo stays in memory for redo but is not saved");
  }

  std::error_code ec;
  fs::remove_all(dir, ec);
  printf("\n%s: %d passed, %d failed\n", g_fail ? "FAILED" : "ALL PASSED", g_pass, g_fail);
  return g_fail ? 1 : 0;
}
