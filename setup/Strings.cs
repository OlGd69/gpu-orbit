using System.Collections.Generic;
using System.Globalization;

namespace OrbitSetup;

/// <summary>Everything the setup says. The modes, tiles and features are called what the widget calls them (kWords in
/// windhawk\gpu-orbit.wh.cpp). One row per text, in the order of Names.</summary>
static class Strings
{
    public static readonly string[] Codes = { "en", "de", "fr", "es", "pt", "zh-Hans", "zh-Hant", "ja", "tr" };
    public static readonly string[] Names = { "English", "Deutsch", "Français", "Español", "Português", "简体中文", "繁體中文", "日本語", "Türkçe" };
    /// <summary>For what Google Sans Flex has no letters for.</summary>
    static readonly string[] Fallback = { "Segoe UI", "Segoe UI", "Segoe UI", "Segoe UI", "Segoe UI", "Microsoft YaHei UI", "Microsoft JhengHei UI", "Yu Gothic UI", "Segoe UI" };
    public static int Lang;

    /// <summary>Windows' own language, or English.</summary>
    public static int Mine()
    {
        for (var c = CultureInfo.CurrentUICulture; c.Name != ""; c = c.Parent)
            for (int i = 0; i < Codes.Length; i++) if (Codes[i] == c.Name) return i;
        return 0;
    }
    /// <summary>The number of a stored choice, -1 without one.</summary>
    public static int Index(string code) => System.Array.IndexOf(Codes, code);
    public static string FallbackOf(int lang) => Fallback[lang];
    /// <summary>"96.8" as people write a percentage.</summary>
    public static string Pct(string n) => Codes[Lang] == "tr" ? "%" + n.Replace('.', ',') : Lang == 0 ? n + " %" : Codes[Lang] is "ja" or "zh-Hans" or "zh-Hant" ? n + "%" : n.Replace('.', ',') + " %";
    public static string Of(string key) => T.TryGetValue(key, out var t) ? t[Lang] : key;

