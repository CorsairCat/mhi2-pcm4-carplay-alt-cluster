#!/bin/bash
# build-apps.sh SRC OUT [cn] [us] [mu1022] : the app framework (0.8.0) add-on jars and the car app.
# GPL-3.0-only. Runs on home only (sudo -n docker; eclipse-temurin 8 + 17 images). Work dirs under OUT.
#
#   SRC  wireless-us/hmi of a repo checkout
#   OUT  output dir (made; must not exist)
#
# Inputs (env, each checked against its pinned sha256):
#   BASE_CN, BASE_US, BASE_MU1022   the last shipped add-on jars (0.7.19 cn/us, 0.7.20 mu1022)
#   STOCK_CN, STOCK_US, STOCK_MU1022 the converted stock lsd.jxe jars (class library included)
#   ASM                              dir with the asm-9.7 jars
#
# Per family OUT/FAMILY/addon-callback.jar = the base jar with
#   - Pcm4acPage, Pcm4acPage$Panel, Pcm4acPage$Text recompiled (the Apps row; every other
#     page class must recompile byte-identical to the base: the edits keep source lines);
#   - local/pcm4/Pcm4acApps* and local/pcm4/api/* appended (the core and Host API level 1);
#   - nothing else changed (checked entry by entry; OUT/FAMILY/diff.txt).
# The core is compiled twice: for the jar (as the page, JDK boot classes) and once with the
# stock jar as the only boot class path, so any Java API the unit's J9 lacks fails the build.
# Tests: Pcm4acPageTest and Pcm4acAppsTest on the widget stubs, java -Xverify:all of the new
# and changed classes against the stock jar (some shipped stock-patch classes need bundles
# outside lsd.jxe, so not every base class loads on a desktop JVM). The car app (OUT/apps/carapp) is built once (US stock as
# boot class path; it uses local.pcm4.api only) with CarAppTest.
set -euo pipefail
SRC=$(cd "$1" && pwd); OUT=$2; shift 2
FAMILIES=${*:-cn us mu1022}
test ! -e "$OUT"; mkdir -p "$OUT"; OUT=$(cd "$OUT" && pwd)
CP=asm-9.7.jar:asm-tree-9.7.jar:asm-analysis-9.7.jar:asm-util-9.7.jar
U="-u $(id -u):$(id -g)"
pin() { echo "$2  $1" | sha256sum -c --quiet || { echo "pin failed: $1" >&2; exit 1; }; }

