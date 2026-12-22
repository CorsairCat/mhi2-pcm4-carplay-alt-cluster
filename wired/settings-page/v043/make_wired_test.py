"""Stage7WiredTest from the 0.6.8 Stage7FlagsTest: same page checks minus the
wireless switches, plus the Cluster display row and popup."""
import sys
from pathlib import Path
src, out = Path(sys.argv[1]), Path(sys.argv[2])
s = src.read_text()
def sub(a, b, count=1):
    global s
    n = s.count(a)
    assert n == count, (n, a[:160])
    s = s.replace(a, b)
def cut(start, end, repl=""):
    global s
    i = s.index(start); j = s.index(end, i)
    s = s[:i] + repl + s[j:]
s = s.replace("Stage7FlagsTest", "Stage7WiredTest")
sub(''' * and its wireless switches, on the widget stubs''', ''' * and the wired 0.4.3 Cluster display choice, on the widget stubs''')
sub('''    static void profile(int p) throws Exception {''', '''    static void cluster(int c) throws Exception {
        java.lang.reflect.Field f = Stage6Settings.class.getDeclaredField("uiCluster");
        f.setAccessible(true);
        f.setInt(null, c);
    }

    static void profile(int p) throws Exception {''')
sub('''        File state = new File(dir, "pcm4-flags-state"), request = new File(dir, "pcm4-flags-request");
        Stage7Page.Flags.statePath = state.getPath();
        Stage7Page.Flags.requestPath = request.getPath();
''', '')
cut('''            /* Parsing and defaults''', '''            /* The page: the stock list place''')
sub('''            state.delete();
            profile(-1);''', '''            profile(-1);
            cluster(-1);''')
cut('''            String[] names = { "Vehicle data",''', '''            /* Unknown profile: cluster view shows unavailable''', '''            check(panel.rows[Stage7Page.PROFILE].text.getText().equals("Cluster display")
                && panel.rows[Stage7Page.CLUSTER].text.getText().equals("Cluster map")
                && panel.rows[Stage7Page.ETA].text.getText().equals("Arrival time"), "headings");
            check(panel.rows.length == 6 && Stage7Page.ORDER.length == 6 && Stage7Page.ORDER[2] == Stage7Page.PROFILE, "wired items");
            check(panel.rows[Stage7Page.MODE].tick == null && panel.rows[Stage7Page.BACK_ROW].tick == null
                && panel.rows[Stage7Page.PROFILE].tick == null
                && panel.rows[Stage7Page.CLUSTER].tick != null && panel.rows[Stage7Page.SPEED].tick != null, "ticks");
            check(panel.rows[Stage7Page.BACK_ROW].text.getText().equals("Back to vehicle settings"), "back item");
            check(panel.profiles.getParent() == root && !panel.profiles.isVisible(), "display popup attached, hidden");
            /* Unknown cluster profile: unavailable, no popup, greyed. */
            check(panel.rows[Stage7Page.PROFILE].description.getText().equals("Unavailable")
                && !panel.rows[Stage7Page.PROFILE].isEnabled(), "unknown cluster profile");
            panel.rows[Stage7Page.PROFILE].fireEvent();
            check(!panel.profiles.isVisible(), "no display popup without settings");
''')
cut('''            /* Switch taps: request written, switch shows it. */''', '''            /* Cluster view popup (profile known''', '''            /* Cluster display popup: Standard / Cayenne 958, the saved choice ticked;
               choosing another queues the setting (no DB worker on the host: refused). */
            cluster(0);
            panel.refresh();
            check(panel.rows[Stage7Page.PROFILE].description.getText().equals("Standard · after reconnect")
                && panel.rows[Stage7Page.PROFILE].isEnabled(), "standard shown");
            panel.rows[Stage7Page.PROFILE].fireEvent();
            Stage7Page.Popup display = panel.profiles;
            check(display.open && display.isVisible() && Widget.focus == display.list && display.names.length == 2
                && display.heading.getText().equals("Cluster display") && display.names[0].getText().equals("Standard")
                && display.names[1].getText().equals("Cayenne 958") && display.ticks[0].isChecked() && !display.ticks[1].isChecked(), "display popup");
            check(display.getX() == 5 && display.getY() == 20 && display.getWidth() == 790 && display.getHeight() == 417, "display popup geometry");
            check(panel.shownPopup() == display && !panel.popup.open, "one popup");
            check(Stage7Page.back(root, new KeyEvent(15), true) && !display.isVisible() && panel.open && Widget.focus == panel, "back closes display popup");
            panel.rows[Stage7Page.PROFILE].fireEvent();
            display.choices[0].fireEvent();
            check(!display.isVisible() && panel.status.getText().equals("Database not loaded"), "same display choice: nothing queued");
            panel.rows[Stage7Page.PROFILE].fireEvent();
            display.ticks[1].fireEvent();
            check(!display.isVisible() && panel.status.getText().equals("Settings unavailable - try again"), "cayenne requested " + panel.status.getText());
            check(!Stage6Settings.selectFromUi("cluster-profile-bogus"), "unknown action refused");
            cluster(1);
            panel.refresh();
            check(panel.rows[Stage7Page.PROFILE].description.getText().equals("Cayenne 958 · after reconnect"), "cayenne shown");
            panel.rows[Stage7Page.PROFILE].fireEvent();
            check(!display.ticks[0].isChecked() && display.ticks[1].isChecked(), "cayenne ticked");
            {
                java.util.ArrayList kids = root.getChildren();
                check(kids.get(kids.size() - 1) == display, "display popup topmost");
            }
            display.closer.fireEvent();
            check(!display.open && Widget.focus == panel, "display close button");
            check(new Stage7Page.Text(java.util.Locale.GERMAN).t("Saved - reconnect CarPlay to apply").equals("Gespeichert. CarPlay neu verbinden.")
                && new Stage7Page.Text(java.util.Locale.SIMPLIFIED_CHINESE).profileName(0).equals("标准"), "display strings");
            cluster(-1);

''')
sub('''            check(!popup.isVisible() && panel.status.getText().equals("Database not loaded"), "same choice");''',
    '''            check(!popup.isVisible() && panel.status.getText().startsWith("Database not loaded") || panel.status.getText().equals("Settings unavailable - try again"), "same choice " + panel.status.getText());''')
