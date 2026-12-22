#!/bin/bash
# Installs the .deb and uses it like a customer: as a normal user, without the build tree. Run it as a user who may use
# sudo without a password (a CI runner), on a machine where the package may be installed and removed.
#
#   packaging/test/smoke_linux.sh <package.deb> <package.tar.gz>
set -euo pipefail
deb=$(readlink -f "$1") tgz=$(readlink -f "$2")
here=$(dirname "$(readlink -f "$0")")
prefix=/opt/hotvane
work=$(mktemp -d)
agent_pid=
step() { echo; echo "== $*"; }
fail() { echo "FAILED: $*" >&2; exit 1; }
cleanup() {
  [ -z "$agent_pid" ] || sudo pkill -INT -P "$agent_pid" 2>/dev/null || true
  rm -rf "$work"
}
trap cleanup EXIT
[ "$(id -u)" != 0 ] || fail "run this as a normal user"
cd "$work"

cat > demo.sh <<'EOF'
#!/bin/sh
id -u > uid
echo "$HOME" > home
exec hotvane-testbed --scenario spin --duration 3
EOF
chmod +x demo.sh

# Records the demo program and checks what came out. $1: name of the trace.
record() {
  hotvane-cli capture --launch ./demo.sh --duration 10 --connect-timeout-ms 10000 --out "$1.hotvane" || fail "capture"
  [ "$(cat uid)" = "$(id -u)" ] || fail "the launched program ran as uid $(cat uid)"
  [ "$(cat home)" = "$HOME" ] || fail "the launched program had HOME=$(cat home)"
  [ "$(stat -c %u "$1.hotvane")" = "$(id -u)" ] || fail "the trace belongs to $(stat -c %U "$1.hotvane")"
  [ -z "$(find . -name '*.perfspool' -o -name '*.inst')" ] || fail "raw files were left behind"
  hotvane-report "$1.hotvane" --out "$1.md"
  grep -m1 hot_a "$1.md" || fail "hot_a is missing in the report"
}

step "install"
sudo apt-get install -y "$deb" >/dev/null
version=$(dpkg-deb -f "$deb" Version)

step "programs start and agree on the version ($version)"
for p in agent cli report viewer; do
  hotvane-$p --version | tee v.txt
  grep -q " $version " v.txt || fail "hotvane-$p has another version"
done
desktop-file-validate /usr/share/applications/hotvane.desktop

step "the sample opens"
hotvane-viewer --selftest $prefix/samples/frame-hitch.hotvane
hotvane-report $prefix/samples/frame-hitch.hotvane --format md > sample.md
[ -s $prefix/docs/index.html ] || fail "no documentation"
[ -s $prefix/THIRD_PARTY_NOTICES.txt ] || fail "no licence notices"

step "a project builds against the SDK"
cmake -S "$here/sdk_consumer" -B sdk -DCMAKE_PREFIX_PATH=$prefix/sdk -DCMAKE_BUILD_TYPE=Release >/dev/null
cmake --build sdk
HOTVANE_SIDECAR=$work/static.hotvane-inst sdk/consumer_static
HOTVANE_SIDECAR=$work/shared.hotvane-inst sdk/consumer_shared
[ -s static.hotvane-inst ] && [ -s shared.hotvane-inst ] || fail "the SDK recorded nothing"

step "capture through 'sudo hotvane-agent'"
sudo hotvane-agent > agent.log 2>&1 &
agent_pid=$!
record sudo || { cat agent.log; exit 1; }
sudo pkill -INT -P $agent_pid; wait $agent_pid || true; agent_pid=

step "capture without a password after hotvane-enable-capture"
sudo hotvane-enable-capture
sg hotvane -c "hotvane-agent > agent2.log 2>&1 & echo \$! > pid"
record group || { cat agent2.log; exit 1; }
kill -INT "$(cat pid)"
sg hotvane -c "cat /sys/kernel/tracing/events/sched/sched_switch/id" >/dev/null || fail "tracefs is not shared"
sudo hotvane-enable-capture --disable

step "the archive runs without installation"
mkdir archive && tar -xzf "$tgz" -C archive --strip-components=1
archive/bin/hotvane-viewer --selftest archive/samples/frame-hitch.hotvane

step "uninstall"
sudo apt-get purge -y hotvane >/dev/null
[ ! -e $prefix ] || fail "$(find $prefix) is still there"
[ ! -e /usr/bin/hotvane-viewer ] || fail "/usr/bin/hotvane-viewer is still there"
echo; echo "smoke test passed"
