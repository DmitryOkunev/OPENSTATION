#!/system/bin/sh
# Run through an already authorized ADB shell on OpenStation Max 2.0.24.
# No automatic reboot, privilege changes, OTA metadata or edits to config.json.
set -eu
cd /data/local/openstation
export LD_LIBRARY_PATH="$PWD/lib:/vendor/lib64:/system/lib64"
backup=backup/before-pulsar-2.0.24
stage=openstationd.pulsar-new
fail() { echo "$*" >&2; exit 1; }
check_binary() {
    [ -f "$1" ] && [ ! -L "$1" ] && [ -x "$1" ] || fail "No executable $1"
    [ "$("./$1" --version)" = "openstationd 2.0.24" ] || fail "Expected OpenStation 2.0.24"
}
verify_file() {
    [ "${#2}" = 64 ] || fail "Expected SHA-256"
    actual=$(sha256sum "$1")
    [ "${actual%% *}" = "$2" ] || fail "SHA-256 mismatch for $1"
}
[ ! -e ota_trial ] && [ ! -e ota_apply.sh ] || fail "Finish OTA first"
case "${1:-}" in
    check)
        check_binary openstationd
        [ -w . ] || fail "OpenStation directory is not writable"
        [ ! -e "$stage" ] && [ ! -L "$stage" ] || fail "Staged file already exists"
        [ ! -e "$backup" ] || fail "Backup already exists"
        echo "OpenStation 2.0.24 ready"
        exit 0
        ;;
    install)
        check_binary openstationd
        [ -f "$stage" ] && [ ! -L "$stage" ] || fail "Missing staged binary"
        verify_file "$stage" "${2:-}"
        chmod 755 "$stage"
        check_binary "$stage"
        mkdir -p backup
        mkdir "$backup" || fail "Will not overwrite existing backup"
        cp openstationd "$backup/openstationd"
        chmod 755 "$backup/openstationd"
        old=$(sha256sum openstationd)
        verify_file "$backup/openstationd" "${old%% *}"
        echo "${old%% *}" > "$backup/original.sha256"
        echo "$2" > "$backup/installed.sha256"
        ;;
    rollback)
        verify_file openstationd "$(cat "$backup/installed.sha256")"
        verify_file "$backup/openstationd" "$(cat "$backup/original.sha256")"
        check_binary "$backup/openstationd"
        [ ! -e "$stage" ] && [ ! -L "$stage" ] || fail "Staged file already exists"
        cp "$backup/openstationd" "$stage"
        chmod 755 "$stage"
        verify_file "$stage" "$(cat "$backup/original.sha256")"
        ;;
    *) fail "Usage: check | install SHA256 | rollback" ;;
esac
sync
mv -f "$stage" openstationd
sync
echo "Binary replaced. Reboot the station to apply."