cut('''            /* Back key and item; reopen shows the state file. */''', '''            /* Languages:''', '''            /* Back key and item. */
            entry.fireEvent();
            check(Stage7Page.back(root, new KeyEvent(15), true) && !panel.open && list.isVisible(), "back key");
            entry.fireEvent();
            panel.rows[Stage7Page.BACK_ROW].fireEvent();
            check(!panel.open && list.isVisible() && Widget.focus == list
                && ((Label)Stage7Page.find(root, "screenTitleLabel")).getText().equals("Car settings"), "back item closes");
            /* A refused request is shown in the title bar status; reopening clears it. */
            entry.fireEvent();
            Stage7Page.leaving(root);
            entry.fireEvent();
            check(panel.status.getText().equals("Database not loaded"), "failure cleared");
            Stage7Page.leaving(root);

''')
# language table: title, cluster display, standard note, cluster map, show map
i = s.index('            String[][] lang = {'); j = s.index('            };', i) + len('            };')
s = s[:i] + '''            String[][] lang = {
                { "zh", "CN", "CarPlay 设置", "仪表盘显示屏", "标准 · 重连后生效", "仪表盘地图", "在仪表盘显示地图" },
                { "zh", "TW", "CarPlay 設定", "儀錶板顯示屏", "標準 · 重連後生效", "儀錶板地圖", "在儀錶板顯示地圖" },
                { "de", "DE", "CarPlay-Einstellungen", "Kombi-Display", "Standard · neu verbinden", "Kombi-Karte", "Karte im Kombi anzeigen" },
                { "fr", "CA", "Réglages CarPlay", "Écran du combiné", "Standard · reconnexion", "Carte au combiné", "Afficher la carte au combiné" },
                { "it", "IT", "Impostazioni CarPlay", "Display del quadro", "Standard · ricollega", "Mappa nel quadro", "Mostra la mappa nel quadro" },
                { "es", "MX", "Ajustes de CarPlay", "Pantalla del cuadro", "Estándar · reconectar", "Mapa en el cuadro", "Mostrar el mapa en el cuadro" },
                { "ja", "JP", "CarPlay settings", "Cluster display", "Standard · after reconnect", "Cluster map", "Show the map in the cluster" },
            };''' + s[j:]
