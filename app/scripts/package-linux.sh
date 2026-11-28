#!/usr/bin/env sh
set -eu
if [ "${LOCALMESH_PACKAGE_LIMITED:-0}" != 1 ]; then
  export LOCALMESH_PACKAGE_LIMITED=1
  allowed=$(awk '/Cpus_allowed_list/ {print $2}' /proc/self/status)
  segment=${allowed%%,*}
  first=${segment%%-*}
  last=${segment##*-}
  if [ "$first" -lt "$last" ]; then allowed="$first-$((first+1))"; else allowed="$first"; fi
  exec taskset -c "$allowed" nice -n 15 sh "$0" "$@"
fi
tool_root=$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)
binary_root=${1:-$tool_root/runtime/build-linux/bin}
output_root=${2:-$tool_root/runtime/packages}
name=LocalMeshZML-0.1.0-linux-x64
destination="$output_root/$name"
test ! -e "$destination" || { echo "Destination already exists: $destination" >&2; exit 1; }
test -x "$tool_root/runtime/zml/bin/trellis2_flow" || { echo 'Install the native Linux ZML runtime first.' >&2; exit 1; }
mkdir -p "$destination/runtime" "$destination/data"
cp "$binary_root/LocalMeshZML" "$binary_root/LocalMeshZML-cli" "$destination/"
cp -a "$binary_root/"*.so* "$destination/"
cp "$tool_root/LocalMeshZML.sh" "$tool_root/README.md" "$tool_root/LISEZ-MOI.md" "$tool_root/LICENSE" "$destination/"
cp -a "$tool_root/app" "$tool_root/LICENCES" "$destination/"
cp -a "$tool_root/runtime/zml" "$destination/runtime/"
chmod +x "$destination/LocalMeshZML" "$destination/LocalMeshZML-cli" "$destination/LocalMeshZML.sh"
"$destination/LocalMeshZML-cli" --manifest > "$destination/app/CyTool.json"
# App sources are included; trained weights, private settings/jobs and test executables are excluded.
tar -czf "$destination.tar.gz" -C "$output_root" "$name"
(cd "$output_root" && sha256sum "$name.tar.gz" > "$name.tar.gz.sha256")
cat "$destination.tar.gz.sha256"
