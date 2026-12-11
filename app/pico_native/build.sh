#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")"
: "${ANDROID_NDK:?set ANDROID_NDK to an extracted NDK}"
: "${BUILD_TOOLS:?set BUILD_TOOLS to Android SDK build-tools directory}"
: "${ANDROID_JAR:?set ANDROID_JAR to platforms/android-34/android.jar}"
: "${XR_MODULE:?set XR_MODULE to the AAR prefab/modules/openxr_loader directory}"
out=build
mkdir -p "$out/lib/arm64-v8a"
glue="$ANDROID_NDK/sources/android/native_app_glue"
cc="$ANDROID_NDK/toolchains/llvm/prebuilt/linux-x86_64/bin/aarch64-linux-android26-clang"
mkdir -p "$out/assets"
cp "$XR_MODULE/../../../META-INF/LICENSE" "$out/assets/OpenXR-Loader-LICENSE.txt"
cp "$XR_MODULE/libs/android.arm64-v8a/libopenxr_loader.so" "$out/lib/arm64-v8a/"
"$cc" -std=gnu11 -O2 -Wall -Wextra -Wno-missing-field-initializers -fPIC -shared \
  -I"$glue" -I"$XR_MODULE/../headers/include" receiver.c "$glue/android_native_app_glue.c" \
  -o "$out/lib/arm64-v8a/libreceiver.so" -L"$out/lib/arm64-v8a" \
  -lopenxr_loader -landroid -llog -lEGL -lGLESv3 -Wl,-z,defs
"$BUILD_TOOLS/aapt" package -f -M AndroidManifest.xml -A "$out/assets" -I "$ANDROID_JAR" -F "$out/base.apk"
(cd "$out" && zip -q -0 base.apk lib/arm64-v8a/*.so)
"$BUILD_TOOLS/zipalign" -f -p 4 "$out/base.apk" "$out/aligned.apk"
signing_key="${PICO_NATIVE_SIGNING_KEY:-$out/demo.jks}"
if [[ ! -f "$signing_key" ]]; then
  keytool -genkeypair -keystore "$signing_key" -storepass android -keypass android \
    -alias demo -keyalg RSA -validity 3650 -dname "CN=Local Haptics Demo"
fi
"$BUILD_TOOLS/apksigner" sign --ks "$signing_key" --ks-pass pass:android \
  --out "$out/pico-native-teleop.apk" "$out/aligned.apk"
"$BUILD_TOOLS/apksigner" verify "$out/pico-native-teleop.apk"
