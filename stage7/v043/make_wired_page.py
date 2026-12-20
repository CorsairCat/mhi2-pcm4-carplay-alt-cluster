"""Wired Stage7Page from the wireless page source
(wireless-us/hmi/Stage7Page.java): the same page without the wireless items.
0.6.9 source -> wired 0.4.4 (Cluster display row, subtitles applied once
connected); 0.6.10 source -> wired 0.4.6 (row subtitles as two plain Labels);
0.6.11 source -> wired 0.4.7 (entry subtitle too, height follows line count).
The source already holds those changes, so this only removes Flags and its rows.

  make_wired_page.py SRC OUT [cn|us]   us = US MU1476, EU/ER MU1394, P1502
"""
import sys
from pathlib import Path
src, out = Path(sys.argv[1]), Path(sys.argv[2])
region = sys.argv[3] if len(sys.argv) > 3 else "cn"
assert region in ("cn", "us"), region
s = src.read_text()
def sub(a, b, count=1):
    global s
    n = s.count(a)
    assert n == count, (n, a[:120])
    s = s.replace(a, b)

HEAD069 = ''' * 0.6.9: Cluster display (Standard / Cayenne 958), a choice popup like Cluster
 * view, saved through Stage6Settings (own database key) and applied at the
 * next CarPlay connection; row subtitles applied once the rows are connected.
'''
NOTE0610 = ''' *
 * 0.6.10: row subtitles are two plain Labels (as the row headings, which never
 * went blank) instead of a MultiLine: MultiLine.setText rebuilds and detaches
 * its line Labels and hides them by absolute position at paint time, and
 * 0.6.9 still showed empty subtitles on some first entries.
'''
NOTE0611 = ''' * 0.6.11: the same for the CarPlay settings entry in the stock CAR list, and
 * the subtitle height follows its line count as the stock MultiLine did (no
 * empty line under a one-line subtitle).
'''
if HEAD069 + NOTE0610 + NOTE0611 + " */" in s:
    sub(HEAD069 + NOTE0610 + NOTE0611 + " */", ''' * Wired 0.4.7 (0.4.6 + entry subtitle and subtitle height): the 0.6.11 page
 * without any wireless item, plus Cluster display
 * (Standard / Cayenne 958), a choice popup like Cluster view, saved through
 * Stage6Settings (own database key) and applied at the next CarPlay connection.
 * Row and CAR-list entry subtitles are two plain Labels instead of a MultiLine,
 * their height following the line count as the stock MultiLine (no empty line
 * under a one-line subtitle; 0.4.6 could lose the entry subtitle).
 */''')
elif HEAD069 + NOTE0610 + " */" in s:
    sub(HEAD069 + NOTE0610 + " */", ''' * Wired 0.4.6 (0.4.4 + row subtitles as two plain Labels): the 0.6.10 page
 * without any wireless item, plus Cluster display
 * (Standard / Cayenne 958), a choice popup like Cluster view, saved through
 * Stage6Settings (own database key) and applied at the next CarPlay connection.
 * Row subtitles are two plain Labels instead of a MultiLine (0.4.4 could still
 * show empty subtitles on some first entries).
 */''')
else:
    sub(HEAD069 + " */", ''' * Wired 0.4.4 (0.4.3 + row subtitles applied once connected): the 0.6.9 page
 * without any wireless item, plus Cluster display
 * (Standard / Cayenne 958), a choice popup like Cluster view, saved through
 * Stage6Settings (own database key) and applied at the next CarPlay connection.
 */''')
sub('''    /* Item ids (rows[] index): 0-3 cluster controls, 4 cluster display
     * profile, 5-9 the wireless and cluster switches in Flags.KEYS order,
     * 11 Back. ORDER is the list order: cluster map, cluster view, cluster
     * display, turn-by-turn | speed limit, ETA, map zoom | vehicle data, app
     * channel, motion | Back. */
    static final int CLUSTER=0,MODE=1,SPEED=2,ETA=3,PROFILE=4,FLAG_ROW=5,BACK_ROW=11,ROWS=12;
    static final int[] ORDER={CLUSTER,MODE,PROFILE,FLAG_ROW+4,SPEED,ETA,FLAG_ROW+3,FLAG_ROW,FLAG_ROW+1,FLAG_ROW+2,BACK_ROW};''',
'''    /* Item ids (rows[] index): 0-3 cluster controls, 4 cluster display
     * profile, 5 Back. ORDER is the list order: cluster map, cluster view,
     * cluster display | speed limit, ETA, Back. */
    static final int CLUSTER=0,MODE=1,SPEED=2,ETA=3,PROFILE=4,BACK_ROW=5,ROWS=6;
    static final int[] ORDER={CLUSTER,MODE,PROFILE,SPEED,ETA,BACK_ROW};''')
