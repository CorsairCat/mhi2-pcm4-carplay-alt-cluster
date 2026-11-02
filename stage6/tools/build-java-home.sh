#!/bin/bash
set -euo pipefail
workspace="$HOME/dev/pcm4-qnx-toolchain"
cd "$workspace/hmi-tools"
run_dir=$(mktemp -d "$PWD/builds/stage6-db.XXXXXXXX")
image=eclipse-temurin@sha256:185d4ef919b98cd195690c33f3fd93bd49c66c70f0b662e54566c0dbaebea6ce
sudo -n docker run --rm --network none --read-only --cap-drop ALL \
 --security-opt no-new-privileges --user "$(id -u):$(id -g)" --tmpfs /tmp:rw,nosuid,nodev,size=128m \
 --mount "type=bind,src=$PWD,dst=/work,readonly" \
 --mount "type=bind,src=$workspace/pcm4-project/stage6,dst=/source,readonly" \
 --mount "type=bind,src=$run_dir,dst=/out" -w /work "$image" bash -c '
set -euo pipefail
stock=/work/pcm4-stock.jar
osgi=/work/jxe2jar/libs/org.osgi.framework-1.10.0.jar
asm=/work/deps/asm-9.7.jar:/work/deps/asm-tree-9.7.jar:/work/deps/asm-analysis-9.7.jar
mkdir -p /out/classes /out/tools /out/tests
javac -source 1.4 -target 1.4 -Xlint:-options -cp "$stock:/source/stage5-addon.jar:$osgi" -d /out/classes /source/java/local/pcm4/*.java /source/java/de/audi/tghu/storage/*.java
javac -cp "$asm" -d /out/tools /source/tools/PatchStage6.java
java -Xverify:all -cp "/out/tools:$asm" PatchStage6 "$stock" /source/stage5-addon.jar /out/classes /out/pcm4-cluster-addon-stage6.jar
javac -cp "/out/pcm4-cluster-addon-stage6.jar:$stock:$osgi" -d /out/tests /source/tests/local/pcm4/Stage6SettingsTest.java
java -Xverify:all -cp "/out/tests:/out/pcm4-cluster-addon-stage6.jar:$stock:$osgi" local.pcm4.Stage6SettingsTest /out/test-files
java -Xverify:all -cp "/out/pcm4-cluster-addon-stage6.jar:$stock:$osgi" local.pcm4.Stage6Probe
javap -c -p -classpath /out/pcm4-cluster-addon-stage6.jar de.audi.tghu.storage.StorageAccess > /out/patched-storage.txt
'
printf '%s\n' "$run_dir" > "$workspace/pcm4-project/stage6/latest-java-build.txt"
echo "Stage6 Java build: $run_dir"
