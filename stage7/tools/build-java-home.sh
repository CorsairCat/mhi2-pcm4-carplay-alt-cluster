#!/bin/bash
set -euo pipefail
workspace="$HOME/dev/pcm4-qnx-toolchain"
cd "$workspace/hmi-tools"
run_dir=$(mktemp -d "$PWD/builds/stage7-page.XXXXXXXX")
# Use the same pinned Java 8 toolchain as Stage6.
image=eclipse-temurin@sha256:185d4ef919b98cd195690c33f3fd93bd49c66c70f0b662e54566c0dbaebea6ce
sudo -n docker run --rm --network none --read-only --cap-drop ALL \
 --security-opt no-new-privileges --user "$(id -u):$(id -g)" --tmpfs /tmp:rw,nosuid,nodev,size=128m \
 --mount "type=bind,src=$PWD,dst=/work,readonly" \
 --mount "type=bind,src=$workspace/pcm4-project/stage7,dst=/source,readonly" \
 --mount "type=bind,src=$run_dir,dst=/out" -w /work "$image" bash -c '
set -euo pipefail
stock=/work/pcm4-stock.jar
osgi=/work/jxe2jar/libs/org.osgi.framework-1.10.0.jar
asm=/work/deps/asm-9.7.jar:/work/deps/asm-tree-9.7.jar:/work/deps/asm-analysis-9.7.jar
mkdir -p /out/classes /out/tools
javac -encoding UTF-8 -source 1.4 -target 1.4 -Xlint:-options -cp "$stock:/source/stage6-addon.jar:$osgi" -d /out/classes /source/java/local/pcm4/*.java
javac -cp "$asm" -d /out/tools /source/tools/PatchStage7.java
java -Xverify:all -cp "/out/tools:$asm" PatchStage7 "$stock" /source/stage6-addon.jar /out/classes /out/pcm4-cluster-addon-stage7.jar
java -Xverify:all -cp "/out/pcm4-cluster-addon-stage7.jar:$stock:$osgi" local.pcm4.Stage7Probe
'
# Stub source generation is outside the Java container; the test still compiles
# the production helper against the actual stock interfaces above.
python3 "$workspace/pcm4-project/stage7/tests/make_stubs.py" "$run_dir/stubs-src"
sudo -n docker run --rm --network none --read-only --cap-drop ALL \
 --security-opt no-new-privileges --user "$(id -u):$(id -g)" --tmpfs /tmp:rw,nosuid,nodev,size=128m \
 --mount "type=bind,src=$PWD,dst=/work,readonly" \
 --mount "type=bind,src=$workspace/pcm4-project/stage7,dst=/source,readonly" \
 --mount "type=bind,src=$run_dir,dst=/out" -w /work "$image" bash -c '
set -euo pipefail
mkdir -p /out/test-classes
find /out/stubs-src -name "*.java" > /out/stubs-list
javac -encoding UTF-8 -cp /out/pcm4-cluster-addon-stage7.jar:/work/pcm4-stock.jar -d /out/test-classes @/out/stubs-list /source/tests/Stage7PageTest.java
java -Xverify:all -cp /out/test-classes:/out/pcm4-cluster-addon-stage7.jar:/work/pcm4-stock.jar local.pcm4.Stage7PageTest
'
printf '%s\n' "$run_dir" > "$workspace/pcm4-project/stage7/latest-java-build.txt"
echo "Stage7 Java build: $run_dir"
