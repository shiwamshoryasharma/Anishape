# ADR-0007: document core decisions (M2)

- Status: accepted (2026-11-30)
- Decisions:
  1. **Copy-on-execute with whole-document restore.** Every command runs against the live document; on any error the previous copy is restored, so partial edits cannot be observed. Cost is O(document) per command; acceptable for the alpha scale, to be revisited with a delta journal if documents grow.
  2. **Edit-record history.** Each undo entry stores before/after nodes and their list indexes (create/update/delete), applied in reverse for undo. Memory is bounded by entry count (200) and an estimated byte budget (32 MiB); eviction is counted.
  3. **Selection is not history.** It is service state with its own event, validated against the document and pruned on delete/undo.
  4. **Revision is monotonic.** Undo/redo/load also increase it; clients never see a revision go backwards.
  5. **Snapshots are immutable `shared_ptr<const Document>`** republished after each commit; the render thread reads the newest one and never blocks the owner. One mutex serialises commands (single owner semantic) rather than a dedicated owner thread; revisit if commands become long-running (CAD rebuilds run as jobs in M3).
  6. **Own JSON and ZIP code** (about 300 lines each, fully tested, no third-party dependency) because no dependency manager exists yet (ADR-0006). The ZIP layer writes and reads stored entries only, which removes decompression-bomb risk; a standard library with deflate replaces it when external interoperability is needed.
  7. **Gizmo drags preview in the renderer and commit once.** The renderer owns the transient preview; the commit converts world to parent-local and sends one `scene.node.transform` pinned to the revision at drag start (stale => rejected and the scene resyncs).
- Consequences: simple, testable, deterministic; not yet suitable for very large scenes; external ZIP tools can open projects (stored entries) but other writers' deflated archives are refused.
