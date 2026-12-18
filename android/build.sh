#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")"

sdk=${ANDROID_HOME:-${ANDROID_SDK_ROOT:-}}
tools="$sdk/build-tools/34.0.0"
platform="$sdk/platforms/android-34/android.jar"
if [[ -z "$sdk" || ! -f "$platform" || ! -x "$tools/aapt2" || ! -x "$tools/d8" ]]; then
    echo "Укажите ANDROID_HOME с платформой Android 34 и Build Tools 34.0.0." >&2
    exit 1
fi

mkdir -p build
work=$(mktemp -d "$PWD/build/tmp.XXXXXXXX")
trap 'rm -rf -- "$work"' EXIT
mkdir "$work/classes" "$work/dex"
"$tools/aapt2" compile --dir src/main/res -o "$work/res.zip"
"$tools/aapt2" link -I "$platform" --manifest src/main/AndroidManifest.xml \
    -o "$work/app.apk" "$work/res.zip"
javac -parameters --release 8 -encoding UTF-8 -classpath "$platform" -d "$work/classes" \
    src/main/java/ru/korotkevich/seifvkladov/MainActivity.java
jar cf "$work/classes.jar" -C "$work/classes" .
"$tools/d8" --min-api 23 --lib "$platform" --output "$work/dex" "$work/classes.jar"
(cd "$work/dex" && zip -q -0 "$work/app.apk" classes.dex)
"$tools/zipalign" -f 4 "$work/app.apk" build/Seif-Vkladov-unsigned.apk
echo "Сборка без подписи готова в android/build/Seif-Vkladov-unsigned.apk"
