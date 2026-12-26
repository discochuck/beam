#!/bin/bash
set -euo pipefail
ROOT="$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)"
SDK="${ANDROID_HOME:-$HOME/Android/Sdk}"
BT="$SDK/build-tools/35.0.0"
PLATFORM="$SDK/platforms/android-35/android.jar"
OUT="$ROOT/build"
rm -rf "$OUT" && mkdir -p "$OUT/classes" "$OUT/dex"

# 1. Compile Java -> class files (Java 11 bytecode for Android d8)
javac --release 11 -classpath "$PLATFORM" -d "$OUT/classes" \
  "$ROOT/src/org/omarchy/beam/MainActivity.java"

# 2. Convert class files -> classes.dex
"$BT/d8" --min-api 29 --lib "$PLATFORM" --output "$OUT/dex" \
  $(find "$OUT/classes" -name '*.class')

# 3. Link manifest into base APK
"$BT/aapt2" link -o "$OUT/beam-unaligned.apk" \
  -I "$PLATFORM" \
  --manifest "$ROOT/AndroidManifest.xml"

# 4. Add classes.dex into APK
(cd "$OUT/dex" && zip -q "$OUT/beam-unaligned.apk" classes.dex)

# 5. Zipalign
"$BT/zipalign" -f 4 "$OUT/beam-unaligned.apk" "$OUT/beam-aligned.apk"

# 6. Generate debug keystore if needed and sign APK
KS="$OUT/debug.keystore"
if [ ! -f "$KS" ]; then
  keytool -genkeypair -v -keystore "$KS" -storepass android -alias beamdebug \
    -keypass android -keyalg RSA -keysize 2048 -validity 10000 \
    -dname "CN=Beam Debug,O=Omarchy,C=US" >/dev/null 2>&1
fi
"$BT/apksigner" sign --ks "$KS" --ks-pass pass:android --key-pass pass:android \
  --out "$ROOT/beam-android.apk" "$OUT/beam-aligned.apk"
"$BT/apksigner" verify "$ROOT/beam-android.apk"

ls -lh "$ROOT/beam-android.apk"
