// Command-line front end for the updater's network path (manual verification against the real GitHub release feed):
//   update_net check <currentVersion>
//   update_net download <currentVersion> <destDir>      (downloads and verifies the newest installer, never runs it)
#include <cstdio>
#include <string>

#include "../bridge/Updater.h"
#include "../core/Json.h"

using namespace anishape;

int main(int argc, char** argv) {
  if (argc < 3) { printf("usage: update_net check <version> | download <version> <dir>\n"); return 2; }
  const std::string cur = argv[2];
  const std::string r = bridge::UpdateCheck(cur, true);
  printf("%s\n", r.c_str());
  std::string e;
  const core::Json j = core::Json::Parse(r, &e);
  if (std::string(argv[1]) == "check") return j["ok"].AsBool() ? 0 : 1;
  if (std::string(argv[1]) == "download" && argc >= 4 && j["available"].AsBool()) {
    const std::string d = bridge::UpdateDownload(j["installerUrl"].AsString(), j["hashUrl"].AsString(), j["installerName"].AsString(), argv[3]);
    printf("%s\n", d.c_str());
    return core::Json::Parse(d, &e)["ok"].AsBool() ? 0 : 1;
  }
  return j["ok"].AsBool() ? 0 : 1;
}
