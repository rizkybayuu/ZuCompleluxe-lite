# Digital Signing, Verification & OS Trust Guide (`ZuCompleluxe Lite`)

Guide for configuring automated **GitLab CI/CD** / **GitHub Actions** signing and verifying **ZuCompleluxe Lite** (`https://github.com/rizkybayuu/ZuCompleluxe-lite` | `https://gitlab.com/rizkybayuu/ZuCompleluxe-lite`) across all five supported operating systems (**Windows**, **Linux**, **Android**, **macOS**, and **iOS / iPadOS**).

---

## 1. Release CI/CD Variables (`Settings -> CI/CD -> Variables`)

Configure the following variables on `https://gitlab.com/rizkybayuu/ZuCompleluxe-lite/-/settings/ci_cd`:

| Variable | Flags | Required For | Value / How to Generate |
| :--- | :--- | :--- | :--- |
| `SIGNPATH_ORGANIZATION_ID` | Masked | Windows Authenticode | Organization GUID from `app.signpath.io` after approval |
| `SIGNPATH_API_TOKEN` | Masked + Protected | Windows Authenticode | Submitter CI API token from SignPath |
| `ANDROID_KEYSTORE_B64` | Masked + Protected | Android APK CI build | `base64 -w0 <path/to/release.keystore>` |
| `ANDROID_KEY_ALIAS` | Masked | Android APK CI build | Release keystore alias |
| `ANDROID_KEY_PASS` | Masked + Protected | Android APK CI build | Release keystore password |
| `ANDROID_PREBUILT_BUNDLE_URL` | Plain | Android APK CI build | HTTPS tarball URL containing `arm64-v8a/` & `x86_64/` prebuilt `.so` libs + headers |
| `GPG_PRIVATE_KEY` | Masked + Protected | Detached `.asc` signatures | `gpg --export-secret-keys --armor <KEY_ID> \| base64 -w0` |
| `GPG_KEY_ID` | Plain | Detached `.asc` signatures | `6CC86944895CFB3EFF3BE21553A09B141189CCAA` |