for key in ["Turn guidance", "Next turn and distance", "Map zoom", "Allow map zoom", "Vehicle data",
            "Range and fuel · after reconnect", "Car app", "Wireless only · after reconnect", "Motion data",
            "Steadier map · after reconnect", "Switch not saved - try again"]:
    lines = [l for l in s.split("\n") if l.startswith('            {"' + key + '",')]
    assert len(lines) == 1, key
    sub(lines[0] + "\n", "")
sub('''                case FLAG_ROW: return t("Vehicle data");
                case FLAG_ROW+1: return t("Car app");
                case FLAG_ROW+2: return t("Motion data");
                case FLAG_ROW+3: return t("Map zoom");
                case FLAG_ROW+4: return t("Turn guidance");
''', "")
sub('''        final Flags flags=new Flags();final Popup popup,profiles;''', '''        final Popup popup,profiles;''')
sub('''        String stockTitle;boolean open,stockVisible,flagFailed,uiRefused;''', '''        String stockTitle;boolean open,stockVisible,uiRefused;''')
sub('''            boolean[] on=flags.current(System.currentTimeMillis());
            // Phone-side switches: what it does, then " · after reconnect", one
            // line in the stock description style (0.6.7 short labels).
            for(int i=0;i<Flags.KEYS.length;i++)rows[FLAG_ROW+i].checked(on[i]);
            rows[FLAG_ROW].describe(labels.t("Range and fuel · after reconnect"));
            rows[FLAG_ROW+1].describe(labels.t("Wireless only · after reconnect"));
            rows[FLAG_ROW+2].describe(labels.t("Steadier map · after reconnect"));
            rows[FLAG_ROW+3].describe(labels.t("Allow map zoom"));
            rows[FLAG_ROW+4].describe(labels.t("Next turn and distance"));
''', "")
sub('''            status.setText(flagFailed?labels.t("Switch not saved - try again"):
                uiRefused?labels.t("Settings unavailable - try again"):labels.result(Stage6Settings.currentResult()));''',
    '''            status.setText(uiRefused?labels.t("Settings unavailable - try again"):labels.result(Stage6Settings.currentResult()));''')
sub('''            flagFailed=false;uiRefused=false;''', '''            uiRefused=false;''')
sub('''            if(id>=FLAG_ROW && id<FLAG_ROW+Flags.KEYS.length) {
                // The root keeper applies the request within about 10 s; the
                // switch shows the requested state meanwhile (Flags.current).
                int i=id-FLAG_ROW;long now=System.currentTimeMillis();
                boolean next=!flags.current(now)[i];
                flagFailed=!flags.request(i,next,now);refresh();
                health((flagFailed?"NOT QUEUED ":"QUEUED ")+Flags.KEYS[i]+"="+(next?1:0));
                return;
            }
''', "")
sub('''            boolean accepted=Stage6Settings.selectFromUi(action);uiRefused=!accepted;flagFailed=false;refresh();''',
    '''            boolean accepted=Stage6Settings.selectFromUi(action);uiRefused=!accepted;refresh();''')
sub('''            boolean switchable=index==CLUSTER || index==SPEED || index==ETA || (index>=FLAG_ROW && index<FLAG_ROW+Flags.KEYS.length);''',
    '''            boolean switchable=index==CLUSTER || index==SPEED || index==ETA;''')
start = s.index('''    /**
     * A21 wireless switches.''')
s = s[:start].rstrip() + "\n}\n"
assert "Flags" not in s and "FLAG_ROW" not in s and "flagFailed" not in s, [l for l in s.split("\n") if "Flag" in l]
if region == "us":
    # wireless-us/hmi/us/us-stage7page.patch: stock isInited(), GT4 mask of type 17.
    sub('''        java.lang.reflect.Field initialized=Widget.class.getDeclaredField("inited");
        initialized.setAccessible(true);
        if(initialized.getBoolean(root) || find(root,MARKER)!=null)return original;''',
        '''        if(root.isInited() || find(root,MARKER)!=null)return original;''')
    sub('''        /** The type whose dial mask type 14 (Cayman GT4) uses: CN K0816 shows the
         * Cayman overlay (1100177, type 0); US/ER/P1502 show 1100311, the
         * shape of 1100375 (type 17). */
        static final int GT4_AS=0;''', '''        /** The type whose dial mask type 14 (Cayman GT4) uses: US/ER/P1502 show
         * 1100311, the shape of 1100375 (type 17). */
        static final int GT4_AS=17;''')
out.write_text(s)
print("wired page", len(s.split("\n")), "lines")
