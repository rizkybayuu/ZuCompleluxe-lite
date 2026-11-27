#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
TARGET_DIR="${1:-$SCRIPT_DIR/build}"

if [ ! -d "$TARGET_DIR" ]; then
    echo "[ERROR] Target artifact directory does not exist: $TARGET_DIR" >&2
    exit 1
fi

cd "$TARGET_DIR"

mapfile -t ARTIFACTS < <(find . -maxdepth 1 -type f \( -name "*.AppImage" -o -name "*.tar.gz" \) | sed 's|^\./||' | LC_ALL=C sort)
if [ "${#ARTIFACTS[@]}" -eq 0 ]; then
    echo "[ERROR] No .AppImage or .tar.gz artifacts found in $TARGET_DIR" >&2
    exit 1
fi

echo "=== [LINUX SIGN] Generating & verifying SHA256SUMS.txt ==="
sha256sum "${ARTIFACTS[@]}" > SHA256SUMS.txt
sha256sum -c SHA256SUMS.txt

SIGN_TARGETS=("${ARTIFACTS[@]}" "SHA256SUMS.txt")

if command -v gpg >/dev/null 2>&1; then
    GPG_KEY="${GPG_KEY_ID:-}"
    if [ -z "$GPG_KEY" ]; then
        GPG_KEY="$(gpg --list-secret-keys --with-colons 2>/dev/null | awk -F: '/^sec:/ { print $5; exit }' || true)"
    fi

    if [ -n "$GPG_KEY" ] && gpg --list-secret-keys "$GPG_KEY" >/dev/null 2>&1; then
        echo "=== [LINUX SIGN] Signing with GPG key: $GPG_KEY ==="
        GPG_PASSPHRASE_ARGS=()
        if [ -n "${GPG_PASSPHRASE:-}" ]; then
            GPG_PASSPHRASE_ARGS=(--pinentry-mode loopback --passphrase "$GPG_PASSPHRASE")
        fi
        for item in "${SIGN_TARGETS[@]}"; do
            rm -f "${item}.asc"
            gpg --batch --yes --armor --detach-sign -u "$GPG_KEY" \
                "${GPG_PASSPHRASE_ARGS[@]}" \
                -o "${item}.asc" "$item"
            gpg --batch --verify "${item}.asc" "$item"
        done
    else
        echo "[INFO] No GPG secret key available in keyring (skipping .asc detached signatures)."
    fi
else
    echo "[INFO] gpg not installed (skipping .asc detached signatures)."
fi

if command -v cosign >/dev/null 2>&1; then
    if [ "${COSIGN_KEYLESS:-0}" = "1" ] || [ -n "${SIGSTORE_ID_TOKEN:-}" ]; then
        echo "=== [LINUX SIGN] Signing blobs with Sigstore cosign ==="
        export COSIGN_EXPERIMENTAL=1
        export COSIGN_YES=true
        for item in "${SIGN_TARGETS[@]}"; do
            rm -f "${item}.sigstore.json"
            cosign sign-blob --yes --bundle "${item}.sigstore.json" "$item"
        done
    else
        echo "[INFO] COSIGN_KEYLESS!=1 and SIGSTORE_ID_TOKEN is unset (skipping Sigstore cosign)."
    fi
else
    echo "[INFO] cosign not installed (skipping Sigstore .sigstore.json bundles)."
fi

echo "LINUX_SIGN_DONE"