*(Note: Sigstore `cosign` keyless signing for Linux uses GitLab's built-in `SIGSTORE_ID_TOKEN` OIDC integration and requires zero secret variables.)*

---

## 2. Windows Trust (`SignPath Foundation` + Microsoft WDSI)

> [!NOTE]
> **Current Status:** SignPath Foundation application is **planned / pending re-application and is NOT yet active** (deferred pending broader public community visibility/adoption). Meanwhile, Windows release packages are authenticated via **`SHA256SUMS.txt`** and **GPG2 detached signatures (`.asc`, `KEYS.asc`, fingerprint `6CC86944895CFB3EFF3BE21553A09B141189CCAA`)**.

### Step A -- Apply to SignPath Foundation (Free Official Authenticode)
1. Apply at **SignPath Foundation**: <https://signpath.org/> (sign in or link with your **GitLab.com** / **GitHub** account).
2. Verify prerequisites already in place:
   - OSI license: [`LICENSE.md`](../LICENSE.md) (GPLv3)
   - Code Signing Policy & attribution: [`SECURITY.md`](../SECURITY.md) & [`README.md`](../README.md)
   - Automated build pipeline (`project_slug: zucompleluxe-lite`, `signing_policy_slug: release-signing`).
3. Once approved, set `SIGNPATH_ORGANIZATION_ID` and `SIGNPATH_API_TOKEN` in CI Variables so release pipelines output signed `ZuCompleluxe-lite.exe`.

### Step B -- Clear Microsoft Defender Heuristics (WDSI)
Submit release binaries at **Microsoft Security Intelligence**: <https://www.microsoft.com/en-us/wdsi/filesubmission>
- Select **Software Developer** -> **Incorrectly detected as malware/PUA**.
- Suggested description:
  ```text
  ZuCompleluxe Lite (https://github.com/rizkybayuu/ZuCompleluxe-lite) is an open-source GPLv3 lightweight compatibility/resolution patcher and sidecar loader written in C99 (zero libwebp). It modifies only user-selected local game files non-destructively (creating bak/ backups). No telemetry, no credential access, no networking beyond optional user-triggered update checks. SignPath Foundation Authenticode signing is planned / pending re-application.
  ```

---

## 3. Android Trust (Developer Verification + Play Protect Appeal)

### Keystore Identity
- **Package Name(s)**: `com.rizkybayuu.zucompleluxe.lite`
- **Signing Scheme**: APK Signature Scheme v2 + v3 (`v1` JAR disabled)
- **Signer DN**: `CN=Rizky Bayuu, OU=ZuCompleluxe, O=ZuCompleluxe, C=ID`
- **SHA-256 Certificate Digest**:
  `2B:00:87:AF:6A:84:59:F2:CE:94:DB:34:8B:87:3E:05:BA:10:B5:E6:AE:AD:B2:CB:5F:A9:57:D3:61:85:41:73`

### Step A -- Android Developer Verification & Play Protect Appeal
Register the package ID(s) and SHA-256 digest at <https://developer.android.com/developer-verification>, and submit appeals if flagged at <https://support.google.com/googleplay/android-developer/contact/protectappeals>:
- **Public Source URL**: `https://github.com/rizkybayuu/ZuCompleluxe-lite`
- **Appeal Summary**:
  ```text
  ZuCompleluxe Lite is a free, open-source (GPLv3) lightweight game compatibility patcher and native runtime launcher (https://github.com/rizkybayuu/ZuCompleluxe-lite). Unified single-APK architecture (0 nested APKs, 0 REQUEST_INSTALL_PACKAGES, zero libwebp). MANAGE_EXTERNAL_STORAGE is used strictly so users can select and patch their own external Zuma Deluxe folder non-destructively. usesCleartextTraffic=false, allowBackup=false, ZumaRunnerActivity exported=false. Signed with APK Signature Scheme v2+v3.
  ```

### Step B -- Local ADB Testing
```bash
adb devices -l
adb -s <device-serial> install -r compat/android/build/ZuCompleluxe-lite.apk
```

---

## 4. Linux Trust (`SHA256SUMS`, GPG2 & Sigstore `cosign`)

- **GPG Signing Key Fingerprint**: `6CC86944895CFB3EFF3BE21553A09B141189CCAA`
- Verify downloaded releases offline:
  ```bash
  gpg --import KEYS.asc
  sha256sum -c SHA256SUMS.txt
  gpg --verify SHA256SUMS.txt.asc SHA256SUMS.txt
  cosign verify-blob \
    --bundle ZuCompleluxe-lite.AppImage.sigstore.json \
    --certificate-oidc-issuer https://gitlab.com \
    --certificate-identity-regexp "^https://gitlab\.com/rizkybayuu/ZuCompleluxe-lite//" \
    ZuCompleluxe-lite.AppImage
  ```
- Local signing helper: `bash compat/linux/sign_linux_artifacts.sh compat/linux/build`

---

## 5. macOS Trust (`ZuCompleluxe-lite.app` & Ad-hoc Signing)

Official macOS bundles (`OS X 10.9+` Intel `x86_64` / `macOS 11.0+` Apple Silicon `arm64`) are ad-hoc signed (`codesign --force --deep --sign -`, not Apple Developer ID notarized) and accompanied by `SHA256SUMS.txt` + GPG2 `.asc`.

```bash
codesign --verify --deep --strict ZuCompleluxe-lite.app
xattr -dr com.apple.quarantine ZuCompleluxe-lite.app
```

---

## 6. iOS & iPadOS Trust (`ZuCompleluxe-lite-v0.9.3-ios-arm64-64bit.ipa`)

Official `arm64` `.ipa` archives (`MinimumOSVersion 13.0`) are shipped unsigned for user sideloading via **AltStore**, **SideStore**, **Sideloadly**, **TrollStore**, or **Xcode**, and verified via `SHA256SUMS.txt` + GPG2 `.asc` (`6CC86944895CFB3EFF3BE21553A09B141189CCAA`).

```bash
gpg --verify SHA256SUMS.txt.asc SHA256SUMS.txt
unzip -l ZuCompleluxe-lite-v0.9.3-ios-arm64-64bit.ipa
```
