#!/opt/bin/sh
# Complete rollback of awgm-xhttpd-acl to the original awgm-xhttpd binary.
set -e

TARGET="/opt/bin/awgm-xhttpd"
REAL_BIN="/opt/bin/awgm-xhttpd.bin"
BACKUP_DIR="/opt/root/xhttpd_backup"
BACKUP_BIN="$BACKUP_DIR/awgm-xhttpd"

if [ -x "$BACKUP_BIN" ]; then
    cp -a "$BACKUP_BIN" "$TARGET.new"
    chmod 755 "$TARGET.new"
    mv -f "$TARGET.new" "$TARGET"
    echo "Restored original binary from $BACKUP_BIN."
elif [ -x "$REAL_BIN" ]; then
    mv -f "$REAL_BIN" "$TARGET"
    chmod 755 "$TARGET"
    echo "Restored original binary from $REAL_BIN."
else
    echo "ERROR: Neither $BACKUP_BIN nor $REAL_BIN found. Cannot safely rollback."
    exit 1
fi

rm -f "$REAL_BIN" "$TARGET.new" /opt/lib/xhttpd_acl.so /opt/etc/xhttpd_acl.conf /tmp/xhttpd_acl.log
ls -la /opt/bin/awgm-xhttpd*
echo "Rollback complete. Restart VLESS in AWG-Manager UI."
echo "Note: Backup binary is preserved in $BACKUP_DIR/ and helper scripts remain in /opt/root/."
echo "For a completely clean removal, run: rm -rf $BACKUP_DIR /opt/root/xhttpd_acl_rewrap.sh /opt/root/xhttpd_acl_uninstall.sh"
