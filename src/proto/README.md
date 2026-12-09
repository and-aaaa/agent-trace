# src/proto/

| Path | Origin |
|---|---|
| `agenttrace/v1/daemon.proto` | CON-daemon-api v1 schema, **reconstructed** from the excerpt in `PRD.md` (the original file was not supplied). Wire compatibility with the original: unverified. See `DECISION.md` DEC-003, DEC-004. |
| `google/rpc/status.proto`, `google/rpc/error_details.proto` | Unmodified copies from googleapis, see below. |

## Third-party files: googleapis

- Repository: https://github.com/googleapis/googleapis
- Commit: `c31bac38215dc34b131713523d34a96299a1baff` (HEAD of the default branch on 2026-12-09)
- Files, copied byte for byte from `https://raw.githubusercontent.com/googleapis/googleapis/<commit>/<path>`:

| File | SHA-256 |
|---|---|
| `google/rpc/status.proto` | `f5bfd262e6705c7ae73f32e0ad8ee20ce8c0a2578df8c4f76ebf76b572f295ed` |
| `google/rpc/error_details.proto` | `5c18d42e6924f447622534b4b7cdb8b53c0606c8ce729b912ee5edf88d1c5520` |
| `google/LICENSE` (the repository's `LICENSE`) | `c71d239df91726fc519c6eb72d318ec65820627232b2f796219e87dcf35d0ab4` |

- License: Apache License 2.0, full text in `google/LICENSE`. Each file keeps its
  original copyright header ("Copyright 2026 Google LLC" / Apache-2.0 notice).
  The googleapis repository has no NOTICE file at that commit, so there is no
  NOTICE text to carry over.
- Not modified. Their `go_package`, `java_*` and `objc_class_prefix` options
  are kept as they are.
- They import `google/protobuf/any.proto` and `google/protobuf/duration.proto`,
  which come with protoc (`/usr/include` from Ubuntu's `libprotobuf-dev`).

To check the copies: `curl -fsSL https://raw.githubusercontent.com/googleapis/googleapis/c31bac38215dc34b131713523d34a96299a1baff/google/rpc/status.proto | sha256sum`.
