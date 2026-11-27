#!/usr/bin/env sh
# Install the five Linux CPU workers and their relocatable Bazel runfiles.
set -eu
tool_root=$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)
source_root=${1:-$(dirname "$tool_root")/zml_lib}
bin_root="$tool_root/runtime/zml/bin"
shared_root="$tool_root/runtime/zml/runfiles"
mkdir -p "$bin_root" "$shared_root"
for item in birefnet/birefnet_probe dinov3/dinov3_condition trellis/trellis_structure trellis2/trellis2_flow trellis2_vae/trellis2_vae_probe; do
    source="$source_root/bazel-bin/libraries/$item"
    test -x "$source" || { echo "Missing compiled Linux worker: $source" >&2; exit 1; }
    test -f "$source.runfiles/_repo_mapping" || { echo "Missing runfiles mapping: $source" >&2; exit 1; }
done
for item in birefnet/birefnet_probe dinov3/dinov3_condition trellis/trellis_structure trellis2/trellis2_flow trellis2_vae/trellis2_vae_probe; do
    source="$source_root/bazel-bin/libraries/$item"
    name=${item##*/}
    if ! cmp -s "$source" "$bin_root/$name"; then cp "$source" "$bin_root/$name"; fi
    chmod +x "$bin_root/$name"
    mkdir -p "$bin_root/$name.runfiles"
    cp -L "$source.runfiles/_repo_mapping" "$bin_root/$name.runfiles/_repo_mapping"
    sandbox=$(find -L "$source.runfiles" -path '*/platforms/cpu/sandbox' -type d -print -quit)
    test -n "$sandbox" || { echo "Missing CPU runtime sandbox: $source" >&2; exit 1; }
    repository=${sandbox#"$source.runfiles/"}
    repository=${repository%%/*}
    if [ ! -d "$shared_root/$repository/platforms/cpu/sandbox" ]; then
        mkdir -p "$shared_root/$repository/platforms/cpu/sandbox"
        cp -aL "$sandbox/." "$shared_root/$repository/platforms/cpu/sandbox/"
    fi
    link="$bin_root/$name.runfiles/$repository"
    if [ ! -e "$link" ]; then ln -s "../../runfiles/$repository" "$link"; fi
done
(cd "$tool_root/runtime/zml" && find bin runfiles -type f ! -name SHA256SUMS -print0 | sort -z | xargs -0 sha256sum > SHA256SUMS)
echo "Installed native ZML Linux CPU runtime: $tool_root/runtime/zml"