    static readonly Dictionary<string, string[]> T = new Dictionary<string, string[]>
    {
        ["welcome"] = new[] { "Welcome to", "Willkommen bei", "Bienvenue dans", "Te damos la bienvenida a", "Boas-vindas ao", "欢迎使用", "歡迎使用", "ようこそ", "Hoş geldin:" },
        ["language"] = new[] { "Language", "Sprache", "Langue", "Idioma", "Idioma", "语言", "語言", "言語", "Dil" },
        ["next"] = new[] { "Next", "Weiter", "Suivant", "Siguiente", "Avançar", "下一步", "下一步", "次へ", "İleri" },
        ["back"] = new[] { "Back", "Zurück", "Retour", "Atrás", "Voltar", "上一步", "上一步", "戻る", "Geri" },
        ["close"] = new[] { "Close", "Schließen", "Fermer", "Cerrar", "Fechar", "关闭", "關閉", "閉じる", "Kapat" },

        ["gpu"] = new[] { "GPU mode", "GPU-Modus", "Mode GPU", "Modo de GPU", "Modo da GPU", "显卡模式", "顯示卡模式", "GPU モード", "GPU modu" },
        ["profile"] = new[] { "Power profile", "Leistungsprofil", "Profil d’alimentation", "Perfil de energía", "Perfil de energia", "性能模式", "效能模式", "電源プロファイル", "Güç profili" },
        ["restart"] = new[] { "After reboot", "Nach dem Neustart", "Après redémarrage", "Tras reiniciar", "Após reiniciar", "重启后生效", "重新開機後生效", "再起動後", "Yeniden başlatınca" },

        // what the widget has, in its words
        ["mode0"] = new[] { "Eco", "Eco", "Éco", "Eco", "Eco", "集显", "節能", "エコ", "Eko" },
        ["mode1"] = new[] { "Hybrid", "Hybrid", "Hybride", "Híbrido", "Híbrido", "混合", "混合", "ハイブリッド", "Hibrit" },
        ["mode2"] = new[] { "Ultimate", "Ultimativ", "Ultime", "Máximo", "Máximo", "独显直连", "獨顯直連", "究極", "Nihai" },
        ["profile0"] = new[] { "Silent", "Leise", "Silencieux", "Silencio", "Silencioso", "静音", "靜音", "サイレント", "Sessiz" },
        ["profile1"] = new[] { "Balanced", "Ausbalanciert", "Équilibré", "Equilibrado", "Equilibrado", "平衡", "平衡", "バランス", "Dengeli" },
        ["profile2"] = new[] { "Turbo", "Turbo", "Turbo", "Turbo", "Turbo", "增强", "極速", "ターボ", "Turbo" },
        ["switching"] = new[] { "Switching", "Wechselt", "Bascule", "Cambiando", "Trocando", "切换中", "切換中", "切り替え中", "Geçiliyor" },
        ["cancelled"] = new[] { "Cancelled", "Abgebrochen", "Annulé", "Cancelado", "Cancelado", "已取消", "已取消", "取り消し", "İptal edildi" },
        ["on"] = new[] { "On", "An", "Activé", "Activado", "Ligado", "开", "開", "オン", "Açık" },
        ["off"] = new[] { "Off", "Aus", "Désactivé", "Desactivado", "Desligado", "关", "關", "オフ", "Kapalı" },
        ["t.kb"] = new[] { "Keyboard sync", "Tastatur-Sync", "Synchro du clavier", "Sincronizar teclado", "Sincronizar teclado", "键盘同步", "鍵盤同步", "キーボード同期", "Klavye eşitleme" },
        ["t.opt"] = new[] { "Optimized", "Optimiert", "Optimisé", "Optimizado", "Otimizado", "自动切换", "自動切換", "最適化", "Optimize" },
        ["t.fn"] = new[] { "Fn Lock", "Fn-Sperre", "Verrouillage Fn", "Bloqueo Fn", "Bloqueio Fn", "Fn 锁定", "Fn 鎖定", "Fn ロック", "Fn Kilidi" },
        ["t.flash"] = new[] { "dGPU flash", "dGPU-Blitz", "Flash dGPU", "Destello dGPU", "Flash da dGPU", "独显闪光", "獨顯閃光", "dGPU フラッシュ", "dGPU ışığı" },
        ["p.queue"] = new[] { "Queue Ultimate", "Ultimativ vormerken", "Ultime en attente", "Máximo en cola", "Máximo na fila", "独显直连排队", "獨顯直連佇列", "究極の予約", "Nihai’yi sıraya al" },
        ["m.health"] = new[] { "Health", "Zustand", "Santé", "Salud", "Saúde", "电池健康", "電池健康", "健康度", "Pil sağlığı" },
        ["m.limit"] = new[] { "Charge limit", "Ladegrenze", "Limite de charge", "Límite de carga", "Limite de carga", "充电上限", "充電上限", "充電上限", "Şarj sınırı" },
        ["m.good"] = new[] { "Excellent", "Sehr gut", "Excellente", "Excelente", "Excelente", "极佳", "極佳", "最良", "Mükemmel" },

        // the tour: a small line, then the big one
        ["s0"] = new[] { "Change your", "Wechsle deinen", "Changez de", "Cambia el", "Troque o", "切换", "切換", "切り替え", "Değiştir:" },
        ["s0.b"] = new[] { "GPU mode", "GPU-Modus", "Mode GPU", "Modo de GPU", "Modo da GPU", "显卡模式", "顯示卡模式", "GPU モード", "GPU modu" },
        ["s1"] = new[] { "Change your", "Wechsle deinen", "Changez de", "Cambia el", "Troque o", "切换", "切換", "切り替え", "Değiştir:" },
        ["s1.b"] = new[] { "Power mode", "Leistungsmodus", "Mode de puissance", "Modo de energía", "Modo de energia", "性能模式", "效能模式", "電源モード", "Güç modu" },
        ["s2"] = new[] { "Change your", "Ändere deine", "Modifiez vos", "Cambia tus", "Mude seus", "更改", "變更", "変更", "Değiştir:" },
        ["s2.b"] = new[] { "Settings", "Einstellungen", "Réglages", "Ajustes", "Ajustes", "设置", "設定", "設定", "Ayarlar" },
        ["s3"] = new[] { "Keep your system", "Halte dein System", "Gardez un système", "Mantén tu equipo", "Mantenha seu sistema", "让你的系统", "讓你的系統", "システムを", "Sistemini" },
        ["s3.b"] = new[] { "Healthy", "Gesund", "En bonne santé", "Sano", "Saudável", "保持健康", "保持健康", "健康に", "Sağlıklı tut" },
        ["s4"] = new[] { "And", "Und", "Et", "Y", "E", "还有", "還有", "ほかにも", "Ve" },
        ["s4.b"] = new[] { "Much more", "Vieles mehr", "Bien plus", "Mucho más", "Muito mais", "更多功能", "更多功能", "多くの機能", "Daha fazlası" },
        ["c.eco"] = new[] { "Eco turns the dGPU off to save battery.", "Eco schaltet die dGPU aus und spart Akku.", "Éco éteint la dGPU pour économiser la batterie.", "Eco apaga la dGPU para ahorrar batería.", "O Eco desliga a dGPU para poupar bateria.", "集显模式会关闭独立显卡以省电。", "節能模式會關閉獨立顯示卡以省電。", "エコは dGPU をオフにして電池を節約します。", "Eko, pil tasarrufu için dGPU’yu kapatır." },
        ["c.hybrid"] = new[] { "Hybrid uses the dGPU when an app needs it.", "Hybrid nutzt die dGPU, wenn eine App sie braucht.", "Hybride utilise la dGPU quand une app en a besoin.", "Híbrido usa la dGPU cuando una app la necesita.", "O Híbrido usa a dGPU quando um app precisa dela.", "混合模式在应用需要时使用独立显卡。", "混合模式在應用程式需要時使用獨立顯示卡。", "ハイブリッドはアプリが必要とするときに dGPU を使います。", "Hibrit, bir uygulama gerektirdiğinde dGPU’yu kullanır." },
        ["c.ultimate"] = new[] { "Ultimate runs the screen from the dGPU. It starts after a reboot.", "Ultimativ betreibt den Bildschirm über die dGPU. Gilt nach dem Neustart.", "Ultime relie l’écran à la dGPU. Actif après un redémarrage.", "Máximo conecta la pantalla a la dGPU. Se activa al reiniciar.", "O Máximo liga a tela à dGPU. Vale após reiniciar.", "独显直连由独立显卡驱动屏幕，重启后生效。", "獨顯直連由獨立顯示卡驅動螢幕，重新開機後生效。", "究極は dGPU が画面を直接動かします。再起動後に有効になります。", "Nihai, ekranı dGPU’dan çalıştırır. Yeniden başlatınca etkin olur." },
        ["c.profile"] = new[] { "The ring shows Silent, Balanced or Turbo.", "Der Ring zeigt Leise, Ausbalanciert oder Turbo.", "L’anneau indique Silencieux, Équilibré ou Turbo.", "El anillo muestra Silencio, Equilibrado o Turbo.", "O anel mostra Silencioso, Equilibrado ou Turbo.", "圆环显示静音、平衡或增强模式。", "圓環顯示靜音、平衡或極速模式。", "リングはサイレント、バランス、ターボを示します。", "Halka Sessiz, Dengeli veya Turbo modunu gösterir." },
        ["c.settings"] = new[] { "Turn laptop features on and off.", "Schalte Funktionen des Laptops ein und aus.", "Activez ou désactivez les fonctions du portable.", "Activa o desactiva funciones del portátil.", "Ligue ou desligue recursos do notebook.", "打开或关闭笔记本电脑的功能。", "開啟或關閉筆記型電腦的功能。", "ノート PC の機能をオン／オフします。", "Dizüstünün özelliklerini aç veya kapat." },
        ["c.fn"] = new[] { "With Fn Lock on, F1 to F12 work without Fn.", "Mit Fn-Sperre gehen F1 bis F12 ohne Fn.", "Avec le verrouillage Fn, F1 à F12 marchent sans Fn.", "Con el bloqueo Fn, F1 a F12 funcionan sin Fn.", "Com o bloqueio Fn, F1 a F12 funcionam sem Fn.", "开启 Fn 锁定后，无需按 Fn 即可使用 F1–F12。", "開啟 Fn 鎖定後，無需按 Fn 即可使用 F1–F12。", "Fn ロックがオンなら Fn なしで F1〜F12 を使えます。", "Fn Kilidi açıkken F1–F12, Fn olmadan çalışır." },
        ["c.health"] = new[] { "Health compares the battery’s capacity with when it was new.", "Der Zustand vergleicht die Akkukapazität mit dem Neuzustand.", "La santé compare la capacité de la batterie à celle d’origine.", "La salud compara la capacidad de la batería con la original.", "A saúde compara a capacidade da bateria com a original.", "电池健康：当前容量与全新时的对比。", "電池健康：目前容量與全新時的對比。", "健康度は、新品時と比べた電池の容量です。", "Pil sağlığı, kapasiteyi yeni haliyle karşılaştırır." },
        ["c.limit"] = new[] { "A lower charge limit slows battery wear.", "Eine niedrigere Ladegrenze verringert den Verschleiß.", "Une limite plus basse ralentit l’usure de la batterie.", "Un límite más bajo reduce el desgaste de la batería.", "Um limite menor reduz o desgaste da bateria.", "降低充电上限可减缓电池损耗。", "降低充電上限可減緩電池損耗。", "充電上限を下げると電池の劣化が遅くなります。", "Daha düşük şarj sınırı pilin yıpranmasını yavaşlatır." },

        ["perm"] = new[] { "Permissions", "Berechtigungen", "Autorisations", "Permisos", "Permissões", "权限", "權限", "許可", "İzinler" },
        ["perm.sub"] = new[] { "Installing needs administrator approval. Orbit runs without it.", "Die Installation braucht Administratorrechte. Orbit läuft ohne.", "L’installation demande les droits d’administrateur. Orbit s’en passe ensuite.", "La instalación requiere permiso de administrador. Orbit funciona sin él.", "A instalação exige permissão de administrador. O Orbit roda sem ela.", "安装需要管理员权限，Orbit 运行时不需要。", "安裝需要系統管理員權限，Orbit 執行時不需要。", "インストールには管理者の許可が必要です。Orbit の動作には不要です。", "Kurulum için yönetici onayı gerekir. Orbit onsuz çalışır." },
        ["p.widget"] = new[] { "Taskbar widget", "Widget in der Taskleiste", "Widget de barre des tâches", "Widget en la barra", "Widget na barra de tarefas", "任务栏小组件", "工作列小工具", "タスクバーウィジェット", "Görev çubuğu bileşeni" },
        ["p.widget.d"] = new[] { "Shown in the taskbar using Windhawk", "Wird über Windhawk angezeigt", "Affiché dans la barre des tâches via Windhawk", "Se muestra en la barra mediante Windhawk", "Exibido na barra de tarefas pelo Windhawk", "通过 Windhawk 显示在任务栏中", "透過 Windhawk 顯示在工作列中", "Windhawk を使ってタスクバーに表示", "Windhawk ile görev çubuğunda gösterilir" },
        ["p.silent"] = new[] { "Update without asking", "Ohne Nachfrage aktualisieren", "Mises à jour sans demander", "Actualizar sin preguntar", "Atualizar sem perguntar", "更新时不再询问", "更新時不再詢問", "確認なしで更新", "Sormadan güncelle" },
        ["p.silent.d"] = new[] { "No Windows prompt for new Orbit versions", "Keine Windows-Abfrage bei neuen Versionen", "Sans invite Windows à chaque version", "Sin aviso de Windows en versiones nuevas", "Sem aviso do Windows em novas versões", "Orbit 新版本无需 Windows 确认", "Orbit 新版本無需 Windows 確認", "Orbit の新版で Windows の確認を省略", "Yeni sürümlerde Windows onayı istenmez" },
        ["p.apps"] = new[] { "App updates", "App-Updates", "Mises à jour des apps", "Actualizar apps", "Atualizar apps", "应用更新", "應用程式更新", "アプリの更新", "Uygulama güncellemeleri" },
        ["p.apps.d"] = new[] { "Checks for app updates every hour", "Sucht stündlich nach App-Updates", "Cherche les mises à jour toutes les heures", "Busca actualizaciones cada hora", "Procura atualizações a cada hora", "每小时检查应用更新", "每小時檢查應用程式更新", "1 時間ごとにアプリの更新を確認", "Her saat uygulama güncellemelerini denetler" },
        ["p.queue.d"] = new[] { "Changes the GPU setting in firmware at reboot", "Ändert die Firmware beim Neustart", "Modifie le firmware au redémarrage", "Cambia el firmware al reiniciar", "Altera o firmware ao reiniciar", "重启时更改固件中的显卡设置", "重新開機時變更韌體中的顯示卡設定", "再起動時にファームウェアの GPU 設定を変更", "Yeniden başlatırken firmware’i değiştirir" },
        ["needed"] = new[] { "Needed", "Nötig", "Requis", "Necesario", "Necessário", "必需", "必要", "必須", "Gerekli" },
        ["privacy"] = new[] { "Orbit doesn’t collect any data.", "Orbit sammelt keine Daten.", "Orbit ne collecte aucune donnée.", "Orbit no recopila datos.", "O Orbit não coleta dados.", "Orbit 不收集任何数据。", "Orbit 不會收集任何資料。", "Orbit はデータを収集しません。", "Orbit hiçbir veri toplamaz." },

        ["install"] = new[] { "Install", "Installieren", "Installer", "Instalar", "Instalar", "安装", "安裝", "インストール", "Yükle" },
        ["here"] = new[] { "Already installed", "Bereits installiert", "Déjà installé", "Ya instalado", "Já instalado", "已安装", "已安裝", "インストール済み", "Zaten yüklü" },
        ["get"] = new[] { "Will be downloaded", "Wird heruntergeladen", "Sera téléchargé", "Se descargará", "Será baixado", "将会下载", "將會下載", "ダウンロードします", "İndirilecek" },
        ["included"] = new[] { "Included", "Enthalten", "Inclus", "Incluido", "Incluído", "已包含", "已包含", "同梱", "Dahil" },
        ["wait"] = new[] { "Waiting", "Wartet", "En attente", "En espera", "Aguardando", "等待中", "等待中", "待機中", "Bekliyor" },
        ["run"] = new[] { "Installing", "Wird installiert", "Installation", "Instalando", "Instalando", "正在安装", "正在安裝", "インストール中", "Yükleniyor" },
        ["ok"] = new[] { "Done", "Fertig", "Terminé", "Listo", "Pronto", "完成", "完成", "完了", "Tamam" },
        ["fail"] = new[] { "Failed", "Fehlgeschlagen", "Échec", "Error", "Falhou", "失败", "失敗", "失敗", "Başarısız" },
        ["approve"] = new[] { "Approve the Windows prompt", "Bestätige die Windows-Abfrage", "Acceptez l’invite Windows", "Acepta el aviso de Windows", "Aceite o aviso do Windows", "请在 Windows 提示中确认", "請在 Windows 提示中確認", "Windows の確認画面で許可してください", "Windows istemini onayla" },
        ["working"] = new[] { "This can take a few minutes.", "Das kann ein paar Minuten dauern.", "Cela peut prendre quelques minutes.", "Puede tardar unos minutos.", "Pode levar alguns minutos.", "可能需要几分钟。", "可能需要幾分鐘。", "数分かかることがあります。", "Bu birkaç dakika sürebilir." },
        ["terms"] = new[] { "By installing, you accept the licences of {0}.", "Mit der Installation akzeptierst du die Lizenzen von {0}.", "En installant, vous acceptez les licences de {0}.", "Al instalar, aceptas las licencias de {0}.", "Ao instalar, você aceita as licenças de {0}.", "安装即表示接受 {0} 的许可条款。", "安裝即表示接受 {0} 的授權條款。", "インストールすると {0} のライセンスに同意したことになります。", "Yükleyerek {0} lisanslarını kabul edersin." },
        ["ready"] = new[] { "Nothing else needs to be downloaded.", "Es muss nichts weiter heruntergeladen werden.", "Rien d’autre à télécharger.", "No hay que descargar nada más.", "Não é preciso baixar mais nada.", "无需再下载其他内容。", "無需再下載其他內容。", "ほかにダウンロードするものはありません。", "İndirilecek başka bir şey yok." },
        ["done"] = new[] { "Installed", "Installiert", "Installé", "Instalado", "Instalado", "已安装", "已安裝", "完了しました", "Yüklendi" },
        ["done.sub"] = new[] { "Orbit is in the taskbar. Click it to open the menu.", "Orbit ist in der Taskleiste. Ein Klick öffnet das Menü.", "Orbit est dans la barre des tâches. Cliquez dessus pour ouvrir le menu.", "Orbit está en la barra de tareas. Haz clic para abrir el menú.", "O Orbit está na barra de tarefas. Clique para abrir o menu.", "Orbit 已在任务栏中，点击可打开菜单。", "Orbit 已在工作列中，按一下可開啟選單。", "Orbit はタスクバーにあります。クリックするとメニューが開きます。", "Orbit görev çubuğunda. Menüyü açmak için tıkla." },
        ["finish"] = new[] { "Done", "Fertig", "Terminer", "Listo", "Concluir", "完成", "完成", "完了", "Bitti" },
        ["notdone"] = new[] { "Not installed", "Nicht installiert", "Non installé", "Sin instalar", "Não instalado", "未安装", "未安裝", "未完了", "Yüklenmedi" },
        ["again"] = new[] { "Try again", "Nochmal versuchen", "Réessayer", "Reintentar", "Tentar de novo", "重试", "重試", "もう一度試す", "Yeniden dene" },

        ["err.declined"] = new[] { "Approval was declined. Nothing was changed.", "Die Abfrage wurde abgelehnt. Nichts wurde geändert.", "L’autorisation a été refusée. Rien n’a changé.", "Se rechazó el permiso. No se cambió nada.", "A permissão foi recusada. Nada mudou.", "权限请求被拒绝，未做任何更改。", "權限要求遭拒絕，未做任何變更。", "許可されませんでした。何も変更していません。", "Onay reddedildi. Hiçbir şey değişmedi." },
        ["err.winget"] = new[] { "Get “App Installer” from the Microsoft Store, then try again.", "Hol dir den „App-Installer“ im Microsoft Store und versuch es nochmal.", "Installez « App Installer » depuis le Microsoft Store, puis réessayez.", "Instala «App Installer» desde Microsoft Store y reintenta.", "Instale o “App Installer” pela Microsoft Store e tente de novo.", "请先从 Microsoft Store 安装“应用安装程序”，然后重试。", "請先從 Microsoft Store 安裝「應用程式安裝程式」，然後重試。", "Microsoft Store で「アプリ インストーラー」を入れてから、もう一度お試しください。", "Microsoft Store’dan “Uygulama Yükleyicisi”ni al, sonra yeniden dene." },
        ["err.download"] = new[] { "{0} couldn’t be installed. Check your connection.", "{0} ließ sich nicht installieren. Prüf deine Verbindung.", "{0} n’a pas pu être installé. Vérifiez votre connexion.", "No se pudo instalar {0}. Revisa la conexión.", "Não foi possível instalar {0}. Verifique a conexão.", "无法安装 {0}，请检查网络连接。", "無法安裝 {0}，請檢查網路連線。", "{0} をインストールできませんでした。接続を確認してください。", "{0} yüklenemedi. Bağlantını denetle." },
        ["err.widget"] = new[] { "The widget didn’t start and was removed.", "Das Widget ist nicht gestartet und wurde entfernt.", "Le widget n’a pas démarré et a été retiré.", "El widget no arrancó y se ha quitado.", "O widget não iniciou e foi removido.", "小组件未能启动，已将其移除。", "小工具未能啟動，已將其移除。", "ウィジェットが起動しなかったため、取り除きました。", "Bileşen başlamadı ve kaldırıldı." },
        ["err.helper"] = new[] { "Orbit’s helper didn’t start.", "Orbits Hilfsprogramm ist nicht gestartet.", "L’assistant d’Orbit n’a pas démarré.", "El asistente de Orbit no arrancó.", "O auxiliar do Orbit não iniciou.", "Orbit 辅助程序未能启动。", "Orbit 輔助程式未能啟動。", "Orbit のヘルパーが起動しませんでした。", "Orbit yardımcısı başlamadı." },
        ["err.admin"] = new[] { "Setup failed. Details are in setup.log.", "Setup fehlgeschlagen. Details stehen in setup.log.", "L’installation a échoué. Détails dans setup.log.", "La instalación falló. Detalles en setup.log.", "A instalação falhou. Detalhes em setup.log.", "安装程序出错，详情见 setup.log。", "安裝程式發生錯誤，詳情見 setup.log。", "セットアップに失敗しました。詳細は setup.log にあります。", "Kurulum başarısız. Ayrıntılar setup.log dosyasında." },
        ["err.asus"] = new[] { "Orbit only works on ASUS laptops.", "Orbit läuft nur auf ASUS-Laptops.", "Orbit ne fonctionne que sur les portables ASUS.", "Orbit solo funciona en portátiles ASUS.", "O Orbit só funciona em notebooks ASUS.", "Orbit 仅支持华硕笔记本电脑。", "Orbit 僅支援華碩筆記型電腦。", "Orbit は ASUS のノート PC 専用です。", "Orbit yalnızca ASUS dizüstülerde çalışır." },
        ["err.queued"] = new[] { "A GPU mode is waiting for a restart. Cancel it in the widget first.", "Ein GPU-Modus wartet auf den Neustart. Brich ihn zuerst im Widget ab.", "Un mode GPU attend un redémarrage. Annulez-le d’abord dans le widget.", "Un modo de GPU espera un reinicio. Cancélalo antes en el widget.", "Um modo da GPU aguarda reinício. Cancele-o antes no widget.", "有显卡模式正在等待重启，请先在小组件中取消。", "有顯示卡模式正在等待重新開機，請先在小工具中取消。", "GPU モードが再起動待ちです。先にウィジェットで取り消してください。", "Bir GPU modu yeniden başlatmayı bekliyor. Önce bileşenden iptal et." },

        ["flash"] = new[] { "The taskbar may flash briefly.", "Die Taskleiste kann kurz flackern.", "La barre des tâches peut clignoter un instant.", "La barra de tareas puede parpadear un momento.", "A barra de tarefas pode piscar por um instante.", "任务栏可能会短暂闪烁。", "工作列可能會短暫閃爍。", "タスクバーが一瞬ちらつくことがあります。", "Görev çubuğu kısa süre yanıp sönebilir." },
        ["remove"] = new[] { "Remove Orbit", "Orbit entfernen", "Supprimer Orbit", "Quitar Orbit", "Remover o Orbit", "移除 Orbit", "移除 Orbit", "Orbit を削除", "Orbit’i kaldır" },
        ["remove.sub"] = new[] { "Windhawk, .NET and G-Helper stay installed.", "Windhawk, .NET und G-Helper bleiben installiert.", "Windhawk, .NET et G-Helper restent installés.", "Windhawk, .NET y G-Helper siguen instalados.", "Windhawk, .NET e G-Helper continuam instalados.", "Windhawk、.NET 和 G-Helper 会保留。", "Windhawk、.NET 和 G-Helper 會保留。", "Windhawk、.NET、G-Helper は残ります。", "Windhawk, .NET ve G-Helper yüklü kalır." },
        ["keep"] = new[] { "Keep my settings", "Einstellungen behalten", "Garder mes réglages", "Conservar mis ajustes", "Manter meus ajustes", "保留我的设置", "保留我的設定", "設定を残す", "Ayarlarımı sakla" },
        ["keep.d"] = new[] { "Also your battery history", "Auch den Akkuverlauf", "Et l’historique de la batterie", "También el historial de batería", "E o histórico da bateria", "包括电池历史记录", "包括電池歷程記錄", "バッテリー履歴も", "Pil geçmişi de" },
        ["removing"] = new[] { "Removing", "Wird entfernt", "Suppression", "Quitando", "Removendo", "正在移除", "正在移除", "削除中", "Kaldırılıyor" },
        ["remove.b"] = new[] { "Remove", "Entfernen", "Supprimer", "Quitar", "Remover", "移除", "移除", "削除", "Kaldır" },
        ["removed"] = new[] { "Removed", "Entfernt", "Supprimé", "Quitado", "Removido", "已移除", "已移除", "削除しました", "Kaldırıldı" },

        // the demo's menu, and dual boot
        ["w.switching"] = new[] { "Switching…", "Wird gewechselt…", "Bascule en cours…", "Cambiando…", "Trocando…", "正在切换…", "正在切換…", "切り替え中…", "Geçiliyor…" },
        ["w.eco"] = new[] { "Eco on battery", "Eco im Akkubetrieb", "Éco sur batterie", "Eco con batería", "Eco na bateria", "电池供电时用集显", "使用電池時節能", "バッテリー時はエコ", "Pilde Eko" },
        ["w.ton"] = new[] { "Turning on…", "Wird aktiviert…", "Activation…", "Activando…", "Ligando…", "正在开启…", "正在開啟…", "オンにしています…", "Açılıyor…" },
        ["w.toff"] = new[] { "Turning off…", "Wird deaktiviert…", "Désactivation…", "Desactivando…", "Desligando…", "正在关闭…", "正在關閉…", "オフにしています…", "Kapatılıyor…" },
        ["w.open"] = new[] { "Open window", "Fenster öffnen", "Ouvrir la fenêtre", "Abrir ventana", "Abrir janela", "打开窗口", "開啟視窗", "ウィンドウを開く", "Pencereyi aç" },
        ["w.manual"] = new[] { "Manual", "Manuell", "Manuel", "Manual", "Manual", "手动", "手動", "手動", "Manuel" },
        ["w.applying"] = new[] { "Applying…", "Wird gesetzt…", "Application…", "Aplicando…", "Aplicando…", "正在应用…", "正在套用…", "適用中…", "Uygulanıyor…" },
        ["w.drag"] = new[] { "Drag to {0} or {1}", "Auf {0} oder {1} ziehen", "Glissez sur {0} ou {1}", "Arrastra a {0} o {1}", "Arraste até {0} ou {1}", "拖动到 {0} 或 {1}", "拖曳到 {0} 或 {1}", "{0} か {1} へドラッグ", "{0} veya {1} için sürükle" },
        ["w.release"] = new[] { "Release to set", "Loslassen zum Setzen", "Relâchez pour régler", "Suelta para fijar", "Solte para definir", "松开以设置", "放開以設定", "離して設定", "Ayarlamak için bırak" },
        ["w.limit"] = new[] { "Limit {0}", "Limit {0}", "Limite {0}", "Límite {0}", "Limite {0}", "上限 {0}", "上限 {0}", "上限 {0}", "Sınır {0}" },
        ["w.ac"] = new[] { "AC adapter", "Netzteil", "Adaptateur", "Adaptador", "Adaptador", "电源适配器", "變壓器", "AC アダプター", "AC adaptör" },
        ["w.best"] = new[] { "Best", "Optimal", "Optimal", "Óptimo", "Ideal", "最佳", "最佳", "最適", "En iyi" },
        ["w.holding"] = new[] { "Holding", "Hält", "Stable", "Estable", "Estável", "保持中", "保持中", "維持中", "Sabit" },
        ["w.min"] = new[] { "{0} min", "{0} min", "{0} min", "{0} min", "{0} min", "{0} 分钟", "{0} 分鐘", "{0} 分", "{0} dk" },
        ["w.uptodate"] = new[] { "Up to date", "Aktuell", "À jour", "Al día", "Em dia", "已是最新", "已是最新", "最新です", "Güncel" },
        ["w.checked"] = new[] { "Checked {0}", "Geprüft {0}", "Vérifié à {0}", "Revisado {0}", "Verificado {0}", "检查于 {0}", "檢查於 {0}", "{0} に確認", "Denetlendi {0}" },
        ["build"] = new[] { "build", "Build", "build", "build", "build", "build", "build", "build", "derleme" },
        ["db"] = new[] { "Dual boot", "Dual-Boot", "Double démarrage", "Arranque dual", "Dual boot", "双系统", "雙系統", "デュアルブート", "Çift önyükleme" },
        ["db.sub"] = new[] { "{0} is also installed on this laptop.", "{0} ist auch auf diesem Laptop installiert.", "{0} est aussi installé sur ce portable.", "{0} también está instalado en este portátil.", "O {0} também está instalado neste notebook.", "此笔记本电脑上还安装了 {0}。", "此筆記型電腦上也安裝了 {0}。", "このノート PC には {0} も入っています。", "Bu dizüstünde {0} da yüklü." },
        ["db.ask"] = new[] { "Set up Orbit on {0} too", "Orbit auch unter {0} einrichten", "Installer aussi Orbit sur {0}", "Instalar Orbit también en {0}", "Instalar o Orbit também no {0}", "同时在 {0} 上设置 Orbit", "也在 {0} 上設定 Orbit", "{0} でも Orbit を使う", "Orbit’i {0} için de kur" },
        ["db.ask.d"] = new[] { "Shares the charge limit and battery history", "Teilt Ladegrenze und Akkuverlauf", "Partage la limite et l’historique de batterie", "Comparte el límite de carga y el historial", "Compartilha o limite de carga e o histórico", "共享充电上限和电池记录", "共用充電上限和電池記錄", "充電上限とバッテリー履歴を共有", "Şarj sınırını ve pil geçmişini paylaşır" },
        ["db.again"] = new[] { "Funny seeing you again", "Da bist du ja wieder", "Tiens, vous revoilà", "Nos vemos otra vez", "Olha você de novo", "又见面了", "又見面了", "また会いましたね", "Yine karşılaştık" },
        ["db.again.d"] = new[] { "Dual boot setup was started on {0}.", "Die Dual-Boot-Einrichtung wurde unter {0} begonnen.", "La configuration a été commencée sur {0}.", "La configuración se empezó en {0}.", "A configuração foi iniciada no {0}.", "双系统设置已在 {0} 上开始。", "雙系統設定已在 {0} 上開始。", "{0} でデュアルブートの設定が始まっています。", "Çift önyükleme kurulumu {0} üzerinde başlatıldı." },
        ["db.finish"] = new[] { "Finish dual boot setup", "Dual-Boot fertig einrichten", "Terminer la configuration", "Terminar la configuración", "Concluir a configuração", "完成双系统设置", "完成雙系統設定", "デュアルブート設定を完了", "Kurulumu tamamla" },
        ["db.on"] = new[] { "Connected to", "Verbunden mit", "Connecté à", "Conectado a", "Conectado ao", "已连接到", "已連線到", "接続先", "Bağlandı:" },
        ["db.gpu.no"] = new[] { "A change is waiting. Cancel it in the widget first", "Eine Änderung steht aus. Brich sie im Widget ab", "Un changement attend. Annulez-le dans le widget", "Hay un cambio pendiente. Cancélalo en el widget", "Há uma mudança pendente. Cancele-a no widget", "有更改待生效，请先在小组件中取消", "有變更待生效，請先在小工具中取消", "待機中の変更があります。先にウィジェットで取り消してください", "Bekleyen değişiklik var. Önce bileşenden iptal et" },
        ["db.next"] = new[] { "Reboot into {0} to install Orbit there.", "Starte {0}, um Orbit dort zu installieren.", "Redémarrez sous {0} pour y installer Orbit.", "Reinicia en {0} para instalar Orbit allí.", "Reinicie no {0} para instalar o Orbit lá.", "重启进入 {0} 以在其中安装 Orbit。", "重新開機進入 {0} 以在其中安裝 Orbit。", "{0} で再起動して Orbit をインストールしてください。", "Orbit’i kurmak için {0} ile yeniden başlat." },
    };
}
