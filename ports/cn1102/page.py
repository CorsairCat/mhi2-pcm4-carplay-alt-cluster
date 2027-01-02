"""Reuse upstream labels, persisted settings format, and install record for the JP UI."""
from pathlib import Path

def page_sources(hmi, here, tmp, pinned):
    base=(hmi/'Pcm4acPage.java').read_text()
    def part(a,b):
        start=base.index(a)
        return base[start:base.index(b,start)]
    shared=part('    static final int CLUSTER=','    /* CAR colorArrays')
    shared+='    private static int healthWrites;\n'
    shared+=part('    private static String mode()', '    static Widget find(')
    shared=shared.replace('LASTMODE_HOME=40','LASTMODE_HOME=54').replace('Home (40)','MyScreen (54)')
    if 'LASTMODE_HOME=54' not in shared: raise ValueError('JP home mapping missing')
    shared+=part('    static String where(', '    static Screen decorate(')
    shared+=part('    private static Locale displayLocale()', '    static Label label(')
    shared+=base[base.index('    static final class Flags {'):].rstrip()[:-1]
    # The pinned JP hotspot tries video bundling by default. Preserve that
    # default until the keeper publishes its first state. Early startup is opt-in.
    defaults='static final boolean[] DEFAULTS={true,false,true,true,true,false,false};'
    if shared.count(defaults)!=1: raise ValueError('Review upstream flag defaults')
    shared=shared.replace(defaults,'static final boolean[] DEFAULTS={true,false,true,true,true,true,false};')
    shared=shared.replace('Widget.framework','AbstractWidget.framework')
    src=(here/'CNPage.java.in').read_text()
    src=src.replace('    // JP_DEVICES',(here/'JPDevices.java.in').read_text())
    (tmp/'Pcm4acPage.java').write_text(src.replace('    // UPSTREAM_PAGE_MODEL',shared))
    # One guarded factory return. The new controls own their input and lifetime.
    # No modifications to global screen, key or popup dispatch.
    src=(hmi/'base/PatchPage.java').read_text()
    src=src.replace('porschehigh/CarScreenFactory','pgen2high/CarScreenFactory')
    src=src.replace('porschehigh/CarScreenBag3','pgen2high/CarScreenBag1').replace('"carSettingsCar"','"carSettings"')
    src=src[:src.index('            if(owner.equals(SCREEN)')]+src[src.index('        }\n        check(sites=='):]
    src=src.replace('sites==(owner.equals(FACTORY)?1:3)','sites==1').replace('MU1476','JP1102')
    src=src.replace('9f0e9c3733dc1d82826b0fc78b5232960c010f4e8760508c9b16722afb16e5ef',pinned)
    src=src.replace('&&!content.containsKey(SCREEN+".class")','')
    src='\n'.join(l for l in src.splitlines() if 'content.put(SCREEN+' not in l and 'static final String SCREEN=' not in l)
    src=src.replace('x.add(new MethodInsnNode(INVOKESTATIC,HELPER,"decorate","(Lde/audi/atip/hmi/view/Screen;)',
                    'x.add(new VarInsnNode(ILOAD,2));x.add(new MethodInsnNode(INVOKESTATIC,HELPER,"decorate","(Lde/audi/atip/hmi/view/Screen;I)')
    if 'SCREEN' in src or 'ILOAD,2' not in src or pinned not in src: raise ValueError('JP page patch drift')
    (tmp/'PatchPage.java').write_text(src)