build_family() {
  F=$1
  case $F in
  cn)     BASE=$BASE_CN;     BASE_SHA=bd614d349dbbbfbf008ba8db742bfd09e43a4f08ce44adf7fb9c952c2482b4c9
          STOCK=$STOCK_CN;   STOCK_SHA=3b38e5f544bb3d6cad3781b197324d3cbbc6dea140971431e31ede8a0dce55d6; PAGE=cn; FAM=cn ;;
  us)     BASE=$BASE_US;     BASE_SHA=fa33728cdbdf34cf25c5e848c4f48bb1459a8127f3f725ec5154269fb943b739
          STOCK=$STOCK_US;   STOCK_SHA=f85ce4608c41d4da33586efb2a85e2c1c3d4149b715c4c5b62b13fec5067fa50; PAGE=us; FAM=us ;;
  mu1022) BASE=$BASE_MU1022; BASE_SHA=9b810b98b5b883792a69b7b2e96f9ce110bacb3d179f2f8cd37eee4372d998d2
          STOCK=$STOCK_MU1022; STOCK_SHA=d56e36ae9f649045559983e56d8968bf2167de4a5331bedddba02194c4dd7fba; PAGE=us; FAM=us ;;
  *) echo "family cn|us|mu1022" >&2; exit 2 ;;
  esac
  pin "$BASE" "$BASE_SHA"; pin "$STOCK" "$STOCK_SHA"
  echo "== $F"
  W=$OUT/$F; mkdir -p "$W"/{page,src/api,src/core,c-new,c-j9,stubs,t,vcheck,testapp}
  cp "$BASE" "$W/base.jar"; cp "$STOCK" "$W/stock.jar"; cp "$ASM"/asm-*.jar "$W/"
  cp "$SRC/Pcm4acPage.java" "$SRC/Pcm4acPageArt.java" "$SRC/Pcm4acPageTest.java" "$SRC/make_stubs.py" "$W/page/"
  [ $PAGE = us ] && (cd "$W/page" && patch -s --no-backup-if-mismatch Pcm4acPage.java < "$SRC/us/us-page.patch")
  cp -R "$SRC/apps/api/." "$W/src/api/"
  cp "$SRC"/apps/core/*.java "$W/src/core/"
  sed -i "s/@FAMILY@/$FAM/" "$W/src/core/Pcm4acAppsFamily.java"
  grep -q "\"$FAM\"" "$W/src/core/Pcm4acAppsFamily.java"
  cp "$SRC/apps/tools/AdapterGen.java" "$SRC/apps/tests/Pcm4acAppsTest.java" "$W/t/"
  cp -R "$SRC/apps/tests/testapp/." "$W/testapp/"
  cp "$SRC/apps/carapp/app.properties" "$W/app.properties"
  cd "$W"
  D="sudo -n docker run --rm --network none $U -v $W:/w -w /w"
  API=$(cd "$W" && find src/api -name '*.java' | sort | tr '\n' ' ')
  CORE=$(cd "$W" && find src/core -name '*.java' | sort | tr '\n' ' ')
  echo "-- comfort adapter (stock DSICarComfortListener)"
  $D eclipse-temurin:17-jdk sh -c "javac -nowarn -d t -cp $CP t/AdapterGen.java && java -cp t:$CP AdapterGen stock.jar c-new local/pcm4/Pcm4acAppsComfortAdapter org/dsi/ifc/carcomfort/DSICarComfortListener"
  cp -R c-new/local c-j9/
  echo "-- page + core (Java 1.4)"
  $D eclipse-temurin:8-jdk-jammy sh -c "javac -nowarn -encoding UTF-8 -source 1.4 -target 1.4 -cp c-new:base.jar:stock.jar -d c-new page/Pcm4acPage.java page/Pcm4acPageArt.java $API $CORE" 2>&1 | grep -v "warning\|^Note" || true
  test -s c-new/local/pcm4/Pcm4acApps.class && test -s c-new/local/pcm4/api/Host.class && test -s 'c-new/local/pcm4/Pcm4acPage$Panel.class'
  echo "-- J9 API check: stock jar as the only boot class path"
  $D eclipse-temurin:8-jdk-jammy sh -c "javac -nowarn -encoding UTF-8 -source 1.4 -target 1.4 -bootclasspath stock.jar:base.jar -extdirs '' -cp c-j9 -d c-j9 page/Pcm4acPage.java page/Pcm4acPageArt.java $API $CORE" 2>&1 | grep -v "warning\|^Note" || true
  test -s c-j9/local/pcm4/Pcm4acApps.class && test -s c-j9/local/pcm4/Pcm4acAppsRunner.class
  python3 -I - "$F" <<'PY'
import zipfile, glob, sys, hashlib
F = sys.argv[1]
z = zipfile.ZipFile('base.jar'); names = z.namelist(); have = set(names)
def classes(d):
    return {f[len(d) + 1:]: open(f, 'rb').read() for f in glob.glob(d + '/local/pcm4/**/*.class', recursive=True)}
new = classes('c-new'); j9 = classes('c-j9')
assert set(new) == set(j9), ('J9 check compiled other classes', sorted(set(new) ^ set(j9)))
assert all(v[7] == 48 for v in new.values()), 'not Java 1.4'
changed = sorted(n for n in new if n in have and z.read(n) != new[n])
added = sorted(n for n in new if n not in have)
same = sorted(n for n in new if n in have and z.read(n) == new[n])
allowed = {'local/pcm4/Pcm4acPage.class', 'local/pcm4/Pcm4acPage$Panel.class', 'local/pcm4/Pcm4acPage$Text.class'}
assert set(changed) == allowed, ('changed existing classes', changed)
assert all(n.startswith('local/pcm4/Pcm4acApps') or n.startswith('local/pcm4/api/') for n in added), added
page = sorted(n for n in have if n.startswith('local/pcm4/Pcm4acPage'))
assert set(page) <= set(new), ('page classes not rebuilt', sorted(set(page) - set(new)))
out = zipfile.ZipFile('addon-callback.jar', 'w')
for info in z.infolist():
    i = zipfile.ZipInfo(info.filename, info.date_time); i.compress_type = info.compress_type
    i.external_attr = info.external_attr; i.extra = info.extra; i.create_system = info.create_system
    out.writestr(i, new[info.filename] if info.filename in changed else z.read(info.filename))
