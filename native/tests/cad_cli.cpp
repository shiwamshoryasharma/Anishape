// Headless CAD driver: cad_cli <feature.json> [--step out.step] [--drawing out.svg|out.dxf]
// Prints one JSON line with ok, exact volume / area / bounds (metres) and the diagnostics, so scripts (and the UI's feature
// generators in src/ui/cadSteps.ts) can be checked against the real kernel without starting the app.
#include <cstdio>
#include <fstream>
#include <iterator>
#include <string>

#include "../cad/Cad.h"

using namespace anishape;
using core::Json;

int main(int argc, char** argv) {
  if (argc < 2) { std::fprintf(stderr, "usage: cad_cli <feature.json> [--step out.step] [--drawing out.svg|out.dxf]\n"); return 2; }
  std::ifstream in(argv[1], std::ios::binary);
  if (!in) { std::printf("{\"ok\":false,\"error\":\"cannot read the feature file\"}\n"); return 1; }
  const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
  std::string perr;
  const Json feature = Json::Parse(text, &perr);
  if (!perr.empty()) { std::printf("%s\n", Json::MakeObject().Set("ok", false).Set("error", "invalid JSON: " + perr).Dump().c_str()); return 1; }
  const auto r = cad::Build(feature, "Part");
  Json diags = Json::MakeArray();
  for (const auto& d : r.diagnostics) diags.Push(Json::MakeObject().Set("severity", d.severity).Set("message", d.message).Set("entity", d.entity));
  Json out = Json::MakeObject().Set("ok", r.ok).Set("diagnostics", std::move(diags));
  if (r.ok) {
    out.Set("volume", r.props.volume).Set("area", r.props.area)
        .Set("bmin", Json(Json::Array{r.props.boundsMin[0], r.props.boundsMin[1], r.props.boundsMin[2]}))
        .Set("bmax", Json(Json::Array{r.props.boundsMax[0], r.props.boundsMax[1], r.props.boundsMax[2]}))
        .Set("triangles", (uint64_t)r.mesh->TriangleCount());
    for (int i = 2; i + 1 < argc; i += 2) {
      std::string err;
      const std::string flag = argv[i];
      bool ok = false;
      if (flag == "--step") ok = cad::ExportStep(feature, argv[i + 1], &err);
      else if (flag == "--drawing") { cad::DrawingInfo di; ok = cad::ExportDrawing(feature, "Part", argv[i + 1], &di, &err); }
      out.Set(flag.substr(2), ok ? Json("ok") : Json(err));
    }
  }
  std::printf("%s\n", out.Dump().c_str());
  return r.ok ? 0 : 1;
}
