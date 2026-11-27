# Ballast: related work and proposals (not part of PROJECT_PLAN.md)

Status: research note, 27 Nov 2026. Nothing here is a dependency or a build item until approved and merged into the plan.

## Related work (README "Related work" paragraph candidates)

| Project | What it is | How Ballast differs (narrow, defensible wording) |
|---|---|---|
| **Eclipse Ankaios** (Elektrobit; projects.eclipse.org/projects/automotive.ankaios) | Workload and container orchestration for automotive HPC software; manifests describe desired state; update, configure and roll back workloads; Podman first, other runtimes and native apps possible | Ankaios manages automotive workloads. Ballast adds target-side rollout admission and recovery decisions driven by measured deadlines of co-located protected QNX functions, on QNX Containers 1.0. Do not claim Ankaios lacks real-time awareness. |
| **COOTA** (Eclipse SDV Hackathon 2025 finalist) | "Canary Orchestrator for Over The Air": progressive rollouts with error monitoring and telemetry | Fleet-level canary on error signals; Ballast is single-ECU, deadline-gated, with recovery under supervisor failure. No QNX thread-deadline admission seen in its public material. |
| **MegaBosses** (Eclipse SDV Hackathon 2025, 3rd) | End-to-end OTA solution (Eclipse Symphony, uProtocol, Ankaios, Muto) | Covers the cloud-to-vehicle pipeline that Ballast declares out of scope (§3.2 stage 1). |
| **DLR "Update Cockpit"** / modular online updates for mixed-criticality systems | Contract-based metadata for updatable apps: interfaces, time and resource contracts; compatibility checks; runtime monitoring | Research foundation for Ballast's `functions.json` timing profiles. Cite as inspiration only. |

## Proposal awaiting review: anti-rollback release counter in CHECK

- **Idea:** each package carries a monotonic integer `release_counter`. CHECK rejects an *incoming* package whose counter is lower than the last **committed** counter (downgrade protection).
- **Must not break Ballast's own rollback:** restoring the retained last-known-good version is not an incoming package and never passes through CHECK; it is a recovery action on an already-staged version. The rule applies only to new update requests.
- **Limits:** without signature verification (an extension), this is a version-policy check, not proof of authenticity.
- **Cost if approved:** one CHECK condition, one invariant clause (BI-13), one mutant ("accept a lower counter"), one scenario row.
