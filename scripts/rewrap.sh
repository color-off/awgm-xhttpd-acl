#!/opt/bin/sh
# Safely install or restore the LD_PRELOAD wrapper for /opt/bin/awgm-xhttpd.
# Run after initial setup or after every AWG-Manager package update.
set -e

TARGET="/opt/bin/awgm-xhttpd"
REAL_BIN="/opt/bin/awgm-xhttpd.bin"
ACL_LIB="/opt/lib/xhttpd_acl.so"
ACL_CONF="/opt/etc/xhttpd_acl.conf"
BACKUP_DIR="/opt/root/xhttpd_backup"

if [ ! -f "$ACL_LIB" ]; then
    echo "ERROR: $ACL_LIB not found. Build or copy xhttpd_acl.so first."
    exit 1
fi

if [ ! -f "$ACL_CONF" ]; then
    echo "WARNING: $ACL_CONF not found. Library will run in fail-closed fallback mode."
fi

if [ ! -e "$TARGET" ]; then
    echo "ERROR: $TARGET not found."
    exit 1
fi

SIZE=$(wc -c < "$TARGET")

if [ "$SIZE" -gt 10000 ]; then
    echo "Testing LD_PRELOAD against new binary before swapping..."
    if ! LD_PRELOAD="$ACL_LIB" "$TARGET" -version; then
        echo "ERROR: LD_PRELOAD test failed. Aborting without modifying $TARGET."
        exit 1
    fi
    mkdir -p "$BACKUP_DIR"
    cp -a "$TARGET" "$BACKUP_DIR/awgm-xhttpd"
    mv "$TARGET" "$REAL_BIN"
    echo "Original binary backed up to $BACKUP_DIR/awgm-xhttpd and moved to $REAL_BIN."
elif [ ! -x "$REAL_BIN" ]; then
    echo "ERROR: $TARGET looks like a wrapper (size=$SIZE), but $REAL_BIN is missing."
    exit 1
else
    echo "Testing LD_PRELOAD against existing $REAL_BIN..."
    if ! LD_PRELOAD="$ACL_LIB" "$REAL_BIN" -version; then
        echo "ERROR: LD_PRELOAD test failed."
        exit 1
    fi
fi

cat << 'EOF' > "$TARGET.new"
#!/opt/bin/sh
exec env LD_PRELOAD=/opt/lib/xhttpd_acl.so /opt/bin/awgm-xhttpd.bin "$@"
EOF

chmod 755 "$TARGET.new"
mv -f "$TARGET.new" "$TARGET"
echo "Wrapper installed. Verifying:"
"$TARGET" -version
echo "Done. Restart VLESS in AWG-Manager UI and verify /proc/<PID>/maps."
