/*
 * PCM4 app framework core. GPL-3.0-only.
 */
package local.pcm4;

/**
 * Texts of the Apps row, list and messages, in the settings page's columns
 * (Pcm4acPage.Text): en, de, fr, it, es, zh-CN, zh-TW, ja, ru.
 * "%n" and "%m" are numbers.
 */
final class Pcm4acAppsText {
    static final String[][] S = {
        {"Apps","Apps","Applis","App","Apps","应用","應用程式","アプリ","Приложения"},
        {"No apps installed","Keine Apps installiert","Aucune appli installée","Nessuna app installata","No hay apps instaladas","未安装应用","未安裝應用程式","アプリ未導入","Нет приложений"},
        {"%n installed · %m on","%n installiert · %m ein","%n installées · %m actives","%n installate · %m attive","%n instaladas · %m activas","已安装 %n 个 · 已开启 %m 个","已安裝 %n 個 · 已開啟 %m 個","%n 個導入 · %m 個オン","Установлено: %n · вкл.: %m"},
        {"All apps switched off","Alle Apps ausgeschaltet","Toutes les applis désactivées","Tutte le app disattivate","Todas las apps desactivadas","所有应用已关闭","所有應用程式已關閉","全アプリ停止中","Все приложения выключены"},
        {"On","Ein","Activée","Attiva","Activada","开","開","オン","Вкл."},
        {"Off","Aus","Désactivée","Disattivata","Desactivada","关","關","オフ","Выкл."},
        {"Off after two failures","Aus nach zwei Fehlern","Désactivée après deux erreurs","Disattivata dopo due errori","Desactivada tras dos fallos","两次故障后已关闭","兩次故障後已關閉","2 回の不具合でオフ","Выкл. после двух сбоев"},
        {"Off after a restart while open","Aus nach Neustart","Désactivée après un redémarrage","Disattivata dopo un riavvio","Desactivada tras un reinicio","打开时重启后已关闭","開啟時重新啟動後已關閉","起動中の再起動でオフ","Выкл. после перезапуска"},
        {"Not allowed - install from the card","Nicht erlaubt – von der Karte installieren","Non autorisée – installer depuis la carte","Non consentita – installa dalla scheda","No permitida: instalar desde la tarjeta","未获允许，请从存储卡安装","未獲允許，請從記憶卡安裝","未許可。カードから導入","Не разрешено – установите с карты"},
        {"Not for this unit","Nicht für dieses Gerät","Pas pour cet appareil","Non per questa unità","No es para esta unidad","不适用于本机","不適用於本機","本機には非対応","Не для этого блока"},
        {"Loading...","Wird geladen…","Chargement…","Caricamento…","Cargando…","正在加载…","正在載入…","読み込み中…","Загрузка…"},
        {"Not enough memory","Nicht genug Speicher","Mémoire insuffisante","Memoria insufficiente","Memoria insuficiente","内存不足","記憶體不足","メモリ不足","Недостаточно памяти"},
        {"App stopped: not responding","App beendet: reagiert nicht","Appli arrêtée : ne répond pas","App chiusa: non risponde","App detenida: no responde","应用已停止：无响应","應用程式已停止：無回應","アプリ停止：応答なし","Приложение остановлено: не отвечает"},
        {"App stopped: error","App beendet: Fehler","Appli arrêtée : erreur","App chiusa: errore","App detenida: error","应用已停止：错误","應用程式已停止：錯誤","アプリ停止：エラー","Приложение остановлено: ошибка"},
        {"App could not be loaded","App konnte nicht geladen werden","Impossible de charger l’appli","Impossibile caricare l’app","No se pudo cargar la app","无法加载应用","無法載入應用程式","アプリを読み込めません","Не удалось загрузить приложение"},
        {"Switch the app on first","Zuerst die App einschalten","Activez d’abord l’appli","Prima attiva l’app","Activa primero la app","请先开启该应用","請先開啟該應用程式","先にアプリをオンに","Сначала включите приложение"},
        {"PCM still starting - try again","PCM startet noch – erneut versuchen","Le PCM démarre – réessayez","PCM in avvio – riprova","El PCM aún arranca: reinténtalo","PCM 仍在启动，请重试","PCM 仍在啟動，請重試","PCM 起動中。再試行","PCM запускается – повторите"},
        {"Switched off: restart PCM to apply","Ausgeschaltet: PCM neu starten","Désactivée : redémarrez le PCM","Disattivata: riavvia il PCM","Desactivada: reinicia el PCM","已关闭：重启 PCM 后生效","已關閉：重新啟動 PCM 後生效","オフ：PCM 再起動で反映","Выключено: перезапустите PCM"},
    };

    final int column;

    Pcm4acAppsText(int column) {
        this.column = column >= 0 && column < 9 ? column : 0;
    }

    String t(String en) {
        for (int i = 0; i < S.length; i++) if (S[i][0].equals(en)) return S[i][column];
        return en;
    }

    String count(String en, int n, int m) {
        String s = t(en);
        int at = s.indexOf("%n");
        if (at >= 0) s = s.substring(0, at) + n + s.substring(at + 2);
        at = s.indexOf("%m");
        if (at >= 0) s = s.substring(0, at) + m + s.substring(at + 2);
        return s;
    }
}
