#!/bin/bash
# Wired 0.4.4+ HMI jars: the region's v0.4.2 stage6/stage7 jars with
# Stage6Settings (cluster profile key) and, in stage7, the wired page (0.4.7: from 0.6.11;
# 0.4.6: from the 0.6.10 source; 0.4.4: from 0.6.9).
#   build-wired-hmi.sh REGION   (in ~/dev/pcm4-qnx-toolchain/pcm4-v044-hmi, pcm4-v046-hmi)
set -euo pipefail
REGION=$1; cd "$(dirname "$0")"; ROOT=$PWD; W=$ROOT/$REGION
cd "$W"; rm -rf s6 s7 out s7test stubs-src vcheck; mkdir -p s6 s7 out s7test vcheck
U="-u $(id -u):$(id -g)"; R="sudo -n docker run --rm --network none $U -v $ROOT:/w -w /w/$REGION"
TIME="2026-12-19 00:00:00 UTC"
echo "== compile (Java 1.4 classes)"
$R eclipse-temurin:8-jdk-jammy sh -c "javac -nowarn -encoding UTF-8 -source 1.4 -target 1.4 -cp stage6.jar:stock.jar -d s6 ../src/Stage6Settings.java && \
  javac -nowarn -encoding UTF-8 -source 1.4 -target 1.4 -cp s6:stage7.jar:stock.jar -d s7 ../src/$REGION/Stage7Page.java ../src/Stage7PageArt.java" 2>&1 | grep -v "warning\|^Note" || true
test -s s6/local/pcm4/Stage6Settings.class && test -s s7/local/pcm4/Stage7Page.class && test -s 's7/local/pcm4/Stage7Page$Cockpit.class'
find s6 s7 -name '*.class' -exec touch -d "$TIME" {} +
python3 - "$TIME" <<'PY'
import glob, sys, time, zipfile
stamp = time.strptime(sys.argv[1], "%Y-%m-%d %H:%M:%S UTC")[:6]
def build(src, dst, dirs, drop):
    new = {}
    for d in dirs:
        for f in sorted(glob.glob(d + "/local/pcm4/*.class")):
            new[f[len(d) + 1:]] = open(f, "rb").read()
    with zipfile.ZipFile(src) as old, zipfile.ZipFile(dst, "w", zipfile.ZIP_DEFLATED) as out:
        names = old.namelist()
        for info in old.infolist():
            base = info.filename.rsplit("/", 1)[-1]
            if info.filename in new or any(base.startswith(p) for p in drop):
                continue
            out.writestr(info, old.read(info.filename))
        for name in sorted(new):
            zi = zipfile.ZipInfo(name, stamp); zi.compress_type = zipfile.ZIP_DEFLATED; zi.external_attr = 0o644 << 16
            out.writestr(zi, new[name])
    with zipfile.ZipFile(dst) as z:
        n = z.namelist(); assert len(n) == len(set(n))
        for name in n:
            if name.startswith("local/pcm4/") and name.endswith(".class"):
                assert z.read(name)[7] == 48, name
        print(dst, len(n), "entries")
build("stage6.jar", "out/stage6.jar", ["s6"], ["Stage6Settings"])
build("stage7.jar", "out/stage7.jar", ["s6", "s7"], ["Stage6Settings", "Stage7Page"])
PY
echo "== Stage7WiredTest (widget stubs, -Xverify:all)"
cp ../src/make_stubs.py make_stubs.py
python3 make_stubs.py stubs-src; find stubs-src -name '*.java' > stubs-list
$R eclipse-temurin:17-jdk sh -c "set -e
javac -nowarn -encoding UTF-8 -d s7test -cp out/stage7.jar:stock.jar @stubs-list ../src/$REGION/Stage7Page.java ../src/Stage7PageArt.java ../src/Stage7WiredTest.java ../src/Stage6SettingsClusterTest.java 2>&1 | grep -v ^Note || true
java -Xverify:all -cp s7test:out/stage7.jar:stock.jar local.pcm4.Stage7WiredTest
java -Xverify:all -cp s7test:out/stage7.jar:stock.jar local.pcm4.Stage6SettingsClusterTest"
echo "== every add-on class against stock.jar (Java 8, -Xverify:all)"
cat > vcheck/V.java <<'J'
import java.util.*; import java.util.zip.*;
public class V { public static void main(String[] a) throws Exception {
  ZipFile z = new ZipFile(a[0]); int n = 0;
  for (Enumeration e = z.entries(); e.hasMoreElements();) { String s = ((ZipEntry) e.nextElement()).getName();
    if (!s.endsWith(".class")) continue; String c = s.substring(0, s.length() - 6).replace('/', '.');
    Class.forName(c, true, V.class.getClassLoader()); n++; }
  System.out.println("verified " + n + " classes of " + a[0]); } }
J
$R eclipse-temurin:8-jdk-jammy sh -c 'javac -d vcheck vcheck/V.java && for s in stage6 stage7; do java -Xverify:all -cp vcheck:out/$s.jar:stock.jar V out/$s.jar || exit 1; done'
sha256sum out/*.jar
