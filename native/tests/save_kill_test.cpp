// Process-kill-during-save test (M2). The parent starts a writer process that saves a large project in a loop, hard-kills it
// (TerminateProcess, no cleanup code runs) at random moments, and after every kill checks that the project file is either
// absent (before the first save completed) or a complete, valid project of some version - never torn or empty.
// Finally a normal save must succeed and remove the orphaned temp files the killed writers left behind.
#include <windows.h>

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <random>
#include <string>

#include "../core/Document.h"
#include "../persistence/Project.h"

namespace fs = std::filesystem;
using namespace anishape;

constexpr int kNodes = 2000;
static core::Document MakeDoc(const std::string& projectId, int version) {
  core::Document d;
  d.meta.projectId = projectId;
  d.meta.name = "v" + std::to_string(version);
  for (int i = 0; i < kNodes; ++i) {  // several hundred KB, so a save takes long enough to be interrupted mid-write
    core::Node n;
    n.id = core::NewUuid();
    n.name = "node-" + std::to_string(i) + "-v" + std::to_string(version);
    n.translation = {i * 0.01, 0, 0};
    d.nodes.push_back(n);
  }
  return d;
}

static int Writer(const fs::path& file, const std::string& projectId) {
  for (int v = 1;; ++v) {
    std::string err;
    if (!persist::SaveProject(file, MakeDoc(projectId, v), &err)) {
      fprintf(stderr, "writer: save failed: %s\n", err.c_str());
      Sleep(5);
    }
  }
}

static int failures = 0, checks = 0;
#define CHECK(cond, msg) do { ++checks; if (cond) printf("  PASS  %s\n", msg); else { ++failures; printf("  FAIL  %s\n", msg); } } while (0)

int wmain(int argc, wchar_t** argv) {
  if (argc >= 4 && std::wstring(argv[1]) == L"--writer") {
    std::wstring pid = argv[3];
    return Writer(argv[2], std::string(pid.begin(), pid.end()));
  }
  const int rounds = argc >= 2 ? _wtoi(argv[1]) : 40;
  wchar_t tmpBuf[MAX_PATH];
  GetTempPathW(MAX_PATH, tmpBuf);
  const fs::path dir = fs::path(tmpBuf) / ("anishape-kill-" + std::to_string(GetCurrentProcessId()));
  fs::create_directories(dir);
  const fs::path file = dir / "project.anishape";
  const std::string projectId = core::NewUuid();
  wchar_t self[MAX_PATH];
  GetModuleFileNameW(nullptr, self, MAX_PATH);
  std::mt19937 rng{12345};

  std::string err0;
  if (!persist::SaveProject(file, MakeDoc(projectId, 0), &err0)) { printf("baseline save failed: %s\n", err0.c_str()); return 2; }  // the file always exists, so every kill also tests the replace path
  printf("== kill the writer %d times at random moments\n", rounds);
  int torn = 0, missing = 0, opened = 0, midWrite = 0, newer = 0;
  for (int i = 0; i < rounds; ++i) {
    std::wstring cmd = L"\"" + std::wstring(self) + L"\" --writer \"" + file.wstring() + L"\" " + std::wstring(projectId.begin(), projectId.end());
    STARTUPINFOW si{sizeof(si)};
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(self, cmd.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) { printf("cannot start writer\n"); return 2; }
    Sleep(15 + rng() % 450);
    // note whether a temp file exists right now: a kill while one exists interrupts a save in flight
    bool tmpExists = false;
    for (auto& e : fs::directory_iterator(dir)) tmpExists = tmpExists || e.path().filename().string().find(".tmp-") != std::string::npos;
    TerminateProcess(pi.hProcess, 1);
    WaitForSingleObject(pi.hProcess, 5000);
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);
    if (tmpExists) ++midWrite;
    core::Document d;
    std::string err;
    if (!fs::exists(file)) {
      ++missing;
      DWORD attr = GetFileAttributesW(file.c_str());
      printf("  kill %d: project file missing (attrs=0x%lx, error %lu); directory now holds:", i, attr, GetLastError());
      for (auto& e2 : fs::directory_iterator(dir)) printf(" %s", e2.path().filename().string().c_str());
      puts("");
      continue;
    }
    if (persist::OpenProject(file, &d, &err) && d.nodes.size() == (size_t)kNodes && d.meta.projectId == projectId) { ++opened; newer += d.meta.name != "v0"; }
    else { ++torn; printf("  torn/invalid project after kill %d: %s\n", i, err.c_str()); }
  }
  printf("  kills: %d, of which with a temp file in flight: %d; file valid: %d, not yet created: %d, torn: %d\n", rounds, midWrite, opened, missing, torn);
  CHECK(torn == 0, "the project file was never torn or invalid after a hard kill");
  CHECK(midWrite > 0, "at least one kill interrupted a save in flight (the test exercised the risky window)");
  CHECK(opened == rounds && missing == 0, "the project file existed and was valid after every kill");
  CHECK(newer > 0, "some kills happened after a replace, so both outcomes (old file kept, new file complete) were observed");

  printf("== orphaned temp files and the next save\n");
  int orphans = 0;
  for (auto& e : fs::directory_iterator(dir)) orphans += e.path().filename().string().find(".tmp-") != std::string::npos;
  printf("  orphaned temp files left by killed writers: %d\n", orphans);
  std::string err;
  CHECK(persist::SaveProject(file, MakeDoc(projectId, 9999), &err), "a normal save after the kills succeeds");
  int left = 0;
  for (auto& e : fs::directory_iterator(dir)) left += e.path().filename().string().find(".tmp-") != std::string::npos;
  CHECK(left == 0, "the next save removes orphaned temp files");
  core::Document d;
  CHECK(persist::OpenProject(file, &d, &err) && d.meta.name == "v9999", "and the new version is what the file contains");
  std::error_code ec;
  fs::remove_all(dir, ec);
  printf("\n%d checks, %d failed\n", checks, failures);
  return failures ? 1 : 0;
}
