# Security & Code Signing Policy (`ZuCompleluxe Lite`)

Free code signing provided by [SignPath.io](https://about.signpath.io/), certificate by [SignPath Foundation](https://signpath.org/).

## Code Signing Policy

### Scope of Signed Artifacts

Official release binaries built from [`https://gitlab.com/rizkybayuu/ZuCompleluxe-lite`](https://gitlab.com/rizkybayuu/ZuCompleluxe-lite) cover all three supported platforms:

| Platform | Signed Artifact(s) | Signing Authority / Mechanism | Certificate / Verification Details |
| :--- | :--- | :--- | :--- |
| **Windows** (x86 / x64) | `ZuCompleluxe-lite.exe` (standalone Lite patcher with 17 embedded clean-room sidecar DLLs, zero WebP) | **SignPath Foundation** (HSM Authenticode via automated GitLab CI) | Subject / Issuer: `SignPath Foundation`; helper runtime binaries embedded inside compressed `.zdll` resources are built in the same pipeline from clean-room C99 sources. |
| **Linux** (`x86_64`) | `ZuCompleluxe-lite.AppImage`, `SHA256SUMS.txt` | **Sigstore `cosign`** (keyless GitLab CI OIDC `.sigstore.json`) + **GPG2** detached signature (`.asc`) | Verified against `https://gitlab.com/rizkybayuu/ZuCompleluxe-lite` OIDC identity and `SHA256SUMS.txt`. |
| **Android** (`arm64-v8a`, `x86_64`) | `ZuCompleluxe-lite.apk` (`com.rizkybayuu.zucompleluxe.lite`) | **APK Signature Scheme v2 + v3** (v1 JAR signing disabled) | Signer DN: `CN=Rizky Bayuu, OU=ZuCompleluxe, O=ZuCompleluxe, C=ID`<br>SHA-256 Digest: `2B:00:87:AF:6A:84:59:F2:CE:94:DB:34:8B:87:3E:05:BA:10:B5:E6:AE:AD:B2:CB:5F:A9:57:D3:61:85:41:73` |

### Build Provenance

- Every signed binary is compiled exclusively from tagged commits or protected branches on automated **GitLab CI/CD** pipelines (`.gitlab-ci.yml`) directly from public source in this repository.
- Artifacts are transferred directly from GitLab CI build jobs to SignPath HSM without manual local tampering or third-party uploaders.

### Team Roles & Access Control

- **Committer, Reviewer, Approver**: Rizky Bayuu (`@rizkybayuu`)
- Repository signing tokens and release keystores are stored exclusively as **masked & protected GitLab CI/CD Variables** and never committed to source control.

### Open-Source & Clean-Room Compliance

- **License**: **GNU General Public License v3.0 (GPLv3)** with Section 7 Non-Commercial Runtime Interoperability Exception (see [`LICENSE.md`](LICENSE.md)).
- **No Proprietary Third-Party Binaries**: Neither the repository nor any signed release contains retail commercial executables, `.pak` archives, audio tracks, or proprietary SDKs.
- **No Credential Harvesting / Telemetry**: Binaries contain zero telemetry, zero advertising SDKs, and do not read external application credentials from Windows Credential Manager or system stores.
- **Privacy Policy**: This program will not transfer any information to other networked systems unless specifically requested by the user or the person installing or operating it. Optional network requests (update checks) contact only public release APIs on GitHub and GitLab.
- **Permission Justification (Android)**: `MANAGE_EXTERNAL_STORAGE` is required strictly because the user must select their own external *Zuma Deluxe* folder (`Android/data` / shared storage) so the patcher can back up `bak/Zuma.exe`, stage sidecar `.dll` modules, and patch user-owned files non-destructively. Cleartext HTTP (`usesCleartextTraffic`) is disabled (`false`), and internal `ZumaRunnerActivity` is `exported="false"`.

## Reporting a Vulnerability

Please report security issues, false-positive AV/SmartScreen/Play Protect reports, or build integrity concerns via **GitLab Confidential Issues** on [`https://gitlab.com/rizkybayuu/ZuCompleluxe-lite/-/issues`](https://gitlab.com/rizkybayuu/ZuCompleluxe-lite/-/issues) (`This issue is confidential`).