for n in added:
    i = zipfile.ZipInfo(n, (1980, 1, 1, 0, 0, 0)); i.compress_type = zipfile.ZIP_DEFLATED; i.external_attr = 0o644 << 16
    out.writestr(i, new[n])
out.close()
o = zipfile.ZipFile('addon-callback.jar'); on = o.namelist()
assert len(on) == len(set(on)) and on[:len(names)] == names
sha = lambda b: hashlib.sha256(b).hexdigest()
lines = ['app framework add-on, %s: class-by-class comparison with the base jar' % F,
         'base %s  %d entries' % (sha(open('base.jar', 'rb').read()), len(names)),
         'new  %s  %d entries' % (sha(open('addon-callback.jar', 'rb').read()), len(on)), '']
ident = 0
for n in on:
    d = o.read(n)
    if n not in have: lines.append('NEW      %s  %6d  %s' % (sha(d)[:16], len(d), n))
    elif d != z.read(n): lines.append('CHANGED  %s  %6d  %s  (base %s %d)' % (sha(d)[:16], len(d), n, sha(z.read(n))[:16], len(z.read(n))))
    else: ident += 1
lines.insert(4, 'identical entries: %d of %d base entries; changed: %d; new: %d; removed: 0' % (ident, len(names), len(changed), len(added)))
lines.append('')
lines.append('page classes recompiled byte-identical to the base (kept): %d' % len(same))
open('diff.txt', 'w').write('\n'.join(lines) + '\n')
print('\n'.join(lines[:5]))
PY
  echo "-- java -Xverify:all of the new and changed classes against the stock jar"
  cat > vcheck/V.java <<'JAVA'
import java.util.*; import java.util.zip.*;
public class V { public static void main(String[] a) throws Exception {
  ZipFile z = new ZipFile(a[0]); int n = 0;
  for (Enumeration e = z.entries(); e.hasMoreElements();) { String s = ((ZipEntry) e.nextElement()).getName();
    if (!s.endsWith(".class")) continue; String c = s.substring(0, s.length() - 6).replace('/', '.');
    if (!c.startsWith("local.pcm4.Pcm4acApps") && !c.startsWith("local.pcm4.api.") && !c.startsWith("local.pcm4.Pcm4acPage")) continue;
    try { Class.forName(c, true, V.class.getClassLoader()); }
    catch (Throwable t) {
      // SDSHMIListener's static initialiser asks the PCM runtime: verified if the failure is from its own <clinit>.
      Throwable r = t instanceof ExceptionInInitializerError && t.getCause() != null ? t.getCause() : t;
      boolean clinit = false; StackTraceElement[] f = r.getStackTrace();
      for (int i = 0; i < f.length; i++) if (f[i].getClassName().equals(c) && f[i].getMethodName().equals("<clinit>")) clinit = true;
      if (!c.equals("de.audi.app.sdsmanager.SDSHMIListener") || r instanceof VerifyError || !clinit) throw t;
    }
    n++; }
  System.out.println("verified " + n + " classes of " + a[0]); } }
