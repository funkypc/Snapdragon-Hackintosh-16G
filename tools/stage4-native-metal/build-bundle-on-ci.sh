#!/usr/bin/env bash
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
OUT="$ROOT/build/stage4-native-metal"
WORK="${X1E_NM_WORK:-$HOME/x1e-native-metal}"

if [[ "${1:-}" == "--force" ]]; then
  rm -rf "$WORK/src" "$WORK/mesa" "$WORK/build-mesa-arm64e" "$WORK/build-bundle"
fi

mkdir -p "$WORK/patches" "$OUT"

cp "$ROOT/tools/stage4-native-metal/patches/NativeMetal-x1e-v59.patch" "$WORK/patches/"
cp "$ROOT/tools/stage4-native-metal/patches/mesa-85fda3b-x1e-ir3.patch" "$WORK/patches/"
cp "$ROOT/tools/stage4-native-metal/rust-pac-rewrite.py" "$WORK/"
cp "$ROOT/tools/stage4-native-metal/prepare-air-sources.py" "$WORK/"
cp "$ROOT/tools/stage4-native-metal/prepare-pm4-sources.py" "$WORK/"
cp "$ROOT/tools/stage4-native-metal/prepare-frontend.py" "$WORK/"
cp "$ROOT/tools/stage4-native-metal/X1EAirDigest.hpp" "$WORK/"
cp "$ROOT/tools/stage4-native-metal/X1ENpuOffload.hpp" "$WORK/"

if [[ ! -d "$WORK/src" ]]; then
  git clone -q https://github.com/UniXNU/NativeMetal.git "$WORK/src"
  git -C "$WORK/src" checkout -q f884d7ea60213e366d6b3da4d3427ac151b41ad2
  git -C "$WORK/src" apply --whitespace=nowarn "$WORK/patches/NativeMetal-x1e-v59.patch"
fi

if [[ ! -d "$WORK/mesa" ]]; then
  git clone -q --filter=blob:none https://gitlab.freedesktop.org/mesa/mesa.git "$WORK/mesa"
  git -C "$WORK/mesa" checkout -q 85fda3b36405bcaea8bffc64aa4f2651dc90770d
  git -C "$WORK/mesa" apply --whitespace=nowarn "$WORK/patches/mesa-85fda3b-x1e-ir3.patch"
fi

if [[ ! -x "$WORK/venv/bin/python3" ]]; then
  /opt/homebrew/bin/python3 -m venv "$WORK/venv"
  "$WORK/venv/bin/pip" install -q mako pyyaml packaging
fi

export PATH="$WORK/venv/bin:/opt/homebrew/opt/bison/bin:/opt/homebrew/bin:$HOME/.cargo/bin:$PATH"

if [[ ! -f "$WORK/build-mesa-arm64e/src/freedreno/ir3/libfreedreno_ir3.a" ]]; then
  SDK="$(xcrun --sdk macosx --show-sdk-path)"
  printf "[binaries]\npython = '%s'\npython3 = '%s'\n" \
    "$WORK/venv/bin/python3" "$WORK/venv/bin/python3" > "$WORK/mesa-native.ini"

  CC="xcrun clang" CXX="xcrun clang++" \
  CFLAGS="-target arm64e-apple-macos27.0 -isysroot $SDK" \
  CXXFLAGS="-target arm64e-apple-macos27.0 -isysroot $SDK" \
  LDFLAGS="-target arm64e-apple-macos27.0 -isysroot $SDK" \
  meson setup "$WORK/build-mesa-arm64e" "$WORK/mesa" \
    --native-file "$WORK/mesa-native.ini" \
    -Dbuildtype=release \
    -Dplatforms= \
    -Dgallium-drivers=softpipe \
    -Dvulkan-drivers= \
    -Dglx=disabled \
    -Degl=disabled \
    -Dopengl=true \
    -Dgles1=disabled \
    -Dgles2=disabled \
    -Dllvm=disabled \
    -Dshared-llvm=disabled \
    -Dfreedreno-kmds= \
    -Dtools=freedreno \
    -Dxmlconfig=disabled \
    -Dzstd=disabled \
    -Dexpat=disabled \
    -Dlibunwind=disabled \
    -Dvalgrind=disabled

  ninja -C "$WORK/build-mesa-arm64e" \
    src/c11/impl/libmesa_util_c11.a \
    src/compiler/isaspec/libisaspec.a \
    src/compiler/libcompiler.a \
    src/compiler/nir/libnir.a \
    src/freedreno/common/libfreedreno_common.a \
    src/freedreno/ir3/libfreedreno_ir3.a \
    src/freedreno/isa/libir3decode.a \
    src/freedreno/isa/libir3encode.a \
    src/util/blake3/libblake3.a \
    src/util/libmesa_util.a \
    src/util/libmesa_util_simd.a
fi

