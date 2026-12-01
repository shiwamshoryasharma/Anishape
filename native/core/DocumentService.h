// Versioned command API + transaction manager over the authoritative Document (M2). Platform-free.
// Every mutation is a typed request {requestId, projectId, expectedRevision, type, payload}; the response carries the
// committed revision, changed ids, diagnostics and a typed error. Undo/redo, drag transactions and selection live here.
#pragma once
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

#include "Document.h"

namespace anishape::core {

struct Request {
  std::string requestId;
  std::string projectId;
  int64_t expectedRevision = -1;  // required for mutating commands
  std::string type;
  Json payload;
  static bool FromJson(const Json& j, Request* out, std::string* err);
};

struct Diagnostic {
  std::string severity;  // info | warning | error
  std::string message;
  std::string entity;
};

struct Response {
  bool ok = false;
  std::string requestId;
  uint64_t revision = 0;
  std::vector<std::string> changedIds;
  std::vector<Diagnostic> diagnostics;
  std::string errorCode;  // REVISION_CONFLICT | VALIDATION_ERROR | NOT_FOUND | UNSUPPORTED | ...
  std::string errorMessage;
  Json details;
  Json result;
  Json ToJson() const;
};

struct Event {
  std::string type;  // document.changed | selection.changed
  Json data;
};

/// Result of a CAD operation supplied by the host (the document core does not link the geometry kernel).
struct CadOutcome {
  bool ok = false;
  std::shared_ptr<MeshAsset> mesh;
  Json props;  // {volume, area, boundsMin[3], boundsMax[3]} of the exact solid
  std::vector<Diagnostic> diagnostics;
};

class DocumentService {
 public:
  DocumentService();
  explicit DocumentService(Document initial);

  Response Execute(const Request& r);
  /// Parses a request JSON string and executes it; malformed input yields a VALIDATION_ERROR response.
  Response ExecuteJson(const std::string& json);

  std::shared_ptr<const Document> Snapshot() const;
  uint64_t Revision() const;
  std::vector<std::string> Selection() const;
  bool Dirty() const;
  void MarkSaved();
  void MarkSavedHash(uint64_t hash);  // saves race with edits: only the written state counts as saved
  /// Replaces the document (open / new). History and selection are cleared; the revision keeps increasing.
  void Load(Document d, bool markSaved = true);

  size_t UndoDepth() const;
  size_t RedoDepth() const;
  bool InTransaction() const;

  std::function<void(const Event&)> onEvent;  // invoked after the lock is released
  // CAD hooks (set by hosts that link OpenCascade): build a feature into a mesh, export STEP, import STEP.
  std::function<CadOutcome(const Json& feature, const std::string& name)> cadBuild;
  std::function<bool(const Json& feature, const std::string& path, std::string* err)> cadExportStep;
  std::function<bool(const Json& feature, const std::string& title, const std::string& path, Json* info, std::string* err)> cadExportDrawing;
  std::function<CadOutcome(const std::string& path)> cadImportStep;
  /// Validates an encoded picture (PNG, JPEG, BMP, ...) and reports its size; installed by the host (Windows Imaging Component), so the core stays platform-free.
  std::function<bool(const std::vector<uint8_t>& bytes, uint32_t* width, uint32_t* height, std::string* err)> imageProbe;
  size_t maxUndoEntries = 200;
  size_t maxUndoBytes = 32u << 20;

 private:
  struct Edit {
    std::string id;
    std::optional<Node> before, after;
    int indexBefore = -1, indexAfter = -1;
  };
  struct Entry {
    std::string label;
    std::vector<Edit> edits;
    std::optional<Meta> metaBefore, metaAfter;
    size_t Bytes() const { return sizeof(Entry) + edits.size() * (2 * sizeof(Node) + 160); }
  };
  struct Ctx;  // per-command working state

  Response Fail(const Request& r, const char* code, std::string msg, Json details = {}) const;
  bool Dispatch(const Request& r, Ctx& c, Response& out);
  void Apply(const Entry& e, bool forward, std::vector<std::string>* changed);
  void PushHistory(Entry e);
  void Publish();
  void TrimHistory();

  mutable std::mutex mu_;
  Document doc_;
  uint64_t revision_ = 1;
  uint64_t savedHash_ = 0;
  std::vector<std::string> selection_;
  std::deque<Entry> undo_, redo_;
  std::optional<Entry> open_;  // explicit transaction (drag preview)
  std::shared_ptr<const Document> snapshot_;
  uint64_t evicted_ = 0;
};

}  // namespace anishape::core