sub('''                    for (int i = 0; i < 5; i++) check(e.panel.rows[5 + i].text.getText().equals(lang[k][3 + i]), tag + " " + i);
                    check(e.panel.rows[5].description.getText().equals(lang[k][8]) && e.panel.rows[Stage7Page.CLUSTER].text.getText().equals(lang[k][9])
                        && e.panel.labels.t("Show the map in the cluster").equals(lang[k][10])
                        && e.panel.rows[7].description.getText().equals(lang[k][11]), tag + " note");''',
'''                    check(e.panel.rows[Stage7Page.PROFILE].text.getText().equals(lang[k][3]), tag + " display");
                    check(e.panel.rows[Stage7Page.PROFILE].description.getText().equals(lang[k][4]) && e.panel.rows[Stage7Page.CLUSTER].text.getText().equals(lang[k][5])
                        && e.panel.labels.t("Show the map in the cluster").equals(lang[k][6]), tag + " note");''')
sub('''                    Stage7Page.decorate(r, "add\\n");
                    r.connectTree();''', '''                    cluster(0);
                    Stage7Page.decorate(r, "add\\n");
                    r.connectTree();''')
# Two popups (cluster view + cluster display) under the root.
sub("root.getChildren().size() == 7 + L", "root.getChildren().size() == 8 + L")
sub('''&& plain.getChildren().size() == 7, "fade bitmap missing: stock tree");''', '''&& plain.getChildren().size() == 8, "fade bitmap missing: stock tree (both popups)");''')
sub('''&& root.getChildren().size() == 7 && root.getChildren().get(1) == car, "no cockpit without bitmaps");''', '''&& root.getChildren().size() == 8 && root.getChildren().get(1) == car, "no cockpit without bitmaps (two popups)");''')
# The display popup test leaves a refused request; start the view checks clean.
sub('''                && new Stage7Page.Text(java.util.Locale.SIMPLIFIED_CHINESE).profileName(0).equals("标准"), "display strings");
            cluster(-1);
''', '''                && new Stage7Page.Text(java.util.Locale.SIMPLIFIED_CHINESE).profileName(0).equals("标准"), "display strings");
            cluster(-1);
            panel.uiRefused = false;
            panel.refresh();
''')
sub('''check(!popup.isVisible() && panel.status.getText().startsWith("Database not loaded") || panel.status.getText().equals("Settings unavailable - try again"), "same choice " + panel.status.getText());''', '''check(!popup.isVisible() && panel.status.getText().equals("Database not loaded"), "same choice");''')
i = s.index('        System.out.println("Stage7WiredTest: ok'); j = s.index(');', i) + 2
s = s[:i] + '''        System.out.println("Stage7WiredTest: ok (wired 0.4.4: no wireless items; Cluster display row and popup "
            + "(Standard / Cayenne 958, Back, close, topmost, refused request); B1 layout with stock checkboxes, cluster view "
            + "popup, title bar status, Back key and item, en/de/fr/it/es/zh-CN/zh-TW strings; cockpit shown, hidden, restored, "
            + "fallbacks, own fade, bar crop; masked dial previews; save repaint; row subtitles applied on first paint after connect)");''' + s[j:]
assert "Flags" not in s and "rows[5]" not in s and "rows[11]" not in s, [l for l in s.split("\n") if "Flags" in l or "rows[5]" in l or "rows[11]" in l]
out.write_text(s)
print("wired test", len(s.split("\n")), "lines")