if [[ ! -f "$WORK/src/target/arm64e-apple-darwin/release/libnative_metal_v2_ffi.a" ]]; then
  (cd "$WORK/src/rust" && \
    RUSTFLAGS="-C opt-level=3" \
    cargo +nightly build -p native-metal-v2-ffi \
      --release \
      --target arm64e-apple-darwin \
      -Z build-std=std,panic_unwind)
fi

OBJ="$WORK/build-bundle/obj"
BUNDLE="$WORK/build-bundle/NativeAdrenoMetalV2.bundle"
SRC="$WORK/src"
MESA_SRC="$WORK/mesa"
MESA_BLD="$WORK/build-mesa-arm64e"
SDK="$(xcrun --sdk macosx --show-sdk-path)"
OBJCOPY="/opt/homebrew/opt/llvm@22/bin/llvm-objcopy"

rm -rf "$WORK/build-bundle"
mkdir -p "$OBJ" "$BUNDLE/Contents/MacOS" "$BUNDLE/Contents/Resources"

COMMON_FLAGS=(
  -target arm64e-apple-macos27.0
  -isysroot "$SDK"
  -O2 -g -fPIC -fstack-protector-strong
)

python3 "$WORK/prepare-air-sources.py" "$SRC/cpp/air-to-nir/src" "$OBJ/air"
python3 "$WORK/prepare-frontend.py" \
  "$SRC/objc/NativeAdrenoMetalV2/NativeAdrenoMetalV2.mm" \
  "$OBJ/NativeAdrenoMetalV2.mm"
cp "$WORK/X1EAirDigest.hpp" "$OBJ/air/"
cp "$WORK/X1ENpuOffload.hpp" "$OBJ/"

AIR_FLAGS=(
  "${COMMON_FLAGS[@]}"
  -std=c++20
  -DNM_AIR_HAS_MESA=1
  -DNDEBUG
  -DHAVE_FUNC_ATTRIBUTE_PACKED=1
  -DUTIL_ARCH_LITTLE_ENDIAN=1
  -DUTIL_ARCH_BIG_ENDIAN=0
  -DHAVE_PTHREAD=1
  -DHAVE_TIMESPEC_GET=1
  -DHAVE_STRUCT_TIMESPEC=1
  -I"$SRC/cpp/air-to-nir/include"
  -I"$SRC/cpp/air-to-nir/src"
  -isystem "$MESA_SRC/include"
  -isystem "$MESA_SRC/src"
  -isystem "$MESA_SRC/src/compiler"
  -isystem "$MESA_SRC/src/compiler/nir"
  -isystem "$MESA_SRC/src/freedreno"
  -isystem "$MESA_SRC/src/freedreno/common"
  -isystem "$MESA_SRC/src/freedreno/ir3"
  -isystem "$MESA_BLD/src"
  -isystem "$MESA_BLD/src/compiler"
  -isystem "$MESA_BLD/src/compiler/nir"
  -isystem "$MESA_BLD/src/freedreno"
  -isystem "$MESA_BLD/src/freedreno/common"
  -isystem "$MESA_BLD/src/freedreno/ir3"
  -isystem "$MESA_BLD/src/freedreno/isa"
  -isystem "$MESA_BLD/src/util"
)

compile_pids=()
for f in \
  air_cache.cpp \
  air_metadata.cpp \
  air_to_nir.cpp \
  air_to_nir_cabi.cpp \
  bitcode_reader.cpp \
  ir3_pipeline.cpp \
  mtlb_parser.cpp; do
  unit="$SRC/cpp/air-to-nir/src/$f"
  if [[ -f "$OBJ/air/$f" ]]; then
    unit="$OBJ/air/$f"
  fi
  xcrun clang++ "${AIR_FLAGS[@]}" -c "$unit" -o "$OBJ/air_${f%.cpp}.o" &
  compile_pids+=("$!")
done

python3 "$WORK/prepare-pm4-sources.py" "$SRC/cpp/pm4-a740/src" "$OBJ/pm4"

PM4_FLAGS=(
  "${COMMON_FLAGS[@]}"
  -std=c++20
  -DNDEBUG
  -I"$SRC/schema/include"
  -I"$SRC/cpp/pm4-a740/include"
  -I"$SRC/cpp/pm4-a740/third_party/mesa-registers"
  -I"$SRC/cpp/pm4-a740/third_party/mesa-registers/generated"
  -I"$SRC/cpp/pm4-a740/src"
)

for f in \
  descriptors_a740.cpp \
  emitter.cpp \
  gmem_a740.cpp \
  ib_writer.cpp \
  sysmem_3d.cpp \
  ubwc_a740.cpp; do
  unit="$SRC/cpp/pm4-a740/src/$f"
  if [[ -f "$OBJ/pm4/$f" ]]; then
    unit="$OBJ/pm4/$f"
  fi
  xcrun clang++ "${PM4_FLAGS[@]}" -c "$unit" -o "$OBJ/pm4_${f%.cpp}.o" &
  compile_pids+=("$!")
