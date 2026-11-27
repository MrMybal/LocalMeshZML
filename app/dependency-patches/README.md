# Dependency working-tree snapshots

The development machine already contained uncommitted changes in CyToolsCore and
zml_lib. LocalMeshZML was built against those sources. The patches in this folder
record the relevant pre-existing differences from the revisions in sources.lock.json.
No upstream checkout was modified by creating these snapshots.

For a source rebuild from clean pinned repositories, apply the corresponding patch
to an isolated dependency checkout with `git apply --check PATCH` followed by
`git apply PATCH`. Do not apply a patch twice to the existing working checkouts.

CyToolsCore's snapshot updates its native communication adapter for CyMCPSDK 0.7.5
and native MCP discovery. The zml_lib snapshot captures the staged BiRefNet changes
and relevant build inputs. The actual model graph hashes are in zml-probes.lock.json.
