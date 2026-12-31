# AGENTS.md

Vein is a Blood workspace. Read the Blood skill (`skills/blood/SKILL.md` in the Blood repository) before writing Blood.

## Commands

```sh
export PATH="$HOME/.blood/bin:$PATH"
blood check                 # type/ownership/lint checks for the workspace
blood test                  # run tests (sibling *_tests.blood files)
blood lint                  # finish gate
blood build vein.cli.main -o ./vein
```

Pin: `workspace.blood` sets `toolchain: "0.0.26"`. Do not bump it without updating CI and `docs/phase0-findings.md`.

## Layout

- One `package.blood` per package; package names are prefixed `vein.` to avoid collisions with Blood's own `pkg/*` (`verify`, `ui`, `config`).
- Workspace members: `cmd/*`, `config`, `inbound/*`, `outbound/*`, `router`, `resilience`, `verify`, `ui`, `spikes/*`.
- `ui` depends on Harmo v0.2.0 (`github:windrunner21/harmo-blood@v0.2.0`, pure `pkg/harmo`, MIT) for Blood Edition tokens/icons; keep CJK-bearing text in `ui/vein_harmo.blood` wrappers because Harmo components hardcode system font face slots (Linux uses `ui.FACE_USER`/`ui.FACE_USER + 1` for `Noto Sans CJK SC`). See `docs/ui-harmo.md`.
- Tests live in sibling `*_tests.blood` files.
- Phase 0 probes live under `spikes/`; they are throwaway validation code, not production modules.

## Rules

- Keep the five guardrails from the PRD: refinement types for config, `scope`/`race_ok` for concurrency, `verify.spec` for state machines, `std.Tape` for parsers, `needs`/`provide` + `std.sim` for weak-network tests.
- `pkg/tls` and `std.crypto` are unaudited: never couple business logic directly to `pkg/tls`; go through `outbound/transport` (`TlsTransport` / `QuicTransport`).
- Never enable `skip_cert_verify` by default; when enabled, warn in logs and UI.
- No `gh pr create`; use the Capy PR tooling.
- Do not commit secrets, real node credentials, or generated build output.