done

xcrun clang "${COMMON_FLAGS[@]}" -std=c11 \
  -c "$SRC/objc/NativeAdrenoMetalV2/RustPacBoundary.c" \
  -o "$OBJ/RustPacBoundary.o" &
compile_pids+=("$!")

xcrun clang++ "${COMMON_FLAGS[@]}" \
  -std=c++20 \
  -fobjc-arc \
  -Wno-deprecated-declarations \
  -I"$SRC/objc/NativeAdrenoMetalV2" \
  -I"$SRC/schema/include" \
  -I"$SRC/cpp/pm4-a740/include" \
  -I"$SRC/cpp/air-to-nir/include" \
  -c -x objective-c++ "$OBJ/NativeAdrenoMetalV2.mm" \
  -o "$OBJ/NativeAdrenoMetalV2.o" &
compile_pids+=("$!")

failed=0
for pid in "${compile_pids[@]}"; do
  wait "$pid" || failed=1
done
if [[ "$failed" != 0 ]]; then
  exit 1
fi

"$OBJCOPY" \
  --redefine-sym=_pthread_create=_nmb_pac_pthread_create \
  --redefine-sym=__tlv_atexit=_nmb_pac_tlv_atexit \
  --redefine-sym=_atexit=_nmb_pac_atexit \
  --redefine-sym=___cxa_atexit=_nmb_pac_cxa_atexit \
  --redefine-sym=__dyld_register_func_for_add_image=_nmb_pac_dyld_register_func_for_add_image \
  --redefine-sym=__Unwind_Backtrace=_nmb_pac_Unwind_Backtrace \
  --redefine-sym=_dlsym=_nmb_pac_dlsym \
  "$SRC/target/arm64e-apple-darwin/release/libnative_metal_v2_ffi.a" \
  "$OBJ/libnative_metal_v2_ffi_pac.a"

EXE="$BUNDLE/Contents/MacOS/NativeAdrenoMetalV2"
MAP="$WORK/build-bundle/NativeAdrenoMetalV2.map"

xcrun clang++ "${COMMON_FLAGS[@]}" -bundle \
  "$OBJ/NativeAdrenoMetalV2.o" \
  "$OBJ/RustPacBoundary.o" \
  "$OBJ"/air_*.o \
  "$OBJ"/pm4_*.o \
  "$OBJ/libnative_metal_v2_ffi_pac.a" \
  "$MESA_BLD/src/freedreno/ir3/libfreedreno_ir3.a" \
  "$MESA_BLD/src/freedreno/isa/libir3encode.a" \
  "$MESA_BLD/src/freedreno/isa/libir3decode.a" \
  "$MESA_BLD/src/compiler/isaspec/libisaspec.a" \
  "$MESA_BLD/src/freedreno/common/libfreedreno_common.a" \
  "$MESA_BLD/src/compiler/nir/libnir.a" \
  "$MESA_BLD/src/compiler/libcompiler.a" \
  "$MESA_BLD/src/util/libmesa_util.a" \
  "$MESA_BLD/src/c11/impl/libmesa_util_c11.a" \
  "$MESA_BLD/src/util/libmesa_util_simd.a" \
  "$MESA_BLD/src/util/blake3/libblake3.a" \
  -Wl,-map,"$MAP" \
  -Wl,-dead_strip \
  -lz -lobjc \
  -framework Foundation \
  -framework Metal \
  -framework IOSurface \
  -framework IOKit \
  -F"$SDK/System/Library/PrivateFrameworks" \
  -framework IOGPU \
  -o "$EXE"

python3 "$WORK/rust-pac-rewrite.py" "$EXE" "$MAP" libnative_metal_v2_ffi_pac.a
strip -x "$EXE"

cat > "$BUNDLE/Contents/Info.plist" <<'PLIST'
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0">
<dict>
  <key>CFBundleIdentifier</key><string>org.x1e.NativeAdrenoMetalV2</string>
  <key>CFBundleExecutable</key><string>NativeAdrenoMetalV2</string>
  <key>CFBundlePackageType</key><string>BNDL</string>
  <key>CFBundleVersion</key><string>1</string>
  <key>CFBundleShortVersionString</key><string>1</string>
  <key>NSPrincipalClass</key><string>NativeAdrenoMetalDevice</string>
  <key>LSMinimumSystemVersion</key><string>27.0</string>
</dict>
</plist>
PLIST

codesign --force --sign - --pagesize 4096 \
  --identifier org.x1e.NativeAdrenoMetalV2 "$BUNDLE"
codesign --verify --strict "$BUNDLE"

rm -rf "$OUT/NativeAdrenoMetalV2.bundle"
cp -R "$BUNDLE" "$OUT/NativeAdrenoMetalV2.bundle"

otool -L "$EXE"
file "$EXE"
ls -lh "$EXE"
