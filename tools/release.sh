#!/bin/sh
set -e
root=$(cd "$(dirname "$0")/.." && pwd)
cd "$root"
version=${1:-$(git describe --tags --always --dirty)}
version=${version#v}
case "$version" in
  ''|.*|*..*|*.) echo "invalid version" >&2; exit 2 ;;
  *[!A-Za-z0-9._+-]*) echo "invalid version" >&2; exit 2 ;;
esac
[ "${#version}" -le 220 ] || { echo "invalid version" >&2; exit 2; }
image=${DEVKIT_IMAGE:-ounce-devkit:latest}

out=$root/dist
stage=$out/kaiDockPerf-$version
rm -rf "$stage" "$stage.zip" backend/build hook/build ui/build overlay/build
mkdir -p "$stage/sd/kaihen/plugins" "$stage/sd/switch/.overlays" "$stage/module"          "$stage/languages/EN" "$stage/languages/RU" "$stage/languages/ES"

# Build shared backend & hook once
for d in backend hook; do
  docker run --rm --user "$(id -u):$(id -g)" -v "$root":/work -w /work "$image"     make -C "$d" DEVKITPRO=/opt/devkitpro VERSION="$version"
done

# Build EN (0), RU (1), ES (2) frontends & overlays
for pair in "0:EN:" "1:RU:-ru" "2:ES:-es"; do
  lid=${pair%%:*}
  rest=${pair#*:}
  lname=${rest%%:*}
  sfx=${rest#*:}
  rm -rf ui/build overlay/build
  for d in ui overlay; do
    docker run --rm --user "$(id -u):$(id -g)" -v "$root":/work -w /work "$image"       make -C "$d" DEVKITPRO=/opt/devkitpro VERSION="$version" LANG_ID="$lid"
  done
  cp ui/build/dockperf-ui.nro "$stage/languages/$lname/dockperf-ui$sfx.nro"
  cp overlay/build/dockperf.ovl "$stage/languages/$lname/dockperf$sfx.ovl"
done

sh tests/run.sh

cp backend/build/dockperf.nso "$stage/sd/kaihen/plugins/"
cp "$stage/languages/EN/dockperf-ui.nro" "$stage/sd/switch/dockperf-ui.nro"
cp "$stage/languages/EN/dockperf.ovl" "$stage/sd/switch/.overlays/dockperf.ovl"
cp hook/build/subsdk "$stage/module/"
cp README.md LICENSE "$stage/"
cat > "$stage/INSTALL.txt" <<EOF
kaiDockPerf $version (EN / RU / ES, 10 clock presets, docked/handheld/handheld+)

languages/EN/dockperf-ui.nro + dockperf.ovl      (English)
languages/RU/dockperf-ui-ru.nro + dockperf-ru.ovl (Russian, embedded CP866 font)
languages/ES/dockperf-ui-es.nro + dockperf-es.ovl (Spanish, embedded Latin-1 font)
sd/kaihen/plugins/dockperf.nso                    (shared backend)
EOF
(cd "$out" && rm -f "kaiDockPerf-$version.zip" &&   zip -qr "kaiDockPerf-$version.zip" "kaiDockPerf-$version")
echo "$out/kaiDockPerf-$version.zip"
