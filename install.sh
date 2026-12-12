#!/bin/sh
# Install the latest released RoLang binary to ~/.local/bin (no sudo),
# or to $PREFIX/bin with --prefix DIR. Verifies SHA256SUMS when the
# release provides them. Linux x86_64 and macOS arm64 are supported;
# other systems should build from source with `make install`.
set -eu

PREFIX="${HOME}/.local"
REPO="Rolang-Programmimg/rolang"
BASE="https://github.com/${REPO}/releases/latest/download"

while [ $# -gt 0 ]; do
    case "$1" in
        --prefix)
            PREFIX="$2"
            shift 2
            ;;
        --prefix=*)
            PREFIX="${1#--prefix=}"
            shift
            ;;
        -h|--help)
            echo "usage: install.sh [--prefix DIR]"
            echo "installs rolang to DIR/bin (default ~/.local/bin)"
            exit 0
            ;;
        *)
            echo "install.sh: unknown argument '$1'" >&2
            exit 2
            ;;
    esac
done

os="$(uname -s)"
arch="$(uname -m)"
case "$os" in
    Linux)  platform="linux" ;;
    Darwin) platform="macos" ;;
    *) echo "install.sh: unsupported OS '$os' (build from source: make install)" >&2; exit 1 ;;
esac
case "$arch" in
    x86_64|amd64)   asset="rolang-${platform}-x86_64" ;;
    arm64|aarch64)  asset="rolang-${platform}-arm64" ;;
    *) echo "install.sh: unsupported architecture '$arch' (build from source: make install)" >&2; exit 1 ;;
esac

tmpdir="$(mktemp -d)"
trap 'rm -rf "$tmpdir"' EXIT INT TERM

echo "downloading ${asset} ..."
curl -fsSL "${BASE}/${asset}" -o "${tmpdir}/rolang"

# Verify against the release SHA256SUMS when available.
if curl -fsSL "${BASE}/SHA256SUMS" -o "${tmpdir}/SHA256SUMS" 2>/dev/null; then
    expected="$(awk -v a="$asset" '$2 == a {print $1}' "${tmpdir}/SHA256SUMS")"
    if [ -n "$expected" ]; then
        if command -v sha256sum >/dev/null 2>&1; then
            actual="$(sha256sum "${tmpdir}/rolang" | awk '{print $1}')"
        elif command -v shasum >/dev/null 2>&1; then
            actual="$(shasum -a 256 "${tmpdir}/rolang" | awk '{print $1}')"
        else
            actual=""
        fi
        if [ -n "$actual" ] && [ "$actual" != "$expected" ]; then
            echo "install.sh: checksum mismatch for ${asset}" >&2
            echo "  expected ${expected}" >&2
            echo "  got      ${actual}" >&2
            exit 1
        fi
        [ -n "$actual" ] && echo "checksum ok: ${asset}"
    fi
fi

chmod +x "${tmpdir}/rolang"
mkdir -p "${PREFIX}/bin"
install -m 0755 "${tmpdir}/rolang" "${PREFIX}/bin/rolang"
echo "installed: ${PREFIX}/bin/rolang"
"${PREFIX}/bin/rolang" --version
case ":${PATH}:" in
    *":${PREFIX}/bin:"*) ;;
    *) echo "note: ${PREFIX}/bin is not on your PATH yet" ;;
esac
