# config/manifests: update manifest templates (A10)

Templates of the plan §3.4 update manifest for the `telematics-agent` 1.5.x candidates. Field names follow the §3.4
example exactly (they are `[ASSUMPTION]` names in the plan). `placement.cpu_affinity` is a **list of CPU numbers**,
never a mask (§3.4, §511); the adapter converts it (`[1]` → `0x2`, `[3]` → `0x8`, the masks of the A9 test configs).

| Template | to | image_ref | cpu_affinity | mask |
|---|---|---|---|---|
| `telematics-1.5.0.json` | 1.5.0 | `local/telematics-agent-150:1.5.0` | `[3]` | `0x8` |
| `telematics-1.5.0-rc2.steering.json` | 1.5.0-rc2 | `local/telematics-agent-150rc2:1.5.0-rc2` | `[1]` | `0x2` |
| `telematics-1.5.0-rc2.comfort.json` | 1.5.0-rc2 | `local/telematics-agent-150rc2:1.5.0-rc2` | `[3]` | `0x8` |
| `telematics-1.5.0-rc3.steering.json` | 1.5.0-rc3 | `local/telematics-agent-150rc3:1.5.0-rc3` | `[1]` | `0x2` |
| `telematics-1.5.0-rc3.comfort.json` | 1.5.0-rc3 | `local/telematics-agent-150rc3:1.5.0-rc3` | `[3]` | `0x8` |

All: `version.from` 1.4.0, `requires.running_version` 1.4.0, `vehicle_mode` `["PARKED", "DRIVE"]` (§3.4: 1.5.x is a
hot-updatable service; for the rc templates this is `[ASSUMPTION]`, same update class), `priority_cap` 60,
`run_as_user`/`run_as_group` 10, `target` and `policy` as in the §3.4 example.

Deviations from the §3.4 example, all deliberate:
- `readiness.port` is **18080**, the port the agent listens on (A9 test configs, `scripts/lib/candidate-configs.py`
  `PORT`); the example shows 8080.
- `service` is `telematics-agent` and `image_ref` uses the A9 image names `local/telematics-agent-<variant>:<version>`
  (P-A9-2, accepted deviation); the example shows `telemetry`.

## Placeholders

`package.file` = `@PACKAGE_FILE@` and `package.sha256` = `@PACKAGE_SHA256@` in every committed template. The image
archives under `build/images/` are not reproducible (`docker save` timestamps), so a committed digest would go stale on
any rebuild. `scripts/make-manifests.sh` fills both fields from the archive pinned in `workloads/images.lock.json`
(refusing if the archive's sha256 differs from the lock) into the ignored `build/a10/manifests/`. Generated manifests
are never committed.

Checks: `python3 scripts/lib/manifest_check.py check config/manifests/*.json`; tests `tests/scripts/test_manifests.py`.
rc4, rc5, the tampered archive and `telematics-2.0.0.parked` belong to A11.
