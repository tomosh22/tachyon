#!/bin/bash
# Installs the .deb and uses it like a customer: as a normal user, without the build tree. Run it as a user who may use
# sudo without a password (a CI runner), on a machine where the package may be installed and removed.
#
#   packaging/test/smoke_linux.sh <package.deb> <package.tar.gz>
set -euo pipefail
deb=$(readlink -f "$1") tgz=$(readlink -f "$2")
here=$(dirname "$(readlink -f "$0")")
prefix=/opt/tachyon-profiler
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
exec tachyon-testbed --scenario spin --duration 3
EOF
chmod +x demo.sh

# Records the demo program and checks what came out. $1: name of the trace.
record() {
  tachyon-cli capture --launch ./demo.sh --duration 10 --connect-timeout-ms 10000 --out "$1.tachyon" || fail "capture"
  [ "$(cat uid)" = "$(id -u)" ] || fail "the launched program ran as uid $(cat uid)"
  [ "$(cat home)" = "$HOME" ] || fail "the launched program had HOME=$(cat home)"
  [ "$(stat -c %u "$1.tachyon")" = "$(id -u)" ] || fail "the trace belongs to $(stat -c %U "$1.tachyon")"
  [ -z "$(find . -name '*.perfspool' -o -name '*.inst')" ] || fail "raw files were left behind"
  tachyon-report "$1.tachyon" --out "$1.md"
  grep -m1 hot_a "$1.md" || fail "hot_a is missing in the report"
}

step "install"
sudo apt-get install -y "$deb" >/dev/null
version=$(dpkg-deb -f "$deb" Version)

step "programs start and agree on the version ($version)"
for p in agent cli report viewer; do
  tachyon-$p --version | tee v.txt
  grep -q " $version " v.txt || fail "tachyon-$p has another version"
done
desktop-file-validate /usr/share/applications/tachyon-profiler.desktop

step "the sample opens"
tachyon-viewer --selftest $prefix/samples/frame-hitch.tachyon
tachyon-report $prefix/samples/frame-hitch.tachyon --format md > sample.md
[ -s $prefix/docs/index.html ] || fail "no documentation"
[ -s $prefix/THIRD_PARTY_NOTICES.txt ] || fail "no licence notices"

step "a project builds against the SDK"
cmake -S "$here/sdk_consumer" -B sdk -DCMAKE_PREFIX_PATH=$prefix/sdk -DCMAKE_BUILD_TYPE=Release >/dev/null
cmake --build sdk
TACHYON_SIDECAR=$work/static.tachyon-inst sdk/consumer_static
TACHYON_SIDECAR=$work/shared.tachyon-inst sdk/consumer_shared
[ -s static.tachyon-inst ] && [ -s shared.tachyon-inst ] || fail "the SDK recorded nothing"

step "capture through 'sudo tachyon-agent'"
sudo tachyon-agent > agent.log 2>&1 &
agent_pid=$!
record sudo || { cat agent.log; exit 1; }
sudo pkill -INT -P $agent_pid; wait $agent_pid || true; agent_pid=

step "capture without a password after tachyon-enable-capture"
sudo tachyon-enable-capture
sg tachyon -c "tachyon-agent > agent2.log 2>&1 & echo \$! > pid"
record group || { cat agent2.log; exit 1; }
kill -INT "$(cat pid)"
sg tachyon -c "cat /sys/kernel/tracing/events/sched/sched_switch/id" >/dev/null || fail "tracefs is not shared"
sudo tachyon-enable-capture --disable

step "the archive runs without installation"
mkdir archive && tar -xzf "$tgz" -C archive --strip-components=1
archive/bin/tachyon-viewer --selftest archive/samples/frame-hitch.tachyon

step "uninstall"
sudo apt-get purge -y tachyon-profiler >/dev/null
[ ! -e $prefix ] || fail "$(find $prefix) is still there"
[ ! -e /usr/bin/tachyon-viewer ] || fail "/usr/bin/tachyon-viewer is still there"
echo; echo "smoke test passed"
