#!/bin/bash
# Compile both complete Java variants against the saved MU1476 stock classes.
set -euo pipefail
cd "$(dirname "$0")/../../.."
# Reuse the selected stable runtime classes; never an old remote Stage5 JAR.
python3 - <<'PYBASE'
from pathlib import Path
import os,zipfile
source=Path(os.environ.get('PCM4_JAVA_BASE','private/releases/complete-build/pcm4-cluster-addon-stage6.jar'))
base=Path('private/releases/complete-build/stage5-stable-base.jar')
with zipfile.ZipFile(source) as old,zipfile.ZipFile(base,'w',zipfile.ZIP_DEFLATED) as new:
    assert 'local/pcm4/ProjectionBridge.class' in old.namelist()
    assert 'com/elektrobit/hmi/widgets/core/ScreenWidget.class' not in old.namelist(),'Use Stage6 base, not Stage7'
    for name in old.namelist():
        if name.startswith(('local/pcm4/Stage6','de/audi/tghu/storage/PCM4Stage6Flush')) or name=='de/audi/tghu/storage/StorageAccess.class':continue
        new.writestr(name,old.read(name))
print('Stable Java base:',source)
PYBASE
scp private/releases/complete-build/stage5-stable-base.jar home:dev/pcm4-qnx-toolchain/pcm4-project/stage6/stage5-addon.jar
# The build host keeps the historical pcm4-project/stage6 and stage7 folder names.
tar -s ',^wired/installer,stage6,' -s ',^wired/settings-page,stage7,' -cf - wired/installer/java wired/installer/tests wired/installer/tools wired/settings-page/java wired/settings-page/tests wired/settings-page/tools |
 ssh -o ClearAllForwardings=yes home 'tar -xf - -C ~/dev/pcm4-qnx-toolchain/pcm4-project'
ssh -o ClearAllForwardings=yes home 'bash -s' <<'REMOTE'
set -euo pipefail
cd "$HOME/dev/pcm4-qnx-toolchain/pcm4-project"
bash stage6/tools/build-java-home.sh
stage6_build=$(cat stage6/latest-java-build.txt)
cp "$stage6_build/pcm4-cluster-addon-stage6.jar" stage7/stage6-addon.jar
bash stage7/tools/build-java-home.sh
REMOTE
stage6_build=$(ssh -o ClearAllForwardings=yes home 'cat ~/dev/pcm4-qnx-toolchain/pcm4-project/stage6/latest-java-build.txt')
stage7_build=$(ssh -o ClearAllForwardings=yes home 'cat ~/dev/pcm4-qnx-toolchain/pcm4-project/stage7/latest-java-build.txt')
mkdir -p private/releases/complete-build
scp "home:$stage6_build/pcm4-cluster-addon-stage6.jar" "home:$stage7_build/pcm4-cluster-addon-stage7.jar" private/releases/complete-build/
