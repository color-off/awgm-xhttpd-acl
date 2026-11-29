#!/opt/bin/sh
# Quick one-command installer for awgm-xhttpd-acl on Keenetic / Netcraze Entware (aarch64).
# Downloads scripts, config template (if missing), and prebuilt xhttpd_acl.so from GitHub,
# sets permissions, and runs /opt/root/xhttpd_acl_rewrap.sh.
# Pure ASCII for BusyBox/Entware compatibility.
set -e

REPO="${AWGM_ACL_REPO:-color-off/awgm-xhttpd-acl}"
BRANCH="${AWGM_ACL_BRANCH:-main}"
RELEASE_TAG="${AWGM_ACL_TAG:-latest}"

RAW_BASE="https://raw.githubusercontent.com/${REPO}/${BRANCH}"
if [ "$RELEASE_TAG" = "latest" ]; then
    SO_URL="https://github.com/${REPO}/releases/latest/download/xhttpd_acl-aarch64.so"
else
    SO_URL="https://github.com/${REPO}/releases/download/${RELEASE_TAG}/xhttpd_acl-aarch64.so"
fi

if echo "$REPO" | grep -q "<"; then
    echo "ERROR: Set your GitHub repository before running:"
    echo "  AWGM_ACL_REPO=owner/repo sh install.sh"
    exit 1
fi

ARCH=$(uname -m)
if [ "$ARCH" != "aarch64" ]; then
    echo "ERROR: Unsupported architecture '$ARCH' (expected aarch64)."
    exit 1
fi

if [ ! -e /opt/bin/awgm-xhttpd ]; then
    echo "ERROR: /opt/bin/awgm-xhttpd not found. Install AWG-Manager (>= 2.21.0) first."
    exit 1
fi

if ! command -v curl >/dev/null 2>&1; then
    echo "ERROR: curl not found. Install via: opkg update && opkg install curl"
    exit 1
fi

trap 'rm -f /opt/root/xhttpd_acl_rewrap.sh.new /opt/root/xhttpd_acl_uninstall.sh.new /opt/etc/xhttpd_acl.conf.new /opt/lib/xhttpd_acl.so.new' EXIT

download_file() {
    curl -fsSL "$1" -o "$2"
}

echo "==> Repository: ${REPO} (branch: ${BRANCH}, release: ${RELEASE_TAG})"
mkdir -p /opt/root /opt/lib /opt/etc

# 1. Download helper scripts atomically and set executable permissions
echo "==> Downloading scripts/rewrap.sh and scripts/uninstall.sh..."
download_file "${RAW_BASE}/scripts/rewrap.sh" /opt/root/xhttpd_acl_rewrap.sh.new
download_file "${RAW_BASE}/scripts/uninstall.sh" /opt/root/xhttpd_acl_uninstall.sh.new
chmod 755 /opt/root/xhttpd_acl_rewrap.sh.new /opt/root/xhttpd_acl_uninstall.sh.new
mv -f /opt/root/xhttpd_acl_rewrap.sh.new /opt/root/xhttpd_acl_rewrap.sh
mv -f /opt/root/xhttpd_acl_uninstall.sh.new /opt/root/xhttpd_acl_uninstall.sh

# 2. Download ACL config template without overwriting existing rules
CONFIG_CREATED=0
if [ ! -f /opt/etc/xhttpd_acl.conf ]; then
    echo "==> Downloading config/xhttpd_acl.conf.example -> /opt/etc/xhttpd_acl.conf..."
    download_file "${RAW_BASE}/config/xhttpd_acl.conf.example" /opt/etc/xhttpd_acl.conf.new
    chmod 644 /opt/etc/xhttpd_acl.conf.new
    mv -f /opt/etc/xhttpd_acl.conf.new /opt/etc/xhttpd_acl.conf
    CONFIG_CREATED=1
else
    echo "==> Existing /opt/etc/xhttpd_acl.conf preserved."
fi

# 3. Download prebuilt aarch64 library from GitHub Releases and verify size
echo "==> Downloading xhttpd_acl-aarch64.so from GitHub Releases..."
SO_READY=0
SO_ERR=""
if download_file "$SO_URL" /opt/lib/xhttpd_acl.so.new; then
    SO_SIZE=$(wc -c < /opt/lib/xhttpd_acl.so.new)
    if [ "$SO_SIZE" -ge 4096 ]; then
        chmod 755 /opt/lib/xhttpd_acl.so.new
        mv -f /opt/lib/xhttpd_acl.so.new /opt/lib/xhttpd_acl.so
        SO_READY=1
    else
        rm -f /opt/lib/xhttpd_acl.so.new
        SO_ERR="Downloaded file is unexpectedly small (${SO_SIZE} bytes)."
    fi
else
    rm -f /opt/lib/xhttpd_acl.so.new
    SO_ERR="Download failed (release asset not found or network error)."
fi

# 4. Run safe LD_PRELOAD wrapper installer or print recovery steps
if [ "$SO_READY" -eq 1 ]; then
    echo "==> Running /opt/root/xhttpd_acl_rewrap.sh..."
    /opt/root/xhttpd_acl_rewrap.sh

    echo ""
    echo "============================================================"
    echo "Quick deployment complete."
    if [ "$CONFIG_CREATED" -eq 1 ]; then
        echo "NEXT STEP: Edit /opt/etc/xhttpd_acl.conf and add your allowed IP:PORT rules."
    fi
    echo "Ensure VLESS is set to LAN open (allow_private=1) in AWG-Manager UI,"
    echo "restart VLESS, and verify: grep xhttpd_acl /proc/\$(pidof awgm-xhttpd.bin)/maps"
    echo "============================================================"
else
    echo ""
    echo "============================================================"
    echo "INCOMPLETE: Prebuilt /opt/lib/xhttpd_acl.so was NOT installed."
    echo "Reason: ${SO_ERR}"
    echo "URL:    ${SO_URL}"
    echo ""
    echo "Current router state:"
    echo "  - /opt/bin/awgm-xhttpd was NOT modified (VLESS is unaffected)."
    echo "  - Scripts ready: /opt/root/xhttpd_acl_rewrap.sh, /opt/root/xhttpd_acl_uninstall.sh"
    echo "  - Config ready:  /opt/etc/xhttpd_acl.conf"
    echo ""
    echo "What to do next (choose Option A or Option B):"
    echo "  Option A (GitHub Release):"
    echo "    1. Push a release tag (e.g. v1.0.0) so GitHub Actions builds xhttpd_acl-aarch64.so."
    echo "    2. Re-run this install script."
    echo "  Option B (Manual build via Docker or router - see docs/INSTALL.md Stage 2):"
    echo "    1. Build and copy the library to /opt/lib/xhttpd_acl.so (chmod 755)."
    echo "    2. Run: /opt/root/xhttpd_acl_rewrap.sh"
    echo "    3. Edit /opt/etc/xhttpd_acl.conf and restart VLESS in AWG-Manager UI."
    echo "============================================================"
    exit 1
fi