JAVA
  $D eclipse-temurin:8-jdk-jammy sh -c 'javac -nowarn -d vcheck vcheck/V.java && java -Xverify:all -cp vcheck:addon-callback.jar:stock.jar V addon-callback.jar' 2>&1 | tail -1
  echo "-- host tests on the widget stubs"
  python3 -I page/make_stubs.py stubs
  find stubs -name '*.java' | sort > stubs.list
  $D eclipse-temurin:8-jdk-jammy sh -c "set -e
    mkdir -p testapp-classes t-classes
    javac -nowarn -encoding UTF-8 -source 1.4 -target 1.4 -bootclasspath stock.jar -extdirs '' -d testapp-classes -cp c-new testapp/local/pcm4/testapp/Probe.java 2>&1 | grep -v 'warning' || true
    javac -nowarn -encoding UTF-8 -d t-classes -cp c-new:base.jar:stock.jar @stubs.list page/Pcm4acPage.java page/Pcm4acPageArt.java page/Pcm4acPageTest.java $API $CORE t/Pcm4acAppsTest.java 2>&1 | grep -v '^Note' || true
    cp -R c-new/local/pcm4/Pcm4acAppsComfortAdapter.class t-classes/local/pcm4/
    echo '-- settings page'; java -Xverify:all -cp t-classes:base.jar:stock.jar local.pcm4.Pcm4acPageTest
    echo '-- app framework'; java -Xverify:all -cp t-classes:base.jar:stock.jar local.pcm4.Pcm4acAppsTest /tmp/appstest testapp-classes /w
    " 2>&1 | grep -v "^Note" | tail -8
  sha256sum addon-callback.jar
  cd "$OUT"
}

build_carapp() {
  pin "$STOCK_US" f85ce4608c41d4da33586efb2a85e2c1c3d4149b715c4c5b62b13fec5067fa50
  echo "== car app"
  W=$OUT/carapp-build; mkdir -p "$W"/{api,src,tests,c-api,c-app,c-test}
  cp "$STOCK_US" "$W/stock.jar"
  cp -R "$SRC/apps/api/." "$W/api/"; cp -R "$SRC/apps/carapp/local" "$W/src/"; cp -R "$SRC/apps/carapp/tests/." "$W/tests/"
  cd "$W"
  D="sudo -n docker run --rm --network none $U -v $W:/w -w /w"
  $D eclipse-temurin:8-jdk-jammy sh -c "set -e
    javac -nowarn -encoding UTF-8 -source 1.4 -target 1.4 -bootclasspath stock.jar -extdirs '' -d c-api \$(find api -name '*.java')
    javac -nowarn -encoding UTF-8 -source 1.4 -target 1.4 -bootclasspath stock.jar -extdirs '' -cp c-api -d c-app \$(find src -name '*.java')
    javac -nowarn -encoding UTF-8 -d c-test -cp c-app:c-api \$(find tests -name '*.java')
    java -Xverify:all -cp c-test:c-app:c-api local.pcm4.carapp.CarAppTest" 2>&1 | grep -v "warning\|^Note"
  mkdir -p "$OUT/apps/carapp"
  python3 -I - "$SRC/apps/carapp" "$OUT/apps/carapp" <<'PY'
import glob, os, sys, zipfile, hashlib
src, out = sys.argv[1], sys.argv[2]
classes = sorted(glob.glob('c-app/local/pcm4/carapp/*.class'))
assert classes and all(open(c, 'rb').read()[7] == 48 for c in classes)
art = sorted(glob.glob(src + '/art/*.png'))
assert len(art) == 8
z = zipfile.ZipFile(out + '/app.jar', 'w')
def add(name, data):
    i = zipfile.ZipInfo(name, (1980, 1, 1, 0, 0, 0)); i.compress_type = zipfile.ZIP_DEFLATED; i.external_attr = 0o644 << 16
    z.writestr(i, data)
for c in classes: add(c[len('c-app/'):], open(c, 'rb').read())
for a in art: add('art/' + os.path.basename(a), open(a, 'rb').read())
z.close()
open(out + '/app.properties', 'wb').write(open(src + '/app.properties', 'rb').read())
jar = open(out + '/app.jar', 'rb').read()
assert len(jar) <= 524288
print('carapp app.jar %d bytes sha256 %s' % (len(jar), hashlib.sha256(jar).hexdigest()))
props = open(out + '/app.properties', 'rb').read()
rows = ''.join('%s  carapp/%s\n' % (hashlib.sha256(d).hexdigest(), n) for n, d in (('app.jar', jar), ('app.properties', props)))
open(os.path.dirname(out) + '/apps.sha256', 'w').write(rows)
print('apps.sha256 %s' % hashlib.sha256(rows.encode()).hexdigest())
PY
  cd "$OUT"
}

build_carapp
for f in $FAMILIES; do build_family "$f"; done
echo BUILD DONE
