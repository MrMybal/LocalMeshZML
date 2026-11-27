#!/usr/bin/env sh
set -eu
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
# App sources are included; trained weights, private settings/jobs and test executables are excluded.
tar -czf "$destination.tar.gz" -C "$output_root" "$name"
sha256sum "$destination.tar.gz" > "$destination.tar.gz.sha256"
cat "$destination.tar.gz.sha256"
