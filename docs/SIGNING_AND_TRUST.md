# Digital Signing, Verification & OS Trust Guide (`ZuCompleluxe Lite`)

Guide for configuring automated **GitLab CI/CD** signing and submitting **ZuCompleluxe Lite** (`https://gitlab.com/rizkybayuu/ZuCompleluxe-lite`) to official Windows, Android, and Linux trust portals without GitHub.

---

## 1. GitLab CI/CD Variables (`Settings -> CI/CD -> Variables`)

Configure the following variables on [`https://gitlab.com/rizkybayuu/ZuCompleluxe-lite/-/settings/ci_cd`](https://gitlab.com/rizkybayuu/ZuCompleluxe-lite/-/settings/ci_cd):

| Variable | Flags | Required For | Value / How to Generate |
| :--- | :--- | :--- | :--- |
| `SIGNPATH_ORGANIZATION_ID` | Masked | Windows Authenticode | Organization GUID from `app.signpath.io` after approval |
| `SIGNPATH_API_TOKEN` | Masked + Protected | Windows Authenticode | Submitter CI API token from SignPath |
| `ANDROID_KEYSTORE_B64` | Masked + Protected | Android APK CI build | `base64 -w0 /run/media/rizkybayuu_/RizkybySSD/.android-cross/zucompleluxe-release.keystore` |
| `ANDROID_KEY_ALIAS` | Masked | Android APK CI build | `zucompleluxe` |
| `ANDROID_KEY_PASS` | Masked + Protected | Android APK CI build | Release keystore password |
| `ANDROID_PREBUILT_BUNDLE_URL` | Plain | Android APK CI build | HTTPS tarball URL containing `arm64-v8a/` & `x86_64/` prebuilt `.so` libs + headers |
| `GPG_PRIVATE_KEY` | Masked + Protected | Linux `.asc` signatures | `gpg --export-secret-keys --armor <KEY_ID> \| base64 -w0` |
| `GPG_KEY_ID` | Plain | Linux `.asc` signatures | 16-char or 40-char GPG key fingerprint |

*(Note: Sigstore `cosign` keyless signing for Linux uses GitLab's built-in `SIGSTORE_ID_TOKEN` OIDC integration and requires zero secret variables.)*

---

## 2. Windows Trust (`SignPath Foundation` + Microsoft WDSI)

### Step A — Apply to SignPath Foundation (\$0 Official Authenticode)
1. Apply at **SignPath Foundation**: <https://signpath.org/> (sign in or link with your **GitLab.com** account).
2. **Start with `https://gitlab.com/rizkybayuu/ZuCompleluxe-lite`**: Lite excludes WebP/transition media assets and has the smallest, cleanest review footprint.
3. Verify prerequisites already in place:
   - OSI license: [`LICENSE.md`](../LICENSE.md) (GPLv3)
   - Code Signing Policy & attribution: [`SECURITY.md`](../SECURITY.md) & [`README.md`](../README.md)
   - Automated build pipeline: [`.gitlab-ci.yml`](../.gitlab-ci.yml) (`gitlab.com/signpath/components/submit-signing-request@1.0.0`, `project_slug: zucompleluxe-lite`, `signing_policy_slug: release-signing`).
4. Once approved, set `SIGNPATH_ORGANIZATION_ID` and `SIGNPATH_API_TOKEN` in GitLab CI Variables -> tag/run pipeline -> `sign_windows_signpath` outputs signed `dist/windows-signed/ZuCompleluxe-lite.exe`.

### Step B — Clear Microsoft Defender Heuristics (\$0 WDSI)
Submit every signed release `.exe` at **Microsoft Security Intelligence**: <https://www.microsoft.com/en-us/wdsi/filesubmission>
- Select **Software Developer** -> **Incorrectly detected as malware/PUA**.
- Suggested description:
  ```text
  ZuCompleluxe Lite (https://gitlab.com/rizkybayuu/ZuCompleluxe-lite) is an open-source GPLv3 compatibility/resolution patcher and sidecar loader written in C99. It modifies only user-selected local game files non-destructively (creating bak/ backups) to add widescreen support and engine bug fixes. No telemetry, no credential access, no networking beyond optional user-triggered update checks. Built reproducibly from public source on GitLab CI and Authenticode-signed via SignPath Foundation.
  ```

---

## 3. Android Trust (Developer Verification + Play Protect Appeal)

### Keystore Identity
- **Package Name**: `com.rizkybayuu.zucompleluxe.lite`
- **Signing Scheme**: APK Signature Scheme v2 + v3 (`v1` JAR disabled)
- **Signer DN**: `CN=Rizky Bayuu, OU=ZuCompleluxe, O=ZuCompleluxe, C=ID`
- **SHA-256 Certificate Digest**:
  `2B:00:87:AF:6A:84:59:F2:CE:94:DB:34:8B:87:3E:05:BA:10:B5:E6:AE:AD:B2:CB:5F:A9:57:D3:61:85:41:73`

### Step A — Android Developer Verification
Register `com.rizkybayuu.zucompleluxe.lite` and the SHA-256 certificate digest at <https://developer.android.com/developer-verification>:
- **Limited Distribution Account (\$0, no government ID)**: Registers your package name & SHA-256 digest for personal/small-group sideloading (capped at ~20 devices by Google policy).
- **Full Distribution Account / Google Play Console (US\$25 one-time + ID verification)**: Required by Google for unlimited public sideloading in Indonesia following the September 2026 rollout.
- **Alternative 100% Free Public Store**: Submit to **F-Droid / IzzyOnDroid** (supports GitLab public repositories directly; builds & signs FOSS releases from source).

### Step B — Google Play Protect Appeal (\$0)
Submit `ZuCompleluxe-lite.apk` at <https://support.google.com/googleplay/android-developer/contact/protectappeals>:
- **Package Name**: `com.rizkybayuu.zucompleluxe.lite`
- **Public Source URL**: `https://gitlab.com/rizkybayuu/ZuCompleluxe-lite`
- **Ready-to-Copy Appeal Explanation**:
  ```text
  ZuCompleluxe Lite is a free, open-source (GPLv3) game compatibility patcher and native runtime launcher (https://gitlab.com/rizkybayuu/ZuCompleluxe-lite).
  1. Single-APK architecture: All native libraries (arm64-v8a / x86_64) are bundled directly inside lib/<abi>/; the APK contains NO nested APK files and does NOT request REQUEST_INSTALL_PACKAGES.
  2. Why MANAGE_EXTERNAL_STORAGE is declared: Users must point the app to their existing external game folder (containing user-owned desktop Zuma.exe and asset files) so the app can create backups (bak/), patch configuration, and load game resources from that folder. Legacy READ/WRITE_EXTERNAL_STORAGE are capped at maxSdkVersion="29".
  3. Why assets/modules/*.dll exist: They are clean-room 32-bit x86 compatibility plugins compiled from C99 source in our public repository and executed inside an in-process ARM64/x86_64 AOT user-space translation sandbox (libzumarunner.so) exclusively for local game compatibility.
  4. Hardened manifest: usesCleartextTraffic="false", allowBackup="false", internal ZumaRunnerActivity exported="false". Signed with APK Signature Scheme v2+v3.
  ```

### Step C — Enable USB Debugging (`udev`) on Void Linux for Live ADB Testing
Before testing Play Protect via ADB on device `3e2f8cfc` (`18d1:4ee7`), add a standard USB permission rule once:
```bash
echo 'SUBSYSTEM=="usb", ATTR{idVendor}=="18d1", MODE="0666", GROUP="plugdev"' | sudo tee /etc/udev/rules.d/51-android.rules
sudo udevadm control --reload-rules && sudo udevadm trigger
```
Unplug/replug the phone, accept **Allow USB debugging**, then test:
```bash
adb devices -l
adb -s 3e2f8cfc install -r compat/android/build/ZuCompleluxe-lite.apk
```

---

## 4. Linux Trust (`SHA256SUMS`, GPG2 & Sigstore `cosign`)

1. Run local signing & verification on built AppImages:
   ```bash
   bash compat/linux/sign_linux_artifacts.sh compat/linux/build
   ```
2. Optional: create a release GPG key (`gpg --full-generate-key`), publish its public armor (`gpg --export --armor <KEY_ID> > KEYS.asc`), and store `GPG_PRIVATE_KEY` + `GPG_KEY_ID` in GitLab CI Variables.
3. End-user verification of CI-signed Linux releases:
   ```bash
   sha256sum -c SHA256SUMS.txt
   gpg --verify SHA256SUMS.txt.asc SHA256SUMS.txt
   cosign verify-blob \
     --bundle ZuCompleluxe-lite.AppImage.sigstore.json \
     --certificate-oidc-issuer https://gitlab.com \
     --certificate-identity-regexp "^https://gitlab\.com/rizkybayuu/ZuCompleluxe-lite//" \
     ZuCompleluxe-lite.AppImage
   ```
4. Optional \$0 Linux software store: publish a Flatpak manifest on **Flathub** (`https://flathub.org/`) pointing directly to the public GitLab repo.
