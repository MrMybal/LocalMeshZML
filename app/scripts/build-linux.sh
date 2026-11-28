#!/usr/bin/env sh
set -eu
if [ "${LOCALMESH_BUILD_LIMITED:-0}" != 1 ]; then
  export LOCALMESH_BUILD_LIMITED=1
  allowed=$(awk '/Cpus_allowed_list/ {print $2}' /proc/self/status)
  segment=${allowed%%,*}
  first=${segment%%-*}
  last=${segment##*-}
  if [ "$first" -lt "$last" ]; then allowed="$first-$((first+1))"; else allowed="$first"; fi
  exec taskset -c "$allowed" nice -n 15 sh "$0" "$@"
fi
tool_root=$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)
project_parent=$(dirname "$tool_root")
set -- -S "$tool_root/app" -B "$tool_root/runtime/build-linux" \
  -DCMAKE_BUILD_TYPE=Release \
  -DCYUI_SOURCE_DIR="${CYUI_SOURCE_DIR:-$project_parent/CyImgui_Interface}" \
  -DCYTOOLS_SOURCE_DIR="${CYTOOLS_SOURCE_DIR:-$project_parent/CyToolsCore}" \
  -DCYMCPSDK_SOURCE_DIR="${CYMCPSDK_SOURCE_DIR:-$project_parent/CyMCPSDK}" \
  -DZML_HOST_SOURCE_DIR="${ZML_HOST_SOURCE_DIR:-$project_parent/zml_lib}" \
  -DCYTOOLS_CYMCP_REVISION=35d2d4fd85982d3d0ba278594e85fa37f325b4f2
if [ -n "${SDL_SOURCE_DIR:-}" ]; then
  set -- "$@" "-DSDL_SOURCE_DIR=$SDL_SOURCE_DIR"
fi
cmake "$@"
if [ "${LOCALMESH_RUN_TESTS:-0}" = 1 ]; then
  cmake --build "$tool_root/runtime/build-linux" --target LocalMeshZML LocalMeshZML-cli localmesh_tests localmesh_probe_fixture --parallel 1
  ctest --test-dir "$tool_root/runtime/build-linux" --output-on-failure
else
  cmake --build "$tool_root/runtime/build-linux" --target LocalMeshZML LocalMeshZML-cli --parallel 1
fi
cp "$tool_root/runtime/build-linux/bin/LocalMeshZML" "$tool_root/LocalMeshZML"
cp "$tool_root/runtime/build-linux/bin/LocalMeshZML-cli" "$tool_root/LocalMeshZML-cli"
cp "$tool_root/runtime/build-linux/bin/"*.so* "$tool_root/"
chmod +x "$tool_root/LocalMeshZML" "$tool_root/LocalMeshZML.sh"
"$tool_root/LocalMeshZML-cli" --manifest > "$tool_root/app/CyTool.json"
