# Shared models with CyModelHub (Core 0.14.0)

CyToolsCore embeds the **MIT C++ client**, pinned to CyModelHub
`3c69e5fd0b87d1e4640a6147d0120ff8c0d6a32e`:
[source and integration guide](https://github.com/MrMybal/CyModelHub/blob/main/docs/INTEGRATION.md).
The GPL-3.0-only service is an **optional external application**, not linked or bundled
with Core. Its own licence and the licences of model weights remain applicable.
The bundled client and provenance hashes are in `Native/vendor/CyModelHub/`;
preserve `LICENCES/CyModelHub-Client-*.txt` when redistributing Core.

## Architecture and lifetime

`cytools_core.model_hub.ModelHubClient` is a thin C ABI binding to
`cytools::ModelHub`, which uses `CyModelHub::Client`. No Python HTTP implementation,
model engine, GUI or service starts on import or client construction. A first explicit
request discovers/connects to the service and can start it if `start_service=True`.
Use `False` for a passive connection. Close the client after the Tool runtime stops;
this does **not** stop the shared service or cancel other applications' downloads.

Use the **default per-user Hub directory** in production so applications share the same
catalogue. `data_directory` and `service_executable` overrides are trusted host settings
for development/isolated tests, not AI operation parameters. Do not place Hub data in a
Tool job, temporary directory or per-Tool private installation.

The Hub owns persistent installations, coordination and verification; the Tool owns
model-engine compatibility, loading, GPU/CPU choice, licences and optional archive extraction.
`DownloadManager` remains available for non-model assets and explicit private installs.
It is not a substitute for the Hub's shared model store.

## Automatic registration at application startup

Connect the application's **real local model detector** when configuring the Core:

```python
def detect_local_models():
    # Read the Tool's existing installed-model catalogue/receipts and check actual paths.
    # A complete package describes shards, config/tokenizer files and expected hashes.
    return [
        {"root": str(installed_model_directory), "package": complete_model_package},
        {"path": str(other_detected_gguf_file)}
    ]

hub = register_model_hub(runtime, local_models=detect_local_models)
runtime.start()  # starts detection + Hub synchronization in a background thread
```

The callback is called at **application startup**, not at Core import or construction.
Start the runtime during application startup, even when no generation has been requested.
Existing applications must connect their detector when they are migrated; Core cannot infer
their private model layouts. A fixed list of detected records may be supplied instead.
The portable record contract is `schemas/model-discovery.schema.json`. Only persistent
absolute paths qualify; current task workspaces and conflicting declarations are rejected.
From 0.14.1, add `"verify": "hashes"` to a path-only record when the Tool needs to
reuse independently installed weight files by their published SHA-256. The Hub verifies
the file once and rechecks its recorded file statistics on future launches.

Core reads the Hub catalogue and compares **canonical local paths**. It registers missing
complete models in place, and skips unchanged packages whose recorded hashes are still
valid. Changed declarations or stale validation are refreshed. Recognized path-only files
or folders use Hub's metadata detector and retain their catalogue ID when refreshed. A file
being catalogued does not prove that it is complete or verified: its `state`/`integrity`
remain authoritative. Give full package records for models needing exact readiness checks.
Hash freshness uses Hub's recorded file statistics; use explicit `verify` for a full re-read.

Two actual copies at different paths are both catalogued, allowing a later duplicate-cleanup
proposal. They are not collapsed into one path or copied elsewhere. Concurrent applications
registering the same path share Hub work and keep one entry. No automatic download, move,
deletion or inference runs during synchronization.

The application stays usable when Hub is unavailable. The background service reports
`Unavailable`/`pending`, retries every 30 seconds by default, and stops cooperatively when
the runtime closes. Other detected-model failures are reported individually as
`CompletedWithErrors`; corrupt/incomplete weights are never silently announced ready.
`hub.local_models.snapshot()` reads status; `.start()` requests a new pass, joining an
existing pass if active. A fresh pass calls the detector again, for example after a private
download. The client also exposes blocking `sync_local_models(records)` for an existing
discovery workflow. It returns counts and per-model results, not copies of weights.

Configured runtimes expose **`model_hub_sync`** (rescan the configured detector) and
**`model_hub_sync_status`** to CLI/MCP/standalone, with no arbitrary path/detector arguments.
These operations require `filesystemExternal`. Cancelling a caller waiting for synchronization
does not cancel the application's shared startup service. On runtime shutdown the service
detaches its active Hub ticket, never force-cancels other clients. A detector ignoring shutdown
causes `Busy`; the runtime retains ownership until it actually stops.

## Resolve before downloading or loading

```python
from cytools_core.model_hub import ModelHubClient

requirement = {
    "repository": "org/model", "revision": "IMMUTABLE_SOURCE_COMMIT",
    "format": "gguf", "quantization": "Q4_K_M", "integrity": "hashes",
    "file": "model-Q4_K_M.gguf", "sha256": "EXPECTED_SHA256_FROM_TRUSTED_CATALOG"
}
with ModelHubClient() as hub:
    result = hub.check(requirement)
    if result["status"] == "ready":
        engine_path = hub.resolve_path(requirement)  # Path, not a copy
        # Pass engine_path to the Tool's compatible loader.
```

Use strict `check`, never fuzzy name lookup for automatic reuse. Statuses are `ready`,
`absent`, `installing`, `incomplete`, `invalid`, `unverified`, `incompatible`, `ambiguous`.
`resolve_path` returns an absolute file/folder only for `ready`; otherwise `ModelNotReady`
contains the verdict. An unknown status fails closed. An unavailable service raises
`ServiceUnavailable`, **not** `absent`: show the connection/install choice, do not silently
download another copy. Likewise, do not download a replacement on ambiguous/invalid results.

`sizes` (default) requires size evidence; `hashes` requires recorded SHA-256 checks.
Cheap `check` reads metadata, not weight contents; `verify` explicitly reads them again:
`hub.wait(hub.verify(model_id))`. Files changed after checking must be revalidated.
Presence and a matching display name alone do not prove readiness or compatibility.

## Complete models and existing installations

The portable contract is `cytools_core/schemas/model-hub.schema.json`.
`contract("package")` and `contract("requirement")` return reusable schemas.
Describe **every required file**, expected size and preferably SHA-256. A package includes
`identity` (name/repository/revision/variant), `provenance`, `classification`, `entry`,
`files`, and optional dependency references. `entry=""` means the engine opens the folder.
Dependency references are metadata; the Hub does not automatically install those dependencies.

```python
package = {
    "identity": {"name": "Model", "repository": "org/model", "revision": "commit"},
    "classification": {"format": "safetensors", "modality": "text"},
    "entry": "", "files": [
        {"path": "config.json", "size": 123, "sha256": "EXPECTED_CONFIG_HASH"},
        {"path": "model.safetensors", "size": 456, "sha256": "EXPECTED_WEIGHT_HASH"}
    ]
}
# model_root is an existing persistent directory inside a Hub-registered location.
installation = hub.register_model(model_root, package, idempotency_key="stable-request-123")
model = hub.wait(installation)["model"]
```

Registration is in place: **no copy, move or deletion**. `add_location(absolute_path)` is an
explicit trusted configuration action; the AI extension does not expose location management.
`wait` rejects registration/verification outcomes whose model is incomplete or invalid, even
if the Hub job itself finished. Tools must preserve this check when implementing custom waits.

`.fermion` is supported through the Hub's real container/layout validation: a complete folder
has `model.fermion`, `config.json`, `packed_manifest.json`; the loader receives the folder.
Known Parakeet record kinds/lengths and manifest/config agreement are checked. Unknown Fermion
variants have more limited structural checks: do not claim engine compatibility from detection.
`.fsq` and `.bps.tar.zst` are not unpacked by Hub; the Tool securely extracts into persistent
storage, describes the resulting files, and registers the folder. No weights are loaded by Core.

## Shared downloads, idempotence and cancellation

After the application's licence/access UI has authorised the download:

```python
request = {"repository": "org/model", "revision": "commit", "file": "model.gguf",
           "sha256": "EXPECTED_HASH", "idempotencyKey": "persisted-install-request-123"}
installation = hub.install(request, provider_token=trusted_credential_or_none)
model = hub.wait(installation, cancellation=job_context.cancellation)["model"]
```

No explicit destination uses Hub's managed shared store. A destination must be persistent and
Hub-registered. If the artifact already exists elsewhere, respect the **actual returned path**
and `destinationHonored`; do not copy it back into the Tool's private models folder.
The native client generates a key if absent and retains it across its safe retries; the reply
contains it. Persist a key in the application's install state to resume a logical request across
application restarts. Same key/different arguments fails with `IdempotencyConflict`.

Concurrent requests for one artifact share a job and receive individual tickets.
`leave(installation)` detaches only that requester; cancellation occurs only when the last
ticket leaves. `wait` detaches on timeout, exception or cancellation. Hub keeps reservations
until its workers really stop. Core reserves only its own client-handler resources; the Hub
worker is external and may continue for other clients after this Tool's job has ended.
Never force-cancel an external shared job or stop the service on Tool shutdown.

`ProviderAccessRequired`, hash/size errors and network errors remain distinct. For gated models,
show the **official model page**, licence acceptance steps and local login/credential instructions.
Acknowledging a Tool dialog does not accept a Hugging Face gate for the user. Obtain credentials
from trusted local settings/environment, never AI job JSON, logs, save files or output.
Do not put credentials in URLs. Shared service credentials remain private to its native client.

## Opt-in operations for MCP, CLI and standalone

Call before `Runtime.start()`:

```python
from cytools_core.model_hub import register_model_hub
hub = register_model_hub(runtime, authorize_install=check_model_licence_and_access,
                         credential_provider=read_private_provider_credential,
                         local_models=detect_local_models)
```

This registers `model_hub_status/list/check/register/verify`, and `model_hub_install` when
`authorize_install` is supplied. The authorisation callback must raise or return False to refuse. Credentials
are private callbacks, not exposed options. All clients use the same operation descriptors
and native communication stack. Existing Free/Protected profiles and permissions still apply.
Shared results are object references, **not** task-owned `File` outputs. Do not call
`JobContext.import_input` on weights, export them as job artifacts, or let `FinishTask` remove them.
The extension rejects registration/destination/lookup under the current runtime's `Workspaces`.
For other temporary roots, add them to the client's `temporary_roots` host configuration.

Expose equivalent controls in the Tool's installation/models UI: Hub connection status, strict
resolution, use the installed path, verify, explicit shared/private choice, gated-model help,
installation progress/errors and detach/cancel. Persist model **references**, never weights or
tokens in generation JSON. Adapt the actual engine loader and installed-model detection; merely
updating Core does not replace existing private-path/receipt logic in already delivered Tools.

## Propose cleanup of a local duplicate

Use `model_cleanup.plan_duplicate_cleanup(hub, local_path, shared_requirement, owned_root=...)`.
Select the retained shared model by ID, require `hashes`, and compare every local/shared file
again by SHA-256. The proposal shows both paths and `reclaimableBytes`. This explicit check
reads large files and belongs in a background UI job. A catalogue fingerprint, equal sizes or
similar names are **not** proof. Extra local files, mismatches, local links, temporary paths,
unowned directories and the same/overlapping installation block cleanup.

The standalone UI offers **Use shared model and remove local copy** / **Utiliser le modèle
partagé et supprimer la copie locale**, with a clear confirmation and a Keep option.
No automatic cleanup after lookup/install and no public MCP deletion operation.
`confirm_duplicate_cleanup` requires the trusted `owned_root`, explicit confirmation and host
callbacks: `is_in_use`, `switch_reference`, `remove_local`. Hold the model lifecycle lock,
unload/check users of the local copy, revalidate the complete proof, persist the shared reference
first, then move only the local copy to the platform's trash/recycle bin. Core delegates this
platform UI operation to the host. It never deletes Hub/shared/cache/provider-managed files.
Space is actually recovered when the OS trash is emptied; the displayed size is potential.

## Build and verification

`python scripts/build_native.py` builds the bundled client with Core. No Hub checkout or network
is required for the client; `scripts/sync_modelhub_client.py --source PATH` updates the allowlisted
MIT source snapshot at the pinned revision. Provenance hashes and notices must stay in sync.
`Examples/model_hub_tool.py` demonstrates real CLI/MCP integration;
`Examples/ModelHubClient` demonstrates native C++ lookup with no Python.

The integration was tested on Windows x64: Hub's seven CTest suites and 186 Core tests
using the real service, synthetic complete models and a local HTTP source, including shared
installation, idempotence, restricted-provider access and task/duplicate cleanup behaviour.
Linux/macOS code paths exist upstream but were not built here. Real gated remote downloads,
GPU inference and each existing Tool's loader require product-specific validation during migration.
