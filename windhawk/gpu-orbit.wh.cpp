// ==WindhawkMod==
// @id              gpu-orbit
// @name            GPU Orbit
// @description     GPU mode + power profile orbit for the Windows 11 taskbar (port of the GPU Orbit Plasma widget)
// @version         0.49.0
// @author          Oliver
// @include         explorer.exe
// @architecture    x86-64
// @compilerOptions -lole32 -loleaut32 -lruntimeobject -lshell32
// ==/WindhawkMod==

// ==WindhawkModReadme==
/*
# GPU Orbit

Shows the GPU mode (Eco / Hybrid / Ultimate), the power profile ring and queued reboots, with the same
animations as the Plasma original. All state comes from **GPU Orbit Helper** over `\\.\pipe\gpu-orbit`;
this mod only draws, animates and sends clicks. If the helper isn't running, the last state is shown dimmed.

Left click: GPU mode / power profile / keyboard menu. Right click: open G-Helper.

If the taskbar misbehaves: Windhawk -> this mod -> Disable.
*/
// ==/WindhawkModReadme==

// ==WindhawkModSettings==
/*
- position: beforeTrayIcons
  $name: Position
  $description: Where the widget sits in the taskbar's right-hand area
  $options:
  - beforeTrayIcons: Left of the tray icons (and the ^ arrow)
  - beforeQuickSettings: Left of Wi-Fi / volume / battery
  - beforeClock: Left of the clock
- labelFont: Google Sans Flex
  $name: Font
  $description: Any installed font family name
- labelFontWeight: medium
  $name: Font weight
  $options:
  - regular: Regular
  - medium: Medium
  - semibold: Semibold
  - bold: Bold
- followFullscreen: true
  $name: Step aside for full-screen apps
  $description: When an app goes full screen on the display the widget is on, move it to another display's taskbar (needs the taskbar shown on all displays), and back when it ends
*/
// ==/WindhawkModSettings==

// SPDX-License-Identifier: GPL-3.0-only
// GPU Orbit is free software under the GNU General Public License, version 3: see LICENSE.

#include <windhawk_utils.h>

#undef GetCurrentTime

#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Devices.Input.h>
#include <winrt/Windows.UI.h>
#include <winrt/Windows.UI.Composition.h>
#include <winrt/Windows.UI.Core.h>
#include <winrt/Windows.UI.Input.h>
#include <winrt/Windows.UI.Text.h>
#include <winrt/Windows.UI.Xaml.h>
#include <winrt/Windows.UI.Xaml.Controls.h>
#include <winrt/Windows.UI.Xaml.Documents.h>
#include <winrt/Windows.UI.Xaml.Input.h>
#include <winrt/Windows.System.h>
#include <winrt/Windows.UI.Xaml.Controls.Primitives.h>
#include <winrt/Windows.UI.Xaml.Markup.h>
#include <winrt/Windows.UI.Xaml.Media.h>
#include <winrt/Windows.UI.Xaml.Hosting.h>
#include <winrt/Windows.UI.Xaml.Media.Animation.h>
#include <winrt/Windows.UI.Xaml.Media.Imaging.h>
#include <winrt/Windows.Storage.Streams.h>
#include <winrt/Windows.UI.Xaml.Shapes.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

// Explorer also starts for a moment without a taskbar: a program opening a link or folder through it. As such a process ends,
// Windows has already stopped the threads, and destroying what is left here (a running std::thread, above all) crashes it.
// So nothing below is destroyed as a process ends. Unloading clears up by itself, in Wh_ModBeforeUninit.
#pragma clang attribute push([[clang::no_destroy]], apply_to = variable(is_global))

using namespace winrt::Windows::UI::Xaml;
namespace wf = winrt::Windows::Foundation;
namespace wux = winrt::Windows::UI::Xaml;
using winrt::Windows::UI::Color;
constexpr double kPi = 3.14159265358979323846;

// ============================================================================================
// Languages
// ============================================================================================

// Everything the widget says is looked up here by its English text; what comes from the helper ("Slow", "Fn Lock") stays
// English on the pipe and in every comparison, and is translated only as it is shown. A row: English, then kLangs' order.
// The mode names follow G-Helper's own translations where it has them. {0}, {1}: filled in by TrF.
struct Lang { const wchar_t* code; const wchar_t* tag; const wchar_t* name; };
static const Lang kLangs[] = {
    {L"en", L"en", L"English"}, {L"de", L"de", L"Deutsch"}, {L"fr", L"fr", L"Français"}, {L"es", L"es", L"Español"}, {L"pt", L"pt-BR", L"Português"},
    {L"zh-Hans", L"zh-Hans", L"简体中文"}, {L"zh-Hant", L"zh-Hant", L"繁體中文"}, {L"ja", L"ja", L"日本語"}, {L"tr", L"tr", L"Türkçe"}};
static constexpr int kLangCount = ARRAYSIZE(kLangs);
static const wchar_t* const kWords[][kLangCount] = {
    // modes and profiles
    {L"Eco", L"Eco", L"Éco", L"Eco", L"Eco", L"集显", L"節能", L"エコ", L"Eko"},
    {L"Hybrid", L"Hybrid", L"Hybride", L"Híbrido", L"Híbrido", L"混合", L"混合", L"ハイブリッド", L"Hibrit"},
    {L"Ultimate", L"Ultimativ", L"Ultime", L"Máximo", L"Máximo", L"独显直连", L"獨顯直連", L"究極", L"Nihai"},
    {L"Silent", L"Leise", L"Silencieux", L"Silencio", L"Silencioso", L"静音", L"靜音", L"サイレント", L"Sessiz"},
    {L"Balanced", L"Ausbalanciert", L"Équilibré", L"Equilibrado", L"Equilibrado", L"平衡", L"平衡", L"バランス", L"Dengeli"},
    {L"Turbo", L"Turbo", L"Turbo", L"Turbo", L"Turbo", L"增强", L"極速", L"ターボ", L"Turbo"},
    {L"Optimized", L"Optimiert", L"Optimisé", L"Optimizado", L"Otimizado", L"自动切换", L"自動切換", L"最適化", L"Optimize"},
    // on the widget
    {L"Switching", L"Wechselt", L"Bascule", L"Cambiando", L"Trocando", L"切换中", L"切換中", L"切り替え中", L"Geçiliyor"},
    {L"Cancelled", L"Abgebrochen", L"Annulé", L"Cancelado", L"Cancelado", L"已取消", L"已取消", L"取り消し", L"İptal edildi"},
    {L"Manual", L"Manuell", L"Manuel", L"Manual", L"Manual", L"手动", L"手動", L"手動", L"Manuel"},
    {L"dGPU on", L"dGPU an", L"dGPU active", L"dGPU activa", L"dGPU ativa", L"独显开启", L"獨顯開啟", L"dGPU オン", L"dGPU açık"},
    {L"dGPU off", L"dGPU aus", L"dGPU éteinte", L"dGPU inactiva", L"dGPU inativa", L"独显休眠", L"獨顯休眠", L"dGPU オフ", L"dGPU kapalı"},
    {L"Updating", L"Aktualisiert", L"Mise à jour", L"Actualizando", L"Atualizando", L"更新中", L"更新中", L"更新中", L"Güncelleniyor"},
    {L"Updated", L"Aktuell", L"À jour", L"Actualizado", L"Atualizado", L"已更新", L"已更新", L"更新完了", L"Güncellendi"},
    {L"Charge to {0} once", L"Einmal bis {0} laden", L"Charger une fois à {0}", L"Cargar una vez al {0}", L"Carregar uma vez até {0}", L"本次充电至 {0}", L"本次充電至 {0}", L"今回だけ {0} まで充電", L"Bir kez {0} şarj et"},
    {L"Slow charging", L"Lädt langsam", L"Charge lente", L"Carga lenta", L"Carga lenta", L"充电缓慢", L"充電緩慢", L"低速充電", L"Yavaş şarj"},
    {L"Not charging", L"Lädt nicht", L"Pas de charge", L"No carga", L"Não carrega", L"未充电", L"未充電", L"充電していません", L"Şarj olmuyor"},
    {L"{0} failed", L"{0} fehlgeschlagen", L"Échec : {0}", L"Error: {0}", L"Falhou: {0}", L"{0} 失败", L"{0} 失敗", L"{0} 失敗", L"{0} başarısız"},
    {L"Orbit update", L"Orbit-Update", L"Mise à jour d’Orbit", L"Actualización de Orbit", L"Atualização do Orbit", L"Orbit 更新", L"Orbit 更新", L"Orbit の更新", L"Orbit güncellemesi"},
    {L"1 app update", L"1 App-Update", L"1 mise à jour d’app", L"1 actualización de app", L"1 atualização de app", L"1 个应用更新", L"1 個應用程式更新", L"アプリの更新 1 件", L"1 uygulama güncellemesi"},
    {L"{0} app updates", L"{0} App-Updates", L"{0} mises à jour d’apps", L"{0} actualizaciones de apps", L"{0} atualizações de apps", L"{0} 个应用更新", L"{0} 個應用程式更新", L"アプリの更新 {0} 件", L"{0} uygulama güncellemesi"},
    // tooltip
    {L"Simulated: {0}", L"Simuliert: {0}", L"Simulé : {0}", L"Simulado: {0}", L"Simulado: {0}", L"模拟：{0}", L"模擬：{0}", L"シミュレーション：{0}", L"Simülasyon: {0}"},
    {L"GPU: {0}", L"GPU: {0}", L"GPU : {0}", L"GPU: {0}", L"GPU: {0}", L"显卡：{0}", L"顯示卡：{0}", L"GPU：{0}", L"GPU: {0}"},
    {L"{0} (last known)", L"{0} (zuletzt bekannt)", L"{0} (dernier connu)", L"{0} (último conocido)", L"{0} (último conhecido)", L"{0}（上次读取）", L"{0}（上次讀取）", L"{0}（前回の値）", L"{0} (son bilinen)"},
    {L"Profile: {0}", L"Profil: {0}", L"Profil : {0}", L"Perfil: {0}", L"Perfil: {0}", L"性能模式：{0}", L"效能模式：{0}", L"プロファイル：{0}", L"Profil: {0}"},
    {L"dGPU: {0}", L"dGPU: {0}", L"dGPU : {0}", L"dGPU: {0}", L"dGPU: {0}", L"独显：{0}", L"獨顯：{0}", L"dGPU：{0}", L"dGPU: {0}"},
    {L"awake", L"aktiv", L"active", L"activa", L"ativa", L"已唤醒", L"已喚醒", L"動作中", L"uyanık"},
    {L"asleep", L"schläft", L"en veille", L"en reposo", L"em repouso", L"休眠中", L"休眠中", L"スリープ中", L"uykuda"},
    {L"Optimized (Eco on battery)", L"Optimiert (Eco im Akkubetrieb)", L"Optimisé (Éco sur batterie)", L"Optimizado (Eco con batería)", L"Otimizado (Eco na bateria)", L"自动切换（电池供电时用集显）", L"自動切換（使用電池時節能）", L"最適化（バッテリー時はエコ）", L"Optimize (pilde Eko)"},
    {L"{0} after reboot", L"{0} nach dem Neustart", L"{0} après redémarrage", L"{0} tras reiniciar", L"{0} após reiniciar", L"重启后切换到{0}", L"重新開機後切換到{0}", L"再起動後に{0}", L"Yeniden başlatınca {0}"},
    {L"GPU Orbit Helper not running", L"GPU Orbit Helper läuft nicht", L"GPU Orbit Helper est arrêté", L"GPU Orbit Helper no está en marcha", L"O GPU Orbit Helper não está em execução", L"GPU Orbit Helper 未运行", L"GPU Orbit Helper 未執行", L"GPU Orbit Helper が動いていません", L"GPU Orbit Helper çalışmıyor"},
    // the menu's pills and tiles
    {L"GPU mode", L"GPU-Modus", L"Mode GPU", L"Modo de GPU", L"Modo da GPU", L"显卡模式", L"顯示卡模式", L"GPU モード", L"GPU modu"},
    {L"Profile", L"Profil", L"Profil", L"Perfil", L"Perfil", L"性能模式", L"效能模式", L"プロファイル", L"Profil"},
    {L"Power profile", L"Leistungsprofil", L"Profil d’alimentation", L"Perfil de energía", L"Perfil de energia", L"性能模式", L"效能模式", L"電源プロファイル", L"Güç profili"},
    {L"Switching…", L"Wird gewechselt…", L"Bascule en cours…", L"Cambiando…", L"Trocando…", L"正在切换…", L"正在切換…", L"切り替え中…", L"Geçiliyor…"},
    {L"Cancelling…", L"Wird abgebrochen…", L"Annulation…", L"Cancelando…", L"Cancelando…", L"正在取消…", L"正在取消…", L"取り消し中…", L"İptal ediliyor…"},
    {L"After reboot", L"Nach dem Neustart", L"Après redémarrage", L"Tras reiniciar", L"Após reiniciar", L"重启后生效", L"重新開機後生效", L"再起動後", L"Yeniden başlatınca"},
    {L"On", L"An", L"Activé", L"Activado", L"Ligado", L"开", L"開", L"オン", L"Açık"},
    {L"Off", L"Aus", L"Désactivé", L"Desactivado", L"Desligado", L"关", L"關", L"オフ", L"Kapalı"},
    {L"Off · needs a reboot", L"Aus · braucht einen Neustart", L"Désactivé · redémarrage requis", L"Desactivado · requiere reiniciar", L"Desligado · precisa reiniciar", L"关 · 需要重启", L"關 · 需要重新開機", L"オフ · 再起動が必要", L"Kapalı · yeniden başlatma gerekir"},
    {L"Turning on…", L"Wird aktiviert…", L"Activation…", L"Activando…", L"Ligando…", L"正在开启…", L"正在開啟…", L"オンにしています…", L"Açılıyor…"},
    {L"Turning off…", L"Wird deaktiviert…", L"Désactivation…", L"Desactivando…", L"Desligando…", L"正在关闭…", L"正在關閉…", L"オフにしています…", L"Kapatılıyor…"},
    {L"Needs keyboard sync", L"Braucht Tastatur-Sync", L"Nécessite la synchro du clavier", L"Requiere sincronizar el teclado", L"Requer sincronizar o teclado", L"需要键盘同步", L"需要鍵盤同步", L"キーボード同期が必要", L"Klavye eşitlemesi gerekir"},
    {L"Eco on battery", L"Eco im Akkubetrieb", L"Éco sur batterie", L"Eco con batería", L"Eco na bateria", L"电池供电时用集显", L"使用電池時節能", L"バッテリー時はエコ", L"Pilde Eko"},
    {L"Not installed", L"Nicht installiert", L"Pas installé", L"No instalado", L"Não instalado", L"未安装", L"未安裝", L"未インストール", L"Yüklü değil"},
    {L"Open window", L"Fenster öffnen", L"Ouvrir la fenêtre", L"Abrir ventana", L"Abrir janela", L"打开窗口", L"開啟視窗", L"ウィンドウを開く", L"Pencereyi aç"},
    {L"Keyboard sync", L"Tastatur-Sync", L"Synchro du clavier", L"Sincronizar teclado", L"Sincronizar teclado", L"键盘同步", L"鍵盤同步", L"キーボード同期", L"Klavye eşitleme"},
    {L"dGPU flash", L"dGPU-Blitz", L"Flash dGPU", L"Destello dGPU", L"Flash da dGPU", L"独显闪光", L"獨顯閃光", L"dGPU フラッシュ", L"dGPU ışığı"},
    {L"Fn Lock", L"Fn-Sperre", L"Verrouillage Fn", L"Bloqueo Fn", L"Bloqueio Fn", L"Fn 锁定", L"Fn 鎖定", L"Fn ロック", L"Fn Kilidi"},
    // battery and power
    {L"Charge limit", L"Ladegrenze", L"Limite de charge", L"Límite de carga", L"Limite de carga", L"充电上限", L"充電上限", L"充電上限", L"Şarj sınırı"},
    {L"Applying…", L"Wird gesetzt…", L"Application…", L"Aplicando…", L"Aplicando…", L"正在应用…", L"正在套用…", L"適用中…", L"Uygulanıyor…"},
    {L"Drag", L"Ziehen", L"Glisser", L"Arrastra", L"Arraste", L"拖动", L"拖曳", L"ドラッグ", L"Sürükle"},
    {L"Drag to set", L"Zum Einstellen ziehen", L"Glissez pour régler", L"Arrastra para ajustar", L"Arraste para ajustar", L"拖动以设置", L"拖曳以設定", L"ドラッグして設定", L"Ayarlamak için sürükle"},
    {L"Drag to {0} or {1}", L"Auf {0} oder {1} ziehen", L"Glissez sur {0} ou {1}", L"Arrastra a {0} o {1}", L"Arraste até {0} ou {1}", L"拖动到 {0} 或 {1}", L"拖曳到 {0} 或 {1}", L"{0} か {1} へドラッグ", L"{0} veya {1} için sürükle"},
    {L"Release to set", L"Loslassen zum Setzen", L"Relâchez pour régler", L"Suelta para fijar", L"Solte para definir", L"松开以设置", L"放開以設定", L"離して設定", L"Ayarlamak için bırak"},
    {L"Health", L"Zustand", L"Santé", L"Salud", L"Saúde", L"电池健康", L"電池健康", L"健康度", L"Pil sağlığı"},
    {L"Excellent", L"Sehr gut", L"Excellente", L"Excelente", L"Excelente", L"极佳", L"極佳", L"最良", L"Mükemmel"},
    {L"Good", L"Gut", L"Bonne", L"Buena", L"Boa", L"良好", L"良好", L"良好", L"İyi"},
    {L"Fair", L"Mittel", L"Moyenne", L"Regular", L"Regular", L"一般", L"普通", L"普通", L"Orta"},
    {L"Poor", L"Schwach", L"Faible", L"Mala", L"Ruim", L"较差", L"較差", L"低下", L"Zayıf"},
    {L"New", L"Neu", L"Neuve", L"Nueva", L"Nova", L"全新", L"全新", L"新品", L"Yeni"},
    {L"Unknown", L"Unbekannt", L"Inconnue", L"Desconocida", L"Desconhecida", L"未知", L"不明", L"不明", L"Bilinmiyor"},
    {L"too new", L"zu neu", L"trop récente", L"muy nueva", L"muito nova", L"太新", L"太新", L"まだ新品", L"çok yeni"},
    {L"1 yr", L"1 Jahr", L"1 an", L"1 año", L"1 ano", L"1 年", L"1 年", L"1 年", L"1 yıl"},
    {L"1 mo", L"1 Mon.", L"1 mois", L"1 mes", L"1 mês", L"1 个月", L"1 個月", L"1 か月", L"1 ay"},
    {L"{0} mo", L"{0} Mon.", L"{0} mois", L"{0} meses", L"{0} meses", L"{0} 个月", L"{0} 個月", L"{0} か月", L"{0} ay"},
    {L"Limit {0}", L"Limit {0}", L"Limite {0}", L"Límite {0}", L"Limite {0}", L"上限 {0}", L"上限 {0}", L"上限 {0}", L"Sınır {0}"},
    {L"Limit {0} once", L"Einmal {0}", L"Une fois {0}", L"Una vez {0}", L"Uma vez {0}", L"本次 {0}", L"本次 {0}", L"今回 {0}", L"Bir kez {0}"},
    {L"Limit", L"Ladegrenze", L"Limite de charge", L"Límite de carga", L"Limite de carga", L"充电上限", L"充電上限", L"充電上限", L"Şarj sınırı"},
    {L"AC adapter", L"Netzteil", L"Adaptateur", L"Adaptador", L"Adaptador", L"电源适配器", L"變壓器", L"AC アダプター", L"AC adaptör"},
    {L"Charger", L"Ladegerät", L"Chargeur", L"Cargador", L"Carregador", L"充电器", L"充電器", L"充電器", L"Şarj aleti"},
    {L"Battery", L"Akku", L"Batterie", L"Batería", L"Bateria", L"电池", L"電池", L"バッテリー", L"Pil"},
    {L"Best", L"Optimal", L"Optimal", L"Óptimo", L"Ideal", L"最佳", L"最佳", L"最適", L"En iyi"},
    {L"Slow", L"Langsam", L"Lent", L"Lento", L"Lento", L"缓慢", L"緩慢", L"低速", L"Yavaş"},
    {L"Full", L"Voll", L"Pleine", L"Llena", L"Cheia", L"已充满", L"已充滿", L"満充電", L"Dolu"},
    {L"Holding", L"Hält", L"Stable", L"Estable", L"Estável", L"保持中", L"保持中", L"維持中", L"Sabit"},
    {L"{0} min", L"{0} min", L"{0} min", L"{0} min", L"{0} min", L"{0} 分钟", L"{0} 分鐘", L"{0} 分", L"{0} dk"},
    {L"{0} h", L"{0} h", L"{0} h", L"{0} h", L"{0} h", L"{0} 小时", L"{0} 小時", L"{0} 時間", L"{0} sa"},
    {L"{0} h {1} m", L"{0} h {1} m", L"{0} h {1} m", L"{0} h {1} m", L"{0} h {1} m", L"{0} 小时 {1} 分", L"{0} 小時 {1} 分", L"{0} 時間 {1} 分", L"{0} sa {1} dk"},
    {L"Once", L"Einmal", L"Une fois", L"Una vez", L"Uma vez", L"仅一次", L"僅一次", L"今回だけ", L"Bir kez"},
    {L"Permanently", L"Dauerhaft", L"Toujours", L"Siempre", L"Sempre", L"始终", L"一律", L"常に", L"Kalıcı"},
    {L"Always", L"Immer", L"Toujours", L"Siempre", L"Sempre", L"始终", L"一律", L"常に", L"Hep"},
    {L"Confirm?", L"Sicher?", L"Confirmer ?", L"¿Confirmar?", L"Confirmar?", L"确认？", L"確認？", L"確認", L"Onaylıyor musun?"},
    // updates
    {L"Updates", L"Updates", L"Mises à jour", L"Actualizaciones", L"Atualizações", L"更新", L"更新", L"更新", L"Güncellemeler"},
    {L"Needs you", L"Braucht dich", L"À faire", L"Te necesita", L"A fazer", L"需要你处理", L"需要你處理", L"要対応", L"Seni bekliyor"},
    {L"1 app needs you", L"1 App braucht dich", L"1 app a besoin de vous", L"1 app te necesita", L"1 app precisa de você", L"1 个应用需要你处理", L"1 個應用程式需要你處理", L"要対応のアプリ 1 件", L"1 uygulama seni bekliyor"},
    {L"{0} apps need you", L"{0} Apps brauchen dich", L"{0} apps ont besoin de vous", L"{0} apps te necesitan", L"{0} apps precisam de você", L"{0} 个应用需要你处理", L"{0} 個應用程式需要你處理", L"要対応のアプリ {0} 件", L"{0} uygulama seni bekliyor"},
    {L"Update yourself", L"Selbst updaten", L"Mise à jour manuelle", L"Actualizar a mano", L"Atualizar à mão", L"请手动更新", L"請手動更新", L"手動で更新", L"Elle güncelle"},
    {L"Update {0} yourself?", L"{0} selbst updaten?", L"Mettre à jour {0} vous-même ?", L"¿Actualizar {0} a mano?", L"Atualizar {0} à mão?", L"手动更新 {0}？", L"手動更新 {0}？", L"{0} を手動で更新しますか？", L"{0} elle güncellensin mi?"},
    {L"opens its page", L"öffnet die Seite", L"ouvre sa page", L"abre su página", L"abre a página", L"会打开其页面", L"會開啟其頁面", L"ページを開きます", L"sayfasını açar"},
    {L"Up to date", L"Aktuell", L"À jour", L"Al día", L"Em dia", L"已是最新", L"已是最新", L"最新です", L"Güncel"},
    {L"1 update", L"1 Update", L"1 mise à jour", L"1 actualización", L"1 atualização", L"1 个更新", L"1 個更新", L"更新 1 件", L"1 güncelleme"},
    {L"{0} updates", L"{0} Updates", L"{0} mises à jour", L"{0} actualizaciones", L"{0} atualizações", L"{0} 个更新", L"{0} 個更新", L"更新 {0} 件", L"{0} güncelleme"},
    {L"1 new", L"1 neues", L"1 nouvelle", L"1 nueva", L"1 nova", L"1 个更新", L"1 個更新", L"更新 1 件", L"1 yeni"},              // on the small tile
    {L"{0} new", L"{0} neue", L"{0} nouvelles", L"{0} nuevas", L"{0} novas", L"{0} 个更新", L"{0} 個更新", L"更新 {0} 件", L"{0} yeni"},
    {L"1 failure", L"1 Fehler", L"1 échec", L"1 error", L"1 falha", L"1 个失败", L"1 個失敗", L"1 件失敗", L"1 hata"},
    {L"{0} failures", L"{0} Fehler", L"{0} échecs", L"{0} errores", L"{0} falhas", L"{0} 个失败", L"{0} 個失敗", L"{0} 件失敗", L"{0} hata"},
    {L"1 update failed", L"1 Update fehlgeschlagen", L"Échec d’une mise à jour", L"Falló 1 actualización", L"1 atualização falhou", L"1 个更新失败", L"1 個更新失敗", L"更新 1 件が失敗", L"1 güncelleme başarısız"},
    {L"{0} updates failed", L"{0} Updates fehlgeschlagen", L"Échec de {0} mises à jour", L"Fallaron {0} actualizaciones", L"{0} atualizações falharam", L"{0} 个更新失败", L"{0} 個更新失敗", L"更新 {0} 件が失敗", L"{0} güncelleme başarısız"},
    {L"Install 1 update?", L"1 Update installieren?", L"Installer 1 mise à jour ?", L"¿Instalar 1 actualización?", L"Instalar 1 atualização?", L"安装 1 个更新？", L"安裝 1 個更新？", L"更新 1 件をインストール？", L"1 güncelleme kurulsun mu?"},
    {L"Install {0} updates?", L"{0} Updates installieren?", L"Installer {0} mises à jour ?", L"¿Instalar {0} actualizaciones?", L"Instalar {0} atualizações?", L"安装 {0} 个更新？", L"安裝 {0} 個更新？", L"更新 {0} 件をインストール？", L"{0} güncelleme kurulsun mu?"},
    {L"open apps may close", L"offene Apps schließen evtl.", L"des apps peuvent se fermer", L"puede cerrar apps", L"pode fechar apps", L"可能会关闭应用", L"可能會關閉應用程式", L"アプリが閉じる場合あり", L"açık uygulamalar kapanabilir"},
    {L"Apps {0}", L"Apps {0}", L"Apps {0}", L"Apps {0}", L"Apps {0}", L"应用 {0}", L"程式 {0}", L"アプリ {0}", L"Uyg. {0}"},
    {L"Checked {0}", L"Geprüft {0}", L"Vérifié à {0}", L"Revisado {0}", L"Verificado {0}", L"检查于 {0}", L"檢查於 {0}", L"{0} に確認", L"Denetlendi {0}"},
    {L"Can’t check", L"Prüfen geht nicht", L"Vérification impossible", L"No se puede revisar", L"Não dá para verificar", L"无法检查", L"無法檢查", L"確認できません", L"Denetlenemiyor"},
    {L"Not checked yet", L"Noch nicht geprüft", L"Pas encore vérifié", L"Sin revisar aún", L"Ainda não verificado", L"尚未检查", L"尚未檢查", L"未確認", L"Henüz denetlenmedi"},
    {L"Checking", L"Wird geprüft", L"Vérification", L"Revisando", L"Verificando", L"正在检查", L"正在檢查", L"確認中", L"Denetleniyor"},
    {L"Asking winget", L"Fragt winget", L"Via winget", L"Consulta winget", L"Consulta o winget", L"查询 winget", L"查詢 winget", L"winget に確認", L"winget soruluyor"},
    {L"Asking winget and Windows", L"Fragt winget und Windows", L"Via winget et Windows", L"Consulta winget y Windows", L"Consulta o winget e o Windows", L"查询 winget 和 Windows", L"查詢 winget 和 Windows", L"winget と Windows に確認", L"winget ve Windows soruluyor"},
    {L"Show log", L"Protokoll zeigen", L"Voir le journal", L"Ver registro", L"Ver registro", L"查看日志", L"檢視記錄", L"ログを表示", L"Günlüğü göster"},
    {L"Approve", L"Zustimmen", L"Accepter", L"Permitir", L"Permitir", L"请批准", L"請核准", L"許可", L"Onayla"},
    {L"Approve in Windows", L"In Windows zustimmen", L"Accepter dans Windows", L"Permitir en Windows", L"Permitir no Windows", L"请在 Windows 中批准", L"請在 Windows 中核准", L"Windows で許可", L"Windows’ta onayla"},
    {L"Downloading", L"Lädt herunter", L"Téléchargement", L"Descargando", L"Baixando", L"正在下载", L"正在下載", L"ダウンロード中", L"İndiriliyor"},
    {L"Compiling", L"Wird kompiliert", L"Compilation", L"Compilando", L"Compilando", L"正在编译", L"正在編譯", L"コンパイル中", L"Derleniyor"},
    {L"Downloading {0}", L"Lädt {0} herunter", L"Téléchargement {0}", L"Descargando {0}", L"Baixando {0}", L"正在下载 {0}", L"正在下載 {0}", L"ダウンロード中 {0}", L"İndiriliyor {0}"},
    {L"Installing {0}", L"Installiert {0}", L"Installation {0}", L"Instalando {0}", L"Instalando {0}", L"正在安装 {0}", L"正在安裝 {0}", L"インストール中 {0}", L"Kuruluyor {0}"},
    {L"{0} left", L"noch {0}", L"reste {0}", L"quedan {0}", L"faltam {0}", L"剩余 {0}", L"剩餘 {0}", L"残り {0}", L"{0} kaldı"},
    {L"{0} build {1}", L"{0} Build {1}", L"{0} build {1}", L"{0} build {1}", L"{0} build {1}", L"{0} build {1}", L"{0} build {1}", L"{0} build {1}", L"{0} derleme {1}"},
    // the actions bar
    {L"GPU Orbit Helper stopped", L"GPU Orbit Helper gestoppt", L"GPU Orbit Helper s’est arrêté", L"GPU Orbit Helper se detuvo", L"O GPU Orbit Helper parou", L"GPU Orbit Helper 已停止", L"GPU Orbit Helper 已停止", L"GPU Orbit Helper が停止", L"GPU Orbit Helper durdu"},
    {L"G-Helper isn’t running", L"G-Helper läuft nicht", L"G-Helper est arrêté", L"G-Helper no está abierto", L"O G-Helper não está aberto", L"G-Helper 未运行", L"G-Helper 未執行", L"G-Helper が動いていません", L"G-Helper çalışmıyor"},
    {L"G-Helper isn’t installed", L"G-Helper ist nicht installiert", L"G-Helper n’est pas installé", L"G-Helper no está instalado", L"O G-Helper não está instalado", L"未安装 G-Helper", L"未安裝 G-Helper", L"G-Helper が見つかりません", L"G-Helper yüklü değil"},
    {L"Can’t read the GPU mode", L"GPU-Modus nicht lesbar", L"Mode GPU illisible", L"No se lee el modo de GPU", L"Modo da GPU ilegível", L"无法读取显卡模式", L"無法讀取顯示卡模式", L"GPU モードを読めません", L"GPU modu okunamıyor"},
    {L"Can’t read G-Helper’s settings", L"G-Helper-Einstellungen nicht lesbar", L"Réglages de G-Helper illisibles", L"No se leen los ajustes de G-Helper", L"Ajustes do G-Helper ilegíveis", L"无法读取 G-Helper 设置", L"無法讀取 G-Helper 設定", L"G-Helper の設定を読めません", L"G-Helper ayarları okunamıyor"},
    {L"Can’t read the battery", L"Akku nicht lesbar", L"Batterie illisible", L"No se lee la batería", L"Bateria ilegível", L"无法读取电池", L"無法讀取電池", L"バッテリーを読めません", L"Pil okunamıyor"},
    {L"Can’t read the dGPU state", L"dGPU-Status nicht lesbar", L"État de la dGPU illisible", L"No se lee el estado de la dGPU", L"Estado da dGPU ilegível", L"无法读取独显状态", L"無法讀取獨顯狀態", L"dGPU の状態を読めません", L"dGPU durumu okunamıyor"},
    {L"Can’t read battery health", L"Akkuzustand nicht lesbar", L"Santé de la batterie illisible", L"No se lee la salud de la batería", L"Saúde da bateria ilegível", L"无法读取电池健康", L"無法讀取電池健康", L"バッテリーの健康度を読めません", L"Pil sağlığı okunamıyor"},
    {L"Can’t read charging speed", L"Ladetempo nicht lesbar", L"Vitesse de charge illisible", L"No se lee la velocidad de carga", L"Velocidade de carga ilegível", L"无法读取充电速度", L"無法讀取充電速度", L"充電速度を読めません", L"Şarj hızı okunamıyor"},
    {L"Can’t read charger type", L"Ladegerättyp nicht lesbar", L"Type de chargeur illisible", L"No se lee el tipo de cargador", L"Tipo de carregador ilegível", L"无法读取充电器类型", L"無法讀取充電器類型", L"充電器の種類を読めません", L"Şarj aleti türü okunamıyor"},
    {L"Can’t read power draw", L"Verbrauch nicht lesbar", L"Consommation illisible", L"No se lee el consumo", L"Consumo ilegível", L"无法读取功耗", L"無法讀取功耗", L"消費電力を読めません", L"Güç tüketimi okunamıyor"},
    {L"{0} fault: perform EC reset immediately", L"{0}: Fehler. Sofort EC-Reset durchführen", L"Panne : {0}. Faites un reset EC immédiatement", L"Fallo: {0}. Haz un reset del EC de inmediato", L"Falha: {0}. Faça um reset do EC imediatamente", L"{0}故障：请立即重置 EC", L"{0}故障：請立即重置 EC", L"{0}の異常：すぐに EC リセットを", L"{0} arızası: hemen EC sıfırlaması yapın"},
    {L"{0} fault, reset EC", L"{0}: Fehler, EC zurücksetzen", L"Panne : {0}, reset EC", L"Fallo: {0}, reset del EC", L"Falha: {0}, reset do EC", L"{0}故障，请重置 EC", L"{0}故障，請重置 EC", L"{0}の異常、EC リセットを", L"{0} arızası, EC sıfırlayın"},
    {L"Fan fault", L"Lüfterfehler", L"Ventilo HS", L"Fallo ventil.", L"Falha ventil.", L"风扇故障", L"風扇故障", L"ファン異常", L"Fan arızası"},
    {L"Temp fault", L"Temp-Fehler", L"Temp. HS", L"Fallo temp.", L"Falha temp.", L"温度故障", L"溫度故障", L"温度異常", L"Isı arızası"},
    {L"CPU fan", L"CPU-Lüfter", L"ventilateur CPU", L"ventilador de la CPU", L"ventoinha da CPU", L"CPU 风扇", L"CPU 風扇", L"CPU ファン", L"CPU fan"},
    {L"GPU fan", L"GPU-Lüfter", L"ventilateur GPU", L"ventilador de la GPU", L"ventoinha da GPU", L"显卡风扇", L"顯示卡風扇", L"GPU ファン", L"GPU fan"},
    {L"Fan", L"Lüfter", L"ventilateurs", L"ventiladores", L"ventoinhas", L"风扇", L"風扇", L"ファン", L"Fan"},
    {L"CPU temperature", L"CPU-Temperatur", L"température CPU", L"temperatura de la CPU", L"temperatura da CPU", L"CPU 温度", L"CPU 溫度", L"CPU 温度", L"CPU sıcaklık"},
    {L"Fan and temperature", L"Lüfter und Temperatur", L"ventilateurs et température", L"ventiladores y temperatura", L"ventoinhas e temperatura", L"风扇和温度", L"風扇和溫度", L"ファンと温度", L"Fan ve sıcaklık"},
    {L"1 app update failed", L"1 App-Update fehlgeschlagen", L"Échec d’une mise à jour d’app", L"Falló 1 actualización de app", L"1 atualização de app falhou", L"1 个应用更新失败", L"1 個應用程式更新失敗", L"アプリの更新 1 件が失敗", L"1 uygulama güncellenemedi"},
    {L"{0} app updates failed", L"{0} App-Updates fehlgeschlagen", L"Échec de {0} mises à jour d’apps", L"Fallaron {0} actualizaciones de apps", L"{0} atualizações de apps falharam", L"{0} 个应用更新失败", L"{0} 個應用程式更新失敗", L"アプリの更新 {0} 件が失敗", L"{0} uygulama güncellenemedi"},
    {L"Reboot to finish updating", L"Neustart schließt das Update ab", L"Redémarrez pour finir la mise à jour", L"Reinicia para terminar de actualizar", L"Reinicie para concluir a atualização", L"重启以完成更新", L"重新開機以完成更新", L"再起動して更新を完了", L"Güncelleme için yeniden başlat"},
    {L"Reboot to switch to {0}", L"Neustart für {0}", L"Redémarrez pour {0}", L"Reinicia para usar {0}", L"Reinicie para usar {0}", L"重启以切换到{0}", L"重新開機以切換到{0}", L"再起動して{0}へ", L"{0} için yeniden başlat"},
    {L"Reboot to install Orbit on", L"Neustart: Orbit installieren auf", L"Installer Orbit : redémarrez sur", L"Reinicia para instalar Orbit en", L"Reinicie para instalar o Orbit no", L"重启以安装 Orbit 到", L"重新開機以安裝 Orbit 到", L"再起動して Orbit をインストール:", L"Yeniden başlat, Orbit\u2019i kur:"},
    {L"Orbit {0} failed", L"Orbit {0} fehlgeschlagen", L"Échec d’Orbit {0}", L"Falló Orbit {0}", L"Orbit {0} falhou", L"Orbit {0} 失败", L"Orbit {0} 失敗", L"Orbit {0} に失敗", L"Orbit {0} başarısız"},
    {L"Update Orbit to {0}", L"Orbit {0} ist da", L"Passer à Orbit {0}", L"Actualizar Orbit a {0}", L"Atualizar o Orbit para {0}", L"将 Orbit 更新至 {0}", L"將 Orbit 更新至 {0}", L"Orbit を {0} に更新", L"Orbit {0} hazır"},
    {L"Downloading Orbit {0}", L"Lädt Orbit {0} herunter", L"Télécharge Orbit {0}", L"Descargando Orbit {0}", L"Baixando o Orbit {0}", L"正在下载 Orbit {0}", L"正在下載 Orbit {0}", L"Orbit {0} をダウンロード中", L"Orbit {0} indiriliyor"},
    {L"Compiling Orbit {0}", L"Kompiliert Orbit {0}", L"Compilation d’Orbit {0}", L"Compilando Orbit {0}", L"Compilando o Orbit {0}", L"正在编译 Orbit {0}", L"正在編譯 Orbit {0}", L"Orbit {0} をコンパイル中", L"Orbit {0} derleniyor"},
    {L"Approve Orbit {0}", L"Orbit {0} zustimmen", L"Accepter Orbit {0}", L"Permitir Orbit {0}", L"Permitir o Orbit {0}", L"请批准 Orbit {0}", L"請核准 Orbit {0}", L"Orbit {0} を許可", L"Orbit {0} için onay ver"},
    {L"Updating Orbit to {0}", L"Aktualisiert auf Orbit {0}", L"Installation d’Orbit {0}", L"Instalando Orbit {0}", L"Instalando o Orbit {0}", L"正在更新至 Orbit {0}", L"正在更新至 Orbit {0}", L"Orbit {0} に更新中", L"Orbit {0} kuruluyor"},
    {L"This laptop is simulated", L"Dieser Laptop ist simuliert", L"Ce portable est simulé", L"Este portátil es simulado", L"Este notebook é simulado", L"正在模拟此笔记本", L"正在模擬此筆電", L"この PC はシミュレーションです", L"Bu dizüstü bir simülasyon"},
    {L"Windows changed the taskbar", L"Windows änderte die Taskleiste", L"La barre des tâches a changé", L"Windows cambió la barra de tareas", L"A barra de tarefas mudou", L"Windows 更改了任务栏", L"Windows 變更了工作列", L"タスクバーの仕様が変わりました", L"Windows görev çubuğunu değiştirdi"},
    {L"Start it?", L"Starten?", L"Démarrer ?", L"¿Iniciar?", L"Iniciar?", L"启动？", L"啟動？", L"起動しますか？", L"Başlatılsın mı?"},
    {L"Get it?", L"Holen?", L"L’obtenir ?", L"¿Obtener?", L"Obter?", L"获取？", L"取得？", L"入手しますか？", L"İndirilsin mi?"},
    {L"Open G-Helper?", L"G-Helper öffnen?", L"Ouvrir G-Helper ?", L"¿Abrir G-Helper?", L"Abrir o G-Helper?", L"打开 G-Helper？", L"開啟 G-Helper？", L"G-Helper を開きますか？", L"G-Helper açılsın mı?"},
    {L"Try again?", L"Nochmal versuchen?", L"Réessayer ?", L"¿Reintentar?", L"Tentar de novo?", L"重试？", L"重試？", L"もう一度試しますか？", L"Tekrar denensin mi?"},
    {L"Show how?", L"Anleitung zeigen?", L"Voir comment ?", L"¿Ver cómo?", L"Ver como?", L"查看方法？", L"檢視方法？", L"手順を見ますか？", L"Nasıl yapılır?"},
    {L"Show log?", L"Protokoll zeigen?", L"Voir le journal ?", L"¿Ver el registro?", L"Ver o registro?", L"查看日志？", L"檢視記錄？", L"ログを見ますか？", L"Günlük gösterilsin mi?"},
    {L"Reboot now?", L"Jetzt neu starten?", L"Redémarrer maintenant ?", L"¿Reiniciar ahora?", L"Reiniciar agora?", L"立即重启？", L"立即重新開機？", L"今すぐ再起動しますか？", L"Şimdi yeniden başlatılsın mı?"},
    {L"Update it now?", L"Jetzt updaten?", L"Mettre à jour ?", L"¿Actualizar ahora?", L"Atualizar agora?", L"立即更新？", L"立即更新？", L"今すぐ更新しますか？", L"Şimdi güncellensin mi?"},
    {L"Stop it?", L"Beenden?", L"Arrêter ?", L"¿Detener?", L"Parar?", L"停止？", L"停止？", L"停止しますか？", L"Durdurulsun mu?"},
    {L"helper error", L"Helper-Fehler", L"erreur du helper", L"error del helper", L"erro do helper", L"个辅助程序错误", L"個輔助程式錯誤", L"件のヘルパーエラー", L"yardımcı hatası"},
    {L"cooling fault", L"Kühlungsfehler", L"panne de refroidissement", L"fallo de refrigeración", L"falha de refrigeração", L"个散热故障", L"個散熱故障", L"件の冷却異常", L"soğutma arızası"},
    {L"G-Helper error", L"G-Helper-Fehler", L"erreur G-Helper", L"error de G-Helper", L"erro do G-Helper", L"个 G-Helper 错误", L"個 G-Helper 錯誤", L"件の G-Helper エラー", L"G-Helper hatası"},
    {L"GPU mode error", L"GPU-Modus-Fehler", L"erreur de mode GPU", L"error de modo de GPU", L"erro de modo da GPU", L"个显卡模式错误", L"個顯示卡模式錯誤", L"件の GPU モードエラー", L"GPU modu hatası"},
    {L"settings error", L"Einstellungsfehler", L"erreur de réglages", L"error de ajustes", L"erro de ajustes", L"个设置错误", L"個設定錯誤", L"件の設定エラー", L"ayar hatası"},
    {L"statistic error", L"Messfehler", L"erreur de mesure", L"error de medición", L"erro de medição", L"个读数错误", L"個讀數錯誤", L"件の測定エラー", L"ölçüm hatası"},
    {L"statistic errors", L"Messfehler", L"erreurs de mesure", L"errores de medición", L"erros de medição", L"个读数错误", L"個讀數錯誤", L"件の測定エラー", L"ölçüm hatası"},
    {L"G-Helper errors", L"G-Helper-Fehler", L"erreurs G-Helper", L"errores de G-Helper", L"erros do G-Helper", L"个 G-Helper 错误", L"個 G-Helper 錯誤", L"件の G-Helper エラー", L"G-Helper hatası"},
    {L"update error", L"Update-Fehler", L"erreur de mise à jour", L"error de actualización", L"erro de atualização", L"个更新错误", L"個更新錯誤", L"件の更新エラー", L"güncelleme hatası"},
    {L"update errors", L"Update-Fehler", L"erreurs de mise à jour", L"errores de actualización", L"erros de atualização", L"个更新错误", L"個更新錯誤", L"件の更新エラー", L"güncelleme hatası"},
    {L"pending reboot", L"ausstehender Neustart", L"redémarrage en attente", L"reinicio pendiente", L"reinício pendente", L"个待重启", L"個待重新開機", L"件の再起動待ち", L"bekleyen yeniden başlatma"},
    {L"pending reboots", L"ausstehende Neustarts", L"redémarrages en attente", L"reinicios pendientes", L"reinícios pendentes", L"个待重启", L"個待重新開機", L"件の再起動待ち", L"bekleyen yeniden başlatma"},
    {L"simulation", L"Simulation", L"simulation", L"simulación", L"simulação", L"个模拟", L"個模擬", L"件のシミュレーション", L"simülasyon"},
    {L"taskbar warning", L"Taskleisten-Hinweis", L"alerte de la barre des tâches", L"aviso de la barra de tareas", L"aviso da barra de tarefas", L"个任务栏警告", L"個工作列警告", L"件のタスクバー警告", L"görev çubuğu uyarısı"},
    // arranging the menu
    {L"Eco, Hybrid or Ultimate", L"Eco, Hybrid oder Ultimativ", L"Éco, Hybride ou Ultime", L"Eco, Híbrido o Máximo", L"Eco, Híbrido ou Máximo", L"集显、混合或独显直连", L"節能、混合或獨顯直連", L"エコ、ハイブリッド、究極", L"Eko, Hibrit veya Nihai"},
    {L"Silent, Balanced or Turbo", L"Leise, Ausbalanciert oder Turbo", L"Silencieux, Équilibré ou Turbo", L"Silencio, Equilibrado o Turbo", L"Silencioso, Equilibrado ou Turbo", L"静音、平衡或增强", L"靜音、平衡或極速", L"サイレント、バランス、ターボ", L"Sessiz, Dengeli veya Turbo"},
    {L"Battery health", L"Akkuzustand", L"Santé de la batterie", L"Salud de la batería", L"Saúde da bateria", L"电池健康", L"電池健康", L"バッテリーの健康度", L"Pil sağlığı"},
    {L"Wear, and the charge limit", L"Verschleiß und Ladegrenze", L"Usure et limite de charge", L"Desgaste y límite de carga", L"Desgaste e limite de carga", L"损耗和充电上限", L"損耗和充電上限", L"劣化と充電上限", L"Yıpranma ve şarj sınırı"},
    {L"Power", L"Strom", L"Alimentation", L"Energía", L"Energia", L"电源", L"電源", L"電源", L"Güç"},
    {L"Charger, charge rate and time left", L"Ladegerät, Ladetempo und Restzeit", L"Chargeur, vitesse et temps restant", L"Cargador, ritmo y tiempo restante", L"Carregador, ritmo e tempo restante", L"充电器、充电速度和剩余时间", L"充電器、充電速度和剩餘時間", L"充電器、充電速度、残り時間", L"Şarj aleti, hız ve kalan süre"},
    {L"Keyboard lights follow the widget", L"Tastaturlicht folgt dem Widget", L"Le clavier suit le widget", L"Las luces siguen al widget", L"As luzes seguem o widget", L"键盘灯随小组件变化", L"鍵盤燈隨小工具變化", L"キーボードの光が連動", L"Klavye ışıkları bileşeni izler"},
    {L"Flash as the dGPU wakes or sleeps", L"Tasten blitzen, wenn die dGPU aufwacht", L"Flash quand la dGPU s’éveille ou dort", L"Destello al activarse la dGPU", L"Pisca quando a dGPU acorda", L"独显唤醒或休眠时闪光", L"獨顯喚醒或休眠時閃光", L"dGPU の起動と休止で点滅", L"dGPU uyanınca tuşlar parlar"},
    {L"Eco on battery, Hybrid plugged in", L"Eco im Akkubetrieb, sonst Hybrid", L"Éco sur batterie, Hybride sur secteur", L"Eco con batería, Híbrido enchufado", L"Eco na bateria, Híbrido na tomada", L"电池用集显，插电用混合", L"電池用節能，插電用混合", L"電池はエコ、電源はハイブリッド", L"Pilde Eko, prizde Hibrit"},
    {L"F1 to F12 without holding Fn (Fn+Esc)", L"F1 bis F12 ohne Fn (Fn+Esc)", L"F1 à F12 sans Fn (Fn+Échap)", L"F1 a F12 sin pulsar Fn (Fn+Esc)", L"F1 a F12 sem segurar Fn (Fn+Esc)", L"直接使用 F1–F12（Fn+Esc）", L"直接使用 F1–F12（Fn+Esc）", L"Fn なしで F1～F12（Fn+Esc）", L"Fn’siz F1–F12 (Fn+Esc)"},
    {L"App and Windows updates", L"Updates für Apps und Windows", L"Mises à jour des apps et de Windows", L"Actualizaciones de apps y Windows", L"Atualizações de apps e do Windows", L"应用和 Windows 更新", L"應用程式和 Windows 更新", L"アプリと Windows の更新", L"Uygulama ve Windows güncellemeleri"},
    {L"Open G-Helper’s window", L"Öffnet G-Helper", L"Ouvre la fenêtre de G-Helper", L"Abre la ventana de G-Helper", L"Abre a janela do G-Helper", L"打开 G-Helper 窗口", L"開啟 G-Helper 視窗", L"G-Helper の画面を開く", L"G-Helper penceresini açar"},
    {L"Hidden · drag here to hide, out to show", L"Ausgeblendet · hierher ziehen", L"Masqués · glissez ici pour masquer", L"Ocultos · arrastra aquí para ocultar", L"Ocultos · arraste aqui para ocultar", L"已隐藏 · 拖到此处隐藏，拖出显示", L"已隱藏 · 拖到此處隱藏，拖出顯示", L"非表示 · ここへドラッグで隠す", L"Gizli · gizlemek için buraya sürükle"},
    // settings
    {L"Settings", L"Einstellungen", L"Réglages", L"Ajustes", L"Ajustes", L"设置", L"設定", L"設定", L"Ayarlar"},
    {L"Same as Windows", L"Wie Windows", L"Comme Windows", L"Como Windows", L"Igual ao Windows", L"跟随 Windows", L"與 Windows 相同", L"Windows と同じ", L"Windows ile aynı"},
    {L"Font", L"Schrift", L"Police", L"Fuente", L"Fonte", L"字体", L"字型", L"フォント", L"Yazı tipi"},
    {L"Appearance", L"Aussehen", L"Apparence", L"Apariencia", L"Aparência", L"外观", L"外觀", L"外観", L"Görünüm"},
    {L"Color scheme", L"Farbschema", L"Palette de couleurs", L"Combinación de colores", L"Esquema de cores", L"配色方案", L"配色", L"配色", L"Renk düzeni"},
    {L"Position", L"Position", L"Position", L"Posición", L"Posição", L"位置", L"位置", L"位置", L"Konum"},
    {L"Services", L"Dienste", L"Services", L"Servicios", L"Serviços", L"服务", L"服務", L"サービス", L"Hizmetler"},
    {L"Features", L"Funktionen", L"Fonctions", L"Funciones", L"Recursos", L"功能", L"功能", L"機能", L"Özellikler"},
    {L"Regular", L"Normal", L"Normal", L"Normal", L"Normal", L"常规", L"標準", L"標準", L"Normal"},
    {L"Medium", L"Mittel", L"Moyen", L"Medio", L"Médio", L"中等", L"中等", L"中", L"Orta"},
    {L"Semi", L"Halbfett", L"Demi", L"Semi", L"Semi", L"半粗", L"半粗", L"中太", L"Yarı"},
    {L"Semibold", L"Halbfett", L"Demi-gras", L"Seminegrita", L"Seminegrito", L"半粗体", L"半粗體", L"中太", L"Yarı kalın"},
    {L"Bold", L"Fett", L"Gras", L"Negrita", L"Negrito", L"粗体", L"粗體", L"太字", L"Kalın"},
    {L"Choose installed", L"Installierte wählen", L"Choisir une police", L"Elegir instalada", L"Escolher instalada", L"选择已安装字体", L"選擇已安裝字型", L"一覧から選ぶ", L"Yüklülerden seç"},
    {L"Import a file", L"Datei importieren", L"Importer un fichier", L"Importar archivo", L"Importar arquivo", L"导入文件", L"匯入檔案", L"ファイルを読み込む", L"Dosya içe aktar"},
    {L"Couldn’t use that font", L"Diese Schrift geht nicht", L"Police inutilisable", L"Esa fuente no sirve", L"Essa fonte não serve", L"无法使用该字体", L"無法使用該字型", L"そのフォントは使えません", L"Bu yazı tipi kullanılamadı"},
    {L"That file is too big", L"Die Datei ist zu groß", L"Ce fichier est trop gros", L"El archivo es muy grande", L"O arquivo é grande demais", L"文件太大", L"檔案太大", L"ファイルが大きすぎます", L"Dosya çok büyük"},
    {L"That file isn’t a font", L"Das ist keine Schriftdatei", L"Ce n’est pas une police", L"Ese archivo no es una fuente", L"O arquivo não é uma fonte", L"该文件不是字体", L"該檔案不是字型", L"フォントではありません", L"Bu dosya yazı tipi değil"},
    {L"Left of the tray icons", L"Links von den Symbolen", L"À gauche des icônes", L"A la izquierda de los iconos", L"À esquerda dos ícones", L"托盘图标左侧", L"系統匣圖示左側", L"トレイアイコンの左", L"Simgelerin solunda"},
    {L"Left of Wi-Fi and volume", L"Links von WLAN und Lautstärke", L"À gauche du Wi-Fi et du volume", L"A la izquierda del wifi y volumen", L"À esquerda do Wi-Fi e volume", L"Wi-Fi 和音量左侧", L"Wi-Fi 和音量左側", L"Wi-Fi と音量の左", L"Wi-Fi ve sesin solunda"},
    {L"Left of the clock", L"Links von der Uhr", L"À gauche de l’horloge", L"A la izquierda del reloj", L"À esquerda do relógio", L"时钟左侧", L"時鐘左側", L"時計の左", L"Saatin solunda"},
    {L"Above the tray icons", L"Über den Symbolen", L"Au-dessus des icônes", L"Encima de los iconos", L"Acima dos ícones", L"托盘图标上方", L"系統匣圖示上方", L"トレイアイコンの上", L"Simgelerin üstünde"},
    {L"Above Wi-Fi and volume", L"Über WLAN und Lautstärke", L"Au-dessus du Wi-Fi et du volume", L"Encima del wifi y volumen", L"Acima do Wi-Fi e volume", L"Wi-Fi 和音量上方", L"Wi-Fi 和音量上方", L"Wi-Fi と音量の上", L"Wi-Fi ve sesin üstünde"},
    {L"Above the clock", L"Über der Uhr", L"Au-dessus de l’horloge", L"Encima del reloj", L"Acima do relógio", L"时钟上方", L"時鐘上方", L"時計の上", L"Saatin üstünde"},
    {L"Smart", L"Smart", L"Intelligent", L"Inteligente", L"Inteligente", L"智能", L"智慧", L"スマート", L"Akıllı"},
    {L"Displays", L"Bildschirme", L"Écrans", L"Pantallas", L"Telas", L"显示器", L"螢幕", L"画面", L"Ekranlar"},
    {L"All displays", L"Alle Bildschirme", L"Tous les écrans", L"Todas las pantallas", L"Todas as telas", L"所有显示器", L"所有螢幕", L"すべての画面", L"Tüm ekranlar"},
    {L"Main display", L"Hauptbildschirm", L"Écran principal", L"Pantalla principal", L"Tela principal", L"主显示器", L"主螢幕", L"メイン画面", L"Ana ekran"},
    {L"Built-in", L"Eingebaut", L"Intégré", L"Integrada", L"Integrada", L"内置", L"內建", L"内蔵", L"Dahili"},
    {L"Placement", L"Platzierung", L"Emplacement", L"Ubicación", L"Posicionamento", L"放置", L"放置", L"配置", L"Yerleşim"},
    {L"Taskbar settings", L"Taskleisteneinstellungen", L"Paramètres de la barre des tâches", L"Configuración de la barra de tareas", L"Configurações da barra de tarefas", L"任务栏设置", L"工作列設定", L"タスク バーの設定", L"Görev çubuğu ayarları"},
    {L"Orbit updates", L"Orbit-Updates", L"Mises à jour d’Orbit", L"Actualizar Orbit", L"Atualizar o Orbit", L"Orbit 更新", L"Orbit 更新", L"Orbit の更新", L"Orbit güncellemeleri"},
    {L"Checks GitHub once a day", L"Prüft einmal täglich GitHub", L"Vérifie GitHub chaque jour", L"Consulta GitHub cada día", L"Consulta o GitHub todo dia", L"每天在 GitHub 上检查一次", L"每天在 GitHub 上檢查一次", L"1 日 1 回 GitHub を確認", L"GitHub’ı her gün denetler"},
    {L"App updates", L"App-Updates", L"Mises à jour des apps", L"Actualizar apps", L"Atualizar apps", L"应用更新", L"應用程式更新", L"アプリの更新", L"Uygulama güncellemeleri"},
    {L"Checks winget and Windows every hour", L"Prüft winget und Windows stündlich", L"Vérifie winget et Windows chaque heure", L"Revisa winget y Windows cada hora", L"Verifica winget e Windows a cada hora", L"每小时检查 winget 和 Windows", L"每小時檢查 winget 和 Windows", L"winget と Windows を毎時確認", L"winget ve Windows’u saat başı denetler"},
    {L"Dual boot", L"Dual-Boot", L"Double démarrage", L"Arranque dual", L"Dual boot", L"双系统", L"雙系統", L"デュアルブート", L"Çift önyükleme"},
    {L"Connected to Linux", L"Mit Linux verbunden", L"Connecté à Linux", L"Conectado a Linux", L"Conectado ao Linux", L"已连接 Linux", L"已連接 Linux", L"Linux と接続済み", L"Linux’a bağlı"},
    {L"Switch anyway? Eco is still waiting on Linux. Start Linux once first, or its screen may come up wrong.", L"Trotzdem wechseln? Eco wartet noch unter Linux. Starte zuerst einmal Linux, sonst ist dort das Bild vielleicht gestört.", L"Changer quand même ? Éco attend encore sous Linux. Démarrez d’abord Linux une fois, sinon son affichage peut être perturbé.", L"¿Cambiar de todos modos? Eco sigue pendiente en Linux. Inicia Linux una vez antes, o su pantalla puede verse mal.", L"Mudar mesmo assim? O Eco ainda está pendente no Linux. Inicie o Linux uma vez antes, ou a tela dele pode ficar com problemas.", L"仍要切换？Linux 上的集显模式仍在等待生效。请先启动一次 Linux，否则其屏幕可能显示异常。", L"仍要切換？Linux 上的節能模式仍在等待生效。請先啟動一次 Linux，否則其螢幕可能顯示異常。", L"切り替えますか？Linux でエコの適用待ちです。先に Linux を一度起動しないと、画面が正しく表示されないことがあります。", L"Yine de geçilsin mi? Eko, Linux’ta hâlâ bekliyor. Önce Linux’u bir kez başlatın, yoksa ekranı bozuk açılabilir."},
    {L"Sharing with Linux is off", L"Teilen mit Linux ist aus", L"Le partage avec Linux est désactivé", L"Compartir con Linux está desactivado", L"O compartilhamento com o Linux está desligado", L"已关闭与 Linux 共享", L"已關閉與 Linux 共享", L"Linux との共有はオフです", L"Linux ile paylaşım kapalı"},
    {L"Sharing was switched off on Linux", L"Teilen wurde unter Linux ausgeschaltet", L"Le partage a été désactivé sous Linux", L"Se desactivó el uso compartido en Linux", L"O compartilhamento foi desligado no Linux", L"已在 Linux 上关闭共享", L"已在 Linux 上關閉共享", L"共有は Linux 側でオフにされました", L"Paylaşım Linux tarafında kapatıldı"},
    {L"Install Orbit on Linux next", L"Als Nächstes unter Linux installieren", L"Installez ensuite Orbit sur Linux", L"Ahora instala Orbit en Linux", L"Agora instale o Orbit no Linux", L"接下来在 Linux 上安装 Orbit", L"接下來在 Linux 上安裝 Orbit", L"次は Linux に Orbit をインストール", L"Sırada Linux’a Orbit kurmak var"},
    {L"Begun on Linux: finish it here", L"Unter Linux begonnen: hier abschließen", L"Commencé sur Linux : terminez ici", L"Empezado en Linux: termínalo aquí", L"Começado no Linux: termine aqui", L"已在 Linux 上开始：在这里完成", L"已在 Linux 上開始：在這裡完成", L"Linux で開始済み：ここで完了", L"Linux’ta başladı: burada bitir"},
    {L"Remove Orbit", L"Orbit entfernen", L"Supprimer Orbit", L"Quitar Orbit", L"Remover o Orbit", L"移除 Orbit", L"移除 Orbit", L"Orbit を削除", L"Orbit’i kaldır"},
    {L"Not set up", L"Nicht eingerichtet", L"Non configuré", L"Sin configurar", L"Não configurado", L"未设置", L"未設定", L"未設定", L"Kurulmadı"},
    {L"Set up", L"Einrichten", L"Configurer", L"Configurar", L"Configurar", L"设置", L"設定", L"設定", L"Kur"},
    {L"Queue Ultimate", L"Ultimativ vormerken", L"Ultime en attente", L"Máximo en cola", L"Máximo na fila", L"独显直连排队", L"獨顯直連佇列", L"究極の予約", L"Nihai’yi sıraya al"},
    {L"Written to firmware as Windows restarts", L"Schreibt beim Neustart in die Firmware", L"Écrit dans le firmware au redémarrage", L"Se escribe en el firmware al reiniciar", L"Gravado no firmware ao reiniciar", L"Windows 重启时写入固件", L"Windows 重新開機時寫入韌體", L"再起動時にファームウェアへ書き込み", L"Yeniden başlatırken firmware’e yazılır"},
    {L"Untested here. Click again to turn on", L"Hier ungetestet. Nochmal klicken", L"Non testé ici. Cliquez encore", L"Sin probar aquí. Haz clic otra vez", L"Não testado aqui. Clique de novo", L"此机型未测试，再次点击以开启", L"此機型未測試，再按一次以開啟", L"この機種では未検証。もう一度クリック", L"Burada denenmedi. Açmak için tekrar tıkla"},
    // features
    {L"Not on this laptop", L"Nicht in diesem Laptop", L"Pas sur ce portable", L"No en este portátil", L"Não neste notebook", L"此笔记本不支持", L"此筆電不支援", L"この PC にはなし", L"Bu dizüstünde yok"},
    {L"Found", L"Gefunden", L"Trouvée", L"Encontrada", L"Encontrada", L"已找到", L"已找到", L"検出済み", L"Bulundu"},
    {L"Key animations", L"Tasten-Animation", L"Clavier animé", L"Teclas animadas", L"Teclas animadas", L"键盘动画", L"鍵盤動畫", L"キーの光の演出", L"Tuş animasyonu"},
    {L"Enhanced, per key", L"Erweitert, je Taste", L"Avancé, par touche", L"Mejorado, por tecla", L"Avançado, por tecla", L"增强，逐键", L"進階，逐鍵", L"拡張（キーごと）", L"Gelişmiş, tuş tuş"},
    {L"Standard", L"Standard", L"Standard", L"Estándar", L"Padrão", L"标准", L"標準", L"標準", L"Standart"},
    {L"Single-colour keys", L"Einfarbige Tasten", L"Une seule couleur", L"De un solo color", L"De uma só cor", L"单色键盘", L"單色鍵盤", L"単色キー", L"Tek renkli tuşlar"},
    {L"Set by firmware", L"Von der Firmware", L"Géré par firmware", L"Por firmware", L"Pelo firmware", L"由固件控制", L"由韌體控制", L"ファームウェア制御", L"Firmware belirler"},
    {L"No key lights", L"Kein Tastenlicht", L"Sans éclairage", L"Sin luces", L"Sem luzes", L"无键盘灯", L"無鍵盤燈", L"キーの光なし", L"Tuş ışığı yok"},
    {L"Switches live", L"Ohne Neustart", L"Sans redémarrer", L"Sin reiniciar", L"Sem reiniciar", L"即时切换", L"即時切換", L"再起動なし", L"Anında geçer"},
    {L"Standard, {0}", L"Standard, {0}", L"Standard, {0}", L"Estándar, {0}", L"Padrão, {0}", L"标准，{0}", L"標準，{0}", L"標準 {0}", L"Standart, {0}"},
    {L"Enhanced, {0}", L"Erweitert, {0}", L"Avancé, {0}", L"Mejorado, {0}", L"Avançado, {0}", L"增强，{0}", L"進階，{0}", L"拡張 {0}", L"Gelişmiş, {0}"},
    {L"Not supported", L"Nicht unterstützt", L"Non pris en charge", L"No compatible", L"Não compatível", L"不支持", L"不支援", L"非対応", L"Desteklenmiyor"},
    {L"No battery", L"Kein Akku", L"Sans batterie", L"Sin batería", L"Sem bateria", L"没有电池", L"沒有電池", L"バッテリーなし", L"Pil yok"},
    {L"Through G-Helper", L"Über G-Helper", L"Via G-Helper", L"Desde G-Helper", L"Pelo G-Helper", L"通过 G-Helper", L"透過 G-Helper", L"G-Helper 経由", L"G-Helper ile"},
    {L"Charger type", L"Ladegerättyp", L"Type de chargeur", L"Tipo de cargador", L"Carregador", L"充电器类型", L"充電器類型", L"充電器の種類", L"Şarj aleti türü"},
    {L"Adapter or USB-C", L"Netzteil/USB-C", L"Secteur ou USB-C", L"Normal o USB-C", L"Normal ou USB-C", L"适配器或 USB-C", L"變壓器或 USB-C", L"AC か USB-C", L"Adaptör/USB-C"},
    {L"Not reported", L"Nicht gemeldet", L"Non signalé", L"No se indica", L"Não informado", L"未报告", L"未回報", L"情報なし", L"Bildirilmiyor"},
    {L"Plug in to find out", L"Einstecken zeigt es", L"Branchez pour voir", L"Enchufa para verlo", L"Ligue para saber", L"插电后可知", L"插電後可知", L"接続すると判明", L"Takınca belli olur"},
    {L"Available", L"Vorhanden", L"Disponible", L"Disponible", L"Disponível", L"可用", L"可用", L"使用可", L"Var"},
    {L"Not found", L"Nicht gefunden", L"Introuvable", L"No encontrado", L"Não encontrado", L"未找到", L"未找到", L"未検出", L"Bulunamadı"},
    {L"Power draw", L"Verbrauch", L"Consommation", L"Consumo", L"Consumo", L"功耗", L"功耗", L"消費電力", L"Güç tüketimi"},
    {L"Measured", L"Gemessen", L"Mesurée", L"Medido", L"Medido", L"已测量", L"已測量", L"測定可", L"Ölçülüyor"},
    {L"No power meter", L"Kein Messwert", L"Pas de mesure", L"Sin medidor", L"Sem medidor", L"无功率计", L"無功率計", L"測定なし", L"Ölçer yok"},
    {L"Not read yet", L"Noch offen", L"Pas encore lue", L"Aún sin leer", L"Ainda não lido", L"尚未读取", L"尚未讀取", L"未取得", L"Henüz okunmadı"},
    {L"{0} of {1} on this laptop", L"{0} von {1} auf diesem Laptop", L"{0} sur {1} sur ce portable", L"{0} de {1} en este portátil", L"{0} de {1} neste notebook", L"此笔记本支持 {0}/{1}", L"此筆電支援 {0}/{1}", L"この PC では {1} 中 {0}", L"Bu dizüstünde {0}/{1}"},
    // the two programs, build info
    {L"Running", L"Läuft", L"Actif", L"En marcha", L"Em execução", L"运行中", L"執行中", L"動作中", L"Çalışıyor"},
    {L"Running · simulating", L"Läuft · simuliert", L"Actif · simulation", L"En marcha · simulando", L"Em execução · simulando", L"运行中 · 模拟", L"執行中 · 模擬", L"動作中 · シミュレーション", L"Çalışıyor · simülasyon"},
    {L"Not running", L"Läuft nicht", L"Arrêté", L"Detenido", L"Parado", L"未运行", L"未執行", L"停止中", L"Çalışmıyor"},
    {L"Stopped", L"Gestoppt", L"Arrêté", L"Detenido", L"Parado", L"已停止", L"已停止", L"停止", L"Durdu"},
    {L"Can’t tell without the helper", L"Ohne den Helper unbekannt", L"Inconnu sans le helper", L"No se sabe sin el helper", L"Sem o helper não dá para saber", L"没有辅助程序无法得知", L"沒有輔助程式無法得知", L"ヘルパーがないと不明", L"Yardımcı olmadan bilinmez"},
    {L"Get", L"Holen", L"Obtenir", L"Obtener", L"Obter", L"获取", L"取得", L"入手", L"Al"},
    {L"Start", L"Starten", L"Lancer", L"Iniciar", L"Iniciar", L"启动", L"啟動", L"起動", L"Başlat"},
    {L"Open", L"Öffnen", L"Ouvrir", L"Abrir", L"Abrir", L"打开", L"開啟", L"開く", L"Aç"},
    {L"The helper has stopped", L"Der Helper läuft nicht", L"Le helper s’est arrêté", L"El helper se detuvo", L"O helper parou", L"辅助程序已停止", L"輔助程式已停止", L"ヘルパーが停止しています", L"Yardımcı durdu"},
    {L"All running", L"Alles läuft", L"Tout fonctionne", L"Todo en marcha", L"Tudo em execução", L"全部运行中", L"全部執行中", L"すべて動作中", L"Hepsi çalışıyor"},
    {L"Helper", L"Helper", L"Helper", L"Helper", L"Helper", L"辅助程序", L"輔助程式", L"ヘルパー", L"Yardımcı"},
    {L"Laptop", L"Laptop", L"Portable", L"Portátil", L"Notebook", L"笔记本", L"筆電", L"PC", L"Dizüstü"},
    {L"Simulated", L"Simuliert", L"Simulé", L"Simulado", L"Simulado", L"模拟", L"模擬", L"模擬", L"Simülasyon"},
    {L"Copy diagnostics", L"Diagnose kopieren", L"Copier le diagnostic", L"Copiar diagnóstico", L"Copiar diagnóstico", L"复制诊断信息", L"複製診斷資訊", L"診断情報をコピー", L"Tanılamayı kopyala"},
    {L"Copied", L"Kopiert", L"Copié", L"Copiado", L"Copiado", L"已复制", L"已複製", L"コピーしました", L"Kopyalandı"},
    {L"Couldn’t copy, try again", L"Nicht kopiert, nochmal", L"Non copié, réessayez", L"No copiado, reintenta", L"Não copiou, repita", L"复制失败，请重试", L"複製失敗，請重試", L"コピーできません。もう一度", L"Kopyalanamadı, tekrar dene"},
    // the menu's own buttons
    {L"Add your own", L"Eigene hinzufügen", L"Ajouter le vôtre", L"Añadir el tuyo", L"Adicionar o seu", L"添加自定义按钮", L"新增自訂按鈕", L"ボタンを追加", L"Kendininkini ekle"},
    {L"Name", L"Name", L"Nom", L"Nombre", L"Nome", L"名称", L"名稱", L"名前", L"Ad"},
    {L"Run as admin", L"Als Admin ausführen", L"Exécuter en admin", L"Ejecutar como admin", L"Executar como admin", L"以管理员身份运行", L"以系統管理員執行", L"管理者として実行", L"Yönetici olarak çalıştır"},
    {L"Ask before running", L"Vor dem Ausführen fragen", L"Demander avant d’exécuter", L"Preguntar antes de ejecutar", L"Perguntar antes de executar", L"运行前询问", L"執行前詢問", L"実行前に確認", L"Çalıştırmadan önce sor"},
    {L"Choose a script", L"Skript auswählen", L"Choisir un script", L"Elegir un script", L"Escolher um script", L"选择脚本", L"選擇指令碼", L"スクリプトを選ぶ", L"Betik seç"},
    {L"Next", L"Weiter", L"Suivant", L"Siguiente", L"Avançar", L"下一步", L"下一步", L"次へ", L"İleri"},
    {L"Browse", L"Durchsuchen", L"Parcourir", L"Examinar", L"Procurar", L"浏览", L"瀏覽", L"参照", L"Gözat"},
    {L"Change", L"Ändern", L"Changer", L"Cambiar", L"Trocar", L"更改", L"變更", L"変更", L"Değiştir"},
    {L"Add", L"Hinzufügen", L"Ajouter", L"Añadir", L"Adicionar", L"添加", L"新增", L"追加", L"Ekle"},
    {L"Save", L"Speichern", L"Enregistrer", L"Guardar", L"Salvar", L"保存", L"儲存", L"保存", L"Kaydet"},
    {L"Remove", L"Entfernen", L"Supprimer", L"Quitar", L"Remover", L"移除", L"移除", L"削除", L"Kaldır"},
    {L"Added", L"Hinzugefügt", L"Ajouté", L"Añadido", L"Adicionado", L"已添加", L"已新增", L"追加しました", L"Eklendi"},
    {L"Saved", L"Gespeichert", L"Enregistré", L"Guardado", L"Salvo", L"已保存", L"已儲存", L"保存しました", L"Kaydedildi"},
    {L"Run", L"Ausführen", L"Exécuter", L"Ejecutar", L"Executar", L"运行", L"執行", L"実行", L"Çalıştır"},
    {L"Running…", L"Läuft…", L"En cours…", L"Ejecutando…", L"Executando…", L"正在运行…", L"執行中…", L"実行中…", L"Çalışıyor…"},
    {L"Done", L"Fertig", L"Terminé", L"Listo", L"Concluído", L"完成", L"完成", L"完了", L"Bitti"},
    {L"Failed", L"Fehlgeschlagen", L"Échec", L"Error", L"Falhou", L"失败", L"失敗", L"失敗", L"Başarısız"},
    {L"Stop?", L"Stoppen?", L"Arrêter ?", L"¿Detener?", L"Parar?", L"停止？", L"停止？", L"停止しますか？", L"Durdurulsun mu?"},
    {L"File not found", L"Datei nicht gefunden", L"Fichier introuvable", L"Archivo no encontrado", L"Arquivo não encontrado", L"找不到文件", L"找不到檔案", L"ファイルがありません", L"Dosya bulunamadı"},
    {L"Full access to this PC", L"Voller Zugriff auf diesen PC", L"Accès complet à ce PC", L"Acceso total a este PC", L"Acesso total a este PC", L"可完全访问此电脑", L"可完整存取此電腦", L"この PC への完全なアクセス", L"Bu bilgisayara tam erişim"},
    {L"Not a picture", L"Kein Bild", L"Ce n’est pas une image", L"No es una imagen", L"Não é uma imagem", L"不是图片", L"不是圖片", L"画像ではありません", L"Resim değil"},
    {L"Not a script", L"Kein Skript", L"Ce n’est pas un script", L"No es un script", L"Não é um script", L"不是脚本", L"不是指令碼", L"スクリプトではありません", L"Betik değil"},
    {L"That file is too big", L"Die Datei ist zu groß", L"Ce fichier est trop gros", L"El archivo es muy grande", L"O arquivo é muito grande", L"文件太大", L"檔案太大", L"ファイルが大きすぎます", L"Dosya çok büyük"},
    {L"Can’t read that file", L"Datei nicht lesbar", L"Fichier illisible", L"No se puede leer el archivo", L"Não dá para ler o arquivo", L"无法读取该文件", L"無法讀取該檔案", L"ファイルを読めません", L"Dosya okunamıyor"},
    {L"Authentication failed", L"Anmeldung fehlgeschlagen", L"Échec de l’authentification", L"Error de autenticación", L"Falha na autenticação", L"身份验证失败", L"驗證失敗", L"認証に失敗しました", L"Kimlik doğrulama başarısız"},
    {L"Verifying", L"Prüfung", L"Vérification", L"Verificando", L"Verificando", L"正在验证", L"正在驗證", L"確認中", L"Doğrulanıyor"},
    {L"Try again", L"Nochmal versuchen", L"Réessayer", L"Reintentar", L"Tentar de novo", L"重试", L"重試", L"もう一度試す", L"Tekrar dene"},
    {L"Not approved", L"Nicht genehmigt", L"Non approuvé", L"No aprobado", L"Não aprovado", L"未批准", L"未核准", L"許可されませんでした", L"Onaylanmadı"},
    {L"Needs an administrator account", L"Braucht ein Administratorkonto", L"Nécessite un compte administrateur", L"Requiere una cuenta de administrador", L"Requer uma conta de administrador", L"需要管理员账户", L"需要系統管理員帳戶", L"管理者アカウントが必要です", L"Yönetici hesabı gerekir"},
    {L"Couldn’t add it", L"Nicht hinzugefügt", L"Ajout impossible", L"No se pudo añadir", L"Não foi possível adicionar", L"无法添加", L"無法新增", L"追加できませんでした", L"Eklenemedi"},
    {L"Only scripts can run as admin", L"Nur Skripte laufen als Admin", L"Seuls les scripts s’exécutent en admin", L"Solo los scripts se ejecutan como admin", L"Só scripts rodam como admin", L"只有脚本可以管理员身份运行", L"只有指令碼可用系統管理員執行", L"管理者として実行できるのはスクリプトだけです", L"Yalnızca betikler yönetici olarak çalışır"},
};

static int g_lang = 0;                         // row of kLangs
static std::wstring g_langPick;                // its code as picked, "" the same as Windows

static const wchar_t* Tr(const wchar_t* en) {
    if (g_lang == 0) return en;
    static const auto* rows = [] {             // never freed: explorer may still be drawing as the mod goes
        auto* m = new std::unordered_map<std::wstring_view, int>;
        for (int i = 0; i < (int)ARRAYSIZE(kWords); i++) m->emplace(kWords[i][0], i);
        return m;
    }();
    auto it = rows->find(en);
    return it == rows->end() ? en : kWords[it->second][g_lang];
}
static std::wstring Tr(const std::wstring& en) { return Tr(en.c_str()); }
// a long name next to numbers that have to stay in view
static std::wstring Shorter(std::wstring s, size_t most) {
    if (s.size() <= most) return s;
    s.resize(most - 1);
    while (!s.empty() && (s.back() == L' ' || (s.back() & 0xFC00) == 0xD800)) s.pop_back();
    return s + L"\u2026";
}
static std::wstring TrF(const wchar_t* en, const std::wstring& a, const std::wstring& b = L"") {
    std::wstring s = Tr(en), out;
    for (size_t i = 0; i < s.size(); i++) {
        if (s[i] == L'{' && i + 2 < s.size() && s[i + 2] == L'}') { out += s[i + 1] == L'0' ? a : b; i += 2; }
        else out += s[i];
    }
    return out;
}
static std::wstring TrF(const wchar_t* en, int n) { return TrF(en, std::to_wstring(n)); }
// "1 update", "12 updates"
static std::wstring TrN(const wchar_t* one, const wchar_t* many, int n) { return n == 1 ? std::wstring(Tr(one)) : TrF(many, n); }
static bool Cjk() { return g_lang >= 5 && g_lang <= 7; }
// "80 %", "80%", "%80"; and the decimal comma
static std::wstring Pct(const std::wstring& n) { return g_lang == 8 ? L"%" + n : Cjk() ? n + L"%" : n + L" %"; }
static std::wstring Pct(int n) { return Pct(std::to_wstring(n)); }
static wchar_t Point() { return g_lang == 0 || Cjk() ? L'.' : L','; }

static int LangOf(const std::wstring& name) {  // "tr", "de-AT", "zh-TW"; -1: not one of these
    if (name.starts_with(L"zh")) return name.find(L"Hant") != std::wstring::npos || name.ends_with(L"TW") || name.ends_with(L"HK") || name.ends_with(L"MO") ? 6 : 5;
    for (int i = 0; i < kLangCount; i++) if (name.substr(0, name.find(L'-')) == kLangs[i].code) return i;
    return -1;
}
static int WindowsLang() {
    wchar_t n[LOCALE_NAME_MAX_LENGTH] = L"";
    LCIDToLocaleName(MAKELCID(GetUserDefaultUILanguage(), SORT_DEFAULT), n, ARRAYSIZE(n), 0);
    return std::max(LangOf(n), 0);
}
static void LoadLanguage() {
    wchar_t b[32] = L"";
    Wh_GetStringValue(L"lang", b, ARRAYSIZE(b));
    g_langPick = b;
    int n = LangOf(g_langPick);
    g_lang = n < 0 ? WindowsLang() : n;
}

// ============================================================================================
// Settings
// ============================================================================================

namespace Media = winrt::Windows::UI::Xaml::Media;
static std::wstring g_position = L"beforeTrayIcons";
static std::wstring g_fontFamily = L"Google Sans Flex";
static uint16_t g_fontWeight = 500;

static std::wstring StringSetting(const wchar_t* name, const wchar_t* fallback) {
    PCWSTR p = Wh_GetStringSetting(name);
    std::wstring v = (p && *p) ? p : fallback;
    Wh_FreeStringSetting(p);
    return v;
}

// What is picked in the menu's settings window, kept together with what Windhawk's own setting said at the time:
// whichever of the two was changed last counts.
static void SaveChoice(const wchar_t* name, const std::wstring& v, const std::wstring& windhawk) {
    Wh_SetStringValue((L"set." + std::wstring(name)).c_str(), (v + L"\n" + windhawk).c_str());
}
static std::wstring Choice(const wchar_t* name, const std::wstring& windhawk) {
    wchar_t b[256] = L"";
    Wh_GetStringValue((L"set." + std::wstring(name)).c_str(), b, ARRAYSIZE(b));
    std::wstring s = b;
    size_t cut = s.find(L'\n');
    return cut != std::wstring::npos && cut > 0 && s.substr(cut + 1) == windhawk ? s.substr(0, cut) : windhawk;
}

// ---- where Orbit shows: Smart (one display at a time), every display with a taskbar, or one that was picked ----
enum { kSmart, kAll, kOne };
static std::atomic<int> g_shows{kSmart};
struct Display { HWND bar; std::wstring id, name; bool builtIn; };     // with a taskbar; the first is Windows' main one
static std::mutex g_displayMutex;
static std::vector<Display> g_displays;
static std::wstring g_main;                        // the picked one's id, "" or not there: Windows' main display
static std::set<HWND> g_noPlace;                   // taskbars that couldn't take the widget
static HANDLE g_kickEvent = nullptr;
static std::atomic<bool> g_chosen{false};          // the change was asked for: nothing lingers
static void Kick() { g_chosen = true; if (g_kickEvent) SetEvent(g_kickEvent); }
// Windhawk's own setting has only "Step aside for full-screen apps", which is what Smart does
static void LoadShows() {
    const std::wstring raw = Wh_GetIntSetting(L"followFullscreen") ? L"1" : L"0";
    std::wstring v = Choice(L"shows", raw);
    if (v == L"1" || v == L"0") v = Choice(L"fullscreen", raw) == L"1" ? L"smart" : L"one";      // from when it was only a switch
    g_shows = v == L"smart" ? kSmart : v == L"all" ? kAll : kOne;
    wchar_t b[512] = L"";
    Wh_GetStringValue(L"set.main", b, ARRAYSIZE(b));
    std::lock_guard<std::mutex> lk(g_displayMutex);
    g_main = b;
}
static void PickShows(int shows, const std::wstring* main) {
    g_shows = shows;
    SaveChoice(L"shows", shows == kSmart ? L"smart" : shows == kAll ? L"all" : L"one", Wh_GetIntSetting(L"followFullscreen") ? L"1" : L"0");
    if (main) {
        Wh_SetStringValue(L"set.main", main->c_str());
        std::lock_guard<std::mutex> lk(g_displayMutex);
        g_main = *main;
    }
    Kick();
}
// the displays there are to choose from, and which of them is the main one
static std::vector<Display> Displays(std::wstring& main) {
    std::lock_guard<std::mutex> lk(g_displayMutex);
    main = g_displays.empty() ? L"" : g_displays[0].id;
    for (auto& d : g_displays) if (d.id == g_main) main = g_main;
    return g_displays;
}
static void LoadAddedFonts();
static void LoadScheme();
static void LoadSettings() {
    LoadLanguage();
    LoadAddedFonts();
    g_position = Choice(L"position", StringSetting(L"position", L"beforeTrayIcons"));
    g_fontFamily = Choice(L"font", StringSetting(L"labelFont", L"Google Sans Flex"));
    LoadScheme();
    std::wstring wt = Choice(L"weight", StringSetting(L"labelFontWeight", L"medium"));
    int n = _wtoi(wt.c_str());                         // the settings window keeps the number
    g_fontWeight = n >= 100 && n <= 900 ? n : wt == L"regular" ? 400 : wt == L"medium" ? 500 : wt == L"bold" ? 700 : 600;
    LoadShows();
}

// Fonts picked or imported with the settings' buttons, newest first: family, and the file if it was imported. An imported
// font isn't installed in Windows: XAML loads it from GPU Orbit's folder. It takes no full path, only one relative to the
// program's own folder (ms-appx), and drops ".." from it unless it is written %2e%2e.
static std::vector<std::pair<std::wstring, std::wstring>> g_addedFonts;
static bool FontInstalled(const wchar_t* family);
static std::wstring FontSource(const std::wstring& family) {
    std::wstring file;
    for (auto& [n, f] : g_addedFonts) if (n == family) file = f;
    if (file.empty() && family == L"Google Sans Flex") {       // the setup doesn't install it either
        static const bool installed = FontInstalled(L"Google Sans Flex");
        WCHAR own[MAX_PATH];
        if (!installed && ExpandEnvironmentStringsW(L"%LOCALAPPDATA%\\gpu-orbit\\fonts\\GoogleSansFlex.ttf", own, ARRAYSIZE(own)) <= ARRAYSIZE(own)) file = own;
    }
    WCHAR exe[MAX_PATH] = L"";
    GetModuleFileNameW(nullptr, exe, ARRAYSIZE(exe));
    if (file.size() < 4 || towlower(file[0]) != towlower(exe[0]) || file[1] != L':' || GetFileAttributesW(file.c_str()) == INVALID_FILE_ATTRIBUTES) return family;
    std::wstring u = L"ms-appx:///";
    for (WCHAR* c = exe + 3; *c; c++) if (*c == L'\\') u += L"%2e%2e/";
    char b[1024];
    int n = WideCharToMultiByte(CP_UTF8, 0, file.c_str() + 3, -1, b, sizeof(b), nullptr, nullptr);
    for (int i = 0; i + 1 < n; i++) {
        WCHAR h[4];
        if (b[i] == '\\') u += L'/';
        else if (isalnum((unsigned char)b[i]) || b[i] == '-' || b[i] == '_' || b[i] == '.') u += (WCHAR)b[i];
        else { swprintf_s(h, L"%%%02x", (unsigned char)b[i]); u += h; }
    }
    return u + L"#" + family;
}
static Media::FontFamily UiFont() { return Media::FontFamily(FontSource(g_fontFamily)); }
static void LoadAddedFonts() {
    wchar_t b[2048] = L"";
    Wh_GetStringValue(L"set.fonts", b, ARRAYSIZE(b));
    g_addedFonts.clear();
    std::wstring s = b;
    for (size_t i = 0; i < s.size();) {
        size_t e = std::min(s.find(L'\n', i), s.size()), t = s.find(L'\t', i);
        if (t < e && t > i) g_addedFonts.push_back({s.substr(i, t - i), s.substr(t + 1, e - t - 1)});
        i = e + 1;
    }
}
static void AddFont(const std::wstring& family, const std::wstring& file) {
    std::erase_if(g_addedFonts, [&](auto& f) { return f.first == family; });
    g_addedFonts.insert(g_addedFonts.begin(), {family, file});
    if (g_addedFonts.size() > 3) g_addedFonts.resize(3);
    std::wstring s;
    for (auto& [n, f] : g_addedFonts) s += n + L"\t" + f + L"\n";
    Wh_SetStringValue(L"set.fonts", s.c_str());
}

// gdi32 isn't among the libraries the mod is linked with, but it is always loaded
static bool FontInstalled(const wchar_t* family) {
    using Enum_t = int(WINAPI*)(HDC, LPLOGFONTW, FONTENUMPROCW, LPARAM, DWORD);
    auto enumerate = (Enum_t)(void*)GetProcAddress(GetModuleHandleW(L"gdi32.dll"), "EnumFontFamiliesExW");
    if (!enumerate) return false;
    LOGFONTW f{};
    f.lfCharSet = DEFAULT_CHARSET;
    wcsncpy_s(f.lfFaceName, family, _TRUNCATE);
    bool found = false;
    HDC dc = GetDC(nullptr);
    enumerate(dc, &f, [](const LOGFONTW*, const TEXTMETRICW*, DWORD, LPARAM p) -> int { *(bool*)p = true; return 0; }, (LPARAM)&found, 0);
    ReleaseDC(nullptr, dc);
    return found;
}

// ============================================================================================
// Minimal JSON (flat objects with strings, numbers, bools, one nested object level)
// ============================================================================================

struct JVal {
    enum T { Null, Str, Num, Bool, Obj } t = Null;
    std::wstring s;
    double n = 0;
    bool b = false;
    std::map<std::wstring, JVal> o;
    const JVal& operator[](const wchar_t* k) const {
        static JVal none;
        auto it = o.find(k);
        return it == o.end() ? none : it->second;
    }
    std::wstring str(const std::wstring& d = L"") const { return t == Str ? s : d; }
    double num(double d = 0) const { return t == Num ? n : d; }
    bool boolean(bool d = false) const { return t == Bool ? b : d; }
};

struct JParser {
    const std::wstring& src;
    size_t i = 0;
    explicit JParser(const std::wstring& s) : src(s) {}
    void ws() { while (i < src.size() && iswspace(src[i])) i++; }
    bool parse(JVal& v) {
        ws();
        if (i >= src.size()) return false;
        wchar_t c = src[i];
        if (c == L'{') {
            v.t = JVal::Obj;
            i++;
            ws();
            if (i < src.size() && src[i] == L'}') { i++; return true; }
            while (i < src.size()) {
                ws();
                JVal key;
                if (!parse(key) || key.t != JVal::Str) return false;
                ws();
                if (i >= src.size() || src[i] != L':') return false;
                i++;
                JVal val;
                if (!parse(val)) return false;
                v.o[key.s] = std::move(val);
                ws();
                if (i < src.size() && src[i] == L',') { i++; continue; }
                if (i < src.size() && src[i] == L'}') { i++; return true; }
                return false;
            }
            return false;
        }
        if (c == L'"') {
            v.t = JVal::Str;
            i++;
            while (i < src.size() && src[i] != L'"') {
                if (src[i] == L'\\' && i + 1 < src.size()) {
                    i++;
                    wchar_t e = src[i];
                    if (e == L'n') v.s += L'\n';
                    else if (e == L't') v.s += L'\t';
                    else if (e == L'u' && i + 4 < src.size()) {
                        v.s += (wchar_t)wcstol(src.substr(i + 1, 4).c_str(), nullptr, 16);
                        i += 4;
                    } else v.s += e;
                    i++;
                } else v.s += src[i++];
            }
            i++;
            return true;
        }
        if (src.compare(i, 4, L"true") == 0) { v.t = JVal::Bool; v.b = true; i += 4; return true; }
        if (src.compare(i, 5, L"false") == 0) { v.t = JVal::Bool; v.b = false; i += 5; return true; }
        if (src.compare(i, 4, L"null") == 0) { v.t = JVal::Null; i += 4; return true; }
        wchar_t* end = nullptr;
        double d = wcstod(src.c_str() + i, &end);
        if (end == src.c_str() + i) return false;
        v.t = JVal::Num; v.n = d;
        i = end - src.c_str();
        return true;
    }
};

static bool ParseJson(const std::wstring& s, JVal& out) {
    JParser p(s);
    return p.parse(out) && out.t == JVal::Obj;
}

// What this laptop has, and the switches in the settings, from the helper ("t":"device"). Until it says otherwise:
// everything, as before it could. A part the laptop lacks isn't shown at all.
// Which kind of build this is. Compiled from its source it is the one for developing; setup and release in orbit.ps1 say otherwise.
#ifndef ORBIT_CHANNEL
#define ORBIT_CHANNEL 0                        // 0 dev, 1 beta, 2 for everyone
#endif
static constexpr const wchar_t* kBuildName = ORBIT_CHANNEL == 0 ? L"Orbit Dev" : ORBIT_CHANNEL == 1 ? L"Orbit Beta" : L"Orbit";

struct Device {
    bool linux = false;                        // Orbit is wanted on Linux too and isn't there yet
    bool linuxEco = false;                     // Eco is the mode picked last on Linux: it may still wait there for a start of Linux
    bool sim = false, tested = true, dgpu = true, eco = true, mux = true, canQueue = true, queue = true;
    bool charger = false, meter = false, orbitUpdates = true, appUpdates = true, queueUltimate = true;
    std::wstring model, gpu, keyboard = L"rgb", helper, ghelper, windows;
    std::wstring dual;                         // Orbit on Linux too: connected | off | away (off there) | next | begun | no, "" no Linux here
    std::vector<int> limits{80, 100};
    bool noLimit = false;                      // the firmware takes none
    std::wstring lang; bool hasLang = false;   // picked, "" the same as Windows
    bool Lights() const { return keyboard == L"rgb" || keyboard == L"zones" || keyboard == L"keys"; }      // can be animated
};
static Device g_dev;                           // UI thread
static Device ParseDevice(const JVal& j) {
    Device d;
    auto b = [&](const wchar_t* k, bool& v) { v = j[k].boolean(v); };
    b(L"sim", d.sim); b(L"tested", d.tested); b(L"dgpu", d.dgpu); b(L"eco", d.eco); b(L"mux", d.mux); b(L"canQueue", d.canQueue); b(L"queue", d.queue);
    b(L"orbitUpdates", d.orbitUpdates); b(L"appUpdates", d.appUpdates); b(L"queueUltimate", d.queueUltimate);
    b(L"charger", d.charger); b(L"meter", d.meter);
    b(L"linux", d.linux); b(L"linuxEco", d.linuxEco);
    d.gpu = j[L"gpu"].str();
    d.dual = j[L"dual"].str();
    d.model = j[L"model"].str(); d.keyboard = j[L"keyboard"].str(L"rgb");
    d.helper = j[L"helper"].str(); d.ghelper = j[L"ghelper"].str(); d.windows = j[L"windows"].str();
    std::vector<int> l;
    std::wstring s = j[L"limits"].str();
    for (size_t i = 0; i < s.size();) {
        size_t e = std::min(s.find(L',', i), s.size());
        int n = _wtoi(s.substr(i, e - i).c_str());
        if (n >= 40 && n <= 100 && (l.empty() || n > l.back())) l.push_back(n);
        i = e + 1;
    }
    if (l.size() >= 2) d.limits = l;
    d.noLimit = !s.empty() && l.size() < 2;
    d.hasLang = j.o.count(L"lang") > 0;
    d.lang = j[L"lang"].str();
    return d;
}

// ============================================================================================
// Palette, easing, helpers
// ============================================================================================

static Color Rgb(uint32_t v, double a = 1.0) {
    return Color{(uint8_t)std::lround(std::clamp(a, 0.0, 1.0) * 255), (uint8_t)(v >> 16), (uint8_t)(v >> 8), (uint8_t)v};
}
static Color Mix(Color a, Color b, double t) {
    auto m = [t](uint8_t x, uint8_t y) { return (uint8_t)std::lround(x + (y - x) * t); };
    return Color{255, m(a.R, b.R), m(a.G, b.G), m(a.B, b.B)};
}
static Color Alpha(Color c, double a) {
    c.A = (uint8_t)std::lround(std::clamp(a, 0.0, 1.0) * 255);
    return c;
}

static const Color cEco = Rgb(0xf2f4f7), cHybrid = Rgb(0xf5d361), cUltimate = Rgb(0xc9b3ff);
static const Color cSilent = Rgb(0xb5dc5a), cBalanced = Rgb(0x5fdcec), cTurbo = Rgb(0xff5c60);
static const Color cBurnt = Rgb(0xd18a2c);
static const Color cFail = Rgb(0xff453a);    // "<Mode> failed" warning

// "igpu": a laptop without a dGPU. There the power profile stands where the mode would.
static int g_profileNow = 1;
// A profile is 0 Silent, 1 Balanced, 2 Turbo, or the number of one of G-Helper's custom modes (3 and up). Those have a name of
// the user's, and colours and a ring of their own: G-Helper starts each from one of the three, but nothing of that need be left.
// Direct: G-Helper has a hotkey for it, so it can be picked.
static const Color cCustom[2] = {Rgb(0xff8fc7), Rgb(0x7aa2ff)};      // in turn
struct CustomProfile { int id = 0; std::wstring name; bool direct = false; };
static std::vector<CustomProfile> g_customs;   // UI thread
static const CustomProfile* CustomOf(int p) {
    for (auto& c : g_customs) if (c.id == p) return &c;
    return nullptr;
}
static int RingLevel(int p) { return std::min(p, 2); }               // of a custom one all three parts show, as beads
static std::wstring ProfileName(int p) {
    if (p > 2) { auto* c = CustomOf(p); return c ? c->name : L"Custom"; }
    return Tr(p == 0 ? L"Silent" : p == 2 ? L"Turbo" : L"Balanced");
}
static Color ProfileColor(int p) { return p > 2 ? cCustom[(p - 3) % 2] : p == 0 ? cSilent : p == 2 ? cTurbo : cBalanced; }
static std::wstring ModeName(const std::wstring& m) {
    if (m == L"igpu") return ProfileName(g_profileNow);
    return Tr(m == L"eco" ? L"Eco" : m == L"ultimate" ? L"Ultimate" : L"Hybrid");
}
// an outline when no dGPU is running: Eco, a laptop without one, or Hybrid with it asleep
static double HollowCore(const std::wstring& m, bool awake) { return m == L"eco" || m == L"igpu" || (m == L"hybrid" && !awake) ? 1 : 0; }
static int ModeIndex(const std::wstring& m) { return m == L"eco" ? 0 : m == L"ultimate" ? 2 : 1; }
static Color ModeColor(const std::wstring& m) { return m == L"igpu" ? ProfileColor(g_profileNow) : m == L"eco" ? cEco : m == L"ultimate" ? cUltimate : cHybrid; }

using Ease = double (*)(double);
static double Linear(double u) { return u; }
static double InOutSine(double u) { return 0.5 - 0.5 * cos(kPi * u); }
static double InOutCubic(double u) { return u < 0.5 ? 4 * u * u * u : 1 - pow(-2 * u + 2, 3) / 2; }
static double InOutQuad(double u) { return u < 0.5 ? 2 * u * u : 1 - pow(-2 * u + 2, 2) / 2; }

static double NowMs() {
    static LARGE_INTEGER f = [] { LARGE_INTEGER x; QueryPerformanceFrequency(&x); return x; }();
    LARGE_INTEGER c;
    QueryPerformanceCounter(&c);
    return c.QuadPart * 1000.0 / f.QuadPart;
}

// Windows "Animation effects" setting: off -> every animation jumps to its end
static double AnimScale() {
    BOOL on = TRUE;
    SystemParametersInfo(SPI_GETCLIENTAREAANIMATION, 0, &on, 0);
    return on ? 1.0 : 0.0;
}

static Media::SolidColorBrush Brush(Color c) { return Media::SolidColorBrush(c); }

// ============================================================================================
// Pipe client (background thread). All pipe I/O happens on this one thread.
// ============================================================================================

static std::atomic<bool> g_unloading{false};
static HANDLE g_stopEvent = nullptr;
static HANDLE g_sendEvent = nullptr;
static std::mutex g_sendMutex;
static std::deque<std::string> g_sendQueue;
static std::thread g_pipeThread, g_watchThread, g_setupThread;
static std::atomic<bool> g_setupStarting{false};

static std::mutex g_dispatcherMutex;
static winrt::Windows::UI::Core::CoreDispatcher g_dispatcher{nullptr};

static std::mutex g_lastStateMutex;
static std::wstring g_lastStateLine;           // so a (re)injected widget starts from the latest state
static std::wstring g_lastDeviceLine;          // ...what this laptop has...
static std::wstring g_lastBatteryLine;         // ...and the latest battery reading (sent only on change)
static std::map<std::wstring, std::wstring> g_early;       // ...and these: after sign-in they come before there is a widget to post to
static std::atomic<bool> g_connected{false};

static void OnPipeLine(std::wstring line);     // UI thread
static void OnConnectionChanged(bool);         // UI thread

static void PostToUi(std::function<void()> fn) {
    winrt::Windows::UI::Core::CoreDispatcher d{nullptr};
    {
        std::lock_guard<std::mutex> lk(g_dispatcherMutex);
        d = g_dispatcher;
    }
    if (!d || g_unloading) return;
    try {
        d.TryRunAsync(winrt::Windows::UI::Core::CoreDispatcherPriority::Normal,
                      [fn = std::move(fn)]() { if (!g_unloading) fn(); });
    } catch (...) {
    }
}

// Animations go through here, in order. After sign-in the pipe connects a moment before the widget is in the taskbar,
// and "applied" or "failed" after a restart arrives in exactly that gap: they wait until it is (a minute at most).
static std::mutex g_keptMutex;
static std::deque<std::pair<ULONGLONG, std::wstring>> g_kept;
static void KeepForWidget(const std::wstring& line) {
    std::lock_guard<std::mutex> lk(g_keptMutex);
    if (g_kept.size() >= 16) g_kept.pop_front();
    g_kept.push_back({GetTickCount64(), line});
}
static void RunKept();                         // UI thread

static void SendCommand(const std::string& cmd) {
    {
        std::lock_guard<std::mutex> lk(g_sendMutex);
        if (g_sendQueue.size() > 32) g_sendQueue.pop_front();
        g_sendQueue.push_back(cmd + "\n");
    }
    if (g_sendEvent) SetEvent(g_sendEvent);
}

// ---- why the widget isn't where it should be ("none": it is). The helper notifies: see "resilience" ----
static std::atomic<const char*> g_problem{"none"};
static std::atomic<bool> g_retry{false};       // "Try again" was clicked
static void SetProblem(const char* code) {
    if (strcmp(g_problem.exchange(code), code) == 0) return;
    Wh_Log(L"taskbar: %s", std::wstring(code, code + strlen(code)).c_str());
    SendCommand(std::string("problem ") + code);
}
static std::wstring Utf8ToWide(const std::string& s) {
    if (s.empty()) return L"";
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
    std::wstring w(n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), w.data(), n);
    return w;
}

static bool OwnTaskbar();

static void PipeThread() {
    bool lastConnected = false;
    auto setConnected = [&](bool c) {
        if (c == lastConnected) return;
        lastConnected = c;
        g_connected = c;
        Wh_Log(L"helper pipe %s", c ? L"connected" : L"disconnected");
        PostToUi([c] { OnConnectionChanged(c); });
        if (c) {                                       // the helper waits for it after putting a new version in place
            std::string hello = "hello ";
            for (const wchar_t* v = WH_MOD_VERSION; *v; v++) hello += (char)*v;
            SendCommand(hello);
        }
        const char* problem = g_problem;
        if (c && strcmp(problem, "none") != 0) SendCommand(std::string("problem ") + problem);     // a helper that just started
    };

    HANDLE readEv = CreateEvent(nullptr, TRUE, FALSE, nullptr);
    HANDLE writeEv = CreateEvent(nullptr, TRUE, FALSE, nullptr);
    while (!g_unloading) {
        if (!OwnTaskbar()) {                           // not the widget: the helper must not take it for one
            if (WaitForSingleObject(g_stopEvent, 500) == WAIT_OBJECT_0) break;
            continue;
        }
        HANDLE h = CreateFileW(L"\\\\.\\pipe\\gpu-orbit", GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING,
                               FILE_FLAG_OVERLAPPED, nullptr);
        if (h == INVALID_HANDLE_VALUE) {
            setConnected(false);
            if (WaitForSingleObject(g_stopEvent, 2000) == WAIT_OBJECT_0) break;
            continue;
        }
        setConnected(true);
        std::string acc;
        char buf[4096];
        bool alive = true;
        OVERLAPPED ro{};
        auto issueRead = [&]() -> bool {
            ResetEvent(readEv);
            ro = OVERLAPPED{};
            ro.hEvent = readEv;
            if (!ReadFile(h, buf, sizeof(buf), nullptr, &ro) && GetLastError() != ERROR_IO_PENDING) return false;
            return true;
        };
        alive = issueRead();
        while (alive && !g_unloading) {
            HANDLE waits[3] = {g_stopEvent, readEv, g_sendEvent};
            DWORD w = WaitForMultipleObjects(3, waits, FALSE, INFINITE);
            if (w == WAIT_OBJECT_0) break;
            if (w == WAIT_OBJECT_0 + 1) {
                DWORD n = 0;
                if (!GetOverlappedResult(h, &ro, &n, FALSE)) { alive = false; break; }
                acc.append(buf, n);
                size_t pos;
                while ((pos = acc.find('\n')) != std::string::npos) {
                    std::wstring line = Utf8ToWide(acc.substr(0, pos));
                    acc.erase(0, pos + 1);
                    if (line.empty()) continue;
                    if (line.find(L"\"t\":\"state\"") != std::wstring::npos) {
                        // kept here (not on the UI thread) so a widget injected later starts from it
                        std::lock_guard<std::mutex> lk(g_lastStateMutex);
                        g_lastStateLine = line;
                    } else if (line.find(L"\"t\":\"battery\"") != std::wstring::npos) {
                        std::lock_guard<std::mutex> lk(g_lastStateMutex);
                        g_lastBatteryLine = line;
                    } else if (line.find(L"\"t\":\"device\"") != std::wstring::npos) {
                        std::lock_guard<std::mutex> lk(g_lastStateMutex);
                        g_lastDeviceLine = line;
                    } else for (auto t : {L"updates", L"icons", L"scripts"}) {
                        if (line.rfind(L"{\"t\":\"" + std::wstring(t) + L"\"", 0) != 0) continue;
                        std::lock_guard<std::mutex> lk(g_lastStateMutex);
                        g_early[t] = line;
                    }
                    if (line.find(L"\"t\":\"retry\"") != std::wstring::npos) g_retry = true;     // needs no widget
                    if (line.find(L"\"t\":\"job\"") != std::wstring::npos || line.find(L"\"t\":\"snap\"") != std::wstring::npos) {
                        KeepForWidget(line);
                        PostToUi([] { RunKept(); });
                    } else PostToUi([line] { OnPipeLine(line); });
                }
                if (acc.size() > 1 << 20) acc.clear();         // a script to be read comes whole
                alive = issueRead();
            } else if (w == WAIT_OBJECT_0 + 2) {
                for (;;) {
                    std::string msg;
                    {
                        std::lock_guard<std::mutex> lk(g_sendMutex);
                        if (g_sendQueue.empty()) { ResetEvent(g_sendEvent); break; }
                        msg = std::move(g_sendQueue.front());
                        g_sendQueue.pop_front();
                    }
                    ResetEvent(writeEv);
                    OVERLAPPED wo{};
                    wo.hEvent = writeEv;
                    if (!WriteFile(h, msg.data(), (DWORD)msg.size(), nullptr, &wo) && GetLastError() != ERROR_IO_PENDING) {
                        alive = false;
                        break;
                    }
                    HANDLE ww[2] = {g_stopEvent, writeEv};
                    DWORD r = WaitForMultipleObjects(2, ww, FALSE, 2000);
                    DWORD n = 0;
                    if (r != WAIT_OBJECT_0 + 1 || !GetOverlappedResult(h, &wo, &n, FALSE)) {
                        CancelIoEx(h, &wo);
                        GetOverlappedResult(h, &wo, &n, TRUE);
                        alive = false;
                        break;
                    }
                }
            } else {
                alive = false;
            }
        }
        CancelIoEx(h, nullptr);
        DWORD n = 0;
        GetOverlappedResult(h, &ro, &n, TRUE);   // let the cancelled read finish before buf goes away
        CloseHandle(h);
        setConnected(false);
        if (!g_unloading && WaitForSingleObject(g_stopEvent, 1000) == WAIT_OBJECT_0) break;
    }
    CloseHandle(readEv);
    CloseHandle(writeEv);
}

// ============================================================================================
// The widget (lives on the taskbar's UI thread only)
// ============================================================================================

struct ArcShape {
    Shapes::Path path{nullptr};
    Media::PathFigure fig{nullptr};
    Media::ArcSegment seg{nullptr};
};

struct Tween {
    double value = 0, from = 0, to = 0, t0 = 0, dur = 0;
    Ease ease = Linear;
    bool active = false;
    void Set(double target, double durMs, Ease e) {
        if (!active && target == value) return;
        if (active && target == to) return;
        from = value; to = target; t0 = NowMs(); dur = durMs * AnimScale(); ease = e; active = true;
        if (dur <= 0) { value = to; active = false; }
    }
    void Jump(double v) { value = from = to = v; active = false; }
    bool Tick(double now) {
        if (!active) return false;
        double u = dur <= 0 ? 1 : std::clamp((now - t0) / dur, 0.0, 1.0);
        value = from + (to - from) * ease(u);
        if (u >= 1) { value = to; active = false; }
        return true;
    }
};

// one step of a label sequence: instant action, then tween opacity / yOff / marquee x to targets
struct Step {
    double dur = 0;
    Ease ease = Linear;
    double op = NAN, y = NAN, mq = NAN;
    std::function<void()> act;
};

// ---- one battery drawing (port of Plasma's BatteryGlyph.qml): the menu's Power and slider icons, the
//      widget's limit and Not charging marks ----
// A 20 x 12 unit box scaled to `width`: outline, terminal nub, and by mode
//   0 normal    the charge level inside
//   1 charging  the level plus a bolt, the level cut away round it
//   2 off       empty and struck through, the outline cut away either side of the strike
// The gaps are real cut-outs (Plasma paints them in the background colour): the bars' dark text is made
// from the shape of the light text, where a painted gap would turn dark as well.
struct BatGlyph {
    Controls::Canvas root{nullptr};
    Shapes::Rectangle body{nullptr}, nub{nullptr};
    Shapes::Path level{nullptr}, bolt{nullptr}, off{nullptr};
    double u = 1, sw = 1.5;          // px per box unit; stroke in box units
    int mode = -1, pct = -1;
};

static Media::PathFigure BatPoly(std::initializer_list<std::pair<double, double>> pts, double u, bool closed) {
    Media::PathFigure f;
    f.IsClosed(closed);
    f.IsFilled(closed);
    bool first = true;
    for (auto [x, y] : pts) {
        wf::Point p{(float)(x * u), (float)(y * u)};
        if (first) { f.StartPoint(p); first = false; continue; }
        Media::LineSegment l;
        l.Point(p);
        f.Segments().Append(l);
    }
    return f;
}

static BatGlyph MakeBatGlyph(double width, double strokePx, Media::Brush const& brush) {
    BatGlyph g;
    g.u = width / 20;
    g.sw = strokePx / g.u;
    double u = g.u, sw = g.sw;
    g.root = Controls::Canvas();
    g.root.Width(width);
    g.root.Height(12 * u);
    g.root.IsHitTestVisible(false);
    // XAML draws a rectangle's stroke inside its bounds
    g.body = Shapes::Rectangle();
    g.body.Width(17.4 * u);
    g.body.Height(12 * u);
    g.body.RadiusX(2.8 * u);
    g.body.RadiusY(2.8 * u);
    g.body.Stroke(brush);
    g.body.StrokeThickness(strokePx);
    g.root.Children().Append(g.body);
    g.nub = Shapes::Rectangle();
    g.nub.Width(1.7 * u);
    g.nub.Height(4 * u);
    g.nub.RadiusX(0.8 * u);
    g.nub.RadiusY(0.8 * u);
    g.nub.Fill(brush);
    Controls::Canvas::SetLeft(g.nub, 17.9 * u);
    Controls::Canvas::SetTop(g.nub, 4 * u);
    g.root.Children().Append(g.nub);
    auto path = [&](bool stroke) {
        Shapes::Path p;
        if (stroke) { p.Stroke(brush); p.StrokeThickness(strokePx); }
        else p.Fill(brush);
        g.root.Children().Append(p);
        return p;
    };
    g.level = path(false);
    g.bolt = path(false);
    {
        Media::PathGeometry geo;
        geo.Figures().Append(BatPoly({{10, 1.8}, {6.4, 6.6}, {8.7, 6.6}, {7.6, 10.2}, {11.2, 5.4}, {8.9, 5.4}}, u, true));
        g.bolt.Data(geo);
    }
    // off: the strike from (1.2,12.6) to (18,-0.6), and the outline in two parts that stop 1.2 strokes short of it
    g.off = path(true);
    {
        Media::PathGeometry geo;
        geo.Figures().Append(BatPoly({{1.2, 12.6}, {18, -0.6}}, u, false));
        const double m = 13.2 / 16.8, len = std::sqrt(1 + m * m), gap = 1.2 * sw * len;   // gap, measured vertically
        auto lineY = [&](double x) { return 12.6 - m * (x - 1.2); };
        auto lineX = [&](double y) { return 1.2 + (12.6 - y) / m; };
        double lo = sw / 2, r = 2.8 - sw / 2, x1 = 17.4 - sw / 2, y1 = 12 - sw / 2;
        auto part = [&](wf::Point a, wf::Point b, wf::Point c, wf::Point d) {             // a - b (corner) c - d
            auto P = [&](wf::Point p) { return wf::Point{(float)(p.X * u), (float)(p.Y * u)}; };
            Media::PathFigure f;
            f.IsClosed(false);
            f.IsFilled(false);
            f.StartPoint(P(a));
            Media::LineSegment l1, l2;
            Media::ArcSegment arc;
            l1.Point(P(b));
            arc.Point(P(c));
            arc.Size(wf::Size{(float)(r * u), (float)(r * u)});
            arc.SweepDirection(Media::SweepDirection::Clockwise);
            l2.Point(P(d));
            f.Segments().Append(l1);
            f.Segments().Append(arc);
            f.Segments().Append(l2);
            geo.Figures().Append(f);
        };
        auto pt = [](double x, double y) { return wf::Point{(float)x, (float)y}; };
        // left side and top; right side and bottom. The two other corners are where the strike passes.
        part(pt(lo, std::min(y1 - r, lineY(lo) - gap)), pt(lo, lo + r), pt(lo + r, lo), pt(std::min(x1 - r, lineX(lo) - gap / m), lo));
        part(pt(x1, std::max(lo + r, lineY(x1) + gap)), pt(x1, y1 - r), pt(x1 - r, y1), pt(std::max(lo + r, lineX(y1) + gap / m), y1));
        g.off.Data(geo);
    }
    return g;
}

static void SetBatGlyph(BatGlyph& g, int mode, int pct) {
    pct = std::clamp(pct, 0, 100);
    if (mode == g.mode && pct == g.pct) return;
    g.mode = mode;
    g.pct = pct;
    auto show = [](UIElement e, bool on) { e.Visibility(on ? Visibility::Visible : Visibility::Collapsed); };
    show(g.body, mode != 2);
    show(g.off, mode == 2);
    show(g.bolt, mode == 1);
    show(g.level, mode != 2 && pct > 0);
    double in = g.sw + 1.1, top = in, bot = 12 - in;
    double right = in + std::max((bot - top) * 0.4, (17.4 - 2 * in) * pct / 100);
    Media::PathGeometry geo;
    if (mode == 1) {
        // the level in two pieces either side of the bolt, 1 unit clear of it
        auto L = [&](double y) { return 10 - 0.75 * (y - 1.8) - 1; };                  // bolt's left edge, upper half
        auto L2 = [&](double y) { return 8.7 - 1.1 / 3.6 * (y - 6.6) - 1; };           //   ... lower half
        auto R = [&](double y) { return 10 - 1.1 / 3.6 * (y - 1.8) + 1; };             // right edge, upper half
        auto R2 = [&](double y) { return 11.2 - 0.75 * (y - 5.4) + 1; };               //   ... lower half
        auto c = [&](double x) { return std::min(x, right); };
        geo.Figures().Append(BatPoly({{in, top}, {c(L(top)), top}, {c(L(7.4)), 7.4}, {c(L2(7.4)), 7.4}, {c(L2(bot)), bot}, {in, bot}}, g.u, true));
        if (right > R(4.6))
            geo.Figures().Append(BatPoly({{c(R(top)), top}, {right, top}, {right, bot}, {c(R2(bot)), bot}, {c(R2(4.6)), 4.6}, {c(R(4.6)), 4.6}}, g.u, true));
    } else {
        geo.Figures().Append(BatPoly({{in, top}, {right, top}, {right, bot}, {in, bot}}, g.u, true));
    }
    g.level.Data(geo);
}

// Which edge of its display the taskbar is on (Windows 11 26H2 lets people move it).
enum Edge { kBottom, kTop, kLeft, kRight };

struct Widget {
    // XAML
    Controls::Grid root{nullptr};                 // what the tray sees: the taskbar's thickness by the widget's length
    Controls::Grid flat{nullptr};                 // everything drawn, always laid out lying down; turned as one on a side taskbar
    Media::MatrixTransform turn{nullptr};
    HWND bar = nullptr;                            // the taskbar it is in
    Edge edge = kBottom;
    bool sideways = false;                         // the tray stacks downwards
    int64_t orientToken = 0;                       // the tray turning
    Media::RectangleGeometry rootClip{nullptr};   // keeps the drawing inside while the width grows
    Media::TranslateTransform rootShift{nullptr};  // rises in / sinks out when moving between displays
    Controls::Canvas stage{nullptr};
    Media::ScaleTransform scale{nullptr};
    Controls::Canvas orbit{nullptr};
    Media::RotateTransform orbitRot{nullptr};
    ArcShape track[3], seg[3];
    ArcShape ownRing;                // the thin circle a custom profile's beads sit on
    ArcShape ghost[3];               // segments a requested profile will add, glowing while it's on its way
    Shapes::Ellipse core{nullptr};
    Controls::Grid labelBox{nullptr};
    Media::RectangleGeometry labelClip{nullptr};
    Controls::TextBlock label{nullptr};
    Media::TranslateTransform labelShift{nullptr};
    Controls::Canvas mq{nullptr};
    Media::RectangleGeometry mqClip{nullptr};
    // Edge fade without an opacity mask (UWP XAML has none, and a fade through the text brush didn't
    // follow the text): the whole line is drawn once per vertical band, each copy clipped to its band;
    // the middle band is fully opaque, the bands over each 15-unit edge step down to clear (2 px each).
    // Every copy is the same TextBlock content at the same offset, so they join seamlessly.
    struct MqBand { Controls::Canvas c{nullptr}; Controls::TextBlock tb{nullptr}; Media::TranslateTransform tr{nullptr}; };
    std::vector<MqBand> mqBands;
    double k = 1, inset = 2;   // design unit -> pixels, and the outer margin
    Controls::TextBlock mqText{nullptr};
    Shapes::Path rebootArc{nullptr}, rebootHead{nullptr};
    Shapes::Path autoGlyph{nullptr};   // Optimized marker: thin bolt in the running mode's colour
    Shapes::Path failCross{nullptr};   // red cross after a failed change
    Media::CompositeTransform failXf{nullptr};
    // battery mark after a charge-limit change (same slot, same timeline as the cross); markKind picks
    Controls::Canvas batMark{nullptr};
    Media::CompositeTransform batMarkXf{nullptr};
    BatGlyph batMarkGlyph;
    Controls::Canvas lockMark{nullptr};                                  // the Fn Lock padlock, in batMark
    Shapes::Path lockClosed{nullptr}, lockOpen{nullptr};
    int fnLock = -1;                   // 1 on, 0 off, -1 unknown
    bool fnBusy = false;               // being changed: G-Helper restarts to apply it
    std::wstring issues;               // from the helper, comma-separated: "ghelper" (not running), "hardware" (can't read the mode)...
    bool settingsLost = false, dgpuLost = false;   // G-Helper's settings, the dGPU's power state: can't be read
    bool backup = false;               // not in its usual spot (see FindPlace)
    Media::SolidColorBrush batMarkBrush{nullptr};
    int markKind = 0;                  // 0 failure cross, 1 battery, 3 Not charging
    bool failShow = false;
    double failT0 = 0, failOp = 0, failIn = 0;
    double markOutAt = 0, markOp0 = 0, markIn0 = 0;            // sent away early (a marquee needs the slot): since when, from where
    double markWait = 200, markSlide = 350, markPulse = 550;   // slot mark timeline (ms from its start)
    Media::SolidColorBrush glyphBrush{nullptr};          // reboot glyph stroke
    Media::Animation::Storyboard glyphPulse{nullptr};    // white <-> Hybrid yellow while Optimized is queued
    Controls::TextBlock tip{nullptr};

    // where it is attached
    Controls::Panel parent{nullptr};
    Controls::ColumnDefinition column{nullptr};
    std::vector<std::pair<FrameworkElement, int>> shifted;   // whose column was moved up by one, and to what   // only when the parent is a Grid
    int columnIndex = -1;
    winrt::event_token sizeToken{}, tapToken{}, renderToken{};
    double leaveAt = 0;                    // no longer wanted on its taskbar: since when it may go (0: it is wanted)
    bool leaving = false;                  // on its way out
    double placedAt = 0;
    bool rendering = false;
    XamlRoot xamlRoot{nullptr};

    // live state (from the helper)
    bool ready = false;
    std::wstring mode = L"hybrid", pending;
    bool dgpuAwake = false, autoOpt = false;
    bool kbSync = true, dgpuKbd = true, optPending = false;
    bool labelFault = false;         // the label says so
    std::wstring cooling;            // a fault in the fans or the temperature: cpufan | gpufan | fans | cputemp | all, else ""
    std::wstring switching;          // a requested live switch still on its way
    JVal updates;                    // latest {"t":"updates",...} from the helper
    JVal battery;                    // latest {"t":"battery",...} from the helper
    int profId = 1;                  // the profile: 0 Silent, 1 Balanced, 2 Turbo, 3 and up a custom one
    int profSwitching = -1;          // the requested one, until it has landed
    int profWaitFrom = 1, profWaitTarget = 1;   // kept while the ring's waiting animation fades out
    winrt::event_token rightTapToken{};

    // animated values
    Tween lv, gi, hollow, glyphOp, spin, autoOp, warnOp;
    Tween hue, own, ownHue;          // the ring's colour along Silent .. Turbo; 1: a custom profile's, and which of their two
    // a serious problem that lasts (see UpdateGlyphTarget): a red triangle in the glyph slot until it is fixed
    bool warn = false;
    Controls::Canvas warnStage{nullptr};           // over the stage, so it stays bright while the rest is dimmed
    Media::ScaleTransform warnScale{nullptr};
    Shapes::Path warnGlyph{nullptr};
    Media::CompositeTransform warnXf{nullptr};
    // power bar along the bottom of the label + glyph area (see UpdatePowerBar)
    Tween pwrLift, pwrFrac, pwrCol;
    // arriving on / leaving a taskbar (moving between displays): width and opacity, 0..1
    Tween appear;
    double fullW = 0;
    Color pwrFrom{}, pwrTo{};
    Shapes::Rectangle pwrTrack{nullptr}, pwrFill{nullptr};
    Media::TranslateTransform mqLift{nullptr};
    Tween ringWait;                  // 0..1: how much of the "profile on its way" ring breathing shows
    Tween orrery;                    // 0..1, see Render
    Tween glyphSpin;                 // reboot glyph rotation (degrees) as it comes in
    Controls::Canvas rebootGroup{nullptr};
    Media::CompositeTransform rebootXf{nullptr}, autoXf{nullptr};   // glyphs slide from/to the right
    double labelOp = 1, yOff = 0, mqX = 0, mqDur = 5000;
    bool marqueeOn = false, burntBusy = false;
    bool switchWaiting = false;      // "Switching" is up and pulsing, waiting for the switch to land
    double labelW = 78;

    // sequence runner + queue
    std::vector<Step> steps;
    size_t stepIdx = 0;
    double stepT0 = 0, opFrom = 0, yFrom = 0, mqFrom = 0;
    bool seqRunning = false;
    std::deque<JVal> jobs;
    bool busy = false;
    int waitingQueueJobs = 0;
    std::wstring finText;
    Color finColor{};

    // charge limit being applied: the helper says so (battery "applying"), or the menu just sent one
    bool batApplying = false;
    double limitSentAt = -1e9;
    int waitKind = 0;                  // what the "Switching" wait is for: 0 a GPU / power mode switch, 1 a limit
    bool mqHold = false;               // a marquee is running (from its first step): the glyph slot stays empty
    bool HoldGlyphs() const { return marqueeOn || mqHold || waitingQueueJobs > 0; }
};

// One Orbit for each taskbar it is on (see "which taskbars"), all on the taskbars' one thread. They show the same; one of
// them leads: the menu comes from it, and only it plays the key lights. g_w is the one being worked on: outside an On, the
// leading one.
static std::vector<std::unique_ptr<Widget>> g_copies;
static Widget* g_lead = nullptr;
static Widget* g_w = nullptr;
static JVal g_updatesNow;                  // the last "updates", for one that joins later
static bool Here(const Widget* w) {
    return std::any_of(g_copies.begin(), g_copies.end(), [w](auto& c) { return c.get() == w; });
}
static bool Leads() { return g_w == g_lead; }
struct On {
    Widget* was = g_w;
    explicit On(Widget* w) { g_w = w; }
    ~On() { g_w = Here(was) ? was : g_lead; }          // the work may have removed it
    On(const On&) = delete;
};
template <class F> static void EachCopy(F&& f) {
    std::vector<Widget*> all;
    for (auto& c : g_copies) all.push_back(c.get());
    for (auto* w : all) if (Here(w)) { On on(w); f(); }
}
static void SetLead(Widget* w);
static void RemoveWidget();
static bool MenuIsOpen();
static void CloseMenu(bool animate = true);
static void ToggleMenu();
static void RefreshMenu();
static void RefreshBattery();
static void RefreshUpdates();
static void DestroyMenu();
static void Render();
static void JumpRing();
static void EnsureRendering();
static void Pump();
static void UpdateGlyphTarget();
static void TickFailCross(double now);

// everything in the glyph slot is drawn 1.28 x about its centre (Plasma v1.41), filling x 116..130
static void SlotScale(Media::CompositeTransform const& x) {
    x.CenterX(123);
    x.CenterY(19);
    x.ScaleX(1.28);
    x.ScaleY(1.28);
}

// Room beside the label (design units): the enlarged glyphs left barely 2 units after a long word, so the slot
// sits 5 further right and the widget is that much wider. The longest words are then about as far from the
// glyph as from the ring (6-7 units), at the same text size.
static constexpr double kSlotShift = 5;

static ArcShape MakeArc(Controls::Canvas parent, double strokeW) {
    ArcShape a;
    a.seg = Media::ArcSegment();
    a.seg.SweepDirection(Media::SweepDirection::Clockwise);
    a.fig = Media::PathFigure();
    a.fig.IsClosed(false);
    a.fig.IsFilled(false);
    a.fig.Segments().Append(a.seg);
    Media::PathGeometry g;
    g.Figures().Append(a.fig);
    a.path = Shapes::Path();
    a.path.Data(g);
    a.path.StrokeThickness(strokeW);
    a.path.StrokeStartLineCap(Media::PenLineCap::Round);
    a.path.StrokeEndLineCap(Media::PenLineCap::Round);
    a.path.IsHitTestVisible(false);
    parent.Children().Append(a.path);
    return a;
}

// angles in degrees, 0 = 3 o'clock, clockwise (as QML PathAngleArc in a y-down space)
static void SetArc(ArcShape& a, double cx, double cy, double r, double startDeg, double sweepDeg) {
    sweepDeg = std::clamp(sweepDeg, 0.0, 359.9);
    double s = startDeg * kPi / 180, e = (startDeg + sweepDeg) * kPi / 180;
    a.fig.StartPoint(wf::Point{(float)(cx + r * cos(s)), (float)(cy + r * sin(s))});
    a.seg.Point(wf::Point{(float)(cx + r * cos(e)), (float)(cy + r * sin(e))});
    a.seg.Size(wf::Size{(float)r, (float)r});
    a.seg.IsLargeArc(sweepDeg > 180);
}

// Text lives in real pixels (not inside the scaled stage) so it is rasterized crisply at its final size.
static void StyleText(Controls::TextBlock t) {
    t.FontFamily(UiFont());
    t.FontWeight(winrt::Windows::UI::Text::FontWeight{g_fontWeight});
    t.CharacterSpacing(11);   // 0.2 px at 19 px, in 1/1000 em
    t.TextWrapping(TextWrapping::NoWrap);
    t.IsHitTestVisible(false);
}

static void FitLabel() {
    auto& w = *g_w;
    double k = w.k;
    double avail = (w.labelW - 6) * k;
    w.label.FontSize(19 * k);
    w.label.Measure(wf::Size{INFINITY, INFINITY});
    double need = w.label.DesiredSize().Width;
    // other languages have longer names than the original: they may go a little smaller
    if (need > avail && need > 0) w.label.FontSize(std::max((g_lang ? 10.5 : 12) * k, 19 * k * avail / need));
    for (int i = 0; g_lang && i < 3; i++) {            // this font widens as it shrinks: once isn't enough
        w.label.Measure(wf::Size{INFINITY, INFINITY});
        need = w.label.DesiredSize().Width;
        if (need <= avail + 2 * k || w.label.FontSize() <= 10.5 * k) break;
        w.label.FontSize(std::max(10.5 * k, w.label.FontSize() * avail / need));
    }
}

static void SetLabel(const std::wstring& text, Color c) {
    g_w->label.Text(text);
    g_w->label.Foreground(Brush(c));
    g_w->labelFault = false;
    FitLabel();
}

// What the label goes back to: the given text (the mode), or "Fan fault" for as long as one lasts
static void SetRest(const std::wstring& text, Color c) {
    auto& w = *g_w;
    if (w.cooling.empty()) return SetLabel(text, c);
    SetLabel(Tr(w.cooling == L"cputemp" ? L"Temp fault" : L"Fan fault"), cFail);
    w.labelFault = true;
}

// "CPU fan fault: perform EC reset immediately" in the menu and the tooltip; "CPU fan fault, reset EC" on the widget
static std::wstring CoolingText(const std::wstring& what, const wchar_t* text = L"{0} fault: perform EC reset immediately") {
    return TrF(text, Tr(what == L"cpufan" ? L"CPU fan" : what == L"gpufan" ? L"GPU fan" : what == L"fans" ? L"Fan" : what == L"cputemp" ? L"CPU temperature" : L"Fan and temperature"));
}

static void UpdateTooltip() {
    auto& w = *g_w;
    const std::wstring dash = L"\u2013";
    std::wstring t, gpu = ModeName(w.mode);
    auto line = [&](const std::wstring& s) { t += (t.empty() ? L"" : L"\n") + s; };
    if (g_dev.sim) line(TrF(L"Simulated: {0}", g_dev.model));
    if (w.mode != L"igpu") line(TrF(L"GPU: {0}", w.issues.find(L"hardware") != std::wstring::npos ? TrF(L"{0} (last known)", gpu) : gpu));
    line(TrF(L"Profile: {0}", w.settingsLost ? dash : ProfileName(w.profId)));
    if (w.mode == L"hybrid") line(TrF(L"dGPU: {0}", w.dgpuLost ? dash.c_str() : w.dgpuAwake ? Tr(L"awake") : Tr(L"asleep")));
    if (w.autoOpt) line(Tr(L"Optimized (Eco on battery)"));
    if (!w.pending.empty()) line(TrF(L"{0} after reboot", ModeName(w.pending) + (w.optPending ? L" (" + std::wstring(Tr(L"Optimized")) + L")" : L"")));
    if (!g_connected) line(Tr(L"GPU Orbit Helper not running"));
    else {
        if (!w.cooling.empty()) line(CoolingText(w.cooling));
        if (w.issues.find(L"ghelper") != std::wstring::npos) line(Tr(L"G-Helper isn\u2019t running"));
        if (w.issues.find(L"install") != std::wstring::npos) line(Tr(L"G-Helper isn\u2019t installed"));
        if (w.issues.find(L"hardware") != std::wstring::npos) line(Tr(L"Can\u2019t read the GPU mode"));
        if (w.issues.find(L"settings") != std::wstring::npos) line(Tr(L"Can\u2019t read G-Helper\u2019s settings"));
    }
    w.tip.Text(t);
}

static void Build(Widget& w) {
    w.root = Controls::Grid();
    w.rootClip = Media::RectangleGeometry();
    w.rootShift = Media::TranslateTransform();
    w.root.RenderTransform(w.rootShift);
    w.root.Clip(w.rootClip);
    w.root.Name(L"GpuOrbitRoot");
    w.root.Language(kLangs[g_lang].tag);
    w.root.Background(Brush(Color{0, 0, 0, 0}));     // transparent, but hit-testable
    w.root.VerticalAlignment(VerticalAlignment::Stretch);
    w.root.HorizontalAlignment(HorizontalAlignment::Left);
    // on a canvas, so what is drawn never has a say in how big the tray gets
    Controls::Canvas hold;
    hold.HorizontalAlignment(HorizontalAlignment::Left);
    hold.VerticalAlignment(VerticalAlignment::Top);
    hold.IsHitTestVisible(false);
    w.flat = Controls::Grid();
    w.turn = Media::MatrixTransform();
    w.flat.RenderTransform(w.turn);
    hold.Children().Append(w.flat);
    w.root.Children().Append(hold);

    w.stage = Controls::Canvas();
    w.stage.Width(130);
    w.stage.Height(38);
    w.stage.HorizontalAlignment(HorizontalAlignment::Left);
    w.stage.VerticalAlignment(VerticalAlignment::Top);
    w.stage.IsHitTestVisible(false);
    w.scale = Media::ScaleTransform();
    w.stage.RenderTransform(w.scale);
    w.flat.Children().Append(w.stage);

    // orbit: tracks, profile segments, GPU core (rotates during a live switch)
    w.orbit = Controls::Canvas();
    w.orbit.Width(38);
    w.orbit.Height(38);
    w.orbitRot = Media::RotateTransform();
    w.orbitRot.CenterX(19);
    w.orbitRot.CenterY(19);
    w.orbit.RenderTransform(w.orbitRot);
    w.stage.Children().Append(w.orbit);
    const double starts[3] = {-84, 36, 156};
    for (int i = 0; i < 3; i++) {
        w.track[i] = MakeArc(w.orbit, 2.8);
        w.track[i].path.Stroke(Brush(Color{(uint8_t)std::lround(0.09 * 255), 255, 255, 255}));
        SetArc(w.track[i], 19, 19, 13, starts[i], 108);
    }
    for (int i = 0; i < 3; i++) {
        w.ghost[i] = MakeArc(w.orbit, 2.8);      // under the lit segments
        w.ghost[i].path.Opacity(0);
        SetArc(w.ghost[i], 19, 19, 13, starts[i], 108);
    }
    w.ownRing = MakeArc(w.orbit, 1.2);
    w.ownRing.path.Opacity(0);
    SetArc(w.ownRing, 19, 19, 13, 0, 359.9);
    for (int i = 0; i < 3; i++) w.seg[i] = MakeArc(w.orbit, 2.8);
    w.core = Shapes::Ellipse();
    w.core.StrokeThickness(1.5);
    w.core.IsHitTestVisible(false);
    w.orbit.Children().Append(w.core);

    // label (clipped box x 38..116 in design units; placed in pixels by Layout)
    w.labelBox = Controls::Grid();
    w.labelBox.HorizontalAlignment(HorizontalAlignment::Left);
    w.labelBox.VerticalAlignment(VerticalAlignment::Top);
    w.labelBox.IsHitTestVisible(false);
    w.labelClip = Media::RectangleGeometry();
    w.labelBox.Clip(w.labelClip);
    w.label = Controls::TextBlock();
    StyleText(w.label);
    w.label.HorizontalAlignment(HorizontalAlignment::Center);
    w.label.VerticalAlignment(VerticalAlignment::Center);
    w.labelShift = Media::TranslateTransform();
    w.label.RenderTransform(w.labelShift);
    w.labelBox.Children().Append(w.label);
    w.flat.Children().Append(w.labelBox);

    // marquee (scrolls across label + glyph area)
    w.mq = Controls::Canvas();
    w.mq.HorizontalAlignment(HorizontalAlignment::Left);
    w.mq.VerticalAlignment(VerticalAlignment::Top);
    w.mq.IsHitTestVisible(false);
    w.mqClip = Media::RectangleGeometry();
    w.mq.Clip(w.mqClip);
    w.mqLift = Media::TranslateTransform();           // lifts with the label while the power bar shows
    w.mq.RenderTransform(w.mqLift);
    w.mq.Visibility(Visibility::Collapsed);
    w.mqText = Controls::TextBlock();
    StyleText(w.mqText);
    w.flat.Children().Append(w.mq);

    // reboot glyph at (123,19), r 5
    {
        // arc + arrowhead share one group so they slide and spin together around (123,19)
        w.rebootGroup = Controls::Canvas();
        w.rebootGroup.Width(130);
        w.rebootGroup.Height(38);
        w.rebootGroup.IsHitTestVisible(false);
        w.rebootXf = Media::CompositeTransform();
        SlotScale(w.rebootXf);
        w.rebootGroup.RenderTransform(w.rebootXf);
        w.stage.Children().Append(w.rebootGroup);
        ArcShape a = MakeArc(w.rebootGroup, 1.6);
        SetArc(a, 123, 19, 5, -40, 290);
        w.rebootArc = a.path;
        w.rebootHead = Shapes::Path();
        Media::PathFigure f;
        f.StartPoint(wf::Point{118.9f, 13.4f});
        f.IsClosed(false);
        f.IsFilled(false);
        Media::LineSegment l1, l2;
        l1.Point(wf::Point{121.3f, 14.3f});
        l2.Point(wf::Point{120.1f, 16.6f});
        f.Segments().Append(l1);
        f.Segments().Append(l2);
        Media::PathGeometry g;
        g.Figures().Append(f);
        w.rebootHead.Data(g);
        w.rebootHead.StrokeThickness(1.6);
        w.rebootHead.StrokeStartLineCap(Media::PenLineCap::Round);
        w.rebootHead.StrokeEndLineCap(Media::PenLineCap::Round);
        w.rebootHead.StrokeLineJoin(Media::PenLineJoin::Round);
        w.rebootGroup.Children().Append(w.rebootHead);
        w.glyphBrush = Brush(Color{0, 0, 0, 0});
        w.rebootArc.Stroke(w.glyphBrush);
        w.rebootHead.Stroke(w.glyphBrush);
    }

    // Optimized marker in the glyph slot (yields to the reboot glyph)
    {
        w.autoGlyph = Shapes::Path();
        Media::PathFigure f;
        f.StartPoint(wf::Point{124.4f, 13.2f});
        f.IsClosed(true);
        f.IsFilled(false);
        for (auto pt : {wf::Point{120.4f, 19.6f}, wf::Point{123.1f, 19.6f}, wf::Point{121.6f, 24.8f},
                        wf::Point{125.6f, 18.2f}, wf::Point{122.9f, 18.2f}}) {
            Media::LineSegment l;
            l.Point(pt);
            f.Segments().Append(l);
        }
        Media::PathGeometry g;
        g.Figures().Append(f);
        w.autoGlyph.Data(g);
        w.autoGlyph.StrokeThickness(1.3);
        w.autoGlyph.StrokeLineJoin(Media::PenLineJoin::Round);
        w.autoGlyph.Opacity(0);
        w.autoGlyph.IsHitTestVisible(false);
        w.autoXf = Media::CompositeTransform();
        SlotScale(w.autoXf);
        w.autoGlyph.RenderTransform(w.autoXf);
        w.stage.Children().Append(w.autoGlyph);
    }

    // failure cross (red), same slot and slide as the reboot glyph: two strokes through (123,19)
    {
        w.failCross = Shapes::Path();
        Media::PathGeometry g;
        for (auto [a, b] : {std::pair{wf::Point{119.6f, 15.6f}, wf::Point{126.4f, 22.4f}},
                            std::pair{wf::Point{126.4f, 15.6f}, wf::Point{119.6f, 22.4f}}}) {
            Media::PathFigure f;
            f.StartPoint(a);
            f.IsClosed(false);
            f.IsFilled(false);
            Media::LineSegment l;
            l.Point(b);
            f.Segments().Append(l);
            g.Figures().Append(f);
        }
        w.failCross.Data(g);
        w.failCross.Stroke(Brush(cFail));
        w.failCross.StrokeThickness(1.8);
        w.failCross.StrokeStartLineCap(Media::PenLineCap::Round);
        w.failCross.StrokeEndLineCap(Media::PenLineCap::Round);
        w.failCross.Opacity(0);
        w.failCross.IsHitTestVisible(false);
        w.failXf = Media::CompositeTransform();
        SlotScale(w.failXf);
        w.failCross.RenderTransform(w.failXf);
        w.stage.Children().Append(w.failCross);
    }

    // lasting warning: the menu bar's triangle, drawn round (123,19)
    {
        w.warnStage = Controls::Canvas();
        w.warnStage.Width(130);
        w.warnStage.Height(38);
        w.warnStage.HorizontalAlignment(HorizontalAlignment::Left);
        w.warnStage.VerticalAlignment(VerticalAlignment::Top);
        w.warnStage.IsHitTestVisible(false);
        w.warnScale = Media::ScaleTransform();
        w.warnStage.RenderTransform(w.warnScale);
        w.warnGlyph = Shapes::Path();
        Media::PathGeometry g;
        auto line = [&](std::initializer_list<wf::Point> pts, bool closed) {
            Media::PathFigure f;
            f.StartPoint(*pts.begin());
            f.IsClosed(closed);
            f.IsFilled(false);
            for (auto p = pts.begin() + 1; p != pts.end(); p++) {
                Media::LineSegment l;
                l.Point(*p);
                f.Segments().Append(l);
            }
            g.Figures().Append(f);
        };
        line({{123.0f, 13.6f}, {128.6f, 23.4f}, {117.4f, 23.4f}}, true);
        line({{123.0f, 17.2f}, {123.0f, 19.5f}}, false);
        line({{123.0f, 21.4f}, {123.0f, 21.45f}}, false);          // the dot: just its round caps
        w.warnGlyph.Data(g);
        w.warnGlyph.Stroke(Brush(cFail));
        w.warnGlyph.StrokeThickness(1.4);
        w.warnGlyph.StrokeLineJoin(Media::PenLineJoin::Round);
        w.warnGlyph.StrokeStartLineCap(Media::PenLineCap::Round);
        w.warnGlyph.StrokeEndLineCap(Media::PenLineCap::Round);
        w.warnGlyph.Opacity(0);
        w.warnXf = Media::CompositeTransform();
        SlotScale(w.warnXf);
        w.warnGlyph.RenderTransform(w.warnXf);
        w.warnStage.Children().Append(w.warnGlyph);
        w.flat.Children().Append(w.warnStage);
    }

    // battery mark, centred on (123,19): lime at the new limit, or amber and struck through (Not charging)
    {
        w.batMark = Controls::Canvas();
        w.batMark.Width(130);
        w.batMark.Height(38);
        w.batMark.IsHitTestVisible(false);
        w.batMark.Opacity(0);
        w.batMarkXf = Media::CompositeTransform();
        SlotScale(w.batMarkXf);
        w.batMark.RenderTransform(w.batMarkXf);
        w.batMarkBrush = Brush(cSilent);
        w.batMarkGlyph = MakeBatGlyph(11.2, 1.0, w.batMarkBrush);
        Controls::Canvas::SetLeft(w.batMarkGlyph.root, 117.6);
        Controls::Canvas::SetTop(w.batMarkGlyph.root, 19 - 3.36);
        w.batMark.Children().Append(w.batMarkGlyph.root);
        // or a white padlock after Fn+Esc: body, keyhole, and a shackle that is down (locked) or up (unlocked)
        w.lockMark = Controls::Canvas();
        w.lockMark.Visibility(Visibility::Collapsed);
        auto box = [&](double x, double y, double bw, double bh, double r, Media::Brush const& fill) {
            Shapes::Rectangle q;
            q.Width(bw); q.Height(bh); q.RadiusX(r); q.RadiusY(r); q.Fill(fill);
            Controls::Canvas::SetLeft(q, x); Controls::Canvas::SetTop(q, y);
            w.lockMark.Children().Append(q);
        };
        auto shackle = [&](float leftEnd, float top, float rightEnd) {
            Media::PathFigure f;
            f.StartPoint(wf::Point{121.1f, leftEnd});
            f.IsClosed(false); f.IsFilled(false);
            Media::LineSegment l1, l2;
            Media::ArcSegment a;
            l1.Point(wf::Point{121.1f, top});
            a.Point(wf::Point{125.3f, top}); a.Size(wf::Size{2.1f, 2.1f}); a.SweepDirection(Media::SweepDirection::Clockwise);
            l2.Point(wf::Point{125.3f, rightEnd});
            f.Segments().Append(l1); f.Segments().Append(a); f.Segments().Append(l2);
            Media::PathGeometry g;
            g.Figures().Append(f);
            Shapes::Path p;
            p.Data(g); p.Stroke(Brush(cEco)); p.StrokeThickness(1.3);
            p.StrokeStartLineCap(Media::PenLineCap::Round); p.StrokeEndLineCap(Media::PenLineCap::Round);
            w.lockMark.Children().Append(p);
            return p;
        };
        w.lockClosed = shackle(18.4f, 16.2f, 18.4f);
        w.lockOpen = shackle(15.6f, 14.9f, 18.4f);
        box(119.4, 18.2, 7.6, 5.6, 1.3, Brush(cEco));
        box(122.65, 19.9, 1.1, 2.1, 0.55, Brush(Rgb(0x1c1b1f, 0.85)));
        w.batMark.Children().Append(w.lockMark);
        w.stage.Children().Append(w.batMark);
    }

    // power bar: a thin line under the label and glyph slot, x 38..133, y 33.2, 1.5 high, round ends
    {
        w.pwrTrack = Shapes::Rectangle();
        w.pwrTrack.Width(90 + kSlotShift);
        w.pwrTrack.Height(1.5);
        w.pwrTrack.RadiusX(0.75);
        w.pwrTrack.RadiusY(0.75);
        w.pwrTrack.Fill(Brush(Alpha(Color{255, 255, 255, 255}, 0.09)));   // the ring's track white
        w.pwrTrack.Opacity(0);
        w.pwrTrack.IsHitTestVisible(false);
        Controls::Canvas::SetLeft(w.pwrTrack, 38);
        Controls::Canvas::SetTop(w.pwrTrack, 33.2);
        w.stage.Children().Append(w.pwrTrack);
        w.pwrFill = Shapes::Rectangle();
        w.pwrFill.Width(0);
        w.pwrFill.Height(1.5);
        w.pwrFill.RadiusX(0.75);
        w.pwrFill.RadiusY(0.75);
        w.pwrFill.Opacity(0);
        w.pwrFill.IsHitTestVisible(false);
        Controls::Canvas::SetLeft(w.pwrFill, 38);
        Controls::Canvas::SetTop(w.pwrFill, 33.2);
        w.stage.Children().Append(w.pwrFill);
    }

    w.tip = Controls::TextBlock();
    Controls::ToolTipService::SetToolTip(w.root, w.tip);

    // left click: the menu (again to close it); right click: G-Helper's window
    w.tapToken = w.root.Tapped([p = &w](auto&&, Input::TappedRoutedEventArgs const& e) {
        e.Handled(true);
        if (!Here(p)) return;
        SetLead(p);                                    // the menu comes up from the one that was clicked
        ToggleMenu();
    });
    w.rightTapToken = w.root.RightTapped([](auto&&, Input::RightTappedRoutedEventArgs const& e) {
        e.Handled(true);
        if (MenuIsOpen()) CloseMenu();
        SendCommand("open");
    });

    // initial values
    JumpRing();
    w.gi.Jump(ModeIndex(w.mode));
    w.hollow.Jump(1);
    SetRest(ModeName(w.mode), ModeColor(w.mode));
}

static double AppearEase(double u) { return u <= 0 ? 0 : u >= 1 ? 1 : u * u * (3 - 2 * u); }

// The taskbar's thickness, from its window: 0 if it can't be told.
static double BarThickness(Widget& w, RECT& r) {
    if (!w.bar || !GetWindowRect(w.bar, &r)) return 0;
    auto xr = w.root.XamlRoot() ? w.root.XamlRoot() : w.xamlRoot;
    double s = xr ? xr.RasterizationScale() : GetDpiForWindow(w.bar) / 96.0;
    return s > 0 ? std::min(r.right - r.left, r.bottom - r.top) / s : 0;
}

static void FindEdge(Widget& w, RECT const& r, bool known) {
    bool tall = known && r.bottom - r.top > r.right - r.left;
    // How the tray stacks decides how the widget lies. A taskbar turned by another mod is a tall window around a
    // tray that still goes sideways: everything in it is turned already.
    auto sp = w.parent.try_as<Controls::StackPanel>();
    w.sideways = sp ? sp.Orientation() == Controls::Orientation::Vertical : tall && w.backup;
    Edge e = w.sideways ? kLeft : kBottom;
    MONITORINFO mi{sizeof(mi)};
    if (known && GetMonitorInfo(MonitorFromWindow(w.bar, MONITOR_DEFAULTTONEAREST), &mi)) {
        const RECT& m = mi.rcMonitor;
        e = tall ? (r.left + r.right < m.left + m.right ? kLeft : kRight) : (r.top + r.bottom < m.top + m.bottom ? kTop : kBottom);
    }
    if (e == w.edge) return;
    w.edge = e;
    if (Leads()) CloseMenu(false);                 // it opens from the other side next time
}
// The widget's size comes from the taskbar's window, never from what it changes itself. On a side taskbar the tray
// is only as tall as what is in it, so taking its height made both grow in turn until XAML gave up and took explorer
// with it ("Layout cycle detected", 0x88000FA8).
static void Layout() {
    auto& w = *g_w;
    if (!w.parent) return;
    RECT r{};
    double thick = BarThickness(w, r);
    FindEdge(w, r, thick > 0);
    double h;
    if (w.sideways) h = thick >= 24 ? std::min(thick, 48.0) : 48;      // a wide one (with labels) has it in its middle
    else {
        h = w.parent.ActualHeight();
        if (thick >= 16 && h > thick + 1) h = thick;                   // still the height it had standing up
        if (!(h >= 16)) h = 48;
    }
    double inset = std::round(h * 0.04);
    double k = std::max(0.3, (h - 2 * inset) / 38);
    w.fullW = (130 + kSlotShift) * k + 2 * inset;
    w.flat.Width(w.fullW);
    w.flat.Height(h);
    // a quarter turn clockwise: the ring on top, the text reading downwards
    w.turn.Matrix(w.sideways ? Media::Matrix{0, 1, -1, 0, h, 0} : Media::Matrix{1, 0, 0, 1, 0, 0});
    const double none = std::numeric_limits<double>::quiet_NaN();
    if (w.sideways) w.root.Width(h);
    else w.root.Height(w.backup ? h : none);       // as tall as the tray: its own height would keep the tray from shrinking
    if (!w.backup) {
        w.root.HorizontalAlignment(w.sideways ? HorizontalAlignment::Center : HorizontalAlignment::Left);
        w.root.VerticalAlignment(w.sideways ? VerticalAlignment::Top : VerticalAlignment::Stretch);
    }
    w.scale.ScaleX(k);
    w.scale.ScaleY(k);
    w.stage.Margin(Thickness{inset, inset, 0, 0});
    w.warnScale.ScaleX(k);
    w.warnScale.ScaleY(k);
    w.warnStage.Margin(Thickness{inset, inset, 0, 0});
    bool changed = k != w.k;
    w.k = k;
    w.inset = inset;
    w.labelBox.Margin(Thickness{inset + 38 * k, inset, 0, 0});
    w.labelBox.Height(38 * k);
    w.mq.Margin(Thickness{inset + 38 * k, inset, 0, 0});
    w.mq.Width(92 * k);
    w.mq.Height(38 * k);
    w.mqClip.Rect(wf::Rect{0, 0, (float)(92 * k), (float)(38 * k)});
    w.mqText.FontSize(19 * k);
    if (changed) FitLabel();
    Render();
}

// --------------------------------------------------------------------------------------------
// drawing
// --------------------------------------------------------------------------------------------

static constexpr double kOrbitDrop = 34.7 - (19 + 13 + 1.4);   // 1.3: ring bottom to bar bottom
static constexpr double kPwrLift = 2.6;                 // design units the text and glyphs rise for the power bar
static void Render() {
    auto& w = *g_w;
    // ring (power profile)
    double lv = w.lv.value, hue = w.hue.value;
    Color ring = hue <= 1 ? Mix(cSilent, cBalanced, std::max(0.0, hue)) : Mix(cBalanced, cTurbo, std::min(1.0, hue - 1));
    ring = Mix(ring, Mix(cCustom[0], cCustom[1], w.ownHue.value), w.own.value);
    const double starts[3] = {-84, 36, 156};
    // A round-capped arc never gets shorter than its own cap, so a plain "sweep * fill" stops shrinking
    // at a dot and then pops away. Instead the whole visible length (arc + both half caps) scales with
    // fill; once that is shorter than the cap, the cap itself shrinks to nothing toward the segment start.
    // A requested profile on its way: the ring breathes toward it, in step with the menu pill's pulse
    // (1.12 s cycle). Segments it will add glow faintly in its colour, segments it will drop dim with
    // each breath, and the ring's colour leans toward it. When it lands, the normal 1.3 s fill plays
    // while this fades out.
    double wait = w.ringWait.value;
    const int tgt = RingLevel(w.profWaitTarget), from = RingLevel(w.profWaitFrom);
    const bool toOwn = w.profWaitTarget > 2, reshape = toOwn != (w.profWaitFrom > 2);
    double breath = (wait > 0 && AnimScale() > 0) ? (0.5 - 0.5 * cos(2 * kPi * NowMs() / 1120.0)) : 0;
    Color tgtColor = ProfileColor(w.profWaitTarget);
    if (wait > 0) ring = Mix(ring, tgtColor, 0.45 * breath * wait);
    for (int i = 0; i < 3; i++) {
        bool adding = wait > 0 && !reshape && i > from && i <= tgt;
        w.ghost[i].path.Opacity(adding ? wait * (0.18 + 0.5 * breath) : 0);
        if (adding) w.ghost[i].path.Stroke(Brush(tgtColor));
    }
    // A custom profile is no level on that scale: the parts draw in to three beads on a thin circle. While one is on its way
    // (or being left) they lean toward the other shape with each breath.
    double own = w.own.value;
    if (wait > 0 && reshape) own = std::clamp(own + (toOwn ? 0.3 : -0.3) * breath * wait * (1 - std::abs((toOwn ? 0 : 1) - w.own.value)), 0.0, 1.0);
    const double stroke = 2.8 + 1.8 * own, len = std::max(0.1, 108 * (1 - own));
    const double capDeg = stroke / 13 * 180 / kPi;   // stroke width as an angle on the ring (~12.3 deg)
    struct { double start, sweep, stroke; } part[3];
    for (int i = 0; i < 3; i++) {
        double fill = std::clamp(lv + 1 - i, 0.0, 1.0);
        double vis = fill * (len + capDeg);       // visible extent, from its start - capDeg/2
        const double start = starts[i] + 54 * own;
        if (vis >= capDeg) part[i] = {start, std::max(0.1, vis - capDeg), stroke};
        else part[i] = {start - capDeg / 2 + vis / 2 - 0.05, 0.1, std::max(0.0, vis * kPi / 180 * 13)};
        w.seg[i].path.StrokeThickness(part[i].stroke);
        SetArc(w.seg[i], 19, 19, 13, part[i].start, part[i].sweep);
        double a = std::min(1.0, vis / capDeg);   // and fades over that last stretch
        if (wait > 0 && !reshape && i <= from && i > tgt) a *= 1 - 0.65 * breath * wait;   // about to go: dims with each breath
        if (wait > 0 && !reshape && tgt == from) a *= 1 - 0.45 * breath * wait;            // same shape: all of it breathes
        w.seg[i].path.Stroke(Brush(Alpha(ring, a)));
        w.seg[i].path.Opacity(vis <= 0.01 ? 0 : 1);
        w.track[i].path.Opacity(1 - own);
    }
    w.ownRing.path.Stroke(Brush(Alpha(ring, 0.5)));
    w.ownRing.path.Opacity(own);
    // core (GPU mode)
    double gi = w.gi.value;
    Color core = gi <= 1 ? Mix(cEco, cHybrid, std::max(0.0, gi)) : Mix(cHybrid, cUltimate, std::min(1.0, gi - 1));
    if (w.mode == L"igpu") core = ring;
    double r = 4.8 + 2.1 * gi;
    w.core.Width(2 * r);
    w.core.Height(2 * r);
    Controls::Canvas::SetLeft(w.core, 19 - r);
    Controls::Canvas::SetTop(w.core, 19 - r);
    w.core.Stroke(Brush(core));
    w.core.Fill(Brush(Alpha(core, 1 - 0.85 * w.hollow.value)));
    if (w.orrery.active) {
        // the segments draw in to three bodies on paths of their own, the inner ones faster, and end where they began
        double u = w.orrery.value, near_ = InOutSine(std::clamp(std::min(u, 1 - u) / 0.12, 0.0, 1.0)), go = InOutSine(u);
        const Color body[3] = {cSilent, cBalanced, cTurbo};
        const double path[3] = {7.4, 10.2, 13}, turns[3] = {9, 5, 3}, size[3] = {2.2, 3.2, 2.8};
        for (int i = 0; i < 3; i++) {
            const bool sweep = lv + 1 > i;
            SetArc(w.seg[i], 19, 19, 13 + (path[i] - 13) * near_, part[i].start + 360 * turns[i] * go, std::max(0.1, part[i].sweep * (1 - near_)));
            w.seg[i].path.StrokeThickness(sweep ? part[i].stroke + (size[i] - part[i].stroke) * near_ : size[i]);
            w.seg[i].path.Stroke(Brush(Alpha(Mix(ring, body[i], near_), sweep ? 1 : near_)));
            w.seg[i].path.Opacity(1);
        }
        w.ownRing.path.Opacity(own * (1 - near_));
        double sun = r + (3.4 - r) * near_;
        w.core.Width(2 * sun);
        w.core.Height(2 * sun);
        Controls::Canvas::SetLeft(w.core, 19 - sun);
        Controls::Canvas::SetTop(w.core, 19 - sun);
        w.core.Stroke(Brush(Mix(core, cHybrid, near_)));
        w.core.Fill(Brush(Mix(core, cHybrid, near_)));
    }
    w.orbitRot.Angle(w.spin.value);
    // with the power bar up, the orbit drops so its lowest edge (19 + 13 + 1.4) meets the bar's (34.7)
    Controls::Canvas::SetTop(w.orbit, kOrbitDrop * w.pwrLift.value);

    // label
    double k = w.k;
    w.labelBox.Width(w.labelW * k);
    w.labelClip.Rect(wf::Rect{0, 0, (float)(w.labelW * k), (float)(38 * k)});
    w.label.Opacity(w.labelOp);
    double lift = -kPwrLift * w.pwrLift.value;         // text and glyphs rise while the power bar shows
    w.labelShift.Y(std::round((w.yOff + 0.5 + lift) * k * 2) / 2);
    w.mqLift.Y(lift * k);

    // marquee
    w.mq.Visibility(w.marqueeOn ? Visibility::Visible : Visibility::Collapsed);
    if (w.marqueeOn) {
        for (auto& b : w.mqBands) b.tr.X(w.mqX * k);
    }

    // reboot glyph
    // Glyphs slide in from the right as they fade in, and back out to the right as they fade out
    // (7 design units, following the fade's ease); the reboot glyph also spins in (see UpdateGlyphTarget).
    double gop = w.glyphOp.value;
    if (!w.glyphPulse && !w.pending.empty())   // keep the last colour while it fades out
        w.glyphBrush.Color(ModeColor(w.pending));
    w.rebootArc.Opacity(gop);
    w.rebootHead.Opacity(gop);
    w.rebootXf.TranslateX(kSlotShift + 7 * (1 - gop));
    w.rebootXf.Rotation(w.glyphSpin.value);
    w.rebootXf.TranslateY(lift);
    double aop = w.autoOp.value;
    w.autoGlyph.Stroke(Brush(ModeColor(w.mode)));
    w.autoGlyph.Opacity(aop);
    w.autoXf.TranslateX(kSlotShift + 7 * (1 - aop));
    w.autoXf.TranslateY(lift);
    w.warnGlyph.Opacity(w.warnOp.value);
    w.warnXf.TranslateX(kSlotShift + 7 * (1 - w.warnOp.value));
    w.warnXf.TranslateY(lift);
    w.failCross.Opacity(w.markKind == 0 ? w.failOp : 0);
    w.failXf.TranslateX(kSlotShift + 7 * (1 - w.failIn));
    w.batMark.Opacity(w.markKind != 0 ? w.failOp : 0);
    w.batMarkXf.TranslateX(kSlotShift + 7 * (1 - w.failIn));
    w.failXf.TranslateY(lift);
    w.batMarkXf.TranslateY(lift);

    // power bar
    double pl = w.pwrLift.value;
    w.pwrTrack.Opacity(pl);
    w.pwrFill.Opacity(pl);
    w.pwrFill.Width(std::max(pl > 0 ? 1.5 : 0.0, (90 + kSlotShift) * w.pwrFrac.value));   // never less than a round dot
    w.pwrFill.Fill(Brush(Mix(w.pwrFrom, w.pwrTo, w.pwrCol.value)));

    // arriving / leaving: the width grows (the tray makes room) and the widget fades in after it
    double ap = w.appear.value;
    if (w.fullW > 0) {
        float len = (float)(w.fullW * AppearEase(ap));
        if (w.sideways) w.root.Height(len);
        else w.root.Width(len);
        w.rootClip.Rect(w.sideways ? wf::Rect{-50, 0, 1000, len} : wf::Rect{0, -50, len, 1000});   // its length only
    }
    w.root.Opacity(AppearEase(std::clamp((ap - 0.25) / 0.75, 0.0, 1.0)));
    for (UIElement e : {w.stage.as<UIElement>(), w.labelBox.as<UIElement>(), w.mq.as<UIElement>()}) e.Opacity(g_connected ? 1.0 : 0.45);   // not the warning
    // and it comes out of the screen's edge as it arrives (sinks into it as it leaves): 8 design units
    double off = 8 * w.k * (1 - AppearEase(ap));
    w.rootShift.X(w.edge == kLeft ? -off : w.edge == kRight ? off : 0);
    w.rootShift.Y(w.edge == kTop ? -off : w.edge == kBottom ? off : 0);
}

// --------------------------------------------------------------------------------------------
// animation clock: Media::CompositionTarget::Rendering, subscribed only while something moves
// --------------------------------------------------------------------------------------------

static void BeginStep();

static void Frame() {
    if (!g_w) return;
    auto& w = *g_w;
    double now = NowMs();
    bool moving = false;
    for (Tween* t : {&w.lv, &w.hue, &w.own, &w.ownHue, &w.gi, &w.hollow, &w.glyphOp, &w.spin, &w.autoOp, &w.warnOp, &w.ringWait, &w.orrery, &w.glyphSpin,
                     &w.pwrLift, &w.pwrFrac, &w.pwrCol, &w.appear}) moving |= t->Tick(now);
    if (w.profSwitching >= 0 || w.ringWait.value > 0) moving = true;   // the ring breathes on the clock
    if (w.failShow) { TickFailCross(now); moving = true; }
    if (w.seqRunning && w.stepIdx < w.steps.size()) {
        Step& s = w.steps[w.stepIdx];
        double u = s.dur <= 0 ? 1 : std::clamp((now - w.stepT0) / s.dur, 0.0, 1.0);
        double e = s.ease(u);
        if (!std::isnan(s.op)) w.labelOp = w.opFrom + (s.op - w.opFrom) * e;
        if (!std::isnan(s.y)) w.yOff = w.yFrom + (s.y - w.yFrom) * e;
        if (!std::isnan(s.mq)) w.mqX = w.mqFrom + (s.mq - w.mqFrom) * e;
        moving = true;
        if (u >= 1) {
            w.stepIdx++;
            BeginStep();
        }
    }
    Render();
    if (!moving && !w.seqRunning && w.rendering) {
        Media::CompositionTarget::Rendering(w.renderToken);
        w.rendering = false;
    }
    if (w.leaving && !w.appear.active) PostToUi([p = &w] {       // it has folded away: out of the taskbar
        if (!Here(p) || !p->leaving) return;
        On on(p);
        RemoveWidget();
    });
}

static void EnsureRendering() {
    auto& w = *g_w;
    if (w.rendering) return;
    w.renderToken = Media::CompositionTarget::Rendering([p = &w](auto&&, auto&&) {
        if (!Here(p)) return;
        On on(p);
        Frame();
    });
    w.rendering = true;
}


// ---- power bar ----
// A thin line along the bottom of the label + glyph area, shown whenever there's a power figure:
//   charging     battery charge rate, lime (the Silent green)
//   discharging  battery discharge rate, soft orange
//   on AC, the battery neither charging nor discharging: the laptop's draw (processor measured, the rest as
//                learned on battery, the dGPU in Ultimate), dim white
// Length: sqrt(W / 200), capped, so 10-20 W reads clearly and 200 W (the adapter's rating) fills it. While it shows, the label
// and glyphs rise 2.6 units. Length and colour glide (1.3 s InOutSine, like the ring); in/out 450 ms.
static const Color cDrain = {255, 0xF0, 0x9A, 0x48};
static void UpdatePowerBar() {
    if (!g_w) return;
    auto& w = *g_w;
    const JVal& b = w.battery;
    std::wstring flow = b[L"flow"].str();
    double watts = b[L"watts"].num(), draw = b[L"draw"].num(-1);
    bool present = b[L"present"].boolean(false), ac = b[L"ac"].boolean(false);
    double W = 0;
    Color c = cEco;
    if (present && flow == L"charging" && watts > 0.5) { W = watts; c = cSilent; }
    else if (present && flow == L"discharging" && watts < -0.5) { W = -watts; c = cDrain; }
    else if ((ac || !present) && draw >= 1) { W = draw; c = Alpha(cEco, 0.55); }
    bool show = W > 0 && w.labelW >= 40;              // not in the narrow square layout
    w.pwrLift.Set(show ? 1 : 0, 450, InOutCubic);
    if (show) {
        double frac = std::sqrt(std::min(W, 200.0) / 200.0);
        if (w.pwrLift.value <= 0 && !w.pwrLift.active) w.pwrFrac.Jump(frac);   // first showing: no glide
        else w.pwrFrac.Set(frac, 1300, InOutSine);
        if (c.A != w.pwrTo.A || c.R != w.pwrTo.R || c.G != w.pwrTo.G || c.B != w.pwrTo.B) {
            w.pwrFrom = Mix(w.pwrFrom, w.pwrTo, w.pwrCol.value);
            w.pwrTo = c;
            if (w.pwrLift.value <= 0) { w.pwrFrom = c; w.pwrCol.Jump(1); }
            else { w.pwrCol.Jump(0); w.pwrCol.Set(1, 600, InOutSine); }
        }
    }
    EnsureRendering();
}
static void RunSteps(std::vector<Step> steps);
static Step S(double dur, Ease e, double op, double y);
static Step Act(std::function<void()> a);

// "Switching" (or "Optimized") is up and a requested switch hasn't landed yet: keep pulsing it, one
// pulse (1 -> 0.4 -> 1, 280 ms per half) per round, until the switch lands (its live job is next in the
// queue), fails (its failed job is next), or is dropped (then go back to the running mode).
static bool LimitApplying();
static bool Verifying();
static bool ContinueSwitchWait() {
    auto& w = *g_w;
    if (!w.switchWaiting) return false;
    std::wstring next = w.jobs.empty() ? L"" : w.jobs.front()[L"kind"].str();
    if (next == L"live" || next == L"failed" || next == L"ecofail" || next == L"limit" || (w.waitKind == 2 && next == L"updating")) return false;   // Pump finishes it
    bool still = w.waitKind == 2 ? Verifying() : w.waitKind == 1 ? LimitApplying() : !w.switching.empty();
    if (still && AnimScale() > 0) {
        RunSteps({S(280, InOutSine, 0.4, NAN), S(280, InOutSine, 1, NAN)});
        return true;
    }
    // dropped (e.g. the request couldn't be sent): back to what runs
    w.switchWaiting = false;
    w.finText = ModeName(w.mode);
    w.finColor = ModeColor(w.mode);
    RunSteps({S(220, InOutCubic, 0, -8),
              Act([] { SetRest(g_w->finText, g_w->finColor); g_w->yOff = 8; g_w->burntBusy = false; }),
              S(260, InOutCubic, 1, 0)});
    return true;
}

static void Done() {
    if (ContinueSwitchWait()) return;
    g_w->busy = false;
    Pump();
}

// A switch was requested (menu arrow, Optimized): start the widget's "Switching" sequence now, not when
// the hardware gets there. Queued like any other label job.
static void Enqueue(JVal job);
static void MaybeStartSwitchWait() {
    auto& w = *g_w;
    if (w.switching.empty() || w.switchWaiting) return;
    for (auto& j : w.jobs)
        if (j[L"kind"].str() == L"switchwait") return;
    JVal j;
    j.t = JVal::Obj;
    j.o[L"kind"].t = JVal::Str;
    j.o[L"kind"].s = L"switchwait";
    Enqueue(std::move(j));
}

// A charge limit is being applied (G-Helper restarts to apply it, a few seconds). The menu's own request
// counts for 2.5 s before the helper's reading catches up.
static bool LimitApplying() {
    auto& w = *g_w;
    return w.batApplying || NowMs() - w.limitSentAt < 2500;
}

// the limit's "Switching" wait: amber, pulsing until the limit job (or its failure) arrives
static void MaybeStartLimitWait() {
    auto& w = *g_w;
    if (!LimitApplying() || (w.switchWaiting && w.waitKind == 1)) return;
    for (auto& j : w.jobs)
        if (j[L"kind"].str() == L"limitwait") return;
    JVal j;
    j.t = JVal::Obj;
    j.o[L"kind"].t = JVal::Str;
    j.o[L"kind"].s = L"limitwait";
    Enqueue(std::move(j));
}
// start steps[stepIdx]; zero-length steps run through at once
static void BeginStep() {
    auto& w = *g_w;
    double ds = AnimScale();
    while (w.stepIdx < w.steps.size()) {
        Step& s = w.steps[w.stepIdx];
        if (s.act) s.act();
        s.dur *= ds;
        w.opFrom = w.labelOp;
        w.yFrom = w.yOff;
        w.mqFrom = w.mqX;
        w.stepT0 = NowMs();
        if (s.dur > 0) return;
        if (!std::isnan(s.op)) w.labelOp = s.op;
        if (!std::isnan(s.y)) w.yOff = s.y;
        if (!std::isnan(s.mq)) w.mqX = s.mq;
        w.stepIdx++;
    }
    // finished
    w.seqRunning = false;
    w.steps.clear();
    Render();
    Done();
}

static void RunSteps(std::vector<Step> steps) {
    auto& w = *g_w;
    w.steps = std::move(steps);
    w.stepIdx = 0;
    w.seqRunning = true;
    EnsureRendering();
    BeginStep();
}

static Step S(double dur, Ease e, double op = NAN, double y = NAN) {
    Step s;
    s.dur = dur; s.ease = e; s.op = op; s.y = y;
    return s;
}
static Step Act(std::function<void()> a) {
    Step s;
    s.act = std::move(a);
    return s;
}

// main.qml runFull: old text out, mid text in, pulses, out, final text in
static void RunFull(std::wstring mt, Color mc, std::wstring ft, Color fc, bool burnt, int pulses) {
    auto& w = *g_w;
    w.burntBusy = burnt;
    w.finText = ft; w.finColor = fc;
    std::vector<Step> st;
    st.push_back(S(220, InOutCubic, 0, -8));
    st.push_back(Act([mt, mc] { SetLabel(mt, mc); g_w->yOff = 8; }));
    st.push_back(S(240, InOutCubic, 1, 0));
    st.push_back(S(pulses > 0 ? 280 : 0, InOutSine, 0.4));
    st.push_back(S(pulses > 0 ? 280 : 0, InOutSine, 1));
    st.push_back(S(pulses == 0 ? 900 : 0, Linear));   // no pulses: hold (kbd "fade" matches)
    st.push_back(S(pulses > 1 ? 280 : 0, InOutSine, 0.4));
    st.push_back(S(pulses > 1 ? 280 : 0, InOutSine, 1));
    st.push_back(S(220, InOutCubic, 0, -8));
    st.push_back(Act([] { SetRest(g_w->finText, g_w->finColor); g_w->yOff = 8; g_w->burntBusy = false; }));
    st.push_back(S(260, InOutCubic, 1, 0));
    RunSteps(std::move(st));
}

// main.qml seqApply: the name rises in from nothing, double pulse. With a final text, it then hands
// over to it (out up, final in), for "Optimized" arriving -> the mode Optimized runs.
static void RunApply(std::wstring ft, Color fc, std::wstring endText = L"", Color endColor = {}) {
    auto& w = *g_w;
    w.labelOp = 0;
    w.finText = endText; w.finColor = endColor;
    std::vector<Step> st;
    st.push_back(Act([ft, fc] { SetLabel(ft, fc); g_w->yOff = 8; }));
    st.push_back(S(260, InOutCubic, 1, 0));
    for (int i = 0; i < 2; i++) {
        st.push_back(S(280, InOutSine, 0.4));
        st.push_back(S(280, InOutSine, 1));
    }
    if (!endText.empty()) {
        st.push_back(S(220, InOutCubic, 0, -8));
        st.push_back(Act([] { SetRest(g_w->finText, g_w->finColor); g_w->yOff = 8; }));
        st.push_back(S(260, InOutCubic, 1, 0));
    }
    RunSteps(std::move(st));
}

// `after` runs as the final text comes back in (used to start the failure cross)
static void RunMarquee(std::vector<std::pair<std::wstring, Color>> spans, std::wstring ft, Color fc,
                       std::function<void()> after = nullptr, int loops = 2) {
    auto& w = *g_w;
    w.burntBusy = false;
    // the text scrolls across the glyph slot, so every glyph leaves now (while the label goes out) and
    // comes back only once the marquee is done
    // (a mark from the job before included, which would otherwise finish its hold on top of the text)
    w.mqHold = true;
    bool slotBusy = w.failShow || w.glyphOp.value > 0.02 || w.autoOp.value > 0.02 || w.warnOp.value > 0.02;
    if (w.failShow && w.markOutAt == 0) {
        w.markOutAt = NowMs();
        w.markOp0 = w.failOp;
        w.markIn0 = w.failIn;
    }
    UpdateGlyphTarget();
    w.mq.Children().Clear();
    w.mqBands.clear();
    double k = w.k;
    auto makeText = [&] {
        Controls::TextBlock tb;
        StyleText(tb);
        tb.FontSize(19 * k);
        for (auto& [t, c] : spans) {
            Documents::Run run;
            run.Text(t);
            run.Foreground(Brush(c));
            tb.Inlines().Append(run);
        }
        return tb;
    };
    auto probe = makeText();
    probe.Measure(wf::Size{INFINITY, INFINITY});
    double tw = probe.DesiredSize().Width / k;         // design units
    double top = (38 * k - probe.DesiredSize().Height) / 2 + 0.5 * k;
    double W = 92 * k, F = 15 * k;                     // area and fade width, px
    int nb = std::max(1, (int)std::ceil(F / 2));
    double bw = F / nb;
    auto band = [&](double x0, double x1, double op) {
        Widget::MqBand b;
        b.c = Controls::Canvas();
        b.c.Width(W);
        b.c.Height(38 * k);
        b.c.IsHitTestVisible(false);
        Media::RectangleGeometry g;
        double l = std::round(x0), r = std::round(x1);   // whole pixels: neighbouring bands meet exactly
        g.Rect(wf::Rect{(float)l, 0, (float)std::max(0.0, r - l), (float)(38 * k)});
        b.c.Clip(g);
        b.c.Opacity(op);
        b.tb = makeText();
        b.tr = Media::TranslateTransform();
        b.tb.RenderTransform(b.tr);
        Controls::Canvas::SetTop(b.tb, top);
        b.c.Children().Append(b.tb);
        w.mq.Children().Append(b.c);
        w.mqBands.push_back(b);
    };
    for (int i = 0; i < nb; i++) {
        double u = (i + 0.5) / nb, op = u * u * (3 - 2 * u);    // smoothstep across the edge
        band(i * bw, (i + 1) * bw, op);                // left edge
        band(W - (i + 1) * bw, W - i * bw, op);        // right edge
    }
    band(F, W - F, 1);
    for (auto& b : w.mqBands) b.tr.X(92 * k);          // start off to the right
    // constant speed, 55 design units a second, so every marquee reads at the same pace
    // (the Plasma original eases each pass, which makes short texts rush through the window)
    double loopMs = (92 + tw) / 55.0 * 1000;
    w.finText = ft; w.finColor = fc;
    std::vector<Step> st;
    st.push_back(S(220, InOutCubic, 0, -8));
    st.push_back(S(slotBusy ? 160 : 0, Linear));       // glyphs take 350 ms to leave: the text waits for an empty slot
    for (int loop = 0; loop < loops; loop++) {
        st.push_back(Act([] { g_w->mqX = 92; g_w->marqueeOn = true; }));
        Step s = S(loopMs, Linear);
        s.mq = -tw;
        st.push_back(s);
    }
    st.push_back(Act([after] {
        g_w->marqueeOn = false;
        SetRest(g_w->finText, g_w->finColor);
        g_w->yOff = 8;
        if (after) after();
        g_w->mqHold = false;
        UpdateGlyphTarget();
    }));
    st.push_back(S(260, InOutCubic, 1, 0));
    RunSteps(std::move(st));
}

// ---- failure cross: after a "<X> failed" marquee a red cross slides into the glyph slot (like the
//      other glyphs), pulses twice, holds, slides out; a queued reboot glyph steps aside meanwhile.
//      Timeline (ms): 0-200 wait (the reboot glyph moves out), 200-550 in (opacity + slide, InOutQuad),
//      550-1670 two pulses (1 -> 0.4 -> 1, 280 ms per half, InOutSine), hold 2200, 3870-4220 out.
// a mark in the glyph slot: 0 = failure cross, 1 = battery filled to `level` %, 3 = Not charging (the
// battery struck through, amber), 2 = the Fn Lock padlock (level 1 locked, 0 unlocked)
// wait / slide / pulse: when it starts to come in, how long the slide takes, when its two pulses start
// (the battery after a plain limit change keeps time with the label: in as "80 %" rises, pulsing with it)
static void StartSlotMark(int kind, double level = 0, double wait = 200, double slide = 650, double pulse = -1) {
    auto& w = *g_w;
    w.markKind = kind;
    w.lockMark.Visibility(kind == 2 ? Visibility::Visible : Visibility::Collapsed);
    w.batMarkGlyph.root.Visibility(kind == 2 ? Visibility::Collapsed : Visibility::Visible);
    if (kind == 2) {
        w.lockClosed.Visibility(level >= 1 ? Visibility::Visible : Visibility::Collapsed);
        w.lockOpen.Visibility(level >= 1 ? Visibility::Collapsed : Visibility::Visible);
    } else if (kind != 0) {
        w.batMarkBrush.Color(kind == 3 ? cBurnt : cSilent);
        SetBatGlyph(w.batMarkGlyph, kind == 3 ? 2 : 0, (int)level);
    }
    w.markWait = wait;
    w.markSlide = slide;
    w.markPulse = pulse >= 0 ? pulse : wait + slide;
    w.failT0 = NowMs();
    w.markOutAt = 0;
    w.failShow = true;
    UpdateGlyphTarget();
    EnsureRendering();
}

static void StartFailCross() {
    auto& w = *g_w;
    w.markKind = 0;
    w.markWait = 200;
    w.markSlide = 350;
    w.markPulse = 550;
    w.failT0 = NowMs();
    w.markOutAt = 0;
    w.failShow = true;
    UpdateGlyphTarget();
    EnsureRendering();
}

static void TickFailCross(double now) {
    auto& w = *g_w;
    if (!w.failShow) { w.failOp = w.failIn = 0; return; }
    double t = (now - w.failT0) / std::max(AnimScale(), 1e-6);
    if (AnimScale() == 0) t = 1e9;
    if (w.markOutAt > 0) {
        double u = AnimScale() == 0 ? 1 : (now - w.markOutAt) / AnimScale() / 300;
        if (u >= 1) {
            w.failShow = false;
            w.markOutAt = w.failOp = w.failIn = 0;
            UpdateGlyphTarget();
            return;
        }
        w.failOp = w.markOp0 * (1 - InOutQuad(u));
        w.failIn = w.markIn0 * (1 - InOutQuad(u));
        return;
    }
    // One thing in the slot at a time, whatever started the mark: while the reboot or Optimized glyph is
    // still on its way out (UpdateGlyphTarget sends it out while a mark shows), the mark's clock holds
    // before its slide, so it only comes in once the slot is clear.
    if (AnimScale() > 0 && t <= w.markWait && (w.glyphOp.value > 0.02 || w.autoOp.value > 0.02 || w.warnOp.value > 0.02)) {
        w.failT0 = now - std::min(t, std::max(0.0, w.markWait - 1)) * AnimScale();
        t = (now - w.failT0) / AnimScale();
    }
    // Position and opacity run on their own clocks. Position: from markWait over markSlide; the cross
    // eases (InOutQuad), the battery takes an ease-in-out-back curve (pulls back a touch, runs ~10 %
    // past its place, settles once). Opacity: fades in from markWait until the pulses start (at most
    // 350 ms), two pulses from markPulse (1 -> 0.4 -> 1, 280 ms per half), holds 2.2 s, 350 ms out
    // (position and opacity together).
    bool bat = w.markKind != 0;
    double w0 = w.markWait, s1 = w0 + w.markSlide, p0 = std::max(w.markPulse, w0 + 1);
    double h0 = p0 + 4 * 280, o0 = std::max(h0, s1) + 2200, end = o0 + 350;
    double in = 0, op = 0;
    if (t >= end) {
        w.failShow = false;
        w.failOp = w.failIn = 0;
        UpdateGlyphTarget();            // the reboot glyph comes back
        return;
    }
    // position
    if (t < w0) in = 0;
    else if (t < s1) {
        double u = (t - w0) / w.markSlide;
        if (bat) {
            const double c = 1.70158 * 1.525;          // standard back overshoot
            in = u < 0.5 ? (std::pow(2 * u, 2) * ((c + 1) * 2 * u - c)) / 2
                         : (std::pow(2 * u - 2, 2) * ((c + 1) * (u * 2 - 2) + c) + 2) / 2;
        } else in = InOutQuad(u);
    } else in = 1;
    // opacity
    double fadeEnd = std::min(p0, w0 + 350);
    if (t < w0) op = 0;
    else if (t < fadeEnd) op = InOutQuad((t - w0) / std::max(1.0, fadeEnd - w0));
    else if (t < p0) op = 1;
    else if (t < h0) {
        int k = (int)((t - p0) / 280);
        double u = InOutSine((t - p0 - k * 280) / 280.0);
        double from = (k % 2 == 0) ? 1.0 : 0.4, to = (k % 2 == 0) ? 0.4 : 1.0;
        op = from + (to - from) * u;
    } else op = 1;
    if (t >= o0) {                                     // out: back to the right, fading
        double u = InOutQuad((t - o0) / 350);
        op *= 1 - u;
        in *= 1 - u;
    }
    w.failOp = op;
    w.failIn = in;
}

static int CountQueueJobs() {
    int n = 0;
    for (auto& j : g_w->jobs) {
        auto k = j[L"kind"].str();
        if (k == L"queue" || k == L"blocked") n++;
    }
    return n;
}

// Is something broken that keeps GPU Orbit from doing its job? The helper lists G-Helper not running and an unreadable
// GPU mode or settings once they have lasted 15 s; its own absence is timed here. A failed statistic isn't enough.
static bool SeriousProblem() {
    static double lostAt = 0;
    static bool seen = false;
    auto& w = *g_w;
    if (g_connected) {
        seen = true;
        lostAt = 0;
        if (!w.cooling.empty()) return true;
        for (auto k : {L"ghelper", L"install", L"hardware", L"settings"}) if (w.issues.find(k) != std::wstring::npos) return true;
        return false;
    }
    if (lostAt == 0) lostAt = NowMs();
    return w.warn || NowMs() - lostAt >= (seen ? 15000 : 45000);        // at sign-in the helper may start later than the taskbar
}

static void UpdateGlyphTarget() {
    auto& w = *g_w;
    w.warn = SeriousProblem();
    // the warning has the slot to itself while it lasts; marquees and short marks still borrow it. Whichever comes in
    // waits for the other to leave.
    bool free = !w.HoldGlyphs() && !w.failShow;
    auto after = [](Tween& t, bool in, bool busy) {
        bool was = t.active ? t.to >= 1 : t.value >= 1;
        t.Set(in ? 1 : 0, 350, InOutQuad);
        if (in && !was && busy && t.active) t.t0 += 350 * AnimScale();
    };
    bool warnOut = w.warnOp.value > 0.02;
    after(w.warnOp, w.warn && free, w.glyphOp.value > 0.02 || w.autoOp.value > 0.02);
    double glyphTarget = (!w.pending.empty() && free && !w.warn) ? 1 : 0;
    bool wasShowing = w.glyphOp.active ? w.glyphOp.to >= 1 : w.glyphOp.value >= 1;
    after(w.glyphOp, glyphTarget >= 1, warnOut);
    if (glyphTarget >= 1 && !wasShowing) {
        // coming in: one full clockwise turn, settling with a cubic ease-in-out (longer than the fade)
        w.glyphSpin.Jump(-360);
        w.glyphSpin.Set(0, 900, InOutCubic);
        if (warnOut) w.glyphSpin.t0 += 350 * AnimScale();
    }
    after(w.autoOp, w.autoOpt && w.pending.empty() && free && !w.warn, warnOut);

    // Optimized queued: the reboot glyph breathes between white and Hybrid yellow (0.9 s each way)
    bool pulse = w.optPending && AnimScale() > 0;
    if (pulse && !w.glyphPulse) {
        namespace A = winrt::Windows::UI::Xaml::Media::Animation;
        // Same sine ease-in-out timing, but the colour leaves white faster: on a thin glyph a pale
        // yellow still reads as white, so a straight blend looked white for most of the cycle.
        // mix = 1 - (1 - sine(u))^1.4, sampled into 16 linear key frames.
        A::ColorAnimationUsingKeyFrames a;
        const int n = 16;
        const double ms = 900;
        for (int i = 0; i <= n; i++) {
            double u = (double)i / n;
            double s = InOutSine(u);
            double t = 1 - pow(1 - s, 1.4);
            A::LinearColorKeyFrame k;
            k.KeyTime(A::KeyTimeHelper::FromTimeSpan(wf::TimeSpan(std::chrono::microseconds((int64_t)(u * ms * 1000)))));
            k.Value(Mix(cEco, cHybrid, t));
            a.KeyFrames().Append(k);
        }
        a.AutoReverse(true);
        a.RepeatBehavior(A::RepeatBehaviorHelper::Forever());
        a.EnableDependentAnimation(true);
        A::Storyboard::SetTarget(a, w.glyphBrush);
        A::Storyboard::SetTargetProperty(a, L"Color");
        w.glyphPulse = A::Storyboard();
        w.glyphPulse.Children().Append(a);
        w.glyphPulse.Begin();
    } else if (!pulse && w.glyphPulse) {
        w.glyphPulse.Stop();
        w.glyphPulse = nullptr;
    }
    EnsureRendering();
}

// what couldn't be done: a mode, "Fn Lock", "3 app updates"
static std::wstring JobName(const std::wstring& n) { return n.ends_with(L" app updates") ? TrF(L"{0} app updates", _wtoi(n.c_str())) : Tr(n); }

static void Pump() {
    auto& w = *g_w;
    if (!w.busy && w.jobs.empty() && w.ready && w.cooling.empty() == w.labelFault) {
        // a fan or temperature fault began or ended with nothing else playing
        w.busy = true;
        w.finText = ModeName(w.mode);
        w.finColor = ModeColor(w.mode);
        RunSteps({S(220, InOutCubic, 0, -8), Act([] { SetRest(g_w->finText, g_w->finColor); g_w->yOff = 8; }), S(260, InOutCubic, 1, 0)});
    }
    if (w.busy || w.jobs.empty()) {
        UpdateGlyphTarget();
        return;
    }
    JVal job = std::move(w.jobs.front());
    w.jobs.pop_front();
    w.waitingQueueJobs = CountQueueJobs();
    w.busy = true;
    UpdateGlyphTarget();

    std::wstring kbd = job[L"kbd"].str();
    if (!kbd.empty() && Leads()) {                     // once, however many are on show
        int n = WideCharToMultiByte(CP_UTF8, 0, kbd.c_str(), -1, nullptr, 0, nullptr, nullptr);
        std::string s(n > 0 ? n - 1 : 0, '\0');
        WideCharToMultiByte(CP_UTF8, 0, kbd.c_str(), -1, s.data(), n, nullptr, nullptr);
        SendCommand("kbd " + s);
    }

    std::wstring kind = job[L"kind"].str(), to = job[L"to"].str(L"hybrid");
    std::wstring fin = job[L"fin"].str(w.mode);
    if (kind == L"switchwait") {
        // requested switch: "Switching" (or "Optimized") comes in with the orbit spin right away, then
        // pulses until it lands (ContinueSwitchWait)
        if (w.switching.empty()) { w.busy = false; Pump(); return; }
        w.switchWaiting = true;
        w.waitKind = 0;
        std::wstring mid = w.autoOpt ? Tr(L"Optimized") : Tr(L"Switching");
        w.burntBusy = true;
        RunSteps({S(220, InOutCubic, 0, -8),
                  Act([mid] { SetLabel(mid, cBurnt); g_w->yOff = 8; }),
                  S(240, InOutCubic, 1, 0),
                  S(280, InOutSine, 0.4, NAN),
                  S(280, InOutSine, 1, NAN)});
        w.spin.Jump(0);
        w.spin.Set(360, 1600, InOutCubic);
        EnsureRendering();
    } else if (kind == L"limitwait") {
        // a charge limit is being applied: amber "Switching", pulsing until it's in force (the limit job
        // follows) or fails; no orbit spin (that's for GPU switches)
        if (!LimitApplying()) { w.busy = false; Pump(); return; }
        w.switchWaiting = true;
        w.waitKind = 1;
        w.burntBusy = true;
        RunSteps({S(220, InOutCubic, 0, -8),
                  Act([] { SetLabel(Tr(L"Switching"), cBurnt); g_w->yOff = 8; }),
                  S(240, InOutCubic, 1, 0),
                  S(280, InOutSine, 0.4, NAN),
                  S(280, InOutSine, 1, NAN)});
    } else if (kind == L"authwait") {
        // Windows is asking for approval: "Verifying" in white, pulsing until it has its answer
        if (!Verifying()) { w.busy = false; Pump(); return; }
        w.switchWaiting = true;
        w.waitKind = 2;
        w.burntBusy = true;
        RunSteps({S(220, InOutCubic, 0, -8),
                  Act([] { SetLabel(Tr(L"Verifying"), cEco); g_w->yOff = 8; }),
                  S(240, InOutCubic, 1, 0),
                  S(280, InOutSine, 0.4, NAN),
                  S(280, InOutSine, 1, NAN)});
    } else if (kind == L"live" && w.switchWaiting) {
        // it landed while "Switching" was already up: one more pulse, then hand over to the new mode
        w.switchWaiting = false;
        w.finText = ModeName(to);
        w.finColor = ModeColor(to);
        RunSteps({S(280, InOutSine, 0.4, NAN), S(280, InOutSine, 1, NAN),
                  S(220, InOutCubic, 0, -8),
                  Act([] { SetRest(g_w->finText, g_w->finColor); g_w->yOff = 8; g_w->burntBusy = false; }),
                  S(260, InOutCubic, 1, 0)});
    } else if (kind == L"live") {
        RunFull(Tr(job[L"mid"].str(L"Switching")), cBurnt, ModeName(to), ModeColor(to), true, 2);
        w.spin.Jump(0);
        w.spin.Set(360, 1600, InOutCubic);
        EnsureRendering();
    } else if (kind == L"dgpu") {
        bool on = job[L"on"].boolean();
        RunFull(on ? Tr(L"dGPU on") : Tr(L"dGPU off"), cBurnt, ModeName(L"hybrid"), cHybrid, false, 0);
    } else if (kind == L"queue" && job[L"label"].str() == L"optimized") {
        // Optimized queued (from Ultimate): its own name, burnt amber, double pulse; then the running mode + amber reboot glyph
        RunFull(Tr(L"Optimized"), cBurnt, ModeName(fin), ModeColor(fin), false, 2);
    } else if (kind == L"queue") {
        RunFull(ModeName(to), ModeColor(to), ModeName(fin), ModeColor(fin), false, 2);
    } else if (kind == L"cancel") {
        RunFull(Tr(L"Cancelled"), cBurnt, ModeName(fin), ModeColor(fin), false, 1);
    } else if (kind == L"apply" && job[L"label"].str() == L"optimized") {
        // arrived with Optimized after the reboot: "Optimized" rises in, double pulse, then the mode it runs
        RunApply(Tr(L"Optimized"), cBurnt, ModeName(to), ModeColor(to));
    } else if (kind == L"apply") {
        RunApply(ModeName(to), ModeColor(to));
    } else if (kind == L"optimized") {
        bool on = job[L"on"].boolean();
        RunFull(Tr(on ? Tr(L"Optimized") : Tr(L"Manual")), ModeColor(fin), ModeName(fin), ModeColor(fin), false, 1);
    } else if (kind == L"limit") {
        w.switchWaiting = false;                       // ends a limit wait, if one is up
        // charge limit applied: the new limit in lime ("80 %", or "100 % once" scrolling, as text stays
        // one size), two pulses, then back to the mode; a battery filled to the limit takes the glyph slot
        double lim = job[L"to"].num(80);
        bool once = job[L"once"].boolean();
        std::wstring mid = Pct((int)lim);
        if (once) {
            // the marquee runs across the glyph slot, so the battery waits for it (as the failure cross does)
            RunMarquee({{TrF(L"Charge to {0} once", Pct(100)), cSilent}}, ModeName(fin), ModeColor(fin),
                       [lim] { StartSlotMark(1, lim, 0, 460, 460); });
        } else {
            // in with "80 %" (it rises 220-460 ms), pulsing with it from 460 ms
            StartSlotMark(1, lim, 220, 460, 460);
            RunFull(mid, cSilent, ModeName(fin), ModeColor(fin), false, 2);
        }
    } else if (kind == L"profile") {
        // a laptop without a dGPU: the profile is the label
        int p = (int)job[L"id"].num(job[L"to"].num(1));
        w.finText = ProfileName(p);
        w.finColor = ProfileColor(p);
        RunSteps({S(220, InOutCubic, 0, -8),
                  Act([] { SetRest(g_w->finText, g_w->finColor); g_w->yOff = 8; }),
                  S(260, InOutCubic, 1, 0)});
    } else if (kind == L"fnlock") {
        // Fn+Esc: "Fn Lk" in white, one pulse, with the padlock coming in as it rises (Plasma v1.41)
        StartSlotMark(2, job[L"on"].boolean() ? 1 : 0, 220, 460, 460);
        RunFull(L"Fn Lk", cEco, ModeName(fin), ModeColor(fin), false, 1);
    } else if (kind == L"updating") {
        w.switchWaiting = false;                       // ends "Verifying", if that is up
        RunFull(Tr(L"Updating"), cBalanced, ModeName(fin), ModeColor(fin), false, 1);
    } else if (kind == L"updated") {
        RunFull(Tr(L"Updated"), cSilent, ModeName(fin), ModeColor(fin), false, 2);
    } else if (kind == L"charger") {
        // a weak USB-C charger, once per plug-in: "Slow charging" / "Not charging" scrolls past in amber; Not
        // charging then leaves the struck battery in the glyph slot for a moment
        std::wstring text = job[L"text"].str(L"Slow charging");
        std::function<void()> after;
        if (text == L"Not charging") after = [] { StartSlotMark(3, 0, 200, 460, 550); };
        RunMarquee({{Tr(text), cBurnt}}, ModeName(fin), ModeColor(fin), after);
    } else if (kind == L"cooling") {
        // the fans or the temperature are lost: what it is scrolls past once, then "Fan fault" (SetRest) and the triangle stay
        RunMarquee({{CoolingText(job[L"what"].str(), L"{0} fault, reset EC"), cFail}}, ModeName(fin), ModeColor(fin), nullptr, 1);
    } else if (kind == L"failed" || kind == L"ecofail") {
        w.switchWaiting = false;
        // a requested switch never landed (or G-Helper refused it): red warning, two pulses, back to what runs
        // Text on the widget stays one size: "<X> failed" is longer than the label, so it scrolls as a
        // red marquee (as on Fedora), then the red cross takes the glyph slot for a moment.
        std::wstring name = job[L"name"].str(ModeName(to));     // a profile name, or the GPU mode
        RunMarquee({{TrF(L"{0} failed", JobName(name)), cFail}}, ModeName(fin), ModeColor(fin), [] { StartFailCross(); });
    } else {
        w.busy = false;
        Pump();
    }
}

static void Enqueue(JVal job) {
    auto& w = *g_w;
    // dGPU flips while waiting: on then off (or off then on) is no change, so both go
    if (job[L"kind"].str() == L"dgpu" && !w.jobs.empty() && w.jobs.back()[L"kind"].str() == L"dgpu") {
        bool prevOn = w.jobs.back()[L"on"].boolean();
        w.jobs.pop_back();
        if (prevOn != job[L"on"].boolean()) {
            w.waitingQueueJobs = CountQueueJobs();
            return;
        }
    }
    // Fn+Esc again before its job played: only the latest state is worth showing
    if (job[L"kind"].str() == L"fnlock")
        std::erase_if(w.jobs, [](JVal const& j) { return j[L"kind"].str() == L"fnlock"; });
    w.jobs.push_back(std::move(job));
    while (w.jobs.size() > 6) w.jobs.pop_front();
    w.waitingQueueJobs = CountQueueJobs();
    Pump();
}

// the ring for the profile that runs, at once or over ms
static void JumpRing() {
    auto& w = *g_w;
    w.lv.Jump(RingLevel(w.profId));
    w.own.Jump(w.profId > 2);
    if (w.profId > 2) w.ownHue.Jump((w.profId - 3) % 2);
    else w.hue.Jump(w.profId);
}
static void FillRing(double ms) {
    auto& w = *g_w;
    w.lv.Set(RingLevel(w.profId), ms, InOutSine);
    w.own.Set(w.profId > 2, ms, InOutSine);
    // straight from one colour to the other: what doesn't show yet needn't get there by way of the rest
    if (w.profId > 2) {
        const double h = (w.profId - 3) % 2;
        if (w.own.value <= 0) w.ownHue.Jump(h); else w.ownHue.Set(h, ms, InOutSine);
    } else if (w.own.value >= 1) w.hue.Jump(w.profId);
    else w.hue.Set(w.profId, ms, InOutSine);
}

static void Snap() {
    auto& w = *g_w;
    w.jobs.clear();
    w.waitingQueueJobs = 0;
    w.busy = false;
    w.seqRunning = false;
    w.steps.clear();
    w.marqueeOn = false;
    w.mqHold = false;
    w.spin.Jump(0);
    SetRest(ModeName(w.mode), ModeColor(w.mode));
    w.labelOp = 1;
    w.yOff = 0;
    w.burntBusy = false;
    w.switchWaiting = false;
    w.failShow = false;
    w.markOutAt = w.failOp = w.failIn = 0;
    UpdateGlyphTarget();
    Render();
}

// a requested profile change started (which one) or ended (-1): drive the ring's waiting animation
static void SetProfSwitching(int t) {
    auto& w = *g_w;
    if (t >= 0) {
        if (w.profSwitching < 0) w.profWaitFrom = w.profId;
        w.profWaitTarget = t;
        w.ringWait.Set(1, 250, InOutQuad);
    } else if (w.profSwitching >= 0) {
        w.ringWait.Set(0, 300, InOutQuad);
    }
    w.profSwitching = t;
    EnsureRendering();
}

static void ApplyState(const JVal& s) {
    auto& w = *g_w;
    bool first = !w.ready;
    w.ready = s[L"ready"].boolean(true);
    w.mode = s[L"mode"].str(L"hybrid");
    w.pending = s[L"pending"].str();
    w.dgpuAwake = s[L"awake"].boolean();
    w.autoOpt = s[L"auto"].boolean();
    w.profId = g_profileNow = (int)s[L"profileId"].num(s[L"profile"].num(1));
    g_customs.clear();
    {
        const std::wstring ids = s[L"customs"].str();
        for (size_t i = 0; i < ids.size();) {
            size_t e = std::min(ids.find(L',', i), ids.size());
            std::wstring id = ids.substr(i, e - i);
            const JVal& c = s[L"custom"][id.c_str()];
            if (int n = _wtoi(id.c_str()); n > 2) g_customs.push_back({n, c[L"name"].str(L"Custom"), c[L"direct"].boolean()});
            i = e + 1;
        }
    }
    w.kbSync = s[L"kbSync"].boolean(true);
    w.dgpuKbd = s[L"dgpuKbd"].boolean(true);
    w.optPending = s[L"optPending"].boolean(false);
    w.fnLock = (int)s[L"fnLock"].num(-1);
    w.fnBusy = s[L"fnBusy"].boolean(false);
    w.issues = s[L"issues"].str();
    w.cooling = s[L"cooling"].str();
    w.settingsLost = s[L"settingsLost"].boolean(false);
    w.dgpuLost = s[L"dgpuLost"].boolean(false);
    w.switching = s[L"switching"].str();
    SetProfSwitching((int)s[L"switchingId"].num(s[L"switchingProfile"].num(-1)));
    if (!first) MaybeStartSwitchWait();
    if (first) {
        JumpRing();
        w.gi.Jump(ModeIndex(w.mode));
        w.hollow.Jump(HollowCore(w.mode, w.dgpuAwake));
    } else {
        FillRing(1300);
        w.gi.Set(ModeIndex(w.mode), 1200, InOutCubic);
        w.hollow.Set(HollowCore(w.mode, w.dgpuAwake), 600, InOutQuad);
    }
    if (!first && !w.busy) Pump();
    UpdateGlyphTarget();
    UpdateTooltip();
    EnsureRendering();
    if (Leads()) RefreshMenu();
}

// ============================================================================================
// Right-click menu: a card that rises above the widget.
//   row 1: GPU mode pill (mode colour) with < >      row 2: power profile pill (profile colour) with < >
//   then two-per-row tiles: keyboard sync, dGPU flash, G-Helper
// Everything goes through the helper (G-Helper hotkeys, or the guarded MUX queue).
// ============================================================================================

namespace Anim = winrt::Windows::UI::Xaml::Media::Animation;

static const Color cInk = Rgb(0x1b1b1f);                 // text on coloured pills
static const Color cCard = Rgb(0x1c1b1f, 0.98);
static const Color cTileOff = Rgb(0x2b2930);
static const Color cTextOff = Rgb(0xe6e1e5), cSubOff = Rgb(0xcac4d0);
static Color cTileOn = Rgb(0xd0bcff), cTextOn = Rgb(0x381e72);        // the colour scheme's (see "Colour scheme")
static const wchar_t* kIconFont = L"Segoe Fluent Icons";

// ---- Colour scheme ----
// What is on, chosen or the user's own without a colour takes one colour, with dark text in the same hue. It is used as it is; one
// too dark for that text is made lighter, just enough. "": Windows' accent colour. Modes, profiles, bars and warnings keep theirs.
static const wchar_t* const kSchemes[] = {L"d0bcff", L"8ab4ff", L"5fdcec", L"7ee08c", L"c6ee3a", L"ffcf4d", L"ff9a5c", L"ff8fc4"};
static std::wstring g_scheme, g_schemeTry;             // the one chosen; one that is being picked
static uint32_t Hex24(const std::wstring& hex) { return (uint32_t)wcstoul(hex.c_str(), nullptr, 16) & 0xffffff; }
static std::wstring Hex24(Color c) {
    wchar_t b[8];
    swprintf(b, 8, L"%02x%02x%02x", c.R, c.G, c.B);
    return b;
}
static bool IsHex24(const std::wstring& s) { return s.size() == 6 && s.find_first_not_of(L"0123456789abcdefABCDEF") == std::wstring::npos; }
static Color Hsv(double h, double s, double v) {
    auto ch = [&](double n) { double k = std::fmod(n + h * 6, 6.0); return (uint32_t)std::lround(255 * (v - v * s * std::clamp(std::min(k, 4 - k), 0.0, 1.0))); };
    return Rgb(ch(5) << 16 | ch(3) << 8 | ch(1));
}
static void ToHsv(Color c, double& h, double& s, double& v) {          // a grey has no hue: h stays what it was
    double r = c.R / 255.0, g = c.G / 255.0, b = c.B / 255.0, top = std::max({r, g, b}), d = top - std::min({r, g, b});
    v = top;
    s = top > 0 ? d / top : 0;
    if (d > 0) h = std::min(0.9999, std::fmod((top == r ? (g - b) / d + 6 : top == g ? (b - r) / d + 2 : (r - g) / d + 4), 6.0) / 6);
}
static void Tonal(uint32_t seed, Color& on, Color& ink) {
    if (seed == 0xd0bcff) { on = Rgb(seed); ink = Rgb(0x381e72); return; }
    auto lin = [](uint32_t c) { double v = (c & 255) / 255.0; return v <= 0.04045 ? v / 12.92 : std::pow((v + 0.055) / 1.055, 2.4); };
    auto enc = [](double v) { v = std::clamp(v, 0.0, 1.0); return (uint32_t)std::lround(255 * (v <= 0.0031308 ? v * 12.92 : 1.055 * std::pow(v, 1 / 2.4) - 0.055)); };
    // OKLab
    const double r = lin(seed >> 16), g = lin(seed >> 8), b = lin(seed);
    const double l = std::cbrt(0.4122214708 * r + 0.5363325363 * g + 0.0514459929 * b), m = std::cbrt(0.2119034982 * r + 0.6806995451 * g + 0.1073969566 * b),
                 s = std::cbrt(0.0883024619 * r + 0.2817188376 * g + 0.6299787005 * b);
    const double a2 = 1.9779984951 * l - 2.4285922050 * m + 0.4505937099 * s, b2 = 0.0259040371 * l + 0.7827717662 * m - 0.8086757660 * s;
    const double strength = std::hypot(a2, b2), hue = std::atan2(b2, a2);
    auto tone = [&](double L, double most) {
        for (double c = std::min(most, strength);; c -= 0.004) {       // as strong as the screen can show it
            const double k = std::max(0.0, c), x = k * std::cos(hue), y = k * std::sin(hue);
            const double p = std::pow(L + 0.3963377774 * x + 0.2158037573 * y, 3), t = std::pow(L - 0.1055613458 * x - 0.0638541728 * y, 3),
                         u = std::pow(L - 0.0894841775 * x - 1.2914855480 * y, 3);
            const double v[3] = {4.0767416621 * p - 3.3077115913 * t + 0.2309699292 * u, -1.2684380046 * p + 2.6097574011 * t - 0.3413193965 * u,
                                 -0.0041960863 * p - 0.7034186147 * t + 1.7076147010 * u};
            if (k == 0 || std::all_of(v, v + 3, [](double n) { return n >= -0.0005 && n <= 1.0005; })) return Rgb(enc(v[0]) << 16 | enc(v[1]) << 8 | enc(v[2]));
        }
    };
    on = 0.2104542553 * l + 0.7936177850 * m - 0.0040720468 * s >= 0.7 ? Rgb(seed) : tone(0.7, strength);
    ink = tone(0.26, 0.1);
}
static uint32_t WindowsAccent() {
    DWORD v = 0, n = sizeof(v);                        // 0xAABBGGRR
    if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\DWM", L"AccentColor", RRF_RT_REG_DWORD, nullptr, &v, &n) != ERROR_SUCCESS) return 0xd0bcff;
    return (v & 0xff) << 16 | (v & 0xff00) | (v >> 16 & 0xff);
}
static void LoadScheme() {
    g_scheme = Choice(L"scheme", L"");
    if (!IsHex24(g_scheme)) g_scheme.clear();
}
// true: another one than before
static bool TakeScheme() {
    const std::wstring& pick = g_schemeTry.empty() ? g_scheme : g_schemeTry;
    Color on, ink;
    Tonal(pick.empty() ? WindowsAccent() : Hex24(pick), on, ink);
    if (on == cTileOn && ink == cTextOn) return false;
    cTileOn = on;
    cTextOn = ink;
    return true;
}

// ---- the user's own buttons ----
// The helper keeps them and runs them (Scripts.cs); here is what to draw. Each is a tile like the others, its key "s:" + its id.
struct ScriptInfo { std::wstring id, name, icon, color, file, phase; bool admin = false, ask = false; };
static std::vector<ScriptInfo> g_scripts;      // UI thread
static int g_scriptsMost = 0;                  // how many there can be; 0: the helper hasn't said, or is too old to have them
static bool ScriptKey(const std::wstring& k) {
    return k.size() == 10 && k.compare(0, 2, L"s:") == 0 && k.find_first_not_of(L"0123456789abcdef", 2) == std::wstring::npos;
}
static const ScriptInfo* ScriptOf(const std::wstring& key) {
    if (ScriptKey(key)) for (auto& s : g_scripts) if (key.compare(2, 8, s.id) == 0) return &s;
    return nullptr;
}
// icons the user brought: 48 x 48 pixels, made and sent by the helper (Icons.cs). Tint: how much of the tile's ink each takes;
// else its own colours, premultiplied BGRA
struct IconPic { std::wstring id; bool tint = false; std::vector<uint8_t> px; };
static std::vector<IconPic> g_icons;           // UI thread
static bool g_iconsKnown = false;              // false: the helper is too old for them
static constexpr int kIconSide = 48;
static const IconPic* IconOf(const std::wstring& id) {
    for (auto& i : g_icons) if (i.id == id) return &i;
    return nullptr;
}
static std::vector<uint8_t> FromBase64(const std::wstring& s) {
    std::vector<uint8_t> out;
    uint32_t v = 0;
    int bits = 0;
    for (wchar_t c : s) {
        int n = c >= L'A' && c <= L'Z' ? c - L'A' : c >= L'a' && c <= L'z' ? c - L'a' + 26 : c >= L'0' && c <= L'9' ? c - L'0' + 52 : c == L'+' ? 62 : c == L'/' ? 63 : -1;
        if (n < 0) break;
        v = v << 6 | (uint32_t)n;
        if ((bits += 6) >= 8) out.push_back((uint8_t)(v >> (bits -= 8)));
    }
    return out;
}
// one being added or changed ("Add your own"). It outlives the menu, which closes for the file window and Windows' question
struct AddState {
    bool open = false, look = false, sure = false, admin = false, ask = false, program = false;
    bool refused = false, again = false;       // Windows said no: the button says so for 3 s, then "Try again"
    int step = 0;                              // 0 what it is like, 1 the script
    std::wstring id, name, icon = L"E756", color, file, text, error, iconError;
    std::wstring phase;                        // "" | pick | approve | done
};
static AddState g_add;

// Windows is asking for approval: for a button that runs as admin, for updates or for the widget itself
static bool Verifying() {
    auto& u = g_w->updates;
    return g_add.phase == L"approve" || (u[L"phase"].str() == L"run" && u[L"step"].str() == L"approve") || u[L"widgetPhase"].str() == L"approve";
}
static void VerifyWait() {
    EachCopy([] {
        auto& w = *g_w;
        if (!w.ready || !Verifying() || (w.switchWaiting && w.waitKind == 2)) return;
        for (auto& j : w.jobs)
            if (j[L"kind"].str() == L"authwait") return;
        JVal j;
        j.t = JVal::Obj;
        j.o[L"kind"].t = JVal::Str;
        j.o[L"kind"].s = L"authwait";
        Enqueue(std::move(j));
    });
}

// ---- menu layout (edit mode): which items show, in what order, how wide ----  [layout-begin]
// The card is a 4-column grid (cell 74 px, 8 px apart); items flow left to right, top to bottom. Pills
// and bars are 2 or 4 cells wide, tiles 1, 2 or 4. Hidden items wait in the spare pad. Saved by Windhawk
// as "gpu4,prof4,...|kb2,..." (shown | hidden, key then cells). Port of Plasma's menuLayout (v1.69-1.74).
static const wchar_t* const kMenuKeys[] = {L"gpu", L"prof", L"health", L"power", L"kb", L"flash", L"opt", L"fn", L"upd", L"gh"};
static constexpr double kInnerW = 320, kCell = 74, kCellGap = 8;

struct MenuLayout {
    std::vector<std::wstring> shown, spare;
    std::map<std::wstring, int> size;
};
static bool KnownKey(const std::wstring& k) {
    for (auto n : kMenuKeys) if (k == n) return true;
    return ScriptKey(k);
}
static bool WideKey(const std::wstring& k) { return k == L"gpu" || k == L"prof" || k == L"health" || k == L"power" || k == L"upd"; }
static bool BatteryKey(const std::wstring& k) { return k == L"health" || k == L"power"; }
static std::vector<int> SpanOptions(const std::wstring& k) { return WideKey(k) ? std::vector<int>{2, 4} : std::vector<int>{1, 2, 4}; }
static int SpanOf(const MenuLayout& l, const std::wstring& k) {
    auto it = l.size.find(k);
    if (it != l.size.end())
        for (int n : SpanOptions(k)) if (n == it->second) return n;
    return WideKey(k) && k != L"upd" ? 4 : 2;           // Updates and G-Helper share the last row
}
static double SpanW(int n) { return n * kCell + (n - 1) * kCellGap; }
static double KeyH(const std::wstring& k) { return k == L"gpu" || k == L"prof" ? 64 : 56; }
static bool HasKey(const std::vector<std::wstring>& v, const std::wstring& k) { return std::find(v.begin(), v.end(), k) != v.end(); }

struct FlowPos { double x, y, w, h; int row; };
struct Flow { std::map<std::wstring, FlowPos> pos; int rows = 0; double h = 0; };
// What this laptop has no use for is left out, whatever the layout says; it stays in the saved layout.
static bool Available(const std::wstring& k, bool battery) {
    if (BatteryKey(k)) return battery;
    if (k == L"gpu") return g_dev.dgpu;
    if (k == L"opt") return g_dev.dgpu && g_dev.eco;
    if (k == L"kb") return g_dev.Lights();
    if (k == L"flash") return g_dev.dgpu && g_dev.Lights();
    if (k == L"upd") return g_dev.appUpdates;
    if (ScriptKey(k)) return ScriptOf(k) != nullptr;
    return true;
}
static Flow FlowItems(const MenuLayout& l, const std::vector<std::wstring>& keys, bool battery) {
    Flow f;
    int c = 0;
    double y = 0, rowH = 0;
    std::wstring last;
    bool holes = false;
    auto endRow = [&] {
        if (holes && c == 2 && f.pos[last].x == 0) f.pos[last].w = SpanW(4);     // its neighbour isn't there: take the row
        y += rowH + kCellGap; f.rows++; c = 0; rowH = 0;
    };
    for (auto& k : keys) {
        if (!Available(k, battery)) { holes = true; continue; }
        int n = SpanOf(l, k);
        double h = KeyH(k);
        if (c + n > 4) endRow();
        f.pos[k] = {c * (kCell + kCellGap), y, SpanW(n), h, f.rows};
        last = k;
        c += n;
        rowH = std::max(rowH, h);
        if (c == 4) endRow();
    }
    if (c) endRow();
    f.h = std::max(0.0, y - kCellGap);
    return f;
}
// Whether a change fits: neither the card nor the pad grows past the stage (one that already does may stay as it is).
static constexpr double kMostCardH = 584;
static bool Roomy(const MenuLayout& now, const MenuLayout& was, bool battery, bool pad) {
    double h = FlowItems(now, pad ? now.spare : now.shown, battery).h;
    return pad || h <= kMostCardH || h <= FlowItems(was, pad ? was.spare : was.shown, battery).h;
}

static MenuLayout ParseLayout(const std::wstring& s) {
    MenuLayout l;
    size_t bar = s.find(L'|');
    auto take = [&](const std::wstring& part, std::vector<std::wstring>& out) {
        for (size_t i = 0; i < part.size();) {
            size_t e = part.find(L',', i);
            if (e == std::wstring::npos) e = part.size();
            std::wstring item = part.substr(i, e - i);
            i = e + 1;
            int n = 0;
            if (!item.empty() && item.back() >= L'0' && item.back() <= L'9') { n = item.back() - L'0'; item.pop_back(); }
            if (!KnownKey(item) || HasKey(l.shown, item) || HasKey(l.spare, item)) continue;
            out.push_back(item);
            if (n) l.size[item] = n;
        }
    };
    take(s.substr(0, bar), l.shown);
    if (bar != std::wstring::npos) take(s.substr(bar + 1), l.spare);
    // items the saved layout doesn't know (new in this version) go in after their natural predecessor
    const int count = (int)(sizeof(kMenuKeys) / sizeof(kMenuKeys[0]));
    for (int i = 0; i < count; i++) {
        std::wstring k = kMenuKeys[i];
        if (HasKey(l.shown, k) || HasKey(l.spare, k)) continue;
        size_t at = 0;
        for (int j = i - 1; j >= 0; j--) {
            auto it = std::find(l.shown.begin(), l.shown.end(), kMenuKeys[j]);
            if (it != l.shown.end()) { at = it - l.shown.begin() + 1; break; }
        }
        l.shown.insert(l.shown.begin() + at, k);
        if ((k == L"fn" || k == L"upd") && HasKey(l.shown, L"gh")) l.size.erase(L"gh");     // each needs a neighbour in its row
    }
    return l;
}
static std::wstring FormatLayout(const MenuLayout& l) {
    std::wstring s;
    auto put = [&](const std::vector<std::wstring>& v) {
        for (size_t i = 0; i < v.size(); i++) s += (i ? L"," : L"") + v[i] + std::to_wstring(SpanOf(l, v[i]));
    };
    put(l.shown);
    s += L"|";
    put(l.spare);
    return s;
}

// A drag passing over `hover` (or a gap: "") of one of the two lists. Entering another item takes its place:
// after it when coming from before it, before it otherwise. A gap in the item's own list changes nothing; in
// the other list it goes to the end. Returns whether anything moved.
static bool MoveItem(MenuLayout& l, const std::wstring& key, bool toSpare, const std::wstring& hover) {
    auto& list = toSpare ? l.spare : l.shown;
    auto at = [](std::vector<std::wstring>& v, const std::wstring& k) { return std::find(v.begin(), v.end(), k); };
    bool own = HasKey(list, key);
    if (hover == key || (hover.empty() && own)) return false;
    bool after = false;
    if (!hover.empty()) {
        if (!HasKey(list, hover)) return false;
        after = own && at(list, key) < at(list, hover);
    }
    for (auto* v : {&l.shown, &l.spare}) v->erase(std::remove(v->begin(), v->end(), key), v->end());
    if (hover.empty()) list.push_back(key);
    else list.insert(at(list, hover) + (after ? 1 : 0), key);
    return true;
}
// [layout-end]

struct Scroller;
// one of a big pill's two lines of text. Each slides sideways by itself, and only when it changes
struct PillLine {
    FrameworkElement el{nullptr};
    Media::CompositeTransform xf{nullptr};
    std::wstring cur, want;
    bool sliding = false;
};
struct PillUi {
    Controls::Border pill{nullptr};
    Media::SolidColorBrush bg{nullptr};
    Controls::TextBlock title{nullptr}, sub{nullptr};
    Controls::Border prev{nullptr}, next{nullptr};
    std::wstring prevKey, nextKey;   // what the arrows lead to: a GPU mode, or a profile's number; empty: nowhere
    // What the arrows have picked, shown at once but applied only when no other step has followed for a moment, so
    // stepping past a mode never switches to it
    std::wstring pick;
    DispatcherTimer pickTimer{nullptr};
    bool sent = false;               // applied, and shown until the helper says it is so
    std::shared_ptr<Scroller> name, small;      // the two lines: too long for the room between the arrows, they get smaller or scroll
    // text slides sideways (the widget's label sequence, turned horizontal)
    PillLine top, low;               // the name; the small line under it
    Media::Animation::Storyboard pulse{nullptr};
    double curIdx = -1;
    int lastDir = 1;                 // direction of the last arrow pressed (+1 = next)
    int slideDir = 1;                // which way the text goes; the latest change decides
    // two-colour diagonal stripes: a pending Optimized, a change that is picked or on its way
    Controls::Border stripes{nullptr};
    Media::TranslateTransform stripeShift{nullptr};
    // one period: a | b (centred) | a  ->  a@0, a@lo, b@lo, b@hi, a@hi, a@1  (lo/hi = 0.5 -/+ half b's width)
    Media::GradientStop stop[6]{nullptr, nullptr, nullptr, nullptr, nullptr, nullptr};
    Media::Animation::Storyboard stripeScroll{nullptr}, stripeMove{nullptr}, stripeBlend{nullptr};
    Color stripeA{}, stripeB{};      // the colour being left, the colour being switched to
    double stripeTo = 0;             // b's share, or where it is heading: 0.5 shown, 0 or 1 on their way out
    bool striped = false;
    Controls::Border ring{nullptr};  // keyboard selection ring
    Controls::Grid inner{nullptr};   // arrows and text (tighter when the pill is narrow)
    bool compact = false;
};

// Text that doesn't fit its box scrolls: hold, glide to the end, hold, glide back (ease in/out), forever.
struct Scroller {
    Controls::Canvas box{nullptr};
    Controls::TextBlock text{nullptr};
    Media::TranslateTransform shift{nullptr};
    Media::Animation::Storyboard sb{nullptr};
    double overflow = 0;
    FrameworkElement what{nullptr};          // what moves: the text, or a row that has it
    std::function<void(double)> size;        // sets its font size; none: always as it is
    double full = 0;
    double startMs = 0, onceMs = 0;          // when it set off, and how long until all of it has been shown
    // soft edges, as on the widget's marquee: a short gradient in the tile's colour over each end of
    // the box, shown only on the side where text is cut off (they cross-fade as the text glides)
    Shapes::Rectangle fadeL{nullptr}, fadeR{nullptr};
    Media::GradientStop fadeLStop{nullptr}, fadeLClear{nullptr}, fadeRStop{nullptr}, fadeRClear{nullptr};
    // a bar's line lies on two colours: a second pair for the filled part, and what else moves along with the text
    Shapes::Rectangle fillL{nullptr}, fillR{nullptr};
    Media::GradientStop fillLStop{nullptr}, fillLClear{nullptr}, fillRStop{nullptr}, fillRClear{nullptr};
    Media::TranslateTransform along{nullptr};
};
static constexpr double kFadeW = 14;     // px of each soft edge

struct TileUi {
    std::shared_ptr<Scroller> titleS, subS;
    Controls::Border tile{nullptr};
    Media::SolidColorBrush bg{nullptr};
    Controls::TextBlock icon{nullptr}, title{nullptr}, sub{nullptr};
    Controls::StackPanel txt{nullptr};
    Shapes::Path iconPath{nullptr};  // drawn icon in place of the font glyph (the Optimized bolt)
    Controls::Image pic{nullptr};    // or one the user brought
    bool on = false, enabled = true;
    Color painted = cTileOff;
    std::function<void()> tap;
    Media::Animation::Storyboard pulse{nullptr};   // while its change is being applied
};

// One line of text that changes like the widget's label, small: old text up and out (-6 px, fading,
// 150 ms), new text in from below (+6 px, 170 ms), cubic ease-in-out. A change that arrives mid-slide
// is picked up when the new text comes in.
struct AnimText {
    Controls::TextBlock tb{nullptr};
    Media::TranslateTransform tr{nullptr};
    std::wstring cur, want;
    int phase = 0;                     // 0 still, 1 going out, 2 coming in
    double inT0 = 0;
    Media::Animation::Storyboard sb{nullptr};
};
using AnimTextP = std::shared_ptr<AnimText>;

// a menu bar pill: icon, title over a line of details, over a fill bar (see "battery pills")
struct BarPill {
    Controls::Border pill{nullptr}, fill{nullptr};
    double W = 320;                  // the pill's width (edit mode can halve it)
    double valPct = 0, limPct = 100; // what the fill / the hatch and chevrons show, to redraw at a new width
    bool compact = false;            // 2 cells: fewer details
    Controls::Grid fillContent{nullptr};
    // crosshatch over the charge past the limit (power bar). It lives inside the fill, so it can only
    // show where the fill has already reached.
    Controls::Grid over{nullptr};
    // charging towards the limit: chevrons drifting right across the empty stretch up to the limit
    Controls::Canvas chev{nullptr};
    winrt::Windows::UI::Composition::InsetClip chevInset{nullptr}, overClip{nullptr};
    double overTarget = -1;          // where the hatch's left edge is heading
    double overX0 = -1;              // the limit (px) the hatch was last drawn from
    bool overShown = false;
    bool overFresh = false;          // just opened: the hatch sweeps in after the fill settles
    Media::Animation::Storyboard chevFade{nullptr};
    Media::TranslateTransform chevXf{nullptr};
    Media::Animation::Storyboard chevAnim{nullptr};
    bool chevOn = false;
    double chevX0 = -1, chevX1 = -1; // where the chevrons' ends are or are heading (px)
    Controls::StackPanel txt{nullptr};   // title + details (pulses while a limit is being applied)
    Media::Animation::Storyboard txtPulse{nullptr}, holdPulse{nullptr};
    // title and details, too long for the bar: a little smaller if that is enough, else they scroll between a tile's text edges.
    // Their soft edges lie over the text, not in it: the text is also the mask of the dark copy
    std::shared_ptr<Scroller> line[2];
    Controls::Canvas edge[2]{nullptr, nullptr}, fillEdge[2]{nullptr, nullptr};
    Controls::Canvas tintClip[2]{nullptr, nullptr};
    Controls::Grid tintAt[2]{nullptr, nullptr};      // move along with their line
    Media::SolidColorBrush fillBrush{nullptr};
    // The fill is a full-width layer revealed by a composition inset clip, so it slides on the
    // compositor (smooth, off the UI thread; a Width animation re-ran layout every frame and stuttered).
    // The pill's content is clipped to its rounded shape, so the fill takes the track's ends.
    winrt::Windows::UI::Composition::InsetClip fillClip{nullptr};
    double fillTarget = -1;          // inset the running slide is heading to (-1: none)
    double openDelay = 0, openMs = 0;  // the next slide's delay/duration (set as the menu opens)
    double settleAt = 0;             // when the latest fill slide ends (NowMs clock; hatch and chevrons wait)
    Controls::Grid row{nullptr};     // icon + title + details (hidden while the confirm prompt shows)
    Controls::Grid rowWrap{nullptr}, layers{nullptr}, inkHost{nullptr};
    // dark text inside the fill: the light text rendered live into a surface, used as the mask of a
    // dark colour, on a sprite inside the fill (so the fill's clip trims it at the edge)
    winrt::Windows::UI::Composition::CompositionColorBrush inkColor{nullptr};
    winrt::Windows::UI::Composition::CompositionVisualSurface inkSurface{nullptr};
    winrt::Windows::UI::Composition::SpriteVisual inkSprite{nullptr};
    winrt::Windows::UI::Composition::InsetClip lightClip{nullptr};
    // past the fill the text takes the fill's own colour (lime letters on the track, dark ones on lime): the
    // same words inverted. Details are a step darker. Both follow the fill's colour (SetBarColor).
    Media::SolidColorBrush lightStrong{nullptr}, lightSub{nullptr};
    Color fillTo{};
    BatGlyph bat;                    // battery drawing in the icon's place (see SetBarIcon)
    // the charger rating after the title ("AC adapter  ·  Best"): its own piece, as it changes and tints alone
    Controls::StackPanel titleRow{nullptr};
    Controls::TextBlock tailDot{nullptr};
    AnimTextP tail;
    Controls::Border tailBox{nullptr};
    // red tint over one piece of text, breathing: the same live-copy-as-mask trick as the dark text, above
    // everything, so it colours the letters on the fill and on the track alike
    struct Tint {
        Controls::Border box{nullptr};
        winrt::Windows::UI::Composition::CompositionVisualSurface surface{nullptr};
        winrt::Windows::UI::Composition::SpriteVisual sprite{nullptr};
        bool on = false;
    };
    Tint tailTint, drainTint;        // the rating word; the watts while plugged in and draining
    // the rating slides in after the title once the menu is up (520 ms); a good one then glints: a soft
    // band of light passes over its letters (2.2 s, 1.1 s rest)
    Controls::StackPanel tailWrap{nullptr};
    Media::TranslateTransform tailX{nullptr};
    bool tailShown = false, tailReady = false;   // ready: in its place, so the tint and glint can lie over it
    winrt::Windows::UI::Composition::SpriteVisual glint{nullptr};
    winrt::Windows::UI::Composition::CompositionLinearGradientBrush glintBand{nullptr};
    bool glintOn = false;
    float glintW = 0;
    // plugging in while the menu is open: one band of light along the fill (900 ms)
    Controls::Grid plugHost{nullptr};
    winrt::Windows::UI::Composition::SpriteVisual plug{nullptr};
    winrt::Windows::UI::Composition::CompositionLinearGradientBrush plugBand{nullptr};
    Controls::Grid tintHost{nullptr};
    Controls::StackPanel details{nullptr};
    Controls::TextBlock icon{nullptr}, dot[2]{nullptr, nullptr};
    Media::TranslateTransform dotTr[2]{nullptr, nullptr};
    AnimTextP title, seg[3];
    Controls::Border segBox[3]{nullptr, nullptr, nullptr};   // fixed hover/click target around each piece
    // the details line changes as one: see SetBarDetails
    std::wstring dWant[3], dCur[3];
    int dPhase = 0;                  // 0 still, 1 changed pieces going out, 2 coming in / gliding
    Media::Animation::Storyboard dSb{nullptr};
    int hover = -1;                  // which detail is under the pointer (shows its alternative)
    double fillPx = 0;               // where the fill is heading (text over it turns dark)
    bool lavender = false;           // slider-mode text colours (kept for re-inking after a swap)
    int ink[7] = {-1, -1, -1, -1, -1, -1, -1};   // current colour per text piece (0 track, 1 fill, 2 lavender)
    bool hoverable[3] = {false, false, false}, hoverWired = false;
    double slideFrom = 0, slideTo = 0, slideT0 = 0, slideDur = 0;   // the running fill slide, followed by the clock
    bool slideHold = false;          // that front keeps its top speed to the end (chevrons past the fill)
    bool slideCap = false;           // opening sweep: the fill stops at its value while the front runs on
    // Opening: one front sweeps from the left (property "F" here); the fill shows up to min(F, charge),
    // the hatch rides inside the fill, and the chevrons show from the charge up to min(F, limit).
    winrt::Windows::UI::Composition::CompositionPropertySet sweep{nullptr};
    bool sweepOpen = false;          // set while OpenMenu refreshes the bars
    double sweepDelay = 0, sweepMs = 0;
};

// One item of the menu: its live self on the card and its entry in the spare pad (icon, name, what it
// does). Both sit in fixed-size boxes that the layout places; edit mode lays a cover (drag), a ring and a
// size tab over them.
struct MenuSlot {
    std::wstring key;
    PillUi* pill = nullptr;
    BarPill* bar = nullptr;
    TileUi* tile = nullptr;
    struct Side {                          // [0] live, on the card; [1] entry, in the pad
        Controls::Grid box{nullptr};
        Media::CompositeTransform xf{nullptr};     // opening rise, lift while dragged
        Controls::Border cover{nullptr}, ring{nullptr};
        Controls::Canvas tab{nullptr};
        Shapes::Path tabArc{nullptr};
        Controls::Border pencil{nullptr};  // the user's own buttons: to change it
        Tween x, y;                        // px: x in its card; y from the items'' bottom (live) or top (entry)
    } side[2];
    Controls::StackPanel entryText{nullptr};
    Controls::TextBlock entryIcon{nullptr}, entryName{nullptr};
    Controls::Image entryPic{nullptr};
    std::shared_ptr<Scroller> entryLine;
    Tween w, lift;
    int row = 0;
    bool compact = false;                  // 2 cells or fewer: the short version
    bool going = false;                    // into the trash can: shrinking, then gone
};

// what it can say, what the tick does, and what it is called when counted ("+ 2 statistic errors"; see ActionFrames)
struct ActionItem { std::wstring key, text, ask, type; bool error = false; };

// The Pending actions bar: something waits on you: a queued mode that needs a restart, or a problem. A thin
// bar, amber for advice and red for errors, last in the card: glyph, text, chevron; clicked, it asks first, with a cross and a tick.
struct ActionUi {
    Controls::Grid root{nullptr};
    Controls::Border bar{nullptr};
    Media::SolidColorBrush bg{nullptr};
    Color base = cBurnt;                   // amber: worth knowing; red: something isn't working
    Media::RotateTransform rot{nullptr};
    Controls::TextBlock head{nullptr}, chev{nullptr};
    AnimTextP tail;
    Controls::StackPanel ask{nullptr};
    Media::TranslateTransform askX{nullptr};
    Tween e, turn;                         // grown in 0..1; the glyph's one turn as it appears
    bool on = false, asking = false;
    bool ultimate = false;                 // the arrow to Ultimate was used while Eco waits on Linux: the bar asks first
    int install = 0;                       // the Updates tile was clicked: the bar asks before this many are installed; -1: one to do yourself
    std::wstring text, cur;
    ActionItem item;                       // the one showing
    std::vector<ActionItem> frames;        // the worst one, then the rest counted by type; the bar flips through them
    DispatcherTimer flip{nullptr};
    bool hover = false;                    // no flipping under the pointer
    Controls::Canvas turnGlyph{nullptr};
    Controls::TextBlock warn{nullptr};     // instead of the reboot glyph, for problems
    Controls::Grid mark{nullptr};          // holds both glyphs; moves with the text when they swap
    Media::TranslateTransform markY{nullptr};
    Anim::Storyboard markSb{nullptr}, warnSb{nullptr};
    wchar_t markGlyph = 0xE7BA;            // which glyph it should show: an icon, or 0 for the reboot glyph
    Controls::StackPanel txt{nullptr};
    std::shared_ptr<Scroller> line;        // the text row: scrolls when it is too long
    Controls::Canvas tux{nullptr};         // ends the line in place of the system's name
    Media::TranslateTransform tuxY{nullptr};
    Anim::Storyboard tuxSb{nullptr};
    bool tuxOn = false;
    Anim::Storyboard pulse{nullptr};       // while the widget's own update is under way
};

// the settings window (see "Settings window")
struct OptionUi {
    std::wstring key;
    Controls::Border box{nullptr};
    Controls::TextBlock text{nullptr};
    Media::SolidColorBrush bg{nullptr}, ink{nullptr};
    std::shared_ptr<bool> lit = std::make_shared<bool>(false);      // on, for its hover
    bool on = false, set = false;
};
struct SwitchUi {
    std::wstring key;
    Controls::Grid row{nullptr};
    Controls::TextBlock desc{nullptr};
    Media::SolidColorBrush track{nullptr}, knob{nullptr};
    Media::TranslateTransform x{nullptr};
    bool on = false;
    int section = 0;
};
struct ServiceUi {                         // G-Helper, the helper: a light, how it is, and what can be done about it
    Shapes::Ellipse light{nullptr};
    Controls::TextBlock desc{nullptr}, act{nullptr};
    Controls::Border btn{nullptr};
};
struct FeatureUi { Controls::TextBlock mark{nullptr}, how{nullptr}; };
struct SettingRow {                        // a row and what drops down from it
    Controls::Border head{nullptr}, wrap{nullptr};
    Controls::StackPanel body{nullptr};
    Controls::TextBlock sub{nullptr};
    Media::RotateTransform turn{nullptr};
    Media::RectangleGeometry clip{nullptr};
    std::wstring filled;                   // what is in it
    std::vector<std::shared_ptr<Scroller>> lines;      // its descriptions
    std::shared_ptr<Scroller> subLine;
    double h = 0;
    Tween e;                               // 0 shut, 1 open
};
// a pill with arrows for a choice of a few (Position's): its words slide the way the arrow points, as the mode pills' do
struct StepperUi {
    Controls::Border box{nullptr}, prev{nullptr}, next{nullptr}, ring{nullptr};
    Controls::StackPanel mid{nullptr};
    Controls::TextBlock title{nullptr}, sub{nullptr};
    Media::CompositeTransform xf{nullptr};
    std::vector<std::pair<std::wstring, std::wstring>> choices;      // key, name
    std::wstring now, wantTitle, wantSub, curTitle, curSub;
    std::function<void(const std::wstring&)> pick;
    int at = -1, dir = 1;
    bool sliding = false;
};
struct SettingsUi {
    Controls::Canvas group{nullptr};
    Media::TranslateTransform xf{nullptr};
    Controls::Border plate{nullptr}, gear{nullptr}, copy{nullptr}, remove{nullptr};
    Controls::TextBlock caption{nullptr}, gearGlyph{nullptr}, laptop{nullptr}, value[4] = {nullptr, nullptr, nullptr, nullptr};
    Controls::StackPanel rows{nullptr}, info{nullptr};
    Media::SolidColorBrush gearBg{nullptr};
    SettingRow row[5];                     // the last has no row of its own: the language chip opens it
    ServiceUi ghelper, helper, dual;
    std::vector<FeatureUi> features;
    Controls::Border importBtn{nullptr}, pickBtn{nullptr};
    std::wstring note;                     // why a font couldn't be used
    std::vector<OptionUi> fonts, weights, langs, same;
    // Appearance: the colours, and the picker for one's own in the font's place
    std::vector<std::pair<std::wstring, Controls::Border>> dots;       // by colour, in the ring of the chosen one; "own" the last
    Shapes::Ellipse ownDot{nullptr}, fieldKnob{nullptr}, hueKnob{nullptr};
    Controls::StackPanel fontPart{nullptr};
    Controls::Canvas picker{nullptr};
    Controls::Border field{nullptr}, hue{nullptr};
    Media::SolidColorBrush fieldBg{nullptr};
    Controls::TextBox hex{nullptr};
    Tween pickE;
    double pickH = 0, pickS = 0.5, pickV = 1;
    bool picking = false;
    int pickDrag = 0;                      // 1 on the field, 2 on the strip
    std::shared_ptr<StepperUi> where, place;           // Position: which display, and where in its taskbar
    int stepKey = 0, stepOver = -1;                    // the one the arrow keys are on, the one under the pointer (0, 1)
    bool stepNav = false;                              // arrow keys in use: it has a ring
    Controls::Border chip{nullptr};        // the language, on the caption's line
    Controls::TextBlock chipText{nullptr};
    std::vector<SwitchUi> switches;
    AnimTextP copyText;
    DispatcherTimer copyTimer{nullptr};
    int open = -1;
    bool on = false, shown = false, sure = false;      // sure: asked once about queueing on an untested laptop
};

// "Add your own": the pill at the foot of the pad, and the form. The pad shrinks to the form and is its box; pill and hidden
// items make way. All of that is one movement: e, from the pill (0) to the form (1).
struct AddUi {
    Controls::Border pill{nullptr}, box{nullptr}, edge{nullptr};
    Media::SolidColorBrush bg{nullptr}, line{nullptr};
    Controls::ScrollViewer mid{nullptr};       // what is between the name and the buttons: scrolls if there is too much
    Controls::StackPanel midIn{nullptr}, say{nullptr}, saveIn{nullptr};
    Controls::TextBlock sayGlyph{nullptr}, saveWarn{nullptr};
    Media::TranslateTransform saveY{nullptr};
    std::wstring saveNow, saveWant;            // what the button says, and is to say
    bool saveBad = false, saveBadWant = false, saveRolls = false;
    DispatcherTimer refusedTimer{nullptr};
    Media::RectangleGeometry clip{nullptr}, lookClip{nullptr};
    Controls::Grid rest{nullptr}, trash{nullptr}, lookBox{nullptr}, iconGrid{nullptr};
    Controls::TextBlock trashGlyph{nullptr}, trashText{nullptr}, iconError{nullptr};
    Controls::Image pic{nullptr};
    Controls::Border iconX{nullptr};
    Controls::Canvas pages{nullptr};
    Media::TranslateTransform shift{nullptr};
    Controls::StackPanel page[2]{nullptr, nullptr}, look{nullptr};
    Controls::TextBlock head[2]{nullptr, nullptr}, sayText{nullptr}, glyph{nullptr}, removeText{nullptr}, nextText{nullptr}, saveText{nullptr}, types{nullptr}, file{nullptr},
        script{nullptr}, error{nullptr};
    Controls::TextBox name{nullptr};
    Media::SolidColorBrush roundBg{nullptr};
    std::vector<std::pair<std::wstring, Controls::Border>> icons, colors;
    Controls::Border round{nullptr}, hue{nullptr}, remove{nullptr}, drop{nullptr}, save{nullptr};
    Controls::Grid fileRow{nullptr};
    Controls::StackPanel full{nullptr};
    Controls::ScrollViewer read{nullptr};
    Shapes::Ellipse knob{nullptr};
    SwitchUi admin, ask;
    Tween e, h, x, lookE;                      // h: the form's height; x: which page; lookE: icons and colours, 0..1
    double base[2] = {0, 0};                   // each page's height without them
    Media::Animation::Storyboard pulse{nullptr};
    DispatcherTimer timer{nullptr};
    bool over = false, shown = false, dragHue = false;
};

struct MenuUi {
    Controls::Primitives::Popup popup{nullptr};
    Controls::Border card{nullptr};
    Media::CompositeTransform cardXf{nullptr};
    // the stage (see "The menu's stage"): one fixed-size popup with the card and, in edit mode, the spare pad
    Controls::Canvas stage{nullptr}, cardGroup{nullptr}, padGroup{nullptr}, padItems{nullptr}, padPlus{nullptr};
    Controls::Border pad{nullptr}, editBtn{nullptr};
    Controls::TextBlock padCaption{nullptr}, editGlyph{nullptr};
    Media::SolidColorBrush editBg{nullptr};
    Media::TranslateTransform padXf{nullptr};
    double cardX = 0, padX = 0;
    double screenH = 0;                // how tall the screen is; the card is drawn no taller than half of it (see FitTo)
    Tween fit;                         // how large it is drawn
    Media::ScaleTransform cardFit{nullptr};
    Edge edge = kBottom;               // the taskbar's: the menu opens away from it
    MenuLayout layout;
    SettingsUi set;
    AddUi add;
    std::map<std::wstring, std::unique_ptr<TileUi>> own;       // the user's own buttons, by key; kept until the menu goes
    std::wstring armed;                // the one that asks "Confirm?" or "Stop?"
    std::wstring trash;                // right-clicked in the pad: the pill is a trash can for it
    bool trashDrag = false, trashHot = false;                  // so it is while one of them is dragged; over it
    double pressX = 0, pressY = 0;
    DispatcherTimer trashTimer{nullptr};
    std::map<std::wstring, Media::Imaging::WriteableBitmap> pics;      // icons the user brought, by id and ink
    DispatcherTimer armTimer{nullptr};
    std::vector<std::unique_ptr<MenuSlot>> slots;
    int rowCount = 0;
    bool batAvail = true;              // no battery: its two bars are left out
    Tween shownH, padHt;               // height of the items on the card; of the pad, without a form that needs more (PadH)
    double spareH = 0, padScroll = 0, padGoal = 0, padTau = 70, padTickAt = 0;      // the hidden items scroll in what is left of it
    Tween padS;                        // that scroll while the form moves
    Media::RectangleGeometry padClip{nullptr};
    Shapes::Rectangle padBar{nullptr};
    ActionUi action;
    bool editing = false, padShown = false, settled = false;
    std::wstring dragKey, lastHover;   // the item being dragged; the one it last made way for
    bool dragLive = true;              // the look it has now: as on the card, or as in the pad
    double dragX = 0, dragY = 0, dragOffX = 0, dragOffY = 0;
    bool sizing = false, sizeMoved = false;
    int sizeSide = 0;                  // on the card (0) or in the pad (1)
    double sizeLeft = 0;
    std::wstring lastSource;           // to spot plugging in while the menu is open
    winrt::Windows::UI::Xaml::DispatcherTimer tailTimer{nullptr};
    Controls::TextBlock permText{nullptr};
    std::vector<std::pair<Controls::TextBlock, const wchar_t*>> said;      // see Say
    Media::SolidColorBrush onFill = Brush(cTileOn), onInk = Brush(cTextOn);    // the scheme's, for what never changes otherwise
    std::vector<Media::SolidColorBrush> onSoft;        // its ink as a faint fill: the buttons on the charge limit's bar
    bool mainOver[2] = {false, false};                 // the pointer is over the form's Next / Add
    Media::SolidColorBrush mainBg[2]{nullptr, nullptr};
    Controls::Border onceBtn{nullptr}, permBtn{nullptr};
    PillUi gpu, prof;
    TileUi kb, flash, gh, opt, fn;
    // battery: health and power bar pills (see "battery pills")
    BarPill health, power;
    // software updates: click once to be asked, again to start (see RefreshUpdates)
    BarPill upd;
    bool updPress = false;
    // charge-limit slider (the health bar turns into it when "Limit" is clicked)
    bool batSlider = false, batDragging = false, batConfirm = false, limPress = false;
    int batSliderVal = 80, batPending = -1;           // pending: sent, until the helper reports it done
    double batPendingAt = 0;
    int barLimit = -1;                 // the limit the power bar draws: changes only once one is applied
    winrt::Windows::UI::Xaml::DispatcherTimer batPendingTimer{nullptr};
    // "100 %?" prompt: Once | Confirm? (pulsing) | Permanently
    Controls::Grid batConfirmRow{nullptr};
    Controls::TextBlock batConfirmText{nullptr};
    Media::Animation::Storyboard batConfirmPulse{nullptr};
    bool open = false, closing = false;
    double openT0 = 0;                 // when it last opened (rows are still rising for ~560 ms)
    Anim::Storyboard sb{nullptr};
    std::vector<std::shared_ptr<Scroller>> scrollers;
    // arrow keys: Left/Right switch the pill under the pointer; pointer elsewhere, Up/Down pick a pill
    // (GPU first) and a ring shows which one
    Controls::ContentControl host{nullptr};   // focusable wrapper around the card, receives the keys
    int keyPill = 0, overPill = -1;
    bool keyNav = false;
};
static std::unique_ptr<MenuUi> g_menu;
static double MenuMs(double ms);
// open, not closing, rows done rising: text changes animate; before that they are just set
static bool MenuSettled() {
    return g_menu && g_menu->open && !g_menu->closing && AnimScale() > 0 && g_menu->settled;
}

static void FadeTo(UIElement e, double to, int ms);
static void LayoutMenu(bool animate);
static void RefreshAction();
static void UpdateRings() {
    if (!g_menu) return;
    auto& m = *g_menu;
    PillUi* pills[2] = {&m.gpu, &m.prof};
    for (int i = 0; i < 2; i++) {
        bool sel = m.keyNav && m.keyPill == i && m.overPill < 0;
        FadeTo(pills[i]->ring, sel ? 0.9 : 0.0, 180);
    }
}

// a text that never changes, except with the language
static void Say(Controls::TextBlock const& t, const wchar_t* en) {
    t.Text(Tr(en));
    g_menu->said.push_back({t, en});
}

static void StopScroll(Scroller& s) {
    if (s.sb) { s.sb.Stop(); s.sb = nullptr; }
    s.shift.X(0);
    if (s.along) s.along.X(0);
    s.overflow = 0;
    for (auto& r : {s.fadeL, s.fadeR, s.fillL, s.fillR}) if (r) r.Opacity(0);
}

// the soft edges take the colour of whatever is behind the text (the tile, on or off), changing with
// the tile's own colour (same 350 ms ease) so no edge shows as a band while the tile turns on or off
static void AnimateStop(Media::GradientStop s, Color to, bool animate, int ms = 350) {
    if (!animate || AnimScale() == 0 || s.Color() == to) { s.Color(to); return; }
    Anim::ColorAnimation a;
    a.To(to);
    a.Duration(DurationHelper::FromTimeSpan(std::chrono::milliseconds(ms)));
    a.EnableDependentAnimation(true);
    Anim::CubicEase e;
    e.EasingMode(Anim::EasingMode::EaseInOut);
    a.EasingFunction(e);
    Anim::Storyboard::SetTarget(a, s);
    Anim::Storyboard::SetTargetProperty(a, L"Color");
    Anim::Storyboard sb;
    sb.Children().Append(a);
    sb.Begin();
}

static void SetScrollEdge(Scroller& s, Color bg, bool animate = false, int ms = 350) {
    Color clear = bg;
    clear.A = 0;
    AnimateStop(s.fadeLStop, bg, animate, ms); AnimateStop(s.fadeLClear, clear, animate, ms);
    AnimateStop(s.fadeRStop, bg, animate, ms); AnimateStop(s.fadeRClear, clear, animate, ms);
}

static void SetFillEdge(Scroller& s, Color c, bool animate) {
    AnimateStop(s.fillLStop, c, animate); AnimateStop(s.fillLClear, Alpha(c, 0), animate);
    AnimateStop(s.fillRStop, c, animate); AnimateStop(s.fillRClear, Alpha(c, 0), animate);
}

static void RefreshScroll(Scroller& s) {
    double bw = std::isnan(s.box.Width()) ? s.box.ActualWidth() : s.box.Width(), h = s.box.Height();
    if (bw <= 0) return;
    Media::RectangleGeometry clip;
    clip.Rect(wf::Rect{0, -2, (float)bw, (float)(h + 4)});
    s.box.Clip(clip);
    auto need = [&] { s.what.Measure(wf::Size{INFINITY, INFINITY}); return (double)s.what.DesiredSize().Width; };
    if (s.size) s.size(s.full);
    double ov = need() - bw;
    if (s.size && ov > 0 && (ov + bw) * 0.88 <= bw) {      // nearly fits: rather a little smaller than moving
        s.size(s.full * bw / (ov + bw) - 0.05);
        ov = need() - bw;
    }
    // edges: a 14 px gradient at each end of the box
    for (auto& r : {s.fadeL, s.fadeR, s.fillL, s.fillR}) {
        if (!r) continue;
        r.Width(kFadeW);
        r.Height(h + 4);
        Controls::Canvas::SetTop(r, -2);
        Controls::Canvas::SetLeft(r, r == s.fadeL || r == s.fillL ? 0 : bw - kFadeW);
    }
    if (ov <= 1 || !g_menu || !g_menu->open) { StopScroll(s); return; }
    if (AnimScale() == 0) {                   // no animation: still soften the cut-off end
        StopScroll(s);
        s.fadeR.Opacity(1);
        if (s.fillR) s.fillR.Opacity(1);
        return;
    }
    if (s.sb && std::abs(ov - s.overflow) < 0.5) return;   // already scrolling this text
    StopScroll(s);
    s.overflow = ov;
    double hold = 1.4, travel = std::max(0.8, (ov + 2) / 28.0);   // ~28 px/s
    auto ms = [](double sec) { return wf::TimeSpan(std::chrono::milliseconds((int64_t)(sec * 1000))); };
    // one timeline for the text and both edges: hold at the start (only the right edge soft), glide to
    // the end (left edge fades in, right edge fades out, sine ease-in-out), hold, glide back, repeat.
    auto track = [&](DependencyObject target, const wchar_t* prop, double atStart, double atEnd) {
        Anim::DoubleAnimationUsingKeyFrames a;
        auto key = [&](double at, double v, bool eased) {
            if (eased) {
                Anim::EasingDoubleKeyFrame k;
                k.KeyTime(Anim::KeyTimeHelper::FromTimeSpan(ms(at)));
                k.Value(v);
                Anim::SineEase e;
                e.EasingMode(Anim::EasingMode::EaseInOut);
                k.EasingFunction(e);
                a.KeyFrames().Append(k);
            } else {
                Anim::DiscreteDoubleKeyFrame k;
                k.KeyTime(Anim::KeyTimeHelper::FromTimeSpan(ms(at)));
                k.Value(v);
                a.KeyFrames().Append(k);
            }
        };
        key(0, atStart, false);
        key(hold, atStart, false);
        key(hold + travel, atEnd, true);
        key(2 * hold + travel, atEnd, false);
        key(2 * hold + 2 * travel, atStart, true);
        a.RepeatBehavior(Anim::RepeatBehaviorHelper::Forever());
        Anim::Storyboard::SetTarget(a, target);
        Anim::Storyboard::SetTargetProperty(a, prop);
        return a;
    };
    s.sb = Anim::Storyboard();
    s.sb.Children().Append(track(s.shift, L"X", 0, -(ov + 2)));
    s.sb.Children().Append(track(s.fadeL, L"Opacity", 0, 1));
    s.sb.Children().Append(track(s.fadeR, L"Opacity", 1, 0));
    if (s.along) s.sb.Children().Append(track(s.along, L"X", 0, -(ov + 2)));
    if (s.fillL) s.sb.Children().Append(track(s.fillL, L"Opacity", 0, 1));
    if (s.fillR) s.sb.Children().Append(track(s.fillR, L"Opacity", 1, 0));
    s.sb.Begin();
    s.startMs = NowMs();
    s.onceMs = (2 * hold + travel) * 1000;
}

static double MenuMs(double ms) { return ms * AnimScale(); }

static Anim::DoubleAnimation DA(DependencyObject target, const wchar_t* prop, double from, double to, double ms,
                                double delayMs, Anim::EasingMode mode) {
    Anim::DoubleAnimation a;
    a.From(from);
    a.To(to);
    a.Duration(DurationHelper::FromTimeSpan(std::chrono::milliseconds((int64_t)MenuMs(ms))));
    a.BeginTime(wf::TimeSpan(std::chrono::milliseconds((int64_t)MenuMs(delayMs))));
    Anim::CubicEase e;
    e.EasingMode(mode);
    a.EasingFunction(e);
    Anim::Storyboard::SetTarget(a, target);
    Anim::Storyboard::SetTargetProperty(a, prop);
    return a;
}

static bool g_colorNow = false;                        // the scheme follows the pointer: no blending on the way
static void AnimateColor(Media::SolidColorBrush b, Color to, int ms = 350) {
    if (AnimScale() == 0) { b.Color(to); return; }
    if (g_colorNow) ms = 1;
    Anim::ColorAnimation a;
    a.To(to);
    a.Duration(DurationHelper::FromTimeSpan(std::chrono::milliseconds(ms)));
    a.EnableDependentAnimation(true);
    Anim::CubicEase e;
    e.EasingMode(Anim::EasingMode::EaseInOut);
    a.EasingFunction(e);
    Anim::Storyboard::SetTarget(a, b);
    Anim::Storyboard::SetTargetProperty(a, L"Color");
    Anim::Storyboard sb;
    sb.Children().Append(a);
    sb.Begin();
}

// Text that doesn't fit where it is gets smaller, to 70 %, before anything is cut: whatever the language, the font or the width of
// its tile. A size given from outside counts as its full size. For titles, numbers and states, which have to be seen at once; rows
// of several sit in a Viewbox instead (Snug). Sentences and names that may be longer scroll (MakeLine).
static void FitItself(Controls::TextBlock const& t) {
    struct Room { double full, room = 0; bool ours = false; };
    auto r = std::make_shared<Room>(Room{t.FontSize()});
    auto size = [r](Controls::TextBlock const& t, double s) { r->ours = true; t.FontSize(s); r->ours = false; };
    auto fit = [r, size](Controls::TextBlock const& t) {
        if (r->room <= 0) return;
        size(t, r->full);
        for (int i = 0; i < 3; i++) {
            t.Measure(wf::Size{INFINITY, INFINITY});
            double need = t.DesiredSize().Width - t.Margin().Left - t.Margin().Right;
            if (need <= r->room || t.FontSize() <= r->full * 0.7) break;
            size(t, std::max(r->full * 0.7, t.FontSize() * r->room / need - 0.05));
        }
        t.InvalidateMeasure();
    };
    t.RegisterPropertyChangedCallback(Controls::TextBlock::FontSizeProperty(), [r](DependencyObject const& o, auto&&) {
        if (!r->ours) { r->full = o.as<Controls::TextBlock>().FontSize(); r->room = 0; }
    });
    t.RegisterPropertyChangedCallback(Controls::TextBlock::TextProperty(), [r, fit](DependencyObject const& o, auto&&) {
        auto t = o.as<Controls::TextBlock>();
        if (t.FontSize() < r->full) fit(t);             // it had to shrink before: from its full size again, at once
    });
    t.IsTextTrimmedChanged([r, fit](Controls::TextBlock const& t, auto&&) {
        if (!t.IsTextTrimmed() || t.TextWrapping() != TextWrapping::NoWrap || t.FontSize() <= r->full * 0.7) return;
        r->room = t.ActualWidth();
        fit(t);
    });
}
static Controls::TextBlock MenuText(double size, uint16_t weight, Color c) {
    Controls::TextBlock t;
    t.FontFamily(UiFont());
    t.FontWeight(winrt::Windows::UI::Text::FontWeight{weight});
    t.FontSize(size);
    t.Foreground(Brush(c));
    t.TextWrapping(TextWrapping::NoWrap);
    t.TextTrimming(TextTrimming::CharacterEllipsis);
    t.IsHitTestVisible(false);
    FitItself(t);
    return t;
}

// a round, hover-highlighted hit area
static Controls::Border RoundButton(double size, const wchar_t* glyph, Color fg, std::function<void()> onTap) {
    Controls::Border b;
    b.Width(size);
    b.Height(size);
    b.CornerRadius(CornerRadius{size / 2, size / 2, size / 2, size / 2});
    auto bg = Brush(Color{0x1F, 0, 0, 0});
    b.Background(bg);
    Controls::TextBlock g;
    g.Text(glyph);
    g.FontFamily(Media::FontFamily(kIconFont));
    g.FontSize(size * 0.4);
    g.Foreground(Brush(fg));
    g.HorizontalAlignment(HorizontalAlignment::Center);
    g.VerticalAlignment(VerticalAlignment::Center);
    g.IsHitTestVisible(false);
    b.Child(g);
    b.PointerEntered([bg](auto&&, auto&&) { AnimateColor(bg, Color{0x38, 0, 0, 0}, 140); });
    b.PointerExited([bg](auto&&, auto&&) { AnimateColor(bg, Color{0x1F, 0, 0, 0}, 140); });
    b.Tapped([onTap](auto&&, Input::TappedRoutedEventArgs const& e) {
        e.Handled(true);
        onTap();
    });
    return b;
}

static void SetArrow(Controls::Border b, bool enabled) {
    b.Opacity(enabled ? 1.0 : 0.25);
    b.IsHitTestVisible(enabled);
}

// ---- what the two pills step through ----
struct Stop { std::wstring key; std::vector<std::string> cmds; };      // cmds: what it takes to get there from here; none: it is where we are

// GPU: Eco, Hybrid, Ultimate, as far as they can be reached. Nothing is left out for the current mode: what can't switch
// live (anything to or from Ultimate) goes through the reboot flow, or to G-Helper's window where queueing is off.
static std::vector<Stop> GpuStops() {
    auto& w = *g_w;
    if (!g_dev.dgpu) return {};
    if (w.mode == L"eco") return {{L"eco", {}}, {L"hybrid", {"gpu standard"}}};
    if (w.mode == L"hybrid") {
        if (w.pending == L"eco") return {{L"eco", {}}, {L"hybrid", {"gpu standard"}}};      // Eco after boot, still on its way
        const bool queued = w.pending == L"ultimate";
        std::vector<Stop> v;
        if (g_dev.eco) v.push_back({L"eco", {"gpu eco"}});
        v.push_back({L"hybrid", {}});
        if (queued) for (auto& s : v) s.cmds.insert(s.cmds.begin(), "mux cancel");
        if (queued) v.push_back({L"ultimate", {}});
        else if (g_dev.mux) v.push_back({L"ultimate", {g_dev.queue ? "mux ultimate" : "open"}});     // under Optimized this ends it, as a manual pick does
        return v;
    }
    if (!g_dev.queue) return {{L"hybrid", {"open"}}, {L"ultimate", {}}};
    // booted Ultimate: Hybrid (or Optimized) and Eco are both "after reboot"
    std::vector<Stop> v{{L"hybrid", {"mux hybrid"}}, {L"ultimate", {"mux cancel"}}};
    if (g_dev.eco) v.insert(v.begin(), {L"eco", {"mux eco"}});
    for (auto& s : v) if (s.key == (w.pending.empty() ? w.mode : w.pending)) s.cmds.clear();
    return v;
}

// profiles: Silent, Balanced, Turbo, then G-Helper's custom ones that can be picked, and the running one in any case
static std::vector<Stop> ProfileStops() {
    auto& w = *g_w;
    const int at = w.profSwitching >= 0 ? w.profSwitching : w.profId;
    std::vector<Stop> v;
    auto add = [&](int id, std::string cmd) {
        v.push_back({std::to_wstring(id), {}});
        if (id != at) v.back().cmds.push_back("profile " + cmd);
    };
    add(0, "silent"); add(1, "balanced"); add(2, "turbo");
    for (auto& c : g_customs) if (c.direct || c.id == w.profId) add(c.id, std::to_string(c.id));
    return v;
}
static const Stop* StopOf(const std::vector<Stop>& v, const std::wstring& key) {
    for (auto& s : v) if (s.key == key) return &s;
    return nullptr;
}

// Where the arrows lead, from what is picked or else from where we are. A pick that can't be reached any more is dropped.
static void SetStops(PillUi& p, const std::vector<Stop>& v, const std::wstring& here, bool canStep) {
    const Stop* picked = StopOf(v, p.pick);
    if (!canStep || !picked || (p.sent && picked->cmds.empty())) {
        p.pick.clear();
        p.sent = false;
    }
    p.prevKey.clear();
    p.nextKey.clear();
    const std::wstring& at = p.pick.empty() ? here : p.pick;
    for (size_t i = 0; canStep && i < v.size(); i++) {
        if (v[i].key != at) continue;
        if (i > 0) p.prevKey = v[i - 1].key;
        if (i + 1 < v.size()) p.nextKey = v[i + 1].key;
    }
    SetArrow(p.prev, !p.prevKey.empty());
    SetArrow(p.next, !p.nextKey.empty());
}

static constexpr int kPickMs = 700;      // longer than it takes to swipe again

// The pick stands: send it, and show the switch at once (the helper confirms it).
static void ApplyPick(bool isGpu) {
    if (!g_menu || !g_w) return;
    auto& pu = isGpu ? g_menu->gpu : g_menu->prof;
    if (pu.pickTimer) pu.pickTimer.Stop();
    if (pu.pick.empty()) return;
    const std::wstring key = pu.pick;
    const auto stops = isGpu ? GpuStops() : ProfileStops();
    const Stop* to = StopOf(stops, key);
    const bool send = !pu.sent && to && !to->cmds.empty() && g_connected;
    // a queued mode shows once the helper has it: until then the pick stays, a few seconds at most
    pu.sent = send && isGpu && to->cmds.back().rfind("gpu ", 0) != 0;
    if (pu.sent && pu.pickTimer) {
        pu.pickTimer.Interval(std::chrono::seconds(4));
        pu.pickTimer.Start();
    }
    if (!pu.sent) pu.pick.clear();
    if (send) {
        for (auto& c : to->cmds) SendCommand(c);
        if (!isGpu) EachCopy([&] { SetProfSwitching(_wtoi(key.c_str())); });      // the ring breathes
        else if (!pu.sent)
            EachCopy([&] {
                g_w->switching = key;
                g_w->autoOpt = false;        // a manual pick ends Optimized (the helper confirms)
                MaybeStartSwitchWait();      // the widget starts "Switching" now
            });
    }
    RefreshMenu();
}

static void AskUltimate(bool on);
// A pill's ‹ or › (clicked, swiped, or an arrow key): one step on, applied once the steps have stopped.
static void StepPill(bool isGpu, bool next) {
    if (!g_menu || !g_w) return;
    auto& pu = isGpu ? g_menu->gpu : g_menu->prof;
    const std::wstring key = next ? pu.nextKey : pu.prevKey;      // a copy: RefreshMenu below sets them again
    if (key.empty()) return;                         // end of the row, or the pill is busy
    if (isGpu) {
        const auto stops = GpuStops();
        const Stop* to = StopOf(stops, key);
        const std::string first = to && !to->cmds.empty() ? to->cmds[0] : "";
        // These two switch nothing yet, so they don't wait. Ultimate, with the block for Linux's Eco still in place, leaves
        // Linux without its display driver: that is asked first. What can't be done from here, G-Helper can.
        if ((first == "mux ultimate" && g_dev.linuxEco) || first == "open") {
            pu.pick.clear();
            if (pu.pickTimer) pu.pickTimer.Stop();
            RefreshMenu();
            if (first != "open") { AskUltimate(true); return; }
            AllowSetForegroundWindow(ASFW_ANY);
            SendCommand(first);
            CloseMenu();
            return;
        }
        if (g_menu->action.ultimate) AskUltimate(false);
    }
    pu.lastDir = next ? 1 : -1;
    pu.pick = key;
    pu.sent = false;
    if (!pu.pickTimer) {
        pu.pickTimer = DispatcherTimer();
        pu.pickTimer.Tick([isGpu](auto&&, auto&&) { ApplyPick(isGpu); });
    }
    pu.pickTimer.Stop();                             // counts from the last step
    pu.pickTimer.Interval(std::chrono::milliseconds(kPickMs));
    pu.pickTimer.Start();
    RefreshMenu();
}

// Arrow-key feedback: the round button the key stands for darkens briefly, as if pressed.
static void FlashButton(Controls::Border b) {
    auto brush = b.Background().try_as<Media::SolidColorBrush>();
    if (!brush || AnimScale() == 0) return;
    Anim::ColorAnimation a;
    a.From(Color{0x1F, 0, 0, 0});
    a.To(Color{0x55, 0, 0, 0});
    a.Duration(DurationHelper::FromTimeSpan(std::chrono::milliseconds(110)));
    a.AutoReverse(true);
    a.EnableDependentAnimation(true);
    a.FillBehavior(Anim::FillBehavior::Stop);
    Anim::Storyboard::SetTarget(a, brush);
    Anim::Storyboard::SetTargetProperty(a, L"Color");
    Anim::Storyboard sb;
    sb.Children().Append(a);
    sb.Begin();
}

// ---- sideways scrolling over a pill: a two-finger swipe on the trackpad, or a tilting mouse wheel ----
// Right is the right arrow, left the left one. One gesture is one step: a swipe arrives as many small events
// with a coasting tail (and a held tilt repeats), so after a step nothing counts until it has been quiet for
// 200 ms. Otherwise one flick could run from Eco to Ultimate.
struct SwipeState {
    double sum = 0, last = -1e9;
    bool done = false, touch = false;
};
// Trackpad swipes: Windows never shows explorer one over the menu, so the helper reads them from the pad itself
// while the menu is open ("pad 1"), and sends "swipe". If they do arrive as wheel events too, the first one counts.
static SwipeState g_swipe;
static double g_padStep = -1e9, g_wheelStep = -1e9;

// Trackpads scroll the content along with the fingers unless told otherwise (Settings: "Down motion scrolls
// down"), which turns the sign round: fingers right = scroll left.
static bool TouchpadReversed() {
    DWORD v = 0, n = sizeof(v);
    RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\PrecisionTouchPad", L"ScrollDirection",
                 RRF_RT_REG_DWORD, nullptr, &v, &n);
    return v == 0;
}

static void SwipeStep(bool isGpu, bool next) {
    auto& pu = isGpu ? g_menu->gpu : g_menu->prof;
    if (!(next ? pu.nextKey : pu.prevKey).empty()) FlashButton(next ? pu.next : pu.prev);
    StepPill(isGpu, next);
}

// a wheel event: 1 one step to the right, -1 to the left, 0 none (yet)
static int SwipeDir(Input::PointerRoutedEventArgs const& e) {
    auto pt = e.GetCurrentPoint(nullptr);
    auto props = pt.Properties();
    int delta = props.MouseWheelDelta();
    double now = NowMs();
    auto& s = g_swipe;
    if (now - s.last > 200) s = {};
    if (!props.IsHorizontalMouseWheel()) {           // scrolling up or down: not a swipe
        if (!s.done) s.sum = 0;
        return 0;
    }
    e.Handled(true);
    s.last = now;
    // a wheel clicks in whole notches of 120; a trackpad doesn't
    if (delta % 120 != 0 || (int)pt.PointerDevice().PointerDeviceType() == 3 /* Touchpad */) s.touch = true;
    if (s.done) return 0;
    s.sum += delta;
    if (std::abs(s.sum) < 90) return 0;
    s.done = true;
    if (s.touch && now - g_padStep < 600) return 0;  // the helper saw the same swipe
    if (s.touch) g_wheelStep = now;
    return (s.sum > 0) != (s.touch && TouchpadReversed()) ? 1 : -1;
}
static void SwipePill(bool isGpu, Input::PointerRoutedEventArgs const& e) {
    if (!g_menu || !MenuSettled() || g_menu->editing) return;
    if (int d = SwipeDir(e)) SwipeStep(isGpu, d > 0);
}
static bool StepperStep(int i, bool next);
static void AddStep(int n);

// which pill the mouse pointer is over: 0 GPU, 1 profile, 2 and 3 Position's two, -1 none
static int PillUnderCursor() {
    if (!g_menu || !g_menu->open || g_menu->closing) return -1;
    POINT c;
    if (!GetCursorPos(&c)) return -1;
    HWND h = WindowFromPoint(c), owner = h ? GetParent(h) : nullptr;      // the popup; the taskbar that owns it
    RECT r;
    if (!owner || !GetWindowRect(owner, &r)) return -1;
    try {
        double s = g_menu->popup.XamlRoot().RasterizationScale();
        auto& set = g_menu->set;
        for (int i = 0; i < 4; i++) {
            if (i == 0 && !g_dev.dgpu) continue;
            if (i >= 2 && (!set.on || set.open != 1 || !(i == 2 ? set.where : set.place))) continue;
            auto& pill = i == 0 ? g_menu->gpu.pill : i == 1 ? g_menu->prof.pill : (i == 2 ? set.where : set.place)->box;
            auto o = pill.TransformToVisual(nullptr).TransformPoint(wf::Point{0, 0});
            double x = (c.x - r.left) / s - o.X, y = (c.y - r.top) / s - o.Y;
            if (x >= 0 && y >= 0 && x < pill.ActualWidth() && y < pill.ActualHeight()) return i;
        }
    } catch (...) {}
    return -1;
}

static void PadSwipe(bool right) {
    if (g_menu && g_menu->editing && g_add.open && g_menu->add.over && NowMs() - g_wheelStep >= 600) {
        g_padStep = NowMs();
        AddStep(right ? 1 : 0);
        return;
    }
    int pill = PillUnderCursor();
    if (pill < 0 || !MenuSettled() || g_menu->editing || NowMs() - g_wheelStep < 600) return;
    g_padStep = NowMs();
    if (pill >= 2) StepperStep(pill - 2, right);
    else SwipeStep(pill == 0, right);
}
static std::shared_ptr<Scroller> MakeScroller(double size, uint16_t weight, Color c, FrameworkElement const& what);
static PillUi MakePill(bool isGpu) {
    PillUi p;
    p.pill = Controls::Border();
    p.pill.Height(64);
    p.pill.CornerRadius(CornerRadius{32, 32, 32, 32});
    p.bg = Brush(cHybrid);
    p.pill.Background(p.bg);

    // layer 1: two-colour diagonal stripes (see ShowStripes); hidden otherwise.
    // A repeating hard-stop gradient, scrolled sideways by its own transform (candy-stripe motion).
    Controls::Grid layers;
    p.stripes = Controls::Border();
    p.stripes.CornerRadius(CornerRadius{32, 32, 32, 32});
    p.stripes.Opacity(0);
    p.stripes.IsHitTestVisible(false);
    {
        Media::LinearGradientBrush sb;
        sb.MappingMode(Media::BrushMappingMode::Absolute);
        sb.StartPoint(wf::Point{0, 0});
        sb.EndPoint(wf::Point{14, 14});           // 45 degrees, ~10 px stripes
        sb.SpreadMethod(Media::GradientSpreadMethod::Repeat);
        const double offs[6] = {0.0, 0.25, 0.25, 0.75, 0.75, 1.0};
        for (int i = 0; i < 6; i++) {
            p.stop[i] = Media::GradientStop();
            p.stop[i].Color(i == 2 || i == 3 ? cEco : cHybrid);
            p.stop[i].Offset(offs[i]);
            sb.GradientStops().Append(p.stop[i]);
        }
        p.stripeShift = Media::TranslateTransform();
        sb.Transform(p.stripeShift);
        p.stripes.Background(sb);
    }
    layers.Children().Append(p.stripes);

    // keyboard selection ring, 4 px outside the pill (shown once the arrow keys are used)
    p.ring = Controls::Border();
    p.ring.Margin(Thickness{-4, -4, -4, -4});
    p.ring.CornerRadius(CornerRadius{36, 36, 36, 36});
    p.ring.BorderThickness(Thickness{2, 2, 2, 2});
    p.ring.BorderBrush(Brush(cTextOff));
    p.ring.Opacity(0);
    p.ring.IsHitTestVisible(false);
    layers.Children().Append(p.ring);

    // layer 2: arrows and text
    Controls::Grid g;
    p.inner = g;
    g.Padding(Thickness{12, 0, 12, 0});
    for (auto w : {GridLengthHelper::Auto(), GridLengthHelper::FromValueAndType(1, GridUnitType::Star), GridLengthHelper::Auto()}) {
        Controls::ColumnDefinition cd;
        cd.Width(w);
        g.ColumnDefinitions().Append(cd);
    }
    layers.Children().Append(g);
    p.prev = RoundButton(40, L"\xE76B", cInk, [isGpu] { StepPill(isGpu, false); });
    p.next = RoundButton(40, L"\xE76C", cInk, [isGpu] { StepPill(isGpu, true); });
    p.prev.VerticalAlignment(VerticalAlignment::Center);
    p.next.VerticalAlignment(VerticalAlignment::Center);
    Controls::StackPanel mid;
    mid.VerticalAlignment(VerticalAlignment::Center);
    mid.HorizontalAlignment(HorizontalAlignment::Center);
    p.name = MakeScroller(20, 600, cInk, nullptr);
    p.small = MakeScroller(12, 500, Alpha(cInk, 0.72), nullptr);
    for (auto& s : {p.name, p.small}) {
        s->size = [t = s->text](double v) { t.FontSize(v); };
        s->box.HorizontalAlignment(HorizontalAlignment::Center);
    }
    p.title = p.name->text;
    p.sub = p.small->text;
    Controls::Grid low;                              // slides, while the line in it pulses
    low.Children().Append(p.small->box);
    mid.Children().Append(p.name->box);
    mid.Children().Append(low);
    p.top.el = p.name->box;
    p.low.el = low;
    for (auto* l : {&p.top, &p.low}) {
        l->xf = Media::CompositeTransform();
        l->el.RenderTransform(l->xf);
    }
    Controls::Grid::SetColumn(p.prev, 0);
    Controls::Grid::SetColumn(mid, 1);
    Controls::Grid::SetColumn(p.next, 2);
    g.Children().Append(p.prev);
    g.Children().Append(mid);
    g.Children().Append(p.next);
    p.pill.Child(layers);
    p.pill.PointerWheelChanged([isGpu](auto&&, Input::PointerRoutedEventArgs const& e) { SwipePill(isGpu, e); });
    return p;
}

// Pill text change, the widget's label sequence turned sideways: the old text slides out against the
// arrow pressed (220 ms, 18 px) and the new text slides in from that arrow's side (240 ms), both
// ease-in-out. Changes that arrive mid-slide are picked up when the new text comes in.
static void FadeTo(UIElement e, double to, int ms = 140);
static void SlideStep(bool isGpu, bool top, int dir);
static Anim::Storyboard MakePulse(UIElement const& target);

// both lines keep to the room between the arrows: a little smaller if that is enough, else they scroll
static void PillText(PillUi& p, const std::wstring* title, const std::wstring* sub) {       // nullptr: stays as it is
    const double room = p.compact ? 86 : 204;
    auto fit = [&](Scroller& s, const std::wstring& text, double size) {
        s.full = size;
        s.text.Text(text);
        s.text.FontSize(size);
        s.text.Measure(wf::Size{INFINITY, INFINITY});
        auto need = s.text.DesiredSize();
        s.box.Width(std::min(room, std::ceil((double)need.Width)));
        s.box.Height(need.Height);
        RefreshScroll(s);
    };
    if (sub) fit(*p.small, *sub, p.compact ? 11 : 12);
    if (title) fit(*p.name, *title, p.compact ? 15 : 20);           // "Balanced" clear of the arrows
}

// a change on its way: the small line that says so pulses, the name stands still
static void SetPillPulse(PillUi& p, bool on) {
    if (AnimScale() == 0) on = false;
    if (on == (bool)p.pulse) return;
    if (p.pulse) { p.pulse.Stop(); p.pulse = nullptr; p.small->box.Opacity(1); }
    if (!on) return;
    p.pulse = MakePulse(p.small->box);
    p.pulse.Begin();
}

static void SetPillText(bool isGpu, const std::wstring& title, const std::wstring& sub, double idx) {
    auto& p = isGpu ? g_menu->gpu : g_menu->prof;
    p.top.want = title;
    p.low.want = sub;
    bool show = g_menu->open && !g_menu->closing && AnimScale() > 0 && p.curIdx >= 0;
    if (!show) {
        PillText(p, &title, &sub);
        p.top.cur = title; p.low.cur = sub; p.curIdx = idx;
        return;
    }
    if (idx != p.curIdx) p.slideDir = idx > p.curIdx ? 1 : -1;
    else if (title != p.top.cur) p.slideDir = p.lastDir;
    p.curIdx = idx;
    for (bool top : {true, false}) {
        auto& l = top ? p.top : p.low;
        if (!l.sliding && l.want != l.cur) SlideStep(isGpu, top, p.slideDir);
    }
}

static void SlideStep(bool isGpu, bool top, int dir) {
    auto& p = isGpu ? g_menu->gpu : g_menu->prof;
    auto& l = top ? p.top : p.low;
    l.sliding = true;
    const double k = p.pick.empty() ? 1 : 0.5;         // stepping: twice as fast, so the name keeps up
    Anim::Storyboard out;
    out.Children().Append(DA(l.el, L"Opacity", 1, 0, 220 * k, 0, Anim::EasingMode::EaseInOut));
    out.Children().Append(DA(l.xf, L"TranslateX", 0, -18.0 * dir, 220 * k, 0, Anim::EasingMode::EaseInOut));
    out.Completed([isGpu, top, k](auto&&, auto&&) {
        if (!g_menu) return;
        auto& q = isGpu ? g_menu->gpu : g_menu->prof;
        const int dir = q.slideDir;                    // another step may have come meanwhile
        auto& n = top ? q.top : q.low;
        n.cur = n.want;
        PillText(q, top ? &n.cur : nullptr, top ? nullptr : &n.cur);
        Anim::Storyboard in;
        in.Children().Append(DA(n.el, L"Opacity", 0, 1, 240 * k, 0, Anim::EasingMode::EaseInOut));
        in.Children().Append(DA(n.xf, L"TranslateX", 18.0 * dir, 0, 240 * k, 0, Anim::EasingMode::EaseInOut));
        in.Completed([isGpu, top](auto&&, auto&&) {
            if (!g_menu) return;
            auto& r = isGpu ? g_menu->gpu : g_menu->prof;
            auto& e = top ? r.top : r.low;
            e.sliding = false;
            if (e.want != e.cur) SlideStep(isGpu, top, r.slideDir);   // changed again meanwhile
        });
        in.Begin();
    });
    out.Begin();
}

// The pulse of a change on its way, for every pill: the widget's 1 -> 0.4 -> 1, slowed to a waiting
// rhythm and repeated until the change lands or fails.
static Anim::Storyboard MakePulse(UIElement const& target) {
    Anim::DoubleAnimation a;
    a.From(1.0);
    a.To(0.4);
    a.Duration(DurationHelper::FromTimeSpan(std::chrono::milliseconds(560)));
    a.AutoReverse(true);
    a.RepeatBehavior(Anim::RepeatBehaviorHelper::Forever());
    Anim::SineEase e;
    e.EasingMode(Anim::EasingMode::EaseInOut);
    a.EasingFunction(e);
    Anim::Storyboard::SetTarget(a, target);
    Anim::Storyboard::SetTargetProperty(a, L"Opacity");
    Anim::Storyboard sb;
    sb.Children().Append(a);
    return sb;
}

// ---- two-colour diagonal stripes on a pill ----
// a = the colour being left, b = the colour being switched to. They scroll sideways while shown. It is one movement: b opens
// from hairlines to half of the pill with the first step, blends into the next colour with every further one, and widens until
// it fills the pill when the switch lands. After a step back, or if the switch fails, b closes again.
static constexpr double kStripeOff[4] = {-1, -1, 1, 1};      // stops 1 to 4 sit at 0.5 -/+ half of b's share
static double StripeShare(PillUi& p) { return std::clamp((0.5 - p.stop[1].Offset()) * 2, 0.0, 1.0); }      // as it looks right now
static void SetStripeSplit(PillUi& p, double bw) {
    for (int i = 1; i <= 4; i++) p.stop[i].Offset(0.5 + kStripeOff[i - 1] * bw / 2);
}

static void HideStripes(PillUi& p) {
    for (auto* sb : {&p.stripeScroll, &p.stripeMove, &p.stripeBlend}) if (*sb) { sb->Stop(); *sb = nullptr; }
    p.stripes.Opacity(0);
    SetStripeSplit(p, 0);
    p.stripeTo = 0;
    p.striped = false;
}

// b's share, from what it is now. The real values are set first, so nothing depends on the animation finishing.
static void MoveStripes(PillUi& p, double to, int ms, bool hide) {
    const double from = StripeShare(p);
    if (p.stripeMove) { p.stripeMove.Stop(); p.stripeMove = nullptr; }
    SetStripeSplit(p, to);
    p.stripeTo = to;
    if (AnimScale() == 0) {
        if (hide) HideStripes(p);
        return;
    }
    p.stripeMove = Anim::Storyboard();
    for (int i = 1; i <= 4; i++) {
        auto a = DA(p.stop[i], L"Offset", 0.5 + kStripeOff[i - 1] * from / 2, 0.5 + kStripeOff[i - 1] * to / 2, ms, 0, Anim::EasingMode::EaseInOut);
        a.EnableDependentAnimation(true);
        p.stripeMove.Children().Append(a);
    }
    p.stripeMove.FillBehavior(Anim::FillBehavior::Stop);
    PillUi* pp = &p;
    p.stripeMove.Completed([pp, hide](auto&&, auto&&) {
        if (!g_menu) return;
        pp->stripeMove = nullptr;
        if (hide) HideStripes(*pp);
    });
    p.stripeMove.Begin();
}

static void BlendStripes(PillUi& p, Color a, Color b, int ms) {
    const Color fromA = p.stop[0].Color(), fromB = p.stop[2].Color();
    if (p.stripeBlend) { p.stripeBlend.Stop(); p.stripeBlend = nullptr; }
    p.stripeA = a;
    p.stripeB = b;
    Anim::Storyboard sb;
    for (int i = 0; i < 6; i++) {
        const bool isB = i == 2 || i == 3;
        const Color from = isB ? fromB : fromA, to = isB ? b : a;
        p.stop[i].Color(to);
        if (from == to) continue;
        Anim::ColorAnimation c;
        c.From(from);
        c.To(to);
        c.Duration(DurationHelper::FromTimeSpan(std::chrono::milliseconds(ms)));
        c.EnableDependentAnimation(true);
        Anim::Storyboard::SetTarget(c, p.stop[i]);
        Anim::Storyboard::SetTargetProperty(c, L"Color");
        sb.Children().Append(c);
    }
    if (AnimScale() == 0 || !sb.Children().Size()) return;
    sb.FillBehavior(Anim::FillBehavior::Stop);
    p.stripeBlend = sb;
    sb.Begin();
}

static void ShowStripes(PillUi& p, Color a, Color b) {
    if (p.striped && p.stripeTo == 0.5 && p.stripeA == a && p.stripeB == b) return;
    if (!p.striped) {                                 // unseen at first: all of it in the pill's colour
        SetStripeSplit(p, 0);
        for (int i = 0; i < 6; i++) p.stop[i].Color(i == 2 || i == 3 ? b : p.bg.Color());
        p.stripes.Opacity(1);
        p.striped = true;
    }
    BlendStripes(p, a, b, 240);
    if (p.stripeTo != 0.5) MoveStripes(p, 0.5, 320, false);
    if (!p.stripeScroll && AnimScale() > 0) {
        Anim::DoubleAnimation sc;
        sc.From(0.0);
        sc.To(28.0);                            // one stripe period along x for a (14,14) gradient vector
        sc.Duration(DurationHelper::FromTimeSpan(std::chrono::milliseconds(1400)));
        sc.RepeatBehavior(Anim::RepeatBehaviorHelper::Forever());
        sc.EnableDependentAnimation(true);
        Anim::Storyboard::SetTarget(sc, p.stripeShift);
        Anim::Storyboard::SetTargetProperty(sc, L"X");
        p.stripeScroll = Anim::Storyboard();
        p.stripeScroll.Children().Append(sc);
        p.stripeScroll.Begin();
    }
}

// The pill is `now` again: b fills it if that is the new colour, else a closes over it.
static void EndStripes(PillUi& p, Color now) {
    if (!p.striped) return;
    const bool fill = now == p.stripeB;
    if (p.stripeTo == (fill ? 1 : 0)) return;         // on its way out already
    if (!fill) BlendStripes(p, now, p.stripeB, 240);
    MoveStripes(p, fill ? 1 : 0, fill ? 450 : 320, true);
}

// Fades to `to`, and leaves `to` as the element's real value: the storyboard stops holding its end
// value when it finishes (FillBehavior Stop), so later direct Opacity() sets still take effect.
static void FadeTo(UIElement e, double to, int ms) {
    double from = e.Opacity();
    e.Opacity(to);
    if (AnimScale() == 0 || from == to) return;
    Anim::Storyboard sb;
    sb.Children().Append(DA(e, L"Opacity", from, to, ms, 0, Anim::EasingMode::EaseInOut));
    sb.FillBehavior(Anim::FillBehavior::Stop);
    sb.Begin();
}

static Shapes::Rectangle FadeEdge(Media::GradientStop& solid, Media::GradientStop& clear, bool left) {
    Media::LinearGradientBrush b;
    b.StartPoint(wf::Point{0, 0.5f});
    b.EndPoint(wf::Point{1, 0.5f});
    solid = Media::GradientStop();
    clear = Media::GradientStop();
    solid.Offset(left ? 0.0 : 1.0);
    clear.Offset(left ? 1.0 : 0.0);
    b.GradientStops().Append(left ? solid : clear);
    b.GradientStops().Append(left ? clear : solid);
    Shapes::Rectangle r;
    r.Fill(b);
    r.Opacity(0);
    r.IsHitTestVisible(false);
    return r;
}
static std::shared_ptr<Scroller> MakeScroller(double size, uint16_t weight, Color c, FrameworkElement const& what = nullptr) {
    auto s = std::make_shared<Scroller>();
    s->text = MenuText(size, weight, c);
    s->text.TextTrimming(TextTrimming::None);
    s->what = what ? what : s->text.as<FrameworkElement>();
    s->shift = Media::TranslateTransform();
    s->what.RenderTransform(s->shift);
    s->box = Controls::Canvas();
    s->box.HorizontalAlignment(HorizontalAlignment::Stretch);
    s->box.IsHitTestVisible(false);
    s->text.Text(L"Ag");
    s->text.Measure(wf::Size{INFINITY, INFINITY});
    s->box.Height(s->text.DesiredSize().Height);
    s->text.Text(L"");
    s->box.Children().Append(s->what);
    // soft edges (over the text): left = tile colour -> clear, right = clear -> tile colour
    s->fadeL = FadeEdge(s->fadeLStop, s->fadeLClear, true);
    s->fadeR = FadeEdge(s->fadeRStop, s->fadeRClear, false);
    SetScrollEdge(*s, cTileOff);
    s->box.Children().Append(s->fadeL);
    s->box.Children().Append(s->fadeR);
    std::weak_ptr<Scroller> weak = s;
    s->box.SizeChanged([weak](auto&&, auto&&) {
        if (auto sp = weak.lock()) RefreshScroll(*sp);
    });
    return s;
}

// A line that scrolls when it is longer than its place (a little smaller, if that is enough), whenever its text changes.
// For what is read once: names, descriptions, what the actions bar says. Numbers and states never scroll: they get smaller.
static std::shared_ptr<Scroller> MakeLine(std::vector<std::shared_ptr<Scroller>>& keep, double size, uint16_t weight, Color c, Color behind = cTileOff) {
    auto s = MakeScroller(size, weight, c);
    s->full = size;
    s->size = [t = s->text](double v) { t.FontSize(v); };
    SetScrollEdge(*s, behind);
    std::weak_ptr<Scroller> weak = s;
    s->text.RegisterPropertyChangedCallback(Controls::TextBlock::TextProperty(), [weak](auto&&, auto&&) {
        if (auto sp = weak.lock()) RefreshScroll(*sp);
    });
    keep.push_back(s);
    return s;
}

// The widget's Optimized bolt (glyph-slot design units, around (123,19)), drawn as a tile icon: same
// points and proportions, scaled 1.45x into the 18 px icon box, centred.
static void UseBoltIcon(TileUi& t) {
    const wf::Point bolt[6] = {{124.4f, 13.2f}, {120.4f, 19.6f}, {123.1f, 19.6f},
                               {121.6f, 24.8f}, {125.6f, 18.2f}, {122.9f, 18.2f}};
    const float s = 1.45f, minX = 120.4f, minY = 13.2f;
    const float padX = (18 - (125.6f - minX) * s) / 2, padY = (18 - (24.8f - minY) * s) / 2;
    auto P = [&](wf::Point p) { return wf::Point{(p.X - minX) * s + padX, (p.Y - minY) * s + padY}; };
    Media::PathFigure f;
    f.StartPoint(P(bolt[0]));
    f.IsClosed(true);
    f.IsFilled(false);
    for (int i = 1; i < 6; i++) {
        Media::LineSegment l;
        l.Point(P(bolt[i]));
        f.Segments().Append(l);
    }
    Media::PathGeometry g;
    g.Figures().Append(f);
    t.iconPath = Shapes::Path();
    t.iconPath.Data(g);
    t.iconPath.Width(18);
    t.iconPath.Height(18);
    t.iconPath.StrokeThickness(1.3 * s);              // the widget's 1.3, scaled the same
    t.iconPath.StrokeLineJoin(Media::PenLineJoin::Round);
    t.iconPath.Stroke(Brush(cTextOff));
    t.iconPath.VerticalAlignment(VerticalAlignment::Center);
    t.iconPath.Margin(Thickness{0, 0, 12, 0});
    t.iconPath.IsHitTestVisible(false);
    // swap it in for the font glyph (column 0 of the tile's row)
    if (auto row = t.tile.Child().try_as<Controls::Grid>()) {
        uint32_t idx;
        if (row.Children().IndexOf(t.icon, idx)) row.Children().RemoveAt(idx);
        Controls::Grid::SetColumn(t.iconPath, 0);
        row.Children().Append(t.iconPath);
    }
}

static TileUi MakeTile(const wchar_t* glyph, const wchar_t* title, std::function<void()> tap) {
    TileUi t;
    t.tap = std::move(tap);
    t.tile = Controls::Border();
    t.tile.Height(56);
    t.tile.CornerRadius(CornerRadius{28, 28, 28, 28});
    t.bg = Brush(cTileOff);
    t.tile.Background(t.bg);
    t.tile.Padding(Thickness{16, 0, 12, 0});
    Controls::Grid row;   // icon | text (the text column is bounded, so long text can scroll)
    row.VerticalAlignment(VerticalAlignment::Center);
    for (auto w : {GridLengthHelper::Auto(), GridLengthHelper::FromValueAndType(1, GridUnitType::Star)}) {
        Controls::ColumnDefinition cd;
        cd.Width(w);
        row.ColumnDefinitions().Append(cd);
    }
    t.icon = Controls::TextBlock();
    t.icon.Text(glyph);
    t.icon.FontFamily(Media::FontFamily(kIconFont));
    t.icon.FontSize(18);
    t.icon.VerticalAlignment(VerticalAlignment::Center);
    t.icon.Margin(Thickness{0, 0, 12, 0});
    t.icon.IsHitTestVisible(false);
    Controls::StackPanel txt;
    t.txt = txt;
    txt.VerticalAlignment(VerticalAlignment::Center);
    t.titleS = MakeScroller(14, 600, cTextOff);
    t.subS = MakeScroller(12, 400, cSubOff);
    t.title = t.titleS->text;
    t.sub = t.subS->text;
    if (title) Say(t.title, title);
    txt.Children().Append(t.titleS->box);
    txt.Children().Append(t.subS->box);
    Controls::Grid::SetColumn(t.icon, 0);
    Controls::Grid::SetColumn(txt, 1);
    row.Children().Append(t.icon);
    row.Children().Append(txt);
    t.tile.Child(row);
    return t;
}

static void WireTile(TileUi& t) {
    auto* tp = &t;
    t.tile.PointerEntered([tp](auto&&, auto&&) { if (tp->enabled) FadeTo(tp->tile, 0.86); });
    t.tile.PointerExited([tp](auto&&, auto&&) { FadeTo(tp->tile, tp->enabled ? 1.0 : 0.38); });
    t.tile.Tapped([tp](auto&&, Input::TappedRoutedEventArgs const& e) {
        e.Handled(true);
        if (tp->enabled && tp->tap) tp->tap();
    });
}

static void PaintTile(TileUi& t, Color bg, Color ink, Color inkSub, bool enabled, const std::wstring& sub) {
    const bool turn = t.painted.R != bg.R || t.painted.G != bg.G || t.painted.B != bg.B;
    if (turn) AnimateColor(t.bg, bg);
    t.painted = bg;
    SetScrollEdge(*t.titleS, bg, turn);
    SetScrollEdge(*t.subS, bg, turn);
    t.enabled = enabled;
    t.title.Foreground(Brush(ink));
    t.icon.Foreground(Brush(ink));
    if (t.iconPath) t.iconPath.Stroke(Brush(ink));
    t.sub.Foreground(Brush(inkSub));
    t.sub.Text(sub);
    RefreshScroll(*t.subS);
    RefreshScroll(*t.titleS);
    t.tile.Opacity(enabled ? 1.0 : 0.38);
}
static void SetTile(TileUi& t, bool on, bool enabled, const std::wstring& sub) {
    t.on = on;
    PaintTile(t, on ? cTileOn : cTileOff, on ? cTextOn : cTextOff, on ? Alpha(cTextOn, 0.8) : cSubOff, enabled, sub);
}

// the text pulses, or the icon on a tile too small for text
static void SetTilePulse(TileUi& t, bool on) {
    if (on == (bool)t.pulse) return;
    if (!on) {
        t.pulse.Stop();
        t.pulse = nullptr;
        t.txt.Opacity(1);
        t.icon.Opacity(1);
        if (t.pic) t.pic.Opacity(1);
        return;
    }
    if (AnimScale() == 0) return;
    if (t.txt.Visibility() == Visibility::Visible) t.pulse = MakePulse(t.txt);
    else if (t.pic && t.pic.Visibility() == Visibility::Visible) t.pulse = MakePulse(t.pic);
    else t.pulse = MakePulse(t.icon);
    t.pulse.Begin();
}

static void RefreshScripts();

// between two of one colour the stripes would be invisible: a darker shade then stands for the old one
static Color StripeFrom(Color from, Color to) { return from == to ? Mix(from, cInk, 0.16) : from; }

static void RefreshMenu() {
    if (!g_menu || !g_w) return;
    auto& m = *g_menu;
    auto& w = *g_w;
    bool live = g_connected;

    // Both pills: a step already shows the switch it leads to ("Switching…", in stripes), so nothing on the pill changes
    // when it is applied a moment later; only the landing does, or a step back.
    // GPU
    //   title: what the arrows have picked, else the queued mode if any (Optimized when that's what is queued), else the running mode
    //   subtitle: "After reboot" / "Optimized" (running under Optimized) / "GPU mode"
    std::wstring shown = w.pending.empty() ? w.mode : w.pending;
    bool switching = !w.switching.empty();
    if (switching) shown = w.switching;      // the target, pulsing, until the switch lands (then the widget plays it)
    const auto stops = GpuStops();
    SetStops(m.gpu, stops, shown, live && !switching);
    const bool picked = !m.gpu.pick.empty() && m.gpu.pick != shown;
    if (picked) shown = m.gpu.pick;
    const std::wstring dash = L"\u2013";       // for what can't be read; the actions bar says so
    // on its way: a live switch until it has landed, and what needs a restart until it is queued, or no longer is
    const bool going = switching || picked;
    SetPillText(true, w.issues.find(L"hardware") != std::wstring::npos ? dash : switching || picked ? ModeName(shown) : w.optPending ? std::wstring(Tr(L"Optimized")) : ModeName(shown),
                going ? (!w.pending.empty() && shown == w.mode ? Tr(L"Cancelling\u2026") : Tr(L"Switching\u2026")) :
                !w.pending.empty() ? Tr(L"After reboot") : w.autoOpt ? Tr(L"Optimized") : Tr(L"GPU mode"),
                ModeIndex(shown));
    // A live switch gets stripes of the old and new mode's colours. A queued Optimized keeps its Hybrid-yellow / white ones.
    if (going) ShowStripes(m.gpu, StripeFrom(ModeColor(w.pending.empty() ? w.mode : w.pending), ModeColor(shown)), ModeColor(shown));
    else if (w.optPending && !picked) ShowStripes(m.gpu, cHybrid, cEco);
    else EndStripes(m.gpu, ModeColor(shown));
    AnimateColor(m.gpu.bg, ModeColor(shown));        // after the stripes, which start from what it is now
    SetPillPulse(m.gpu, going);
    for (auto& s : {m.gpu.name, m.gpu.small}) SetScrollEdge(*s, ModeColor(shown), true);

    // profile: another can be picked while one is still being applied; it takes over
    int profShown = w.profSwitching >= 0 ? w.profSwitching : w.profId;
    const auto profStops = ProfileStops();
    SetStops(m.prof, profStops, std::to_wstring(profShown), live);
    const bool profPicked = !m.prof.pick.empty() && m.prof.pick != std::to_wstring(profShown);
    if (profPicked) profShown = _wtoi(m.prof.pick.c_str());
    const bool profSwitching = w.profSwitching >= 0 || profPicked;
    int place = 0;                             // for which way the text slides
    while (place < (int)profStops.size() && profStops[place].key != std::to_wstring(profShown)) place++;
    SetPillText(false, w.settingsLost && !profSwitching ? dash : ProfileName(profShown), profSwitching ? Tr(L"Switching\u2026") : Tr(L"Profile"), place);
    SetPillPulse(m.prof, profSwitching);
    for (auto& s : {m.prof.name, m.prof.small}) SetScrollEdge(*s, ProfileColor(profShown), true);
    if (profSwitching) ShowStripes(m.prof, StripeFrom(ProfileColor(w.profId), ProfileColor(profShown)), ProfileColor(profShown));
    else EndStripes(m.prof, ProfileColor(profShown));
    AnimateColor(m.prof.bg, ProfileColor(profShown));

    SetTile(m.kb, w.kbSync, live, w.kbSync ? Tr(L"On") : Tr(L"Off"));
    SetTile(m.flash, w.kbSync && w.dgpuKbd, live && w.kbSync, !w.kbSync ? Tr(L"Needs keyboard sync") : w.dgpuKbd ? Tr(L"On") : Tr(L"Off"));
    SetTile(m.gh, false, live, w.issues.find(L"install") != std::wstring::npos ? Tr(L"Not installed") : Tr(L"Open window"));
    // in Ultimate it goes through the reboot flow (queues Hybrid), never greyed out
    bool optOn = w.autoOpt || w.optPending;
    SetTile(m.opt, optOn, live, w.optPending ? Tr(L"After reboot") : w.autoOpt ? Tr(L"Eco on battery") : w.settingsLost ? dash.c_str() : w.mode == L"ultimate" ? Tr(L"Off \u00B7 needs a reboot") : Tr(L"Off"));
    SetTile(m.fn, w.fnLock == 1 && !w.settingsLost, live && w.fnLock >= 0, w.fnBusy ? (w.fnLock == 1 ? Tr(L"Turning off\u2026") : Tr(L"Turning on\u2026")) : w.settingsLost ? dash.c_str() : w.fnLock == 1 ? Tr(L"On") : Tr(L"Off"));
    SetTilePulse(m.fn, live && w.fnBusy);
    m.fn.icon.Text(w.fnLock == 1 ? L"\xE72E" : L"\xE785");                // closed | open padlock
    RefreshScripts();
    RefreshBattery();
    RefreshAction();
}

// ---- battery pills ----
// Two bar pills in the menu, styled like the tiles (icon, title, a line of details) over a fill bar:
//   Health: red fill = health; "Health" / "88.5 % · Limit 80 % · Fair". Hover: "64.6 Wh", "−2.3 % / 5 mo".
//           Click "Limit": the bar becomes the charge-limit slider (the limits G-Helper takes on this laptop).
//   Power:  lime fill = charge (red when low); source / "82 % · +45 W · 1 h 05 m". Hover: "52.8 Wh", "65 min".
// Every text change slides up and fades (AnimText), fills slide (300 ms), colours blend (350 ms).

static std::wstring Fixed1(double v) {
    wchar_t b[32];
    swprintf(b, 32, L"%.1f", v);
    for (auto& c : b) if (c == L'.') c = Point();
    return b;
}

static std::wstring HoursMinutes(int minutes) {
    if (minutes < 0) return L"";
    if (minutes < 60) return TrF(L"{0} min", minutes);
    wchar_t m[8];
    swprintf(m, 8, L"%02d", minutes % 60);
    return TrF(L"{0} h {1} m", std::to_wstring(minutes / 60), m);
}


static AnimTextP MakeAnimText(double size, uint16_t weight) {
    auto a = std::make_shared<AnimText>();
    a->tb = MenuText(size, weight, cInk);
    a->tb.TextTrimming(TextTrimming::None);
    a->tr = Media::TranslateTransform();
    a->tb.RenderTransform(a->tr);
    return a;
}

// Out (150 ms) then in (170 ms). A change that arrives while the old text is going out is simply picked
// up at the swap; one that arrives while text is coming in turns it round at once, from where it is,
// so pieces changed together move together (before, a late change waited a whole cycle).
static void AnimTextIn(AnimTextP a);
static void AnimTextOut(AnimTextP a, double fromOp, double fromY) {
    a->phase = 1;
    a->sb = Anim::Storyboard();
    double ms = 150 * fromOp;                  // a partly-shown text has less way to go
    a->sb.Children().Append(DA(a->tb, L"Opacity", fromOp, 0, std::max(40.0, ms), 0, Anim::EasingMode::EaseInOut));
    a->sb.Children().Append(DA(a->tr, L"Y", fromY, -6, std::max(40.0, ms), 0, Anim::EasingMode::EaseInOut));
    std::weak_ptr<AnimText> weak = a;
    a->sb.Completed([weak](auto&&, auto&&) {
        auto p = weak.lock();
        if (!p || !g_menu || p->phase != 1) return;
        AnimTextIn(p);
    });
    a->sb.Begin();
}

static void AnimTextIn(AnimTextP a) {
    a->cur = a->want;
    a->tb.Text(a->cur);
    a->phase = 2;
    a->inT0 = NowMs();
    a->sb = Anim::Storyboard();
    a->sb.Children().Append(DA(a->tb, L"Opacity", 0, 1, 170, 0, Anim::EasingMode::EaseInOut));
    a->sb.Children().Append(DA(a->tr, L"Y", 6, 0, 170, 0, Anim::EasingMode::EaseInOut));
    std::weak_ptr<AnimText> weak = a;
    a->sb.Completed([weak](auto&&, auto&&) {
        auto q = weak.lock();
        if (!q || !g_menu || q->phase != 2) return;
        q->phase = 0;
        q->sb = nullptr;
        q->tb.Opacity(1);
        q->tr.Y(0);
        if (q->want != q->cur) AnimTextOut(q, 1, 0);
    });
    a->sb.Begin();
}

static void SetAnimText(const AnimTextP& a, const std::wstring& s) {
    a->want = s;
    bool show = MenuSettled();
    if (!show) {                       // menu closed (or no animations): just set it
        if (a->sb) { a->sb.Stop(); a->sb = nullptr; }
        a->phase = 0;
        a->cur = s;
        a->tb.Text(s);
        a->tb.Opacity(1);
        a->tr.Y(0);
        return;
    }
    if (a->phase == 1) return;                         // going out: the swap picks up `want`
    if (a->phase == 2) {
        if (s == a->cur) return;
        // coming in: turn round from where it is now (cubic ease-in-out of the 170 ms)
        double u = std::clamp((NowMs() - a->inT0) / MenuMs(170), 0.0, 1.0);
        double e = u < 0.5 ? 4 * u * u * u : 1 - std::pow(-2 * u + 2, 3) / 2;
        a->sb.Stop();
        AnimTextOut(a, e, 6 * (1 - e));
        return;
    }
    if (s == a->cur) return;
    AnimTextOut(a, 1, 0);
}

static constexpr int kBarMs = 300;                   // a value change slides this long

// fill to `value` % (0..100), sliding on the compositor (cubic ease-in-out). The menu opening sets
// p.openDelay / p.openMs so each bar rises with its own row.
static void EnsureBarTick();
static double FillNow(const BarPill& p);
// run the opening front F from 0 to `to` px (cubic ease-in-out, the bar's delay and duration). hold: the same
// start, but no slowing down in the second half; it covers that at top speed, so it takes 2/3 of the time.
static void RunSweep(BarPill& p, double to, bool hold = false) {
    auto c = p.sweep.Compositor();
    auto a = c.CreateScalarKeyFrameAnimation();
    a.InsertKeyFrame(0.0f, 0.0f);
    double ms = hold ? p.sweepMs * 2 / 3 : p.sweepMs;
    if (hold) {
        a.InsertKeyFrame(0.75f, (float)(to / 2), c.CreateCubicBezierEasingFunction({1 / 3.f, 0.0f}, {2 / 3.f, 0.0f}));   // u^3
        a.InsertKeyFrame(1.0f, (float)to, c.CreateLinearEasingFunction());
    } else {
        a.InsertKeyFrame(1.0f, (float)to, c.CreateCubicBezierEasingFunction({0.65f, 0.0f}, {0.35f, 1.0f}));
    }
    a.Duration(std::chrono::milliseconds((int64_t)std::max(1.0, MenuMs(ms))));
    if (p.sweepDelay > 0) a.DelayTime(std::chrono::milliseconds((int64_t)MenuMs(p.sweepDelay)));
    p.sweep.StartAnimation(L"F", a);
    p.slideFrom = 0;
    p.slideTo = to;
    p.slideCap = true;
    p.slideHold = hold;
    p.slideT0 = NowMs() + MenuMs(p.sweepDelay);
    p.slideDur = MenuMs(ms);
    p.settleAt = p.slideT0 + p.slideDur;
    EnsureBarTick();
}

static void SetBarFill(BarPill& p, double value, bool animate) {
    p.valPct = value;
    double fw = p.W * std::clamp(value, 0.0, 100.0) / 100;
    if (!p.fillClip) { p.fillPx = fw; return; }
    float target = (float)(p.W - fw + (fw > 0 ? 0 : 1));     // empty: a px past the edge, or a sliver of it shows
    bool anim = animate && AnimScale() > 0 && g_menu && g_menu->open;
    if (anim && p.sweepOpen && p.sweep) {
        // opening: the fill shows up to the sweeping front, stopping at its value
        p.fillTarget = target;
        p.fillPx = fw;
        p.sweepDelay = p.openDelay;
        p.sweepMs = p.openMs > 0 ? p.openMs : kBarMs;
        p.openDelay = p.openMs = 0;
        auto c = p.fillClip.Compositor();
        auto ex = c.CreateExpressionAnimation(L"W - Min(s.F, T)");
        ex.SetScalarParameter(L"W", (float)p.W);
        ex.SetScalarParameter(L"T", (float)(fw > 0 ? fw : -1));
        ex.SetReferenceParameter(L"s", p.sweep);
        p.fillClip.StartAnimation(L"RightInset", ex);
        RunSweep(p, fw);
        return;
    }
    if (!anim) {
        p.fillClip.StopAnimation(L"RightInset");
        p.fillClip.RightInset(target);
        p.fillTarget = -1;
        p.settleAt = 0;
        p.fillPx = fw;
        p.slideDur = 0;
        return;
    }
    if (p.fillTarget >= 0 && std::abs(p.fillTarget - target) < 0.5) return;   // already heading there
    p.fillTarget = target;
    double ms = p.openMs > 0 ? p.openMs : kBarMs;
    // the text's colour follows this slide by the clock (see FillNow / SetBarInk)
    p.slideFrom = FillNow(p);
    p.slideTo = fw;
    p.slideCap = false;
    p.slideT0 = NowMs() + MenuMs(p.openDelay);
    p.slideDur = MenuMs(ms);
    p.fillPx = fw;
    auto c = p.fillClip.Compositor();
    auto a = c.CreateScalarKeyFrameAnimation();
    a.InsertKeyFrame(1.0f, target, c.CreateCubicBezierEasingFunction({0.65f, 0.0f}, {0.35f, 1.0f}));
    a.Duration(std::chrono::milliseconds((int64_t)MenuMs(ms)));
    if (p.openDelay > 0) a.DelayTime(std::chrono::milliseconds((int64_t)MenuMs(p.openDelay)));
    p.settleAt = NowMs() + MenuMs(p.openDelay + ms);
    p.openDelay = p.openMs = 0;
    p.fillClip.StopAnimation(L"RightInset");           // an opening expression, if one is still attached
    p.fillClip.StartAnimation(L"RightInset", a);
    EnsureBarTick();
}

// time left until the bar's fill has settled, in unscaled ms (DA scales it back)
static double SettleDelay(const BarPill& p) {
    return AnimScale() > 0 ? std::max(0.0, (p.settleAt - NowMs()) / AnimScale()) : 0;
}

// slide one edge of a composition inset clip (cubic ease-in-out), from wherever it is now
static void SlideInset(winrt::Windows::UI::Composition::InsetClip clip, const wchar_t* edge, double to,
                       double ms, double delayMs, bool animate, bool sine = false) {
    if (!clip) return;
    clip.StopAnimation(edge);
    if (!animate || AnimScale() == 0) {
        if (std::wstring(edge) == L"LeftInset") clip.LeftInset((float)to); else clip.RightInset((float)to);
        return;
    }
    auto c = clip.Compositor();
    auto a = c.CreateScalarKeyFrameAnimation();
    // sine: a gentler ease-in-out (0.37,0,0.63,1) for the slower, limit-driven moves
    auto ease = sine ? c.CreateCubicBezierEasingFunction({0.37f, 0.0f}, {0.63f, 1.0f})
                     : c.CreateCubicBezierEasingFunction({0.65f, 0.0f}, {0.35f, 1.0f});
    a.InsertKeyFrame(1.0f, (float)to, ease);
    a.Duration(std::chrono::milliseconds((int64_t)std::max(1.0, MenuMs(ms))));
    if (delayMs > 0) a.DelayTime(std::chrono::milliseconds((int64_t)MenuMs(delayMs)));
    clip.StartAnimation(edge, a);
}

// Crosshatch over the charge past the limit: a full-width layer inside the fill (so it never shows past
// the fill's edge), clipped on the left at the limit and on the right by a front. Changes use the opening
// sweep's motion (cubic ease-in-out, left to right), slowed to 900 ms:
//   - hatch appears or the limit moves under the charge: left edge to the new limit at once, then the front
//     sweeps from there to the charge, drawing it in;
//   - hatch goes (the limit is raised past the charge): the left edge wipes across to the charge.
// Opening: placed at once (the fill's own sweep reveals it). It follows the applied limit (RefreshBattery).
static void SetBarOver(BarPill& p, double limit, double value) {
    double x0 = p.W * std::clamp(limit, 0.0, 100.0) / 100;
    double vx = p.W * std::clamp(value, 0.0, 100.0) / 100;
    p.limPct = limit;
    bool show = x0 < vx - 0.5;
    bool anim = AnimScale() > 0 && g_menu && g_menu->open && !p.overFresh;
    bool limitMoved = std::abs(x0 - p.overX0) >= 0.5;
    p.overFresh = false;
    if (show == p.overShown && (!show || !limitMoved)) return;   // only the charge moved: the fill handles it
    p.overShown = show;
    p.overX0 = x0;
    p.overTarget = show ? x0 : vx;
    if (show) {
        SlideInset(p.overClip, L"LeftInset", x0, 0, 0, false);
        if (anim) {
            SlideInset(p.overClip, L"RightInset", p.W - x0, 0, 0, false);   // nothing yet: front at the limit
            SlideInset(p.overClip, L"RightInset", 0, 900, 0, true);           // sweeps out to the charge
        } else {
            SlideInset(p.overClip, L"RightInset", 0, 0, 0, false);
        }
    } else {
        SlideInset(p.overClip, L"LeftInset", vx, 900, 0, anim);              // wipes across to the charge
    }
}

// Charging towards the limit: full-height chevron bands in one shade (">" shapes, 8 px thick, 16 px
// apart) drift right at the pills' stripe speed across the stretch from the charge to the limit. The
// stretch is a clip on a full-width layer, so its ends slide when the charge or the limit moves; the
// chevrons fade in once the fill has settled and out when charging stops.
static void SetBarCharge(BarPill& p, bool on, double value, double limit) {
    double x0 = p.W * std::clamp(value, 0.0, 100.0) / 100;
    double x1 = p.W * std::clamp(limit, 0.0, 100.0) / 100;
    on = on && x1 - x0 > 2;                            // right up to the limit
    bool anim = AnimScale() > 0 && g_menu && g_menu->open;
    if (on && anim && p.sweepOpen && p.sweep) {
        // opening: the chevrons show from the charge up to the sweeping front, which now runs on to the
        // limit; same front as the fill, so the whole bar comes in as one sweep, at full speed to its end
        // (easing out there made the chevrons, being last, creep in)
        p.chevX0 = x0;
        p.chevX1 = x1;
        p.chevInset.StopAnimation(L"LeftInset");
        p.chevInset.LeftInset((float)x0);
        auto c = p.chevInset.Compositor();
        auto ex = c.CreateExpressionAnimation(L"W - Max(Min(s.F, X1), L)");
        ex.SetScalarParameter(L"W", (float)p.W);
        ex.SetScalarParameter(L"X1", (float)x1);
        ex.SetScalarParameter(L"L", (float)x0);
        ex.SetReferenceParameter(L"s", p.sweep);
        p.chevInset.StartAnimation(L"RightInset", ex);
        RunSweep(p, std::max(p.fillPx, x1), true);
        if (p.chevFade) { p.chevFade.Stop(); p.chevFade = nullptr; }
        p.chev.Opacity(1);
        if (!p.chevAnim) {
            Anim::DoubleAnimation a;
            a.From(0.0);
            a.To(16.0);
            a.Duration(DurationHelper::FromTimeSpan(std::chrono::milliseconds(800)));
            a.RepeatBehavior(Anim::RepeatBehaviorHelper::Forever());
            Anim::Storyboard::SetTarget(a, p.chevXf);
            Anim::Storyboard::SetTargetProperty(a, L"X");
            p.chevAnim = Anim::Storyboard();
            p.chevAnim.Children().Append(a);
            p.chevAnim.Begin();
        }
        p.chevOn = true;
        return;
    }
    if (on) {
        // the ends slide only while shown; when (re)appearing they are put in place first. An end that hasn't
        // moved is left alone: a reading that came in as the menu opened used to take the chevrons out of the
        // opening sweep and let them crawl the rest of the way
        bool shown = p.chevOn;
        if (!shown || std::abs(x0 - p.chevX0) >= 0.5) SlideInset(p.chevInset, L"LeftInset", x0, kBarMs, 0, anim && shown);
        if (!shown || std::abs(x1 - p.chevX1) >= 0.5) SlideInset(p.chevInset, L"RightInset", p.W - x1, 1100, 0, anim && shown, true);   // the limit end: slow, like the hatch
        p.chevX0 = x0;
        p.chevX1 = x1;
    }
    if (on == p.chevOn) return;
    p.chevOn = on;
    if (p.chevFade) { p.chevFade.Stop(); p.chevFade = nullptr; }
    if (on) {
        if (!p.chevAnim && AnimScale() > 0) {
            Anim::DoubleAnimation a;
            a.From(0.0);
            a.To(16.0);                                   // one chevron period, 20 px/s like the pill stripes
            a.Duration(DurationHelper::FromTimeSpan(std::chrono::milliseconds(800)));
            a.RepeatBehavior(Anim::RepeatBehaviorHelper::Forever());
            Anim::Storyboard::SetTarget(a, p.chevXf);
            Anim::Storyboard::SetTargetProperty(a, L"X");
            p.chevAnim = Anim::Storyboard();
            p.chevAnim.Children().Append(a);
            p.chevAnim.Begin();
        }
        if (!anim) { p.chev.Opacity(1); return; }
        p.chev.Opacity(0);                              // a delayed animation leaves it alone until it starts
        p.chevFade = Anim::Storyboard();
        p.chevFade.Children().Append(DA(p.chev, L"Opacity", 0, 1, 400, SettleDelay(p), Anim::EasingMode::EaseInOut));
        p.chevFade.Completed([c = p.chev](auto&&, auto&&) { c.Opacity(1); });
        p.chevFade.Begin();
    } else {
        if (!anim) { p.chev.Opacity(0); return; }
        double from = p.chev.Opacity();
        p.chev.Opacity(0);
        p.chevFade = Anim::Storyboard();
        p.chevFade.Children().Append(DA(p.chev, L"Opacity", from, 0, 250, 0, Anim::EasingMode::EaseInOut));
        p.chevFade.Begin();
    }
}

// pulse the title and details while a limit is being applied (as the pills' titles do while switching)
static void SetBarPulse(BarPill& p, bool on) {
    if (on == (bool)p.txtPulse) return;
    if (!on) {
        p.txtPulse.Stop();
        p.txtPulse = nullptr;
        p.txt.Opacity(1);
        return;
    }
    if (AnimScale() == 0) return;
    p.txtPulse = MakePulse(p.txt);
    p.txtPulse.Begin();
}

// Where the fill's edge is right now (px). The compositor runs the slide, so this follows the same
// curve by the clock: (0.65,0,0.35,1) is the cubic ease-in-out.
static double FillNow(const BarPill& p) {
    double now = NowMs();
    if (p.slideDur <= 0 || now >= p.slideT0 + p.slideDur) return p.fillPx;
    if (now <= p.slideT0) return p.slideFrom;
    double u = (now - p.slideT0) / p.slideDur;
    double v = u * 2 / 3;                             // the holding front (RunSweep)
    double e = p.slideCap && p.slideHold ? (v < 0.5 ? 4 * v * v * v : 0.5 + 3 * (v - 0.5))
             : u < 0.5 ? 4 * u * u * u : 1 - std::pow(-2 * u + 2, 3) / 2;
    double x = p.slideFrom + (p.slideTo - p.slideFrom) * e;
    return p.slideCap ? std::min(x, p.fillPx) : x;   // opening: the fill stops at its value, the front runs on
}

// ---- text over the bar: split exactly at the fill's edge ----
// The text row is drawn once, in its light colours. A live copy of it (CompositionVisualSurface of the
// row) masks a dark colour on a sprite that sits inside the fill, so the fill's clip trims the dark text
// at the edge, and the light row is clipped to start at the same edge (an expression on the fill's clip).
// The split follows the fill on the compositor, through every slide, mid-letter if need be. Slider mode
// tints the dark copy lavender ink. Pieces no longer switch colour as a whole (a piece straddling the edge
// showed dark text on the dark track).
static void StartGlintMove(BarPill& p);
static void FadeSprite(winrt::Windows::UI::Composition::SpriteVisual s, double to, int ms);
static void PlaceInk(BarPill* p) {
    if (!p->inkSprite || !p->row || !p->layers) return;
    double w = p->row.ActualWidth(), h = p->row.ActualHeight();
    if (w <= 0 || h <= 0) return;
    wf::Point o{0, 0};
    try { o = p->row.TransformToVisual(p->layers).TransformPoint(wf::Point{0, 0}); } catch (...) {}
    p->inkSurface.SourceSize({(float)w, (float)h});
    p->inkSprite.Size({(float)w, (float)h});
    p->inkSprite.Offset({o.X, o.Y, 0});
    for (int i : {0, 1}) {
        auto& box = p->line[i]->box;
        wf::Point at{0, 0};
        try { at = box.TransformToVisual(p->layers).TransformPoint(wf::Point{0, 0}); } catch (...) {}
        const Thickness m{at.X, at.Y, 0, 0};
        for (auto& c : {p->edge[i], p->fillEdge[i], p->tintClip[i]}) if (c.Margin() != m) c.Margin(m);
        Media::RectangleGeometry g;
        g.Rect(wf::Rect{0, -2, (float)box.ActualWidth(), (float)box.ActualHeight() + 4});
        p->tintClip[i].Clip(g);
    }
    for (auto* t : {&p->tailTint, &p->drainTint}) {
        if (!t->sprite) continue;
        float tw = (float)t->box.ActualWidth(), th = (float)t->box.ActualHeight();
        wf::Point q{0, 0};                            // in its line, wherever that has scrolled to
        try { q = t->box.TransformToVisual(p->line[t == &p->tailTint ? 0 : 1]->what).TransformPoint(wf::Point{0, 0}); } catch (...) {}
        t->surface.SourceSize({tw, th});
        t->sprite.Size({tw, th});
        t->sprite.Offset({q.X, q.Y, 0});
        if (t == &p->tailTint && p->glint) {           // the glint lies over the same word
            p->glint.Size({tw, th});
            p->glint.Offset({q.X, q.Y, 0});
            if (std::abs(p->glintW - tw) > 0.5f) {
                p->glintW = tw;
                if (p->glintOn) StartGlintMove(*p);
            }
        }
    }
}

// breathing red over a piece of text (1.3 s each way, between a light and a full tint)
static void SetTint(BarPill::Tint& t, bool on) {
    if (!t.sprite || on == t.on) return;
    t.on = on;
    auto c = t.sprite.Compositor();
    t.sprite.StopAnimation(L"Opacity");
    if (!on || AnimScale() == 0) {
        t.sprite.Opacity(on ? 0.95f : 0.0f);
        return;
    }
    auto ease = c.CreateCubicBezierEasingFunction({0.37f, 0.0f}, {0.63f, 1.0f});
    auto a = c.CreateScalarKeyFrameAnimation();
    a.InsertKeyFrame(0.0f, 0.57f);
    a.InsertKeyFrame(0.5f, 0.95f, ease);
    a.InsertKeyFrame(1.0f, 0.57f, ease);
    a.Duration(std::chrono::milliseconds(2600));
    a.IterationBehavior(winrt::Windows::UI::Composition::AnimationIterationBehavior::Forever);
    t.sprite.StartAnimation(L"Opacity", a);
}

// the fill's colour, and with it the text past its edge
static void SetBarColor(BarPill& p, Color c) {
    if (c == p.fillTo) return;
    p.fillTo = c;
    AnimateColor(p.fillBrush, c);
    AnimateColor(p.lightStrong, c);
    AnimateColor(p.lightSub, Mix(c, cTileOff, 0.2));
    for (auto& s : p.line) SetFillEdge(*s, c, true);
}

// the icon: a font glyph, or the battery drawing (mode 0 normal, 1 charging, 2 off)
static void SetBarIcon(BarPill& p, const wchar_t* glyph) {
    p.icon.Text(glyph);
    p.icon.Visibility(Visibility::Visible);
    p.bat.root.Visibility(Visibility::Collapsed);
}
static void SetBarIcon(BarPill& p, int mode, int pct) {
    SetBatGlyph(p.bat, mode, pct);
    p.bat.root.Visibility(Visibility::Visible);
    p.icon.Visibility(Visibility::Collapsed);
}

// the light text starts where the fill ends (an expression, so it follows every slide)
static void StartLightClip(BarPill& p) {
    auto ex = p.lightClip.Compositor().CreateExpressionAnimation(L"Max(0, W - f.RightInset)");
    ex.SetScalarParameter(L"W", (float)p.W);
    ex.SetReferenceParameter(L"f", p.fillClip);
    p.lightClip.StartAnimation(L"LeftInset", ex);
}

// a new width (edit mode): everything back in proportion at once; called per frame while it glides
static void SetBarWidth(BarPill& p, double w) {
    if (std::abs(w - p.W) < 0.1) return;
    p.W = w;
    p.fill.Width(w);
    p.over.Width(w);
    p.fillContent.Width(w);
    p.chev.Width(w);
    auto px = [&](double v) { return w * std::clamp(v, 0.0, 100.0) / 100; };
    p.fillPx = px(p.valPct);
    p.fillTarget = w - p.fillPx;
    p.slideDur = 0;
    p.settleAt = 0;
    SlideInset(p.fillClip, L"RightInset", w - p.fillPx + (p.fillPx > 0 ? 0 : 1), 0, 0, false);
    p.overX0 = px(p.limPct);
    SlideInset(p.overClip, L"LeftInset", p.overShown ? p.overX0 : w, 0, 0, false);
    SlideInset(p.overClip, L"RightInset", 0, 0, 0, false);
    p.chevX0 = p.fillPx;
    p.chevX1 = px(p.limPct);
    SlideInset(p.chevInset, L"LeftInset", p.fillPx, 0, 0, false);
    SlideInset(p.chevInset, L"RightInset", w - px(p.limPct), 0, 0, false);
    StartLightClip(p);
}

// a soft white band (bell-shaped, `peak` at its middle), `width` px long, for the glints
static winrt::Windows::UI::Composition::CompositionLinearGradientBrush LightBand(
    winrt::Windows::UI::Composition::Compositor const& c, float width, double peak) {
    auto b = c.CreateLinearGradientBrush();
    b.MappingMode(winrt::Windows::UI::Composition::CompositionMappingMode::Absolute);
    b.StartPoint({0, 0});
    b.EndPoint({width, 0});
    Color white{255, 255, 255, 255};
    for (auto [o, a] : {std::pair{0.f, 0.0}, {0.25f, 0.3}, {0.5f, 1.0}, {0.75f, 0.3}, {1.f, 0.0}})
        b.ColorStops().Append(c.CreateColorGradientStop(o, Alpha(white, a * peak)));
    b.Offset({-2 * width, 0});
    return b;
}

static void StartGlintMove(BarPill& p) {
    auto c = p.glint.Compositor();
    auto ease = c.CreateCubicBezierEasingFunction({0.37f, 0.0f}, {0.63f, 1.0f});
    auto a = c.CreateScalarKeyFrameAnimation();
    a.InsertKeyFrame(0.0f, -40.0f);
    a.InsertKeyFrame(2.2f / 3.3f, p.glintW, ease);
    a.InsertKeyFrame(1.0f, p.glintW);
    a.Duration(std::chrono::milliseconds(3300));
    a.IterationBehavior(winrt::Windows::UI::Composition::AnimationIterationBehavior::Forever);
    p.glintBand.StartAnimation(L"Offset.X", a);
}

static void SetGlint(BarPill& p, bool on) {
    if (!p.glint || AnimScale() == 0) on = false;
    if (on == p.glintOn) return;
    p.glintOn = on;
    if (on) StartGlintMove(p);
    FadeSprite(p.glint, on ? 1 : 0, 400);
}

// the rating slides in from the right as it fades in (520 ms), or goes (300 ms)
static void SetTail(BarPill& p, bool on, bool animate) {
    if (on == p.tailShown) return;
    p.tailShown = on;
    p.tailReady = on && !(animate && AnimScale() > 0);
    if (animate && AnimScale() > 0) {
        Anim::Storyboard sb;
        int ms = on ? 520 : 300;
        sb.Children().Append(DA(p.tailWrap, L"Opacity", p.tailWrap.Opacity(), on ? 1 : 0, ms, 0, Anim::EasingMode::EaseInOut));
        sb.Children().Append(DA(p.tailX, L"X", p.tailX.X(), on ? 0 : 10, ms, 0, Anim::EasingMode::EaseInOut));
        sb.FillBehavior(Anim::FillBehavior::Stop);
        if (on) {
            BarPill* pp = &p;
            sb.Completed([pp](auto&&, auto&&) {
                if (!g_menu || !pp->tailShown || pp->tailReady) return;
                pp->tailReady = true;
                RefreshBattery();
            });
        }
        sb.Begin();
    }
    p.tailWrap.Opacity(on ? 1 : 0);
    p.tailX.X(on ? 0 : 10);
}

// plugged in with the menu open: light runs along the filled part once
static void PlugGlint(BarPill& p) {
    if (!p.plug || AnimScale() == 0) return;
    auto c = p.plug.Compositor();
    auto ease = c.CreateCubicBezierEasingFunction({0.37f, 0.0f}, {0.63f, 1.0f});
    float f = (float)p.fillPx;
    p.plug.Size({(float)p.W, 56});
    auto x = c.CreateScalarKeyFrameAnimation();
    x.InsertKeyFrame(0.0f, -0.25f * f - 75);
    x.InsertKeyFrame(1.0f, 1.25f * f - 75, ease);
    x.Duration(std::chrono::milliseconds(900));
    auto o = c.CreateScalarKeyFrameAnimation();
    o.InsertKeyFrame(0.0f, 0.0f);
    o.InsertKeyFrame(0.5f, 1.0f, ease);
    o.InsertKeyFrame(1.0f, 0.0f, ease);
    o.Duration(std::chrono::milliseconds(900));
    p.plugBand.StartAnimation(L"Offset.X", x);
    p.plug.StartAnimation(L"Opacity", o);
}

static void SetupInk(BarPill* p) {
    namespace Comp = winrt::Windows::UI::Composition;
    using winrt::Windows::UI::Xaml::Hosting::ElementCompositionPreview;
    auto c = ElementCompositionPreview::GetElementVisual(p->layers).Compositor();
    p->inkSurface = c.CreateVisualSurface();
    p->inkSurface.SourceVisual(ElementCompositionPreview::GetElementVisual(p->row));
    auto sb = c.CreateSurfaceBrush(p->inkSurface);
    sb.Stretch(Comp::CompositionStretch::Fill);
    p->inkColor = c.CreateColorBrush(cInk);
    auto mask = c.CreateMaskBrush();
    mask.Source(p->inkColor);
    mask.Mask(sb);
    p->inkSprite = c.CreateSpriteVisual();
    p->inkSprite.Brush(mask);
    ElementCompositionPreview::SetElementChildVisual(p->inkHost, p->inkSprite);
    // the light row starts where the fill ends
    auto wrapVis = ElementCompositionPreview::GetElementVisual(p->rowWrap);
    p->lightClip = c.CreateInsetClip();
    wrapVis.Clip(p->lightClip);
    StartLightClip(*p);
    p->icon.Foreground(p->lightStrong);
    p->title->tb.Foreground(p->lightStrong);
    p->tailDot.Foreground(p->lightStrong);
    p->tail->tb.Foreground(p->lightStrong);
    for (auto& s : p->seg) s->tb.Foreground(p->lightSub);
    for (auto& d : p->dot) d.Foreground(p->lightSub);
    // red tints
    Comp::ContainerVisual all[2]{c.CreateContainerVisual(), c.CreateContainerVisual()};
    p->tailTint.box = p->tailBox;
    p->drainTint.box = p->segBox[1];
    for (auto* t : {&p->tailTint, &p->drainTint}) {
        t->surface = c.CreateVisualSurface();
        t->surface.SourceVisual(ElementCompositionPreview::GetElementVisual(t->box));
        auto tb = c.CreateSurfaceBrush(t->surface);
        tb.Stretch(Comp::CompositionStretch::Fill);
        auto tm = c.CreateMaskBrush();
        tm.Source(c.CreateColorBrush(cFail));
        tm.Mask(tb);
        t->sprite = c.CreateSpriteVisual();
        t->sprite.Brush(tm);
        t->sprite.Opacity(0);
        all[t == &p->tailTint ? 0 : 1].Children().InsertAtTop(t->sprite);
        t->box.SizeChanged([p](auto&&, auto&&) { PlaceInk(p); });
    }
    {
        auto gb = c.CreateSurfaceBrush(p->tailTint.surface);
        gb.Stretch(Comp::CompositionStretch::Fill);
        auto gm = c.CreateMaskBrush();
        p->glintBand = LightBand(c, 40, 0.5);
        gm.Source(p->glintBand);
        gm.Mask(gb);
        p->glint = c.CreateSpriteVisual();
        p->glint.Brush(gm);
        p->glint.Opacity(0);
        all[0].Children().InsertAtTop(p->glint);
        p->plugBand = LightBand(c, 150, 0.38);
        p->plug = c.CreateSpriteVisual();
        p->plug.Brush(p->plugBand);
        p->plug.Opacity(0);
        ElementCompositionPreview::SetElementChildVisual(p->plugHost, p->plug);
    }
    for (int i : {0, 1}) ElementCompositionPreview::SetElementChildVisual(p->tintAt[i], all[i]);
    p->titleRow.SizeChanged([p](auto&&, auto&&) { PlaceInk(p); });
    p->row.SizeChanged([p](auto&&, auto&&) { PlaceInk(p); });
    p->layers.SizeChanged([p](auto&&, auto&&) { PlaceInk(p); });
    PlaceInk(p);
}

static void SetBarInk(BarPill& p, bool lavender) {
    p.lavender = lavender;
    if (p.inkColor) p.inkColor.Color(lavender ? cTextOn : cInk);
    PlaceInk(&p);
}

// per-frame ink while any bar's fill is sliding
static winrt::event_token g_barTickToken{};
static bool g_barTick = false;
static void StopBarTick() {
    if (g_barTick) { Media::CompositionTarget::Rendering(g_barTickToken); g_barTick = false; }
}
static void EnsureBarTick() {
    if (g_barTick) return;
    g_barTickToken = Media::CompositionTarget::Rendering([](auto&&, auto&&) {
        if (!g_menu || !g_menu->open) { StopBarTick(); return; }
        double now = NowMs();
        bool more = false;
        for (BarPill* p : {&g_menu->health, &g_menu->power}) {
            SetBarInk(*p, p->lavender);
            if (p->slideDur > 0 && now < p->slideT0 + p->slideDur) more = true;
        }
        if (!more) StopBarTick();
    });
    g_barTick = true;
}

// ---- the details line changes as one ----
// Pieces changed in one update leave together (up and out, 150 ms), all texts swap at once, then the
// changed pieces come in from below (170 ms) while the unchanged ones glide from their old place to the
// new (260 ms) — no piece lands before another. An update arriving mid-change is picked up at the end.
// While the menu is still rising (or closed) texts are just set.
static void SetBarInk(BarPill& p, bool lavender);

static FrameworkElement DetailPart(BarPill& p, int k) {
    return k % 2 == 0 ? FrameworkElement(p.segBox[k / 2]) : FrameworkElement(p.dot[k / 2]);
}
// what fades (the text itself, inside its box)
static UIElement DetailInk(BarPill& p, int k) {
    return k % 2 == 0 ? UIElement(p.seg[k / 2]->tb) : UIElement(p.dot[k / 2]);
}
static Media::TranslateTransform DetailTr(BarPill& p, int k) {
    return k % 2 == 0 ? p.seg[k / 2]->tr : p.dotTr[k / 2];
}

static void ApplyBarDetails(BarPill& p) {
    for (int i = 0; i < 3; i++) {
        p.seg[i]->tb.Text(p.dCur[i]);
        p.seg[i]->cur = p.seg[i]->want = p.dCur[i];
        p.segBox[i].Visibility(p.dCur[i].empty() ? Visibility::Collapsed : Visibility::Visible);
    }
    p.dot[0].Visibility(p.dCur[1].empty() ? Visibility::Collapsed : Visibility::Visible);
    p.dot[1].Visibility(p.dCur[2].empty() ? Visibility::Collapsed : Visibility::Visible);
}

static void StillBarDetails(BarPill& p) {
    if (p.dSb) { p.dSb.Stop(); p.dSb = nullptr; }
    for (int k = 0; k < 5; k++) {
        DetailInk(p, k).Opacity(1);
        auto tr = DetailTr(p, k);
        tr.X(0);
        tr.Y(0);
    }
}

static void StepBarDetails(BarPill* p);

static void SetBarDetails(BarPill& p, const std::wstring& a, const std::wstring& b, const std::wstring& c) {
    p.dWant[0] = a; p.dWant[1] = b; p.dWant[2] = c;
    if (!MenuSettled()) {
        p.dPhase = 0;
        StillBarDetails(p);
        for (int i = 0; i < 3; i++) p.dCur[i] = p.dWant[i];
        ApplyBarDetails(p);
        return;
    }
    if (p.dPhase != 0) return;                       // the running change picks it up when it ends
    if (p.dWant[0] == p.dCur[0] && p.dWant[1] == p.dCur[1] && p.dWant[2] == p.dCur[2]) return;
    StepBarDetails(&p);
}

static void StepBarDetails(BarPill* p) {
    struct Snap { bool vis[5]; double x[5]; bool ch[3]; };
    Snap s{};
    for (int k = 0; k < 5; k++) {
        auto e = DetailPart(*p, k);
        s.vis[k] = e.Visibility() == Visibility::Visible;
        s.x[k] = s.vis[k] ? e.TransformToVisual(p->details).TransformPoint(wf::Point{0, 0}).X : 0;
    }
    for (int i = 0; i < 3; i++) s.ch[i] = p->dWant[i] != p->dCur[i];
    p->dPhase = 1;

    auto swap = [p, s] {
        if (!g_menu) return;
        for (int i = 0; i < 3; i++)                     // keep the leaving pieces hidden across the swap
            if (s.ch[i] && s.vis[2 * i]) p->seg[i]->tb.Opacity(0);
        if (p->dSb) { p->dSb.Stop(); p->dSb = nullptr; }
        for (int i = 0; i < 3; i++) p->dCur[i] = p->dWant[i];
        ApplyBarDetails(*p);
        p->details.UpdateLayout();
        SetBarInk(*p, p->lavender);
        Anim::Storyboard in;
        for (int k = 0; k < 5; k++) {
            auto e = DetailPart(*p, k);
            if (e.Visibility() != Visibility::Visible) continue;
            auto tr = DetailTr(*p, k);
            bool isSeg = k % 2 == 0;
            if ((isSeg && s.ch[k / 2]) || !s.vis[k]) {   // new text, or a piece appearing: in from below
                tr.X(0);
                in.Children().Append(DA(DetailInk(*p, k), L"Opacity", 0, 1, 170, 0, Anim::EasingMode::EaseInOut));
                if (isSeg) in.Children().Append(DA(tr, L"Y", 6, 0, 170, 0, Anim::EasingMode::EaseInOut));
            } else {                                     // same text, new place: glide there
                double nx = e.TransformToVisual(p->details).TransformPoint(wf::Point{0, 0}).X;
                double dx = s.x[k] - nx;
                if (std::abs(dx) > 0.5) in.Children().Append(DA(tr, L"X", dx, 0, 260, 0, Anim::EasingMode::EaseInOut));
            }
        }
        p->dPhase = 2;
        p->dSb = in;
        in.Completed([p](auto&&, auto&&) {
            if (!g_menu || p->dPhase != 2) return;
            StillBarDetails(*p);
            p->dPhase = 0;
            if (p->dWant[0] != p->dCur[0] || p->dWant[1] != p->dCur[1] || p->dWant[2] != p->dCur[2])
                StepBarDetails(p);
        });
        in.Begin();
    };

    Anim::Storyboard out;
    for (int i = 0; i < 3; i++) {
        if (!s.ch[i] || !s.vis[2 * i]) continue;
        out.Children().Append(DA(p->seg[i]->tb, L"Opacity", 1, 0, 150, 0, Anim::EasingMode::EaseInOut));
        out.Children().Append(DA(p->seg[i]->tr, L"Y", 0, -6, 150, 0, Anim::EasingMode::EaseInOut));
    }
    if (out.Children().Size() == 0) { swap(); return; }
    p->dSb = out;
    out.Completed([p, swap](auto&&, auto&&) {
        if (!g_menu || p->dPhase != 1) return;
        swap();
    });
    out.Begin();
}

// one direction of a crosshatch: thin lines in `line`, clear between, 45 degrees (flip: the other way)
static Media::LinearGradientBrush HatchBrush(Color line, bool flip) {
    Media::LinearGradientBrush g;
    g.MappingMode(Media::BrushMappingMode::Absolute);
    g.StartPoint(wf::Point{0, flip ? 6.f : 0.f});
    g.EndPoint(wf::Point{6, flip ? 0.f : 6.f});
    g.SpreadMethod(Media::GradientSpreadMethod::Repeat);
    Color clear = Alpha(line, 0);
    for (auto [c, o] : {std::pair{line, 0.0}, std::pair{line, 0.3}, std::pair{clear, 0.3}, std::pair{clear, 1.0}}) {
        Media::GradientStop s;
        s.Color(c);
        s.Offset(o);
        g.GradientStops().Append(s);
    }
    return g;
}

static BarPill MakeBarPill(const wchar_t* glyph, Color fillColor) {
    namespace Comp = winrt::Windows::UI::Composition;
    using winrt::Windows::UI::Xaml::Hosting::ElementCompositionPreview;
    BarPill p;
    p.pill = Controls::Border();
    p.pill.Height(56);
    p.pill.CornerRadius(CornerRadius{28, 28, 28, 28});
    p.pill.Background(Brush(cTileOff));
    Controls::Grid layers;
    {
        // everything inside the pill is clipped to its rounded shape (fill, hatch, chevrons)
        auto vis = ElementCompositionPreview::GetElementVisual(layers);
        auto c = vis.Compositor();
        auto geo = c.CreateRoundedRectangleGeometry();
        geo.Size({(float)p.W, 56});
        geo.CornerRadius({28, 28});
        vis.Clip(c.CreateGeometricClip(geo));
        layers.SizeChanged([geo](auto&&, SizeChangedEventArgs const& e) {
            geo.Size({(float)e.NewSize().Width, (float)e.NewSize().Height});
        });
    }
    // full-width fill, revealed from the left by an inset clip (see BarPill::fillClip)
    p.fill = Controls::Border();
    p.fill.HorizontalAlignment(HorizontalAlignment::Left);
    p.fill.Width(p.W);
    p.fillBrush = Brush(fillColor);
    p.fill.Background(p.fillBrush);
    p.fill.IsHitTestVisible(false);
    {
        auto vis = ElementCompositionPreview::GetElementVisual(p.fill);
        p.fillClip = vis.Compositor().CreateInsetClip();
        p.fillClip.RightInset((float)p.W);
        p.sweep = vis.Compositor().CreatePropertySet();
        p.sweep.InsertScalar(L"F", 0.0f);
        vis.Clip(p.fillClip);
    }
    layers.Children().Append(p.fill);
    {
        // the hatch rides inside the fill, so the fill's clip reveals it
        p.over = Controls::Grid();
        p.over.HorizontalAlignment(HorizontalAlignment::Left);
        p.over.Width(p.W);
        {
            auto vis = ElementCompositionPreview::GetElementVisual(p.over);
            p.overClip = vis.Compositor().CreateInsetClip();
            p.overClip.LeftInset((float)p.W);           // nothing hatched until told
            vis.Clip(p.overClip);
        }
        p.over.IsHitTestVisible(false);
        Color line = Alpha(Mix(cSilent, Color{255, 0, 0, 0}, 0.45), 0.85);
        for (bool flip : {false, true}) {
            Shapes::Rectangle r;
            r.Fill(HatchBrush(line, flip));
            p.over.Children().Append(r);
        }
        // fill content: the hatch, and a host for the dark copy of the text (see SetupInk)
        Controls::Grid content;
        p.fillContent = content;
        content.Width(p.W);
        content.IsHitTestVisible(false);
        content.Children().Append(p.over);
        p.plugHost = Controls::Grid();
        content.Children().Append(p.plugHost);
        p.inkHost = Controls::Grid();
        content.Children().Append(p.inkHost);
        for (auto& e : p.fillEdge) { e = Controls::Canvas(); content.Children().Append(e); }
        p.fill.Child(content);
    }
    {
        // chevron bands: filled ">" shapes the bar's full height, one shade, 8 px thick, 16 px apart
        p.chev = Controls::Canvas();
        p.chev.HorizontalAlignment(HorizontalAlignment::Left);
        p.chev.Width(p.W);
        p.chev.Height(56);
        p.chev.Opacity(0);
        p.chev.IsHitTestVisible(false);
        {
            auto vis = ElementCompositionPreview::GetElementVisual(p.chev);
            p.chevInset = vis.Compositor().CreateInsetClip();
            p.chevInset.LeftInset((float)p.W);
            vis.Clip(p.chevInset);
        }
        Controls::Canvas row;
        p.chevXf = Media::TranslateTransform();
        row.RenderTransform(p.chevXf);
        auto shade = Brush(Alpha(fillColor, 0.2));
        for (int i = 0; i < 24; i++) {                   // from -32 (the tip reaches 14 further) to past the end
            float x = -32.f + i * 16.f;
            Shapes::Polygon pg;
            Media::PointCollection pts;
            for (auto [px, py] : {std::pair{0.f, 0.f}, {8.f, 0.f}, {22.f, 28.f}, {8.f, 56.f}, {0.f, 56.f}, {14.f, 28.f}})
                pts.Append(wf::Point{x + px, py});
            pg.Points(pts);
            pg.Fill(shade);
            row.Children().Append(pg);
        }
        p.chev.Children().Append(row);
        layers.Children().Append(p.chev);
    }

    p.row = Controls::Grid();                           // icon | title over details
    auto& row = p.row;
    row.Margin(Thickness{16, 0, 12, 0});               // as a tile's
    row.VerticalAlignment(VerticalAlignment::Center);
    for (auto w : {GridLengthHelper::Auto(), GridLengthHelper::FromValueAndType(1, GridUnitType::Star)}) {
        Controls::ColumnDefinition cd;
        cd.Width(w);
        row.ColumnDefinitions().Append(cd);
    }
    p.icon = Controls::TextBlock();
    p.icon.Text(glyph);
    p.icon.FontFamily(Media::FontFamily(kIconFont));
    p.icon.FontSize(18);
    p.icon.VerticalAlignment(VerticalAlignment::Center);
    p.icon.Margin(Thickness{0, 0, 12, 0});
    p.icon.IsHitTestVisible(false);
    p.fillTo = fillColor;
    p.lightStrong = Brush(fillColor);
    p.lightSub = Brush(Mix(fillColor, cTileOff, 0.2));
    p.bat = MakeBatGlyph(20, 1.5, p.lightStrong);
    p.bat.root.Margin(Thickness{0, 0, 10, 0});         // 20 px in the 18 px icon's place (not left of it: the
                                                       // dark copy starts at the row's edge)
    p.bat.root.VerticalAlignment(VerticalAlignment::Center);
    p.bat.root.Visibility(Visibility::Collapsed);
    Controls::Grid::SetColumn(p.bat.root, 0);
    Controls::StackPanel txt;
    txt.VerticalAlignment(VerticalAlignment::Center);
    p.txt = txt;
    p.title = MakeAnimText(14, 600);
    p.titleRow = Controls::StackPanel();
    p.titleRow.Orientation(Controls::Orientation::Horizontal);
    p.titleRow.HorizontalAlignment(HorizontalAlignment::Left);
    p.titleRow.Children().Append(p.title->tb);
    p.tailDot = MenuText(14, 600, cInk);
    p.tailDot.Text(L"\u00B7");
    p.tailDot.Margin(Thickness{8, 0, 8, 0});
    p.tailDot.Visibility(Visibility::Collapsed);
    p.tailWrap = Controls::StackPanel();
    p.tailWrap.Orientation(Controls::Orientation::Horizontal);
    p.tailX = Media::TranslateTransform();
    p.tailX.X(10);
    p.tailWrap.RenderTransform(p.tailX);
    p.tailWrap.Opacity(0);
    p.titleRow.Children().Append(p.tailWrap);
    p.tailWrap.Children().Append(p.tailDot);
    p.tail = MakeAnimText(14, 600);
    p.tailBox = Controls::Border();
    p.tailBox.Child(p.tail->tb);
    p.tailWrap.Children().Append(p.tailBox);
    p.details = Controls::StackPanel();
    p.details.Orientation(Controls::Orientation::Horizontal);
    for (int i = 0; i < 3; i++) {
        p.seg[i] = MakeAnimText(12, i == 0 ? 600 : 500);
        p.segBox[i] = Controls::Border();
        p.segBox[i].Background(Brush(Color{0, 0, 0, 0}));   // hit-testable everywhere in the box
        p.segBox[i].Child(p.seg[i]->tb);
        p.details.Children().Append(p.segBox[i]);
        if (i < 2) {
            p.dot[i] = MenuText(12, 500, cInk);
            p.dot[i].Text(L"\u00B7");
            p.dot[i].Margin(Thickness{7, 0, 7, 0});      // space both sides (trailing spaces don't count)
            p.dotTr[i] = Media::TranslateTransform();
            p.dot[i].RenderTransform(p.dotTr[i]);
            p.details.Children().Append(p.dot[i]);
        }
    }
    p.line[0] = MakeScroller(14, 600, cInk, p.titleRow);
    p.line[0]->full = 14;
    p.line[0]->size = [a = p.title->tb, b = p.tailDot, c = p.tail->tb](double v) { for (auto& t : {a, b, c}) t.FontSize(v); };
    p.line[1] = MakeScroller(12, 400, cInk, p.details);
    p.line[1]->full = 12;
    p.line[1]->size = [a = p.seg[0]->tb, b = p.dot[0], c = p.seg[1]->tb, d = p.dot[1], e = p.seg[2]->tb](double v) { for (auto& t : {a, b, c, d, e}) t.FontSize(v); };
    p.tintHost = Controls::Grid();
    for (int i : {0, 1}) {
        auto& s = *p.line[i];
        txt.Children().Append(s.box);
        s.box.IsHitTestVisible(true);                  // its pieces are pointed at
        s.box.Children().Clear();
        s.box.Children().Append(s.what);
        p.edge[i] = Controls::Canvas();
        p.edge[i].Children().Append(s.fadeL);
        p.edge[i].Children().Append(s.fadeR);
        s.fillL = FadeEdge(s.fillLStop, s.fillLClear, true);
        s.fillR = FadeEdge(s.fillRStop, s.fillRClear, false);
        SetFillEdge(s, fillColor, false);
        p.fillEdge[i].Children().Append(s.fillL);
        p.fillEdge[i].Children().Append(s.fillR);
        s.along = Media::TranslateTransform();
        p.tintAt[i] = Controls::Grid();
        p.tintAt[i].RenderTransform(s.along);
        p.tintClip[i] = Controls::Canvas();
        p.tintClip[i].Children().Append(p.tintAt[i]);
        p.tintHost.Children().Append(p.tintClip[i]);
        for (auto& e : {p.edge[i], p.fillEdge[i], p.tintClip[i]}) {
            e.HorizontalAlignment(HorizontalAlignment::Left);
            e.VerticalAlignment(VerticalAlignment::Top);
            e.IsHitTestVisible(false);
        }
        std::weak_ptr<Scroller> weak = p.line[i];
        s.what.SizeChanged([weak](auto&&, auto&&) { if (auto sp = weak.lock()) RefreshScroll(*sp); });
    }
    Controls::Grid::SetColumn(p.icon, 0);
    Controls::Grid::SetColumn(txt, 1);
    row.Children().Append(p.icon);
    row.Children().Append(p.bat.root);
    row.Children().Append(txt);
    // the light text sits in a full-size wrapper whose clip starts at the fill edge (see SetupInk)
    p.rowWrap = Controls::Grid();
    p.rowWrap.IsHitTestVisible(true);
    p.rowWrap.Children().Append(row);
    for (auto& e : p.edge) p.rowWrap.Children().Append(e);
    layers.Children().Append(p.rowWrap);
    p.tintHost.IsHitTestVisible(false);
    layers.Children().Append(p.tintHost);
    p.layers = layers;
    p.pill.Child(layers);
    return p;
}

// hovering a detail shows its alternative (Wh, minutes, recent loss)
// is the point (pill coordinates) over detail piece i's box (a few px of slack)?
static bool OverBox(BarPill& p, int i, wf::Point pt) {
    auto b = p.segBox[i];
    if (!b || b.Visibility() != Visibility::Visible) return false;
    try {
        auto o = b.TransformToVisual(p.pill).TransformPoint(wf::Point{0, 0});
        return pt.X >= o.X - 3 && pt.X <= o.X + b.ActualWidth() + 3 &&
               pt.Y >= o.Y - 4 && pt.Y <= o.Y + b.ActualHeight() + 4;
    } catch (...) { return false; }
}

// Hover is worked out from the pointer's position over the whole pill, on pointer moves only. Enter/leave
// events on the pieces also fired when layout changed under a still pointer (the text swapping), which
// ended the hover mid-change and brought the old text back, several times over.
static void HoverAt(BarPill* p, const wf::Point* pt) {
    int idx = -1;
    if (pt) {
        for (int i = 0; i < 3 && idx < 0; i++) {
            if (!p->hoverable[i]) continue;
            auto b = p->segBox[i];
            if (b.Visibility() != Visibility::Visible) continue;
            try {
                auto o = b.TransformToVisual(p->pill).TransformPoint(wf::Point{0, 0});
                if (pt->X >= o.X - 3 && pt->X <= o.X + b.ActualWidth() + 3 &&
                    pt->Y >= o.Y - 4 && pt->Y <= o.Y + b.ActualHeight() + 4) idx = i;
            } catch (...) {}
        }
    }
    if (idx == p->hover) return;
    if (p->hover >= 0) p->segBox[p->hover].MinWidth(0);
    // while hovered a piece keeps at least its width, so a shorter alternative can't pull it away
    if (idx >= 0) p->segBox[idx].MinWidth(p->segBox[idx].ActualWidth());
    p->hover = idx;
    if (g_menu && p == &g_menu->upd) RefreshUpdates();
    else RefreshBattery();
}

static void HoverDetail(BarPill* p, int i) {
    p->hoverable[i] = true;
    if (p->hoverWired) return;
    p->hoverWired = true;
    p->pill.PointerMoved([p](auto&&, Input::PointerRoutedEventArgs const& e) {
        auto pt = e.GetCurrentPoint(p->pill).Position();
        HoverAt(p, &pt);
    });
    p->pill.PointerExited([p](auto&&, auto&&) { HoverAt(p, nullptr); });
}

// ---- charge-limit slider: the bar snaps to the limits G-Helper takes on this laptop (on the G14 80 and 100, or
//      any 5 % from 40 where G-Helper takes it). Picking 100 asks first: Once | Confirm? | Permanently.
//      The helper changes G-Helper's charge_limit and restarts G-Helper so it applies it; "Applying…"
//      while the helper reports it busy (battery reading "applying"), then back to Health.
static void EndLimitPending();

static int LimitFromX(double x) {
    double at = x / g_menu->health.W * 100.0;
    int best = g_dev.limits[0];
    for (int l : g_dev.limits) if (std::abs(l - at) <= std::abs(best - at)) best = l;
    return best;
}
// the next one up or down
static int LimitStep(int from, bool up) {
    int to = from;
    for (int l : g_dev.limits) {
        if (up && l > from) return l;
        if (!up && l < from) to = l;
    }
    return up ? std::max(from, g_dev.limits.back()) : to;
}

static void EnterLimitSlider() {
    if (!g_menu || !g_w || g_dev.noLimit) return;
    auto& m = *g_menu;
    m.batSlider = true;
    m.batConfirm = false;
    m.batSliderVal = (int)g_w->battery[L"limit"].num(80);   // starts at the current limit
    RefreshBattery();
}

static void LeaveLimitSlider() {
    if (!g_menu) return;
    g_menu->batSlider = false;
    g_menu->batDragging = false;
    g_menu->batConfirm = false;
    RefreshBattery();
}

static void EndLimitPending() {
    auto& m = *g_menu;
    m.batPending = -1;
    if (m.batPendingTimer) { m.batPendingTimer.Stop(); m.batPendingTimer = nullptr; }
}

static void SendLimit(int v, bool once) {
    auto& m = *g_menu;
    m.batSlider = false;
    m.batDragging = false;
    m.batConfirm = false;
    m.batPending = v;
    m.batPendingAt = NowMs();
    SendCommand("limit " + std::to_string(v) + (once ? " once" : ""));
    EachCopy([] { g_w->limitSentAt = NowMs(); MaybeStartLimitWait(); });   // the widget's amber "Switching" starts now
    // safety net only: normally the helper's "applying" ends it
    m.batPendingTimer = DispatcherTimer();
    m.batPendingTimer.Interval(std::chrono::seconds(60));
    m.batPendingTimer.Tick([](auto&&, auto&&) {
        if (!g_menu) return;
        EndLimitPending();
        RefreshBattery();
    });
    m.batPendingTimer.Start();
    RefreshBattery();
}

static void ApplyLimit() {
    if (!g_menu || !g_w) return;
    auto& m = *g_menu;
    int v = m.batSliderVal;
    m.batDragging = false;
    if (v == (int)g_w->battery[L"limit"].num(-1)) { LeaveLimitSlider(); return; }   // unchanged
    if (v == 100) {                                     // 100 % asks: once, or permanently?
        m.batConfirm = true;
        RefreshBattery();
        return;
    }
    SendLimit(v, false);
}

// fade a composition sprite (the dark text copy: it renders the row's content, not the row's own opacity)
static void FadeSprite(winrt::Windows::UI::Composition::SpriteVisual s, double to, int ms) {
    if (!s) return;
    if (AnimScale() == 0) { s.Opacity((float)to); return; }
    auto c = s.Compositor();
    auto a = c.CreateScalarKeyFrameAnimation();
    a.InsertKeyFrame(1.0f, (float)to, c.CreateCubicBezierEasingFunction({0.65f, 0.0f}, {0.35f, 1.0f}));
    a.Duration(std::chrono::milliseconds((int64_t)std::max(1.0, MenuMs(ms))));
    s.StartAnimation(L"Opacity", a);
}

static void SetConfirmShown(bool on) {
    auto& m = *g_menu;
    bool shown = m.batConfirmRow.IsHitTestVisible() && m.batConfirmRow.Visibility() == Visibility::Visible;
    if (on == shown) return;
    if (on) {
        // half width: just the two buttons
        m.permText.Text(m.health.compact ? Tr(L"Always") : Tr(L"Permanently"));
        double pad = !m.health.compact ? 14 : g_lang ? 6 : 10;
        for (auto& b : {m.onceBtn, m.permBtn}) b.Child().as<Controls::TextBlock>().FontSize(m.health.compact && g_lang ? 11 : 13);
        for (auto& b : {m.onceBtn, m.permBtn}) b.Padding(Thickness{pad, 0, pad, 0});
        m.batConfirmText.Visibility(m.health.compact ? Visibility::Collapsed : Visibility::Visible);
        m.batConfirmRow.Visibility(Visibility::Visible);
        m.batConfirmRow.IsHitTestVisible(true);
        FadeTo(m.batConfirmRow, 1.0, 180);
        FadeTo(m.health.row, 0.0, 180);
        FadeSprite(m.health.inkSprite, 0.0, 180);   // the dark copy doesn't follow the row's own opacity
        m.health.row.IsHitTestVisible(false);
        if (AnimScale() > 0 && !m.batConfirmPulse) {
            Anim::DoubleAnimation a;                    // "Confirm?" pulses like a waiting title
            a.From(1.0);
            a.To(0.4);
            a.Duration(DurationHelper::FromTimeSpan(std::chrono::milliseconds(560)));
            a.AutoReverse(true);
            a.RepeatBehavior(Anim::RepeatBehaviorHelper::Forever());
            Anim::SineEase e;
            e.EasingMode(Anim::EasingMode::EaseInOut);
            a.EasingFunction(e);
            Anim::Storyboard::SetTarget(a, m.batConfirmText);
            Anim::Storyboard::SetTargetProperty(a, L"Opacity");
            m.batConfirmPulse = Anim::Storyboard();
            m.batConfirmPulse.Children().Append(a);
            m.batConfirmPulse.Begin();
        }
    } else {
        // Fading alone left its Once / Permanently buttons on the bar, invisible but still taking clicks
        // (a click on the right of the bar set a permanent 100 %): they stop taking input at once.
        m.batConfirmRow.IsHitTestVisible(false);
        FadeTo(m.batConfirmRow, 0.0, 180);
        FadeTo(m.health.row, 1.0, 180);
        FadeSprite(m.health.inkSprite, 1.0, 180);
        m.health.row.IsHitTestVisible(true);
        if (m.batConfirmPulse) { m.batConfirmPulse.Stop(); m.batConfirmPulse = nullptr; }
    }
}

static void RefreshBattery() {
    if (!g_menu || !g_w) return;
    auto& m = *g_menu;
    const JVal& b = g_w->battery;
    bool present = b[L"present"].boolean(false);
    auto vis = present ? Visibility::Visible : Visibility::Collapsed;
    m.health.pill.Visibility(vis);
    m.power.pill.Visibility(vis);
    if (present != m.batAvail) {
        m.batAvail = present;
        LayoutMenu(MenuSettled());
    }
    if (!present) return;

    // a reading that can't be had shows a dash in its number's place, and the actions bar says which
    const std::wstring dash = L"\u2013", faults = L"," + b[L"faults"].str() + L",";
    auto lost = [&](const wchar_t* what) { return faults.find(L"," + std::wstring(what) + L",") != std::wstring::npos; };
    auto wh = [&](const wchar_t* key) { double v = b[key].num(-1); return (v < 0 ? dash : Fixed1(v)) + L" Wh"; };

    // ---- health (or the charge-limit slider / confirm prompt) ----
    int curLimit = (int)b[L"limit"].num(100);
    int applying = (int)b[L"applying"].num(-1);
    bool once = b[L"once"].boolean();
    // our request is done when the helper reports nothing in progress (after it had time to start)
    if (m.batPending >= 0 && applying < 0 && (curLimit == m.batPending || NowMs() - m.batPendingAt > 4000))
        EndLimitPending();
    int busyLimit = m.batPending >= 0 ? m.batPending : applying;
    // hatch and chevrons move to a new limit only once it's in force (the config changes first, then
    // G-Helper restarts and applies it); until then they stay at the last applied one
    if (busyLimit < 0 || m.barLimit < 0) m.barLimit = curLimit;
    bool slider = m.batSlider || m.batConfirm || busyLimit >= 0;
    double health = b[L"health"].num(-1);
    double h = health < 0 ? 0 : std::clamp(health, 0.0, 100.0);
    SetConfirmShown(m.batConfirm);
    SetBarPulse(m.health, busyLimit >= 0);
    // "Release to set", for as long as it is held
    if (const bool held = m.batDragging && busyLimit < 0 && !m.batConfirm && AnimScale() > 0; held != (bool)m.health.holdPulse) {
        if (held) {
            m.health.holdPulse = MakePulse(m.health.segBox[1]);
            m.health.holdPulse.Begin();
        } else {
            m.health.holdPulse.Stop();
            m.health.holdPulse = nullptr;
            m.health.segBox[1].Opacity(1);
        }
    }
    if (slider) {
        int v = busyLimit >= 0 ? busyLimit : m.batSliderVal;
        SetBarFill(m.health, v, true);              // slides between 80 and 100 while dragging too
        SetBarColor(m.health, cTileOn);
        SetBarIcon(m.health, 0, v);                     // the battery, filled to the limit
        SetAnimText(m.health.title, Tr(L"Charge limit"));
        SetBarDetails(m.health, Pct(v),
                      busyLimit >= 0 ? Tr(L"Applying\u2026") : m.health.compact ? Tr(L"Drag") : m.batDragging ? Tr(L"Release to set") : g_dev.limits.size() == 2 ? TrF(L"Drag to {0} or {1}", std::to_wstring(g_dev.limits[0]), std::to_wstring(g_dev.limits[1])) : std::wstring(Tr(L"Drag to set")),
                      L"");
        SetBarInk(m.health, true);
    } else {
        SetBarFill(m.health, h, true);
        SetBarColor(m.health, cTurbo);                  // health is red, like the heart
        SetBarIcon(m.health, L"\xEB52");                // heart
        SetAnimText(m.health.title, Tr(L"Health"));
        std::wstring rating = b[L"rating"].str(L"Unknown");
        int span = (int)b[L"spanDays"].num(0);
        std::wstring when = span >= 365 ? std::wstring(Tr(L"1 yr")) : TrN(L"1 mo", L"{0} mo", std::max(1, (int)std::lround(span / 30.4)));
        std::wstring ratingAlt = rating == L"New" ? std::wstring(Tr(L"too new")) : rating == L"Unknown" ? dash
                               : L"\u2212" + Pct(Fixed1(b[L"lossPct"].num())) + L" / " + when;
        // hovering the percent: the capacity and the day the battery measured it ("61.8 Wh (22/12)"); on the
        // half-width tile the limit makes room for it
        std::wstring at = m.health.hover == 0 && b[L"fullWh"].num(-1) >= 0 ? b[L"fullAt"].str() : L"";
        SetBarDetails(m.health,
                      m.health.hover == 0 ? wh(L"fullWh") + (at.empty() ? L"" : L" (" + at + L")") : Pct(health < 0 ? dash : m.health.compact ? std::to_wstring((int)std::lround(health)) : Fixed1(health)),
                      (m.health.compact && !at.empty()) || g_dev.noLimit ? L"" :
                      TrF(once ? L"Limit {0} once" : L"Limit {0}", g_w->settingsLost ? dash : m.health.compact ? std::to_wstring(curLimit) : Pct(curLimit)),
                      m.health.compact ? L"" : m.health.hover == 2 ? ratingAlt : Tr(rating));
        SetBarInk(m.health, false);
    }

    // ---- power: lime fill = charge up to the limit, striped past it; red when low ----
    std::wstring flow = b[L"flow"].str(), source = b[L"source"].str();
    int pct = (int)b[L"pct"].num(), minutes = (int)b[L"minutes"].num(-1);
    double watts = b[L"watts"].num();
    bool low = pct >= 0 && pct <= 20;
    SetBarFill(m.power, std::max(pct, 0), true);
    SetBarOver(m.power, m.barLimit, pct);
    SetBarCharge(m.power, flow == L"charging" && pct < m.barLimit, pct, m.barLimit);
    SetBarColor(m.power, low ? cTurbo : cSilent);
    // plugged in and still draining: the battery struck through (the widget's Not charging mark), red watts
    bool drain = b[L"ac"].boolean(false) && flow == L"discharging";
    SetBarIcon(m.power, drain ? 2 : flow == L"unknown" ? 0 : flow != L"discharging" ? 1 : 0, std::max(pct, 0));
    // the charger's rating after its type ("AC adapter  ·  Best"); bad ones breathe red
    std::wstring charger = lost(L"charger") ? dash : b[L"chargerRating"].str();
    m.power.tailDot.Visibility(charger.empty() ? Visibility::Collapsed : Visibility::Visible);
    SetAnimText(m.power.tail, Tr(charger));
    m.power.tailWrap.Visibility(m.power.compact ? Visibility::Collapsed : Visibility::Visible);
    bool rated = !charger.empty(), bad = charger == L"Slow" || charger == L"Not charging";
    if (source != L"battery" && m.lastSource == L"battery" && MenuSettled()) {
        // plugged in with the menu open: the type alone first, light runs along the fill, and the rating
        // slides in as it passes (560 ms)
        SetTail(m.power, false, false);
        PlugGlint(m.power);
        m.tailTimer = DispatcherTimer();
        m.tailTimer.Interval(std::chrono::milliseconds(560));
        m.tailTimer.Tick([](auto&&, auto&&) {
            if (!g_menu || !g_menu->tailTimer) return;
            g_menu->tailTimer.Stop();
            g_menu->tailTimer = nullptr;
            RefreshBattery();
        });
        m.tailTimer.Start();
    }
    m.lastSource = source;
    if (!rated) SetTail(m.power, false, true);
    else if (!m.tailTimer && (MenuSettled() || AnimScale() == 0)) SetTail(m.power, true, true);
    SetTint(m.power.tailTint, bad && m.power.tailReady && !m.power.compact);
    SetGlint(m.power, rated && !bad && charger != dash && m.power.tailReady && !m.power.compact && m.open);
    SetTint(m.power.drainTint, drain && !m.power.compact);
    SetAnimText(m.power.title, source == L"usbc" ? L"USB-C" : source == L"adapter" ? Tr(L"AC adapter") : source == L"unknown" || source == L"charger" ? Tr(L"Charger") : Tr(L"Battery"));
    std::wstring w = (watts > 0 ? L"+" : watts < 0 ? L"\u2212" : L"") + std::to_wstring((int)std::lround(std::abs(watts))) + L" W";
    bool moving = flow == L"charging" || flow == L"discharging";
    std::wstring idle = flow == L"full" ? Tr(L"Full") : Tr(L"Holding");
    double draw = b[L"draw"].num(-1);
    // Full or holding on AC: the laptop's draw takes the rate's place ("~14 W"; "14 W + GPU" when an awake dGPU that
    // isn't measured comes on top; "14+ W" while the helper hasn't learned the rest), and "Full" / "Holding" moves to where the time would be (there is no time then)
    std::wstring state, time;
    if (lost(L"battery")) {
        state = dash + L" W";
    } else if (moving) {
        state = lost(L"rate") ? dash + L" W" : w;
        time = minutes < 0 ? L"" : m.power.hover == 2 ? TrF(L"{0} min", minutes) : HoursMinutes(minutes);
    } else if (lost(L"draw")) {
        state = dash + L" W";
        time = idle;
    } else if (draw >= 1) {
        std::wstring d = std::to_wstring((int)std::lround(draw));
        std::wstring missing = b[L"drawMissing"].str();
        state = missing == L"gpu" ? d + L" W + GPU" : missing == L"rest" ? d + L"+ W" : L"~" + d + L" W";
        time = idle;
    } else {
        state = idle;
    }
    SetBarDetails(m.power,
                  m.power.hover == 0 ? wh(L"nowWh") : Pct(pct < 0 ? dash : std::to_wstring(pct)),
                  m.power.compact ? L"" : state, m.power.compact && time.empty() ? state : time);
    SetBarInk(m.power, false);
}

// a button inside the confirm prompt (on the lavender fill)
static Controls::Border ConfirmButton(const wchar_t* text, std::function<void()> onTap) {
    Controls::Border b;
    b.Height(36);
    b.CornerRadius(CornerRadius{18, 18, 18, 18});
    b.Padding(Thickness{14, 0, 14, 0});
    auto bg = Brush(Alpha(cTextOn, 0.12));
    g_menu->onSoft.push_back(bg);
    b.Background(bg);
    auto t = MenuText(13, 600, cTextOn);
    t.Foreground(g_menu->onInk);
    Say(t, text);
    t.VerticalAlignment(VerticalAlignment::Center);
    b.Child(t);
    b.VerticalAlignment(VerticalAlignment::Center);
    b.PointerEntered([bg](auto&&, auto&&) { AnimateColor(bg, Alpha(cTextOn, 0.24), 140); });
    b.PointerExited([bg](auto&&, auto&&) { AnimateColor(bg, Alpha(cTextOn, 0.12), 140); });
    b.Tapped([onTap](auto&&, Input::TappedRoutedEventArgs const& e) {
        e.Handled(true);
        onTap();
    });
    return b;
}

// ---- updates: how many wait; fills as they install (port of Plasma's Updates tile) ----
// Apps are winget's and install from here; Windows' own are only counted, and a click opens Windows Update.
// "0.48.0.3" -> "v0.48 build 3": the version moves only when Windows and Fedora match; builds count in between
static std::wstring WidgetName(const std::wstring& v) {
    std::vector<std::wstring> n(1);
    for (wchar_t c : v) if (c == L'.') n.emplace_back(); else n.back() += c;
    std::wstring build = n.size() == 4 ? n[3] : L"";
    if (n.size() == 4) n.pop_back();
    if (n.size() == 3 && n[2] == L"0") n.pop_back();
    std::wstring s = L"v";
    for (size_t i = 0; i < n.size(); i++) s += (i ? L"." : L"") + n[i];
    return build.empty() || build == L"0" ? s : TrF(L"{0} build {1}", s, build);
}

static bool WidgetBusy(const std::wstring& phase);
static void RefreshUpdates() {
    if (!g_menu || !g_w) return;
    auto& p = g_menu->upd;
    const JVal& u = g_w->updates;
    const bool small = p.compact;
    int apps = (int)u[L"apps"].num(0), sys = (int)u[L"system"].num(0);
    int done = (int)u[L"done"].num(0), total = (int)u[L"total"].num(0), failed = (int)u[L"failed"].num(0), yours = (int)u[L"yours"].num(0);
    std::wstring phase = u[L"phase"].str(), step = u[L"step"].str(), at = u[L"checked"].str();
    bool run = phase == L"run", approve = run && step == L"approve", check = phase == L"check" && u[L"asked"].boolean();
    // a new version of the widget itself: ready | compile | approve | apply | failed
    std::wstring wver = WidgetName(u[L"widget"].str()), wphase = u[L"widgetPhase"].str();
    const bool own = wphase == L"ready" || wphase == L"failed", ownBusy = WidgetBusy(wphase);
    const int all = apps + sys + (own ? 1 : 0);
    const wchar_t* icon = L"\xE896";                   // download
    std::wstring title, a, b, c;
    double fill = 0;
    if (ownBusy) {
        icon = wphase == L"approve" ? L"\xEA18" : L"\xE895";            // shield | sync
        title = wphase == L"download" ? Tr(L"Downloading") : wphase == L"compile" ? Tr(L"Compiling") : wphase == L"apply" ? Tr(L"Updating") : small ? Tr(L"Approve") : Tr(L"Approve in Windows");
        a = small ? wver : L"Orbit " + wver;
    } else if (run) {
        // the bar covers the whole job; how far the current app is comes from the helper (up to build 20: half once it installs)
        fill = total > 0 ? 100.0 * (done + std::clamp(u[L"part"].num(step == L"download" ? 0.0 : 0.5), 0.0, 1.0)) / total : 0;
        std::wstring of = std::to_wstring(std::min(done + 1, total)) + L"/" + std::to_wstring(total);
        // the time left stands where the count was; hovering it shows the count. "--" when it can't be relied on
        int left = (int)u[L"left"].num(-1), mins = left / 60;
        std::wstring eta = left < 0 ? L"--" : mins < 1 ? L"<" + TrF(L"{0} min", 1) : mins < 60 ? L"~" + TrF(L"{0} min", mins)
                         : L"~" + (mins % 60 == 0 || g_lang == 0 ? TrF(L"{0} h", mins / 60) + (mins % 60 ? L" " + std::to_wstring(mins % 60) : L"") : TrF(L"{0} h {1} m", std::to_wstring(mins / 60), std::to_wstring(mins % 60)));
        auto timeOr = [&](int piece, const std::wstring& n) { return p.hover != piece ? eta : n; };
        if (approve) {
            icon = L"\xEA18";                          // shield
            title = small ? Tr(L"Approve") : Tr(L"Approve in Windows");
            a = small ? timeOr(0, of) : Shorter(u[L"name"].str(), 24);
            b = small ? L"" : timeOr(1, of);
        } else {
            title = Tr(L"Updating");
            a = p.hover != 0 ? TrF(L"{0} left", eta) : TrF(step == L"download" ? L"Downloading {0}" : L"Installing {0}", of);
            b = Pct((int)std::lround(fill));
            if (small) { a = b; b = timeOr(1, of); }              // as on Fedora: the percent leads where there's little room
        }
        fill = std::max(fill, 1.0);
    } else if (check) {
        icon = L"\xE895";                              // sync
        title = Tr(L"Checking");
        a = small ? Tr(L"Asking winget") : Tr(L"Asking winget and Windows");
    } else if (phase == L"failed") {
        icon = L"\xE783";
        title = small ? (g_lang ? TrN(L"1 failure", L"{0} failures", failed) : TrF(L"{0} failed", failed)) : TrN(L"1 update failed", L"{0} updates failed", failed);
        a = Tr(L"Show log");
    } else if (yours > 0 && apps == 0 && !own) {           // winget can't: shown once what it can is done
        title = small ? Tr(L"Needs you") : TrN(L"1 app needs you", L"{0} apps need you", yours);
        a = small ? TrF(L"Apps {0}", yours) : Tr(L"Update yourself");
        b = g_menu->action.install && !small ? Tr(L"opens its page") : sys > 0 ? (small ? L"Win " : L"Windows ") + std::to_wstring(sys)
          : small || at.empty() ? L"" : TrF(L"Checked {0}", at);
    } else if (all > 0) {
        title = small && g_lang ? TrN(L"1 new", L"{0} new", all) : TrN(L"1 update", L"{0} updates", all);
        if (apps > 0) a = TrF(L"Apps {0}", apps);
        if (sys > 0) (a.empty() ? a : b) = (small && apps > 0 ? L"Win " : L"Windows ") + std::to_wstring(sys);
        if (own) {                                     // the version where it stands alone; no third piece on a small tile
            if (a.empty()) a = small ? wver : L"Orbit " + wver;
            else if (b.empty()) b = small ? L"Orbit" : L"Orbit " + wver;
            else if (!small) c = L"Orbit";
        }
        if (b.empty() && !small && !at.empty()) b = TrF(L"Checked {0}", at);
        if (g_menu->action.install && !small) { b = Tr(L"open apps may close"); c.clear(); }     // while the bar asks
    } else {
        bool cant = u[L"cant"].boolean(false);
        icon = cant || at.empty() ? L"\xE896" : L"\xE930";     // a tick in a circle
        title = cant || at.empty() ? Tr(L"Updates") : Tr(L"Up to date");
        a = cant ? std::wstring(Tr(L"Can\u2019t check")) : at.empty() ? std::wstring(Tr(L"Not checked yet")) : TrF(L"Checked {0}", at);
    }
    SetBarIcon(p, icon);
    SetBarColor(p, cBalanced);
    SetBarFill(p, fill, true);
    SetBarCharge(p, run && !approve, fill, 100);
    SetBarPulse(p, ownBusy || approve || check);
    SetAnimText(p.title, title);
    SetBarDetails(p, a, b, c);
    SetBarInk(p, false);
}

// a new version of this widget: the helper asks Windows for approval, then Windhawk swaps it
static void UpdateWidget() {
    AllowSetForegroundWindow(ASFW_ANY);
    SendCommand("updates widget");
}

static void AskInstall(int apps);
static void AskWidget();
static void UpdatesTapped() {
    const JVal& u = g_w->updates;
    std::wstring phase = u[L"phase"].str();
    if (!g_connected || phase == L"run" || (phase == L"check" && u[L"asked"].boolean())) return;
    std::wstring wphase = u[L"widgetPhase"].str();
    if (WidgetBusy(wphase)) return;
    const bool own = wphase == L"ready" || wphase == L"failed";
    int apps = (int)u[L"apps"].num(0), sys = (int)u[L"system"].num(0);
    auto open = [](const char* what) {
        AllowSetForegroundWindow(ASFW_ANY);            // the helper opens it: let it come to the front
        CloseMenu();
        SendCommand(what);
    };
    if (phase == L"failed") { open("updates log"); return; }
    if (apps > 0) AskInstall(apps);                    // the actions bar asks: install them?
    else if (own) AskWidget();
    else if (u[L"yours"].num(0) > 0) AskInstall(-1);   // or: open the page of the first one winget can't do?
    else if (sys > 0) open("updates system");
    else SendCommand("updates check");
}

static void BuildUpdatesPill(MenuUi& m) {
    m.upd = MakeBarPill(L"\xE896", cBalanced);
    SetupInk(&m.upd);
    // as a tile's small line: there's no reading in it that should stand out
    for (auto& s : m.upd.seg) s->tb.FontWeight(winrt::Windows::UI::Text::FontWeight{400});
    for (auto& d : m.upd.dot) d.FontWeight(winrt::Windows::UI::Text::FontWeight{400});
    HoverDetail(&m.upd, 0);
    HoverDetail(&m.upd, 1);
    // press and release judged by the pill, as on the health bar: Tapped doesn't arrive over its text layers
    m.upd.pill.PointerPressed([](auto&&, Input::PointerRoutedEventArgs const& e) {
        if (g_menu && !g_menu->editing) { g_menu->updPress = true; e.Handled(true); }
    });
    m.upd.pill.PointerExited([](auto&&, auto&&) { if (g_menu) g_menu->updPress = false; });
    m.upd.pill.PointerReleased([](auto&&, Input::PointerRoutedEventArgs const& e) {
        if (!g_menu || !g_menu->updPress) return;
        g_menu->updPress = false;
        e.Handled(true);
        if (!g_menu->editing) UpdatesTapped();
    });
}

static void BuildBatteryPills(MenuUi& m) {
    m.health = MakeBarPill(L"\xEB52", cTurbo);
    m.power = MakeBarPill(L"\xEBA0", cSilent);
    SetupInk(&m.health);                               // after they're in place: the handlers keep these addresses
    SetupInk(&m.power);
    HoverDetail(&m.health, 0);
    HoverDetail(&m.health, 2);
    HoverDetail(&m.power, 0);
    HoverDetail(&m.power, 2);

    // confirm prompt for 100 %: [Once]  Confirm?  [Permanently], over the lavender bar
    m.batConfirmRow = Controls::Grid();
    m.batConfirmRow.Margin(Thickness{10, 0, 10, 0});
    for (auto w : {GridLengthHelper::Auto(), GridLengthHelper::FromValueAndType(1, GridUnitType::Star), GridLengthHelper::Auto()}) {
        Controls::ColumnDefinition cd;
        cd.Width(w);
        m.batConfirmRow.ColumnDefinitions().Append(cd);
    }
    // only while the prompt is up (a second guard: a hidden prompt never sends anything)
    auto onceBtn = ConfirmButton(L"Once", [] { if (g_menu && g_menu->batConfirm) SendLimit(100, true); });
    auto permBtn = ConfirmButton(L"Permanently", [] { if (g_menu && g_menu->batConfirm) SendLimit(100, false); });
    m.permText = permBtn.Child().as<Controls::TextBlock>();
    m.onceBtn = onceBtn;
    m.permBtn = permBtn;
    m.batConfirmText = MenuText(14, 600, cTextOn);
    m.batConfirmText.Foreground(m.onInk);
    Say(m.batConfirmText, L"Confirm?");
    m.batConfirmText.HorizontalAlignment(HorizontalAlignment::Center);
    m.batConfirmText.VerticalAlignment(VerticalAlignment::Center);
    Controls::Grid::SetColumn(onceBtn, 0);
    Controls::Grid::SetColumn(m.batConfirmText, 1);
    Controls::Grid::SetColumn(permBtn, 2);
    m.batConfirmRow.Children().Append(onceBtn);
    m.batConfirmRow.Children().Append(m.batConfirmText);
    m.batConfirmRow.Children().Append(permBtn);
    m.batConfirmRow.Opacity(0);
    m.batConfirmRow.Visibility(Visibility::Collapsed);
    if (auto layers = m.health.pill.Child().try_as<Controls::Grid>()) layers.Children().Append(m.batConfirmRow);

    // the limit: click it to turn the health bar into the charge-limit slider
    auto lim = m.health.segBox[1];
    lim.Padding(Thickness{0, 4, 0, 4});
    lim.Margin(Thickness{0, -4, 0, -4});
    // (a press and release on it, judged by position: its Tapped event never arrived once the text sat
    // in layers drawn by the compositor, so this no longer depends on the tap gesture)
    // dragging on the bar (slider mode): press/move pick 80 or 100, release applies it
    auto xOf = [](Input::PointerRoutedEventArgs const& e) { return e.GetCurrentPoint(g_menu->health.pill).Position().X; };
    // Slider: a press anywhere on the bar (text included) picks 80 or 100 from where it lands (left part
    // 80, right part 100), dragging follows the pointer, release applies it.
    m.health.pill.PointerPressed([](auto&&, Input::PointerRoutedEventArgs const& e) {
        if (!g_menu) return;
        auto& mm = *g_menu;
        auto pt = e.GetCurrentPoint(mm.health.pill).Position();
        if (!mm.batSlider && !mm.batConfirm && mm.batPending < 0 && OverBox(mm.health, 1, pt)) {
            mm.limPress = true;                          // the Limit text: the slider opens on release
            e.Handled(true);
            return;
        }
        if (!mm.batSlider || mm.batConfirm) return;
        e.Handled(true);
        mm.batDragging = true;
        mm.health.pill.CapturePointer(e.Pointer());
        mm.batSliderVal = LimitFromX(pt.X);
        RefreshBattery();
    });
    m.health.pill.PointerMoved([xOf](auto&&, Input::PointerRoutedEventArgs const& e) {
        if (!g_menu || !g_menu->batDragging) return;
        int v = LimitFromX(xOf(e));
        if (v != g_menu->batSliderVal) { g_menu->batSliderVal = v; RefreshBattery(); }
    });
    m.health.pill.PointerReleased([](auto&&, Input::PointerRoutedEventArgs const& e) {
        if (g_menu && g_menu->limPress) {
            g_menu->limPress = false;
            e.Handled(true);
            if (OverBox(g_menu->health, 1, e.GetCurrentPoint(g_menu->health.pill).Position())) EnterLimitSlider();
            return;
        }
        if (!g_menu || !g_menu->batDragging) return;
        e.Handled(true);
        g_menu->health.pill.ReleasePointerCapture(e.Pointer());
        ApplyLimit();
    });
    m.health.pill.PointerCaptureLost([](auto&&, auto&&) {
        if (g_menu && g_menu->batDragging) { g_menu->batDragging = false; RefreshBattery(); }
    });

    // the power bar opens Windows' Power & battery settings
    m.power.pill.Tapped([](auto&&, Input::TappedRoutedEventArgs const& e) {
        e.Handled(true);
        ShellExecuteW(nullptr, L"open", L"ms-settings:batterysaver", nullptr, nullptr, SW_SHOWNORMAL);
        CloseMenu();
    });
}

// ============================================================================================
// The menu's stage: the card, its items, the Pending actions bar and edit mode with the spare pad
// ============================================================================================
// One popup of a fixed size holds everything: room for the tallest card, and beside it (left, or right if
// there is no room) for the pad. Nothing ever resizes or moves the window, so the card stays put. (Plasma
// needs a second window for the pad and snapshots of what is dragged between them.) The empty parts of the
// stage act as "outside": a press there closes the menu.
// Items are placed from the card's bottom, which is fixed: the card grows and shrinks at the top. Under a taskbar at
// the top of the screen it is the other way round: it hangs from its top and grows downwards. Beside a taskbar on the
// left or right it stands level with the widget, with the pad on the far side.

static constexpr double kCardW = 344, kCardPad = 12, kPadGap = 12, kStageEm = 14;   // em: room for the edit circle
static constexpr double kPadTop = 12 + 22;                                          // the pad's caption
static constexpr double kStageH = kStageEm + 2 * kCardPad + kMostCardH + 40;        // the most items there may be + the action bar
static constexpr double kStageW = kStageEm + kCardW + kPadGap + kCardW + kStageEm;     // the gear, on the other side

static double ActionSpace(MenuUi& m) { return 40 * m.action.e.value; }
static double PadLeft(MenuUi& m) { return m.padX; }
static double CardH(MenuUi& m) { return 2 * kCardPad + m.shownH.value + ActionSpace(m); }
// the top of a card `h` tall
static double TopOf(MenuUi& m, double h) { return m.edge == kTop ? std::min(kStageEm, kStageH - h) : kStageH - h; }
static double CardTop(MenuUi& m) { return TopOf(m, CardH(m)); }
// Never more than half as tall as the screen: a taller card is drawn smaller, down to 50 %, from the corner where its foot meets
// the pad's side. The pad and the settings keep their size and are as tall as the card is drawn, or taller. Everything on the card
// is placed as if it had its full size; ToCard turns a point of the stage into that, Drawn a place on the card into one of the stage.
static double FitTo(MenuUi& m, double h) { return m.screenH > 0 ? std::clamp(m.screenH / 2 / h, 0.5, 1.0) : 1; }
static double FitX(MenuUi& m) { return m.padX < m.cardX ? m.cardX : m.cardX + kCardW; }
static double FitY(MenuUi& m) { return m.edge == kTop ? kStageEm : kStageH; }
static wf::Point ToCard(MenuUi& m, wf::Point p) {
    const double f = m.fit.value, x = FitX(m), y = FitY(m);
    return {(float)(x + (p.X - x) / f), (float)(y + (p.Y - y) / f)};
}
static double DrawnX(MenuUi& m, double x) { return FitX(m) + (x - FitX(m)) * m.fit.value; }
static double DrawnY(MenuUi& m, double y) { return FitY(m) + (y - FitY(m)) * m.fit.value; }
// The pad is as tall as the card is drawn, and at least so tall that two whole rows stand above the form of "Add your own". The
// hidden items scroll above what is at its foot, the pill or the form; a form that needs more (icons, a script) makes the pad
// taller, not the rows fewer.
static constexpr double kPadRest = kPadTop + 2 * 64 + 8 + 8 + kCardPad, kFormPad = 10, kFormBase = 2 * kFormPad + 220, kPadLeast = 320;
static double PadBase(MenuUi& m) { return std::max(m.padHt.to, m.padHt.value); }
static double PadFor(MenuUi& m, double base, double form) { return m.add.shown && form > 32 ? std::max(base, kPadRest + form) : base; }
static double PadH(MenuUi& m) { return PadFor(m, m.padHt.value, m.add.h.value); }
static double PadView(MenuUi& m, double pad, double form) { return pad - kPadTop - kCardPad - (m.add.shown ? form + 8 : 0); }     // what is left for the items
// the tallest the form may be
static double FormRoom(MenuUi& m) {
    const double most = kStageH - kStageEm, cap = m.screenH > 0 ? std::min(most, m.screenH * 0.8) : most;
    return std::max({cap, kPadRest + kFormBase, PadBase(m)}) - kPadRest;
}
static double PadTopY(MenuUi& m) { return TopOf(m, PadH(m)); }
static double ItemsBottom(MenuUi& m) { return CardTop(m) + kCardPad + m.shownH.value; }
// a row's turn when the menu opens: the one nearest the taskbar first
static int RowTurn(MenuUi& m, int row) { return m.edge == kTop ? row : std::max(0, m.rowCount - 1 - row); }

static Controls::Canvas SizeTab(Shapes::Path& arc) {
    // a white arc hugging the corner (radius 28), 4.5 px in, 18..72 degrees
    Controls::Canvas c;
    c.Width(26);
    c.Height(26);
    c.Background(Brush(Color{0, 0, 0, 0}));
    c.HorizontalAlignment(HorizontalAlignment::Right);
    c.VerticalAlignment(VerticalAlignment::Bottom);
    auto pt = [](double deg) {
        double a = deg * kPi / 180;
        return wf::Point{(float)(-2 + 23.5 * std::cos(a)), (float)(-2 + 23.5 * std::sin(a))};
    };
    Media::PathFigure f;
    f.StartPoint(pt(18));
    f.IsClosed(false);
    f.IsFilled(false);
    Media::ArcSegment s;
    s.Point(pt(72));
    s.Size(wf::Size{23.5f, 23.5f});
    s.SweepDirection(Media::SweepDirection::Clockwise);
    f.Segments().Append(s);
    Media::PathGeometry g;
    g.Figures().Append(f);
    arc = Shapes::Path();
    arc.Data(g);
    arc.Stroke(Brush(Color{255, 255, 255, 255}));
    arc.StrokeThickness(3.2);
    arc.StrokeStartLineCap(Media::PenLineCap::Round);
    arc.StrokeEndLineCap(Media::PenLineCap::Round);
    arc.Opacity(0.85);
    arc.IsHitTestVisible(false);
    c.Children().Append(arc);
    return c;
}

static void MenuTick();
static winrt::event_token g_menuTickToken{};
static bool g_menuTick = false;
static void StopMenuTick() {
    if (g_menuTick) { Media::CompositionTarget::Rendering(g_menuTickToken); g_menuTick = false; }
}
static void EnsureMenuTick() {
    if (g_menuTick) return;
    g_menuTickToken = Media::CompositionTarget::Rendering([](auto&&, auto&&) { MenuTick(); });
    g_menuTick = true;
}

static void SizeRoundButton(Controls::Border b, double size) {
    b.Width(size);
    b.Height(size);
    b.CornerRadius(CornerRadius{size / 2, size / 2, size / 2, size / 2});
}

// an item's width, and the shorter version that goes with it: 4 cells everything; 2 cells the title and at
// most two details (RefreshBattery picks them for the bars); 1 cell (tiles) just the icon
static void ApplySlotWidth(MenuSlot& s) {
    double w = s.w.value;
    for (auto& sd : s.side) sd.box.Width(w);
    bool iconOnly = w < 100, compact = w < 250;
    s.entryText.Visibility(iconOnly ? Visibility::Collapsed : Visibility::Visible);
    s.entryIcon.Margin(iconOnly ? Thickness{(w - 18) / 2, 0, 0, 0} : Thickness{16, 0, 12, 0});
    if (s.entryPic) s.entryPic.Margin(iconOnly ? Thickness{(w - 20) / 2, 0, 0, 0} : Thickness{15, 0, 11, 0});
    if (s.bar) SetBarWidth(*s.bar, w);
    if (s.tile) {
        s.tile->txt.Visibility(iconOnly ? Visibility::Collapsed : Visibility::Visible);
        s.tile->tile.Padding(iconOnly ? Thickness{(w - 18) / 2, 0, 0, 0} : Thickness{16, 0, 12, 0});
    }
    if (compact == s.compact) return;
    s.compact = compact;
    if (s.pill) {
        SizeRoundButton(s.pill->prev, compact ? 28 : 40);
        SizeRoundButton(s.pill->next, compact ? 28 : 40);
        s.pill->inner.Padding(compact ? Thickness{6, 0, 6, 0} : Thickness{12, 0, 12, 0});
        s.pill->compact = compact;
        const std::wstring title{s.pill->title.Text()}, sub{s.pill->sub.Text()};
        PillText(*s.pill, &title, &sub);
    }
    if (s.bar) {
        s.bar->compact = compact;
        if (s.key == L"upd") RefreshUpdates();
        else RefreshBattery();
    }
}

static double AddHeight(MenuUi& m);
static double LookH();
static bool FormOpen() { return g_add.open && g_add.phase != L"approve" && g_add.phase != L"done"; }
static void PlaceAdd(MenuUi& m, double padTop, double padH);
static void RefreshAdd(bool animate);
static void PlaceSettings(MenuUi& m);
static void RefreshSettings();
static void SetSettings(bool on);
static void PlaceSlots(MenuUi& m) {
    double base = ItemsBottom(m), cardH = CardH(m), cardTop = CardTop(m), padTop = PadTopY(m), padH = PadH(m);
    m.cardFit.CenterX(FitX(m));
    m.cardFit.CenterY(FitY(m));
    m.cardFit.ScaleX(m.fit.value);
    m.cardFit.ScaleY(m.fit.value);
    Controls::Canvas::SetTop(m.card, cardTop);
    m.card.Height(cardH);
    Controls::Canvas::SetTop(m.editBtn, cardTop - 10);
    Controls::Canvas::SetTop(m.pad, padTop);
    m.pad.Height(padH);
    PlaceAdd(m, padTop, padH);
    // the hidden items, in what the pill or the form leaves them
    const double box = m.add.shown ? m.add.h.value : 0, view = PadView(m, padH, box), most = std::max(0.0, m.spareH - view);
    const bool drags = !m.dragKey.empty();
    Controls::Canvas::SetTop(m.padCaption, padTop + 14);
    m.padCaption.Opacity(0.8 * std::clamp((view + 4) / 24, 0.0, 1.0));
    Controls::Canvas::SetTop(m.padPlus, padTop + kPadTop + view / 2 - 15);
    m.padPlus.Opacity((drags ? 0.8 : 0.45) * std::clamp((view - 40) / 30, 0.0, 1.0));
    // the size tabs stand out a little; scrolled, the caption stays clear. On behind the form: cut off before it, a dark edge stood round it
    const double over = std::max(0.0, 7 - m.padScroll);
    m.padClip.Rect(drags ? wf::Rect{-2000, -2000, 6000, 6000}
                         : wf::Rect{(float)PadLeft(m), (float)(padTop + kPadTop - over), (float)kCardW, (float)std::max(0.0, view + over + 8 + (m.add.shown ? std::min(22.0, box / 2) : 0))});
    const bool bar = most > 0.5 && view > 30;
    m.padBar.Visibility(bar ? Visibility::Visible : Visibility::Collapsed);
    if (bar) {
        const double h = std::max(16.0, view * view / m.spareH);
        m.padBar.Height(h);
        Controls::Canvas::SetTop(m.padBar, padTop + kPadTop + std::clamp(m.padScroll / most, 0.0, 1.0) * (view - h));
    }
    for (auto& s : m.slots) {
        if (s->going) {                                // into the trash can
            const double left = std::clamp(1 + s->lift.value / 20, 0.0, 1.0);
            for (auto& sd : s->side) sd.box.Opacity(left);
            if (!s->lift.active) {
                s->going = false;
                s->lift.Jump(0);
                for (auto& sd : s->side) { sd.box.Visibility(Visibility::Collapsed); sd.box.Opacity(1); }
            }
        }
        for (int i = 0; i < 2; i++) {
            auto& sd = s->side[i];
            double k = 1 + 0.04 * s->lift.value;
            sd.xf.ScaleX(k);
            sd.xf.ScaleY(k);
            double x, y;
            if (m.dragKey == s->key) {
                const auto p = i == 0 ? ToCard(m, {(float)m.dragX, (float)m.dragY}) : wf::Point{(float)m.dragX, (float)m.dragY};
                x = p.X - m.dragOffX;
                y = p.Y - m.dragOffY;
            }
            else if (i == 0) { x = m.cardX + kCardPad + sd.x.value; y = base - sd.y.value; }
            else {
                x = PadLeft(m) + kCardPad + sd.x.value;
                y = padTop + kPadTop + sd.y.value - m.padScroll;
                // while one is dragged nothing is cut off: those scrolled out of sight are left out instead
                if (!s->going) sd.box.Opacity(!drags || (sd.y.value - m.padScroll >= -8 && sd.y.value + KeyH(s->key) - m.padScroll <= view + 12) ? 1 : 0);
            }
            Controls::Canvas::SetLeft(sd.box, x);
            Controls::Canvas::SetTop(sd.box, y);
        }
    }
    PlaceSettings(m);
    // action bar: rises 6 px as it grows in
    double e = m.action.e.value;
    m.action.root.Visibility(e > 0.01 ? Visibility::Visible : Visibility::Collapsed);
    m.action.root.Opacity(e);
    Controls::Canvas::SetTop(m.action.root, cardTop + cardH - kCardPad - 32 + 6 * (1 - e));
    m.action.rot.Angle(m.action.turn.value);
}

static void MenuTick() {
    if (!g_menu) { StopMenuTick(); return; }
    auto& m = *g_menu;
    double now = NowMs();
    bool moving = false;
    for (Tween* t : {&m.shownH, &m.fit, &m.padHt, &m.action.e, &m.action.turn, &m.add.e, &m.add.h, &m.add.x, &m.add.lookE, &m.padS}) moving |= t->Tick(now);
    // The scroll runs after its goal, a fixed share of the way per moment: wheel notches and a finger's uneven steps become one
    // movement. While the form moves it goes along with that instead.
    if (m.add.h.active) { m.padScroll = m.padS.value; m.padTickAt = 0; }
    else if (m.padScroll != m.padGoal) {
        const double ms = m.padTickAt ? std::min(50.0, now - m.padTickAt) : 8, d = m.padGoal - m.padScroll;
        m.padScroll = std::abs(d) < 0.3 || AnimScale() == 0 ? m.padGoal : m.padScroll + d * (1 - std::exp(-ms / m.padTau));
        m.padTickAt = now;
        moving = true;
    } else m.padTickAt = 0;
    for (auto& r : m.set.row) moving |= r.e.Tick(now);
    moving |= m.set.pickE.Tick(now);
    for (auto& s : m.slots) {
        for (auto& sd : s->side) { moving |= sd.x.Tick(now); moving |= sd.y.Tick(now); }
        moving |= s->lift.Tick(now);
        if (s->w.Tick(now)) { moving = true; ApplySlotWidth(*s); }
    }
    PlaceSlots(m);
    if (!moving) StopMenuTick();
}

// the wheel over the pad: 64 px a notch; a trackpad's small steps as they are
static void PadWheel(int delta) {
    auto& m = *g_menu;
    const bool fine = delta % 120 != 0;
    const double form = m.add.shown ? m.add.h.to : 0, most = std::max(0.0, m.spareH - PadView(m, PadFor(m, m.padHt.to, form), form));
    m.padTau = fine ? 35 : 70;
    m.padGoal = std::clamp(m.padGoal - delta / 120.0 * 64, 0.0, most);
    EnsureMenuTick();
}

// Put everything where the layout says; glide there (260 ms) or just be there.
static void LayoutMenu(bool animate) {
    if (!g_menu) return;
    auto& m = *g_menu;
    if (AnimScale() == 0) animate = false;
    Flow shown = FlowItems(m.layout, m.layout.shown, m.batAvail), spare = FlowItems(m.layout, m.layout.spare, m.batAvail);
    auto go = [&](Tween& t, double v) { if (animate) t.Set(v, 260, InOutCubic); else t.Jump(v); };
    m.rowCount = shown.rows;
    // an item's distance from the bottom changes with the card's height, so growing at the top moves nothing
    go(m.shownH, shown.h);
    double act = m.action.on ? 40 : 0;
    const double cardH = 2 * kCardPad + shown.h + act, fit = FitTo(m, cardH);
    go(m.fit, fit);
    // the pad: the hidden items, and "Add your own" at its foot, which grows into the form
    auto& ad = m.add;
    const bool form = FormOpen() && g_scriptsMost;
    ad.shown = g_scriptsMost > 0;
    for (auto& b : {ad.box, ad.pill, ad.edge}) b.Visibility(ad.shown ? Visibility::Visible : Visibility::Collapsed);
    if (m.editing || !m.padShown || !animate) {        // while the pad slides away it stays as it was
        go(m.padHt, std::max(cardH * fit, ad.shown ? kPadRest + kFormBase : kPadLeast));
        m.spareH = spare.h;
        // one movement for everything: the box, the page, the icons, and the list above as far as it has to make way
        auto glide = [&](Tween& t, double v) { if (animate) t.Set(v, 320, InOutQuad); else t.Jump(v); };
        const double h = form ? AddHeight(m) : 32, x = -kInnerW * g_add.step, look = g_add.look ? 1 : 0;
        if (form && ad.e.value == 0) { ad.x.Jump(x); ad.lookE.Jump(look); }        // opening, its page is there already
        else if (form) { glide(ad.x, x); glide(ad.lookE, look); }                  // closing, it keeps its page: it just fades
        const bool still = ad.h.to == h;
        glide(ad.h, h);
        glide(ad.e, form ? 1 : 0);
        m.padGoal = std::clamp(m.padGoal, 0.0, std::max(0.0, spare.h - PadView(m, PadFor(m, m.padHt.to, h), ad.shown ? h : 0)));
        if (!animate) m.padScroll = m.padGoal;
        else if (!still) { m.padS.Jump(m.padScroll); m.padS.Set(m.padGoal, 320, InOutQuad); }
    }
    Controls::Canvas::SetZIndex(m.padItems, m.dragKey.empty() ? 0 : 1);     // behind the form; what is dragged passes over it
    for (auto& s : m.slots) {
        auto a = shown.pos.find(s->key), b = spare.pos.find(s->key);
        bool drag = m.dragKey == s->key;
        // an item that just switched card starts from where it is, not from its last place there
        if (a != shown.pos.end()) {
            auto& p = a->second;
            s->row = p.row;
            if (!drag) { go(s->side[0].x, p.x); go(s->side[0].y, shown.h - p.y); }
        }
        if (b != spare.pos.end() && !drag) { go(s->side[1].x, b->second.x); go(s->side[1].y, b->second.y); }
        double w = a != shown.pos.end() ? a->second.w : b != spare.pos.end() ? b->second.w : SpanW(SpanOf(m.layout, s->key));
        go(s->w, w);
        if (!animate) ApplySlotWidth(*s);          // also when a glide to this very width was cut short
        bool live = drag ? m.dragLive : a != shown.pos.end(), entry = drag ? !m.dragLive : b != spare.pos.end();
        // while dragged neither side collapses (that would drop the pointer capture): the other one just fades
        auto show = [&](FrameworkElement el, bool on, bool keep) {
            if (s->going) return;
            el.Visibility(on || keep ? Visibility::Visible : Visibility::Collapsed);
            if (drag) el.Opacity(on ? 1 : 0);
        };
        show(s->side[0].box, live, drag);
        show(s->side[1].box, entry && m.padShown, drag);
        for (int i = 0; i < 2; i++) Controls::Canvas::SetZIndex(s->side[i].box, drag ? 50 : 1);
        for (auto& sd : s->side) {
            sd.cover.Visibility(m.editing ? Visibility::Visible : Visibility::Collapsed);
            sd.tab.Visibility(m.editing && (m.dragKey.empty() || m.sizing) ? Visibility::Visible : Visibility::Collapsed);
            if (sd.pencil) sd.pencil.Visibility(m.editing && m.dragKey.empty() ? Visibility::Visible : Visibility::Collapsed);
            sd.ring.BorderBrush(Brush(m.trash == s->key ? cFail : Color{(BYTE)(drag ? 0x8C : 0x47), 255, 255, 255}));
        }
    }
    m.padPlus.Visibility(spare.rows == 0 ? Visibility::Visible : Visibility::Collapsed);
    // whichever card owns the dragged item's current look goes on top, so it passes over the other one
    bool padTop = !m.dragKey.empty() && !m.dragLive;
    Controls::Canvas::SetZIndex(m.padGroup, padTop ? 2 : 0);
    Controls::Canvas::SetZIndex(m.cardGroup, 1);
    if (animate) EnsureMenuTick();
    else PlaceSlots(m);
}

static void SaveMenuLayout() {
    if (g_menu) Wh_SetStringValue(L"menuLayout", FormatLayout(g_menu->layout).c_str());
}

// ---- dragging ----
static MenuSlot* FindSlot(const std::wstring& key) {
    for (auto& s : g_menu->slots) if (s->key == key) return s.get();
    return nullptr;
}

static bool CanTrash(const std::wstring& key);
static void RefreshTrash(bool animate);
static void TrashScript(const std::wstring& key);
static void ArmTrash(const std::wstring& key);
static void DragMove(wf::Point p) {          // p in stage coordinates
    auto& m = *g_menu;
    m.dragX = p.X;
    m.dragY = p.Y;
    // as large as it is drawn: the card may be smaller, and what has its look with it
    const double fit = m.fit.value, k = m.dragLive ? fit : 1;
    double w = SpanW(SpanOf(m.layout, m.dragKey)) * k, h = KeyH(m.dragKey) * k;
    double ix = p.X - m.dragOffX * k, iy = p.Y - m.dragOffY * k;
    double cardTop = CardTop(m), padTop = PadTopY(m), padEnd = padTop + PadH(m);
    const double cardL = DrawnX(m, m.cardX), cardT = DrawnY(m, cardTop), cardB = DrawnY(m, cardTop + CardH(m)), cardW = kCardW * fit;
    auto inside = [](double x, double y, double l, double t, double b, double wide) { return x >= l && x <= l + wide && y >= t && y <= b; };
    auto whole = [&](double l, double t, double b, double wide) { return ix >= l && ix + w <= l + wide && iy >= t && iy + h <= b; };
    // it keeps its look (live or entry) until all of it is over the other card (as far as it can be: the card may be drawn smaller)
    bool was = m.dragLive;
    if (m.dragLive && whole(PadLeft(m), padTop, padEnd, kCardW)) m.dragLive = false;
    else if (!m.dragLive && (w <= cardW - 2 * kCardPad ? whole(cardL, cardT, cardB, cardW) : inside(ix + w / 2, iy + h / 2, cardL + cardW / 4, cardT, cardB, cardW / 2))) m.dragLive = true;
    bool overPad = inside(p.X, p.Y, PadLeft(m), padTop, padEnd, kCardW), overCard = inside(p.X, p.Y, cardL, cardT, cardB, cardW);
    bool changed = was != m.dragLive;
    // one of the user's own: the pill turns into a trash can as it moves
    const bool can = !FormOpen() && CanTrash(m.dragKey) && (m.trashDrag || std::hypot(p.X - m.pressX, p.Y - m.pressY) > 6);
    const bool hot = can && overPad && p.Y >= padEnd - kCardPad - 32 - 6;
    if (can != m.trashDrag || hot != m.trashHot) {
        m.trashDrag = can;
        m.trashHot = hot;
        RefreshTrash(true);
    }
    if (hot || (!overPad && !overCard)) m.lastHover.clear();
    else {
        // where items are going, not where they are mid-glide
        Flow f = FlowItems(m.layout, overPad ? m.layout.spare : m.layout.shown, m.batAvail);
        double ox = (overPad ? PadLeft(m) : m.cardX) + kCardPad;
        double oy = overPad ? padTop + kPadTop - m.padScroll : m.edge == kTop ? cardTop + kCardPad : ItemsBottom(m) - f.h;
        const wf::Point at = overPad ? p : ToCard(m, p);
        auto move = [&](const std::wstring& to) {
            MenuLayout before = m.layout;
            if (!MoveItem(m.layout, m.dragKey, overPad, to)) return false;
            if (Roomy(m.layout, before, m.batAvail, overPad)) return true;
            m.layout = before;
            return false;
        };
        std::wstring hover;
        const bool behind = overPad && p.Y > padEnd - kCardPad - (m.add.shown ? m.add.h.value : 0);      // over the pill or the form
        if (!behind) for (auto& [k, q] : f.pos)
            if (k != m.dragKey && at.X >= ox + q.x && at.X <= ox + q.x + q.w && at.Y >= oy + q.y && at.Y <= oy + q.y + q.h) hover = k;
        bool sameList = HasKey(overPad ? m.layout.spare : m.layout.shown, m.dragKey);
        if (hover.empty()) {
            m.lastHover.clear();
            if (!sameList) changed |= move(L"");
        } else if (hover != m.lastHover) {           // already made room for this one otherwise
            m.lastHover = hover;
            changed |= move(hover);
        }
    }
    if (changed) LayoutMenu(true);
    FindSlot(m.dragKey)->side[m.dragLive ? 0 : 1].box.Opacity(m.trashHot ? 0.2 : 1);
    PlaceSlots(m);
}

static void DragEnd() {
    auto& m = *g_menu;
    if (m.dragKey.empty()) return;
    auto* s = FindSlot(m.dragKey);
    double x = m.dragX - m.dragOffX, y = m.dragY - m.dragOffY;
    const auto c = ToCard(m, {(float)m.dragX, (float)m.dragY});
    // both sides start gliding from where it was let go
    s->side[0].x.Jump(c.X - m.dragOffX - m.cardX - kCardPad);
    s->side[0].y.Jump(ItemsBottom(m) - c.Y + m.dragOffY);
    s->side[1].x.Jump(x - PadLeft(m) - kCardPad);
    s->side[1].y.Jump(y - PadTopY(m) - kPadTop + m.padScroll);
    s->lift.Set(0, 160, InOutCubic);
    for (auto& sd : s->side) sd.box.Opacity(1);
    const std::wstring gone = m.trashHot ? m.dragKey : L"";
    m.dragKey.clear();
    m.lastHover.clear();
    m.trashDrag = m.trashHot = false;
    if (!gone.empty()) { TrashScript(gone); return; }
    RefreshTrash(true);
    LayoutMenu(true);
    EnsureMenuTick();
    SaveMenuLayout();
}

// another width, if the card has room for it
static bool SizeItem(const std::wstring& key, int cells) {
    auto& m = *g_menu;
    MenuLayout before = m.layout;
    m.layout.size[key] = cells;
    if (Roomy(m.layout, before, m.batAvail, HasKey(m.layout.spare, key))) return true;
    m.layout = before;
    return false;
}

static void WireSlot(MenuSlot* s, int i) {
    auto& sd = s->side[i];
    std::wstring key = s->key;
    // the handlers take their element from the sender: one that holds its own element keeps both for good
    auto cover = sd.cover;
    cover.PointerPressed([key, i](wf::IInspectable const& o, Input::PointerRoutedEventArgs const& e) {
        if (!g_menu || !g_menu->editing || !g_menu->dragKey.empty()) return;
        auto& m = *g_menu;
        auto* sl = FindSlot(key);
        e.Handled(true);
        if (e.GetCurrentPoint(m.stage).Properties().IsRightButtonPressed()) return;       // see RightTapped
        ArmTrash(L"");
        if (!o.as<UIElement>().CapturePointer(e.Pointer())) return;
        auto p = e.GetCurrentPoint(m.stage).Position(), q = e.GetCurrentPoint(sl->side[i].box).Position();
        m.dragKey = key;
        m.dragLive = i == 0;
        m.lastHover.clear();
        m.dragX = m.pressX = p.X; m.dragY = m.pressY = p.Y;
        m.dragOffX = q.X; m.dragOffY = q.Y;
        sl->lift.Set(1, 160, InOutCubic);
        LayoutMenu(true);
        EnsureMenuTick();
    });
    cover.PointerMoved([key](auto&&, Input::PointerRoutedEventArgs const& e) {
        if (!g_menu || g_menu->dragKey != key || g_menu->sizing) return;
        e.Handled(true);
        DragMove(e.GetCurrentPoint(g_menu->stage).Position());
    });
    cover.PointerReleased([key](wf::IInspectable const& o, Input::PointerRoutedEventArgs const& e) {
        if (!g_menu || g_menu->dragKey != key) return;
        e.Handled(true);
        DragEnd();
        o.as<UIElement>().ReleasePointerCapture(e.Pointer());
    });
    cover.PointerCaptureLost([key](auto&&, auto&&) { if (g_menu && g_menu->dragKey == key) DragEnd(); });

    if (i == 1 && ScriptKey(key))
        cover.RightTapped([key](auto&&, Input::RightTappedRoutedEventArgs const& e) {
            e.Handled(true);
            if (g_menu && g_menu->editing) ArmTrash(g_menu->trash == key ? L"" : key);
        });

    // the size tab: drag it to a width the item allows, or click to step through them
    auto tab = sd.tab;
    auto arc = sd.tabArc;
    tab.PointerEntered([arc](auto&&, auto&&) { arc.StrokeThickness(4); arc.Opacity(1); });
    tab.PointerExited([arc](auto&&, auto&&) { if (!g_menu || !g_menu->sizing) { arc.StrokeThickness(3.2); arc.Opacity(0.85); } });
    tab.PointerPressed([key, i](wf::IInspectable const& o, Input::PointerRoutedEventArgs const& e) {
        if (!g_menu || !g_menu->editing || !g_menu->dragKey.empty() || g_menu->sizing) return;
        e.Handled(true);
        if (!o.as<UIElement>().CapturePointer(e.Pointer())) return;
        g_menu->sizing = true;
        g_menu->sizeMoved = false;
        g_menu->sizeSide = i;
        g_menu->sizeLeft = Controls::Canvas::GetLeft(FindSlot(key)->side[i].box);
    });
    tab.PointerMoved([key](auto&&, Input::PointerRoutedEventArgs const& e) {
        if (!g_menu || !g_menu->sizing) return;
        e.Handled(true);
        auto at = e.GetCurrentPoint(g_menu->stage).Position();
        double want = (g_menu->sizeSide ? at : ToCard(*g_menu, at)).X - g_menu->sizeLeft;
        auto o = SpanOptions(key);
        int best = o[0];
        for (int n : o) if (std::abs(SpanW(n) - want) < std::abs(SpanW(best) - want)) best = n;
        if (best == SpanOf(g_menu->layout, key)) return;
        if (!SizeItem(key, best)) return;
        g_menu->sizeMoved = true;
        LayoutMenu(true);
    });
    auto end = [key, arc](bool click) {
        if (!g_menu || !g_menu->sizing) return;
        g_menu->sizing = false;
        arc.StrokeThickness(3.2);
        arc.Opacity(0.85);
        if (click && !g_menu->sizeMoved) {
            auto o = SpanOptions(key);
            size_t at = std::find(o.begin(), o.end(), SpanOf(g_menu->layout, key)) - o.begin();
            for (size_t n = 1; n < o.size() && !SizeItem(key, o[(at + n) % o.size()]); n++) {}
        }
        LayoutMenu(true);
        SaveMenuLayout();
    };
    tab.PointerReleased([end](wf::IInspectable const& o, Input::PointerRoutedEventArgs const& e) {
        e.Handled(true);
        end(true);
        o.as<UIElement>().ReleasePointerCapture(e.Pointer());
    });
    tab.PointerCaptureLost([end](auto&&, auto&&) { end(false); });
}

// the pad or the settings: slides out from behind the card and fades in (300 ms), or back
static void SlideSide(MenuUi& m, Controls::Canvas const& group, Media::TranslateTransform const& xf, bool on, std::function<void()> gone) {
    group.Visibility(Visibility::Visible);
    double off = PadLeft(m) < m.cardX ? 60 : -60, op = group.Opacity();
    Anim::Storyboard sb;
    sb.Children().Append(DA(group, L"Opacity", op, on ? 1 : 0, 300, 0, Anim::EasingMode::EaseInOut));
    sb.Children().Append(DA(xf, L"X", xf.X(), on ? 0 : off, 300, 0, Anim::EasingMode::EaseInOut));
    group.Opacity(on ? 1 : 0);
    xf.X(on ? 0 : off);
    sb.FillBehavior(Anim::FillBehavior::Stop);
    sb.Completed([gone](auto&&, auto&&) { gone(); });
    sb.Begin();
}

static void SetEditing(bool on) {
    if (!g_menu || g_menu->editing == on) return;
    if (on) SetSettings(false);                        // it takes its place
    auto& m = *g_menu;
    if (!m.dragKey.empty()) DragEnd();
    if (!on && g_add.phase.empty()) g_add = {};
    m.trash.clear();
    m.editing = on;
    if (on) {
        m.padScroll = m.padGoal = 0;
        LeaveLimitSlider();
        m.keyNav = false;
        UpdateRings();
    }
    m.padShown = true;
    m.editGlyph.Text(on ? L"\xE73E" : L"\xE70F");          // tick | pencil
    m.editGlyph.Foreground(Brush(on ? cTextOn : cTextOff));
    AnimateColor(m.editBg, on ? cTileOn : cTileOff, 200);
    RefreshAdd(!on);                                   // its layout too
    if (on) LayoutMenu(true);
    SlideSide(m, m.padGroup, m.padXf, on, [] {
        if (!g_menu || g_menu->editing) return;
        g_menu->padShown = false;
        g_menu->padGroup.Visibility(Visibility::Collapsed);
        LayoutMenu(false);
    });
    if (!on) SaveMenuLayout();
}

static std::wstring WidgetName(const std::wstring& v);
static void PlaceSoon();
extern int g_placing;
static void StepperRings();
static void OpenMenu();
static void DoAction(const std::wstring& key);
// ---- Settings window ----
// The edit pad's twin, in the same place beside the card, opened by the gear on the card's top-right corner: rows that
// drop down one at a time (appearance, position, services), build info at the bottom. What is chosen here is kept with
// Wh_SetStringValue (see Choice) or by the helper (services): Windhawk's own settings can't change without its editor.
// Everything has to fit kStageH with the tallest section open.
static constexpr double kSetInfoH = 4 * 18 + 10 + 34, kHeadH = 50, kFontH = 32, kPairH = 28, kSwitchH = 46, kFeatH = 36, kStepH = 56;

static void EachText(DependencyObject const& o, std::function<void(Controls::TextBlock const&)> const& f) {
    if (!o) return;
    if (auto t = o.try_as<Controls::TextBlock>()) f(t);
    int n = Media::VisualTreeHelper::GetChildrenCount(o);
    for (int i = 0; i < n; i++) EachText(Media::VisualTreeHelper::GetChild(o, i), f);
}

// the chosen font, on the widget and in the menu, at once. Icons keep theirs, and so do the font samples (Tag).
static void SetPicking(bool on);
static void RefreshColors();
static double FillColors();
static void BuildPicker(double high);
static void ApplyFont() {
    if (!g_w) return;
    auto set = [](bool widget) {
        return [widget](Controls::TextBlock const& t) {
            if (t.FontFamily().Source() == kIconFont || t.Tag()) return;
            t.FontFamily(UiFont());
            if (widget) t.FontWeight(winrt::Windows::UI::Text::FontWeight{g_fontWeight});
        };
    };
    EachCopy([&] { EachText(g_w->root, set(true)); FitLabel(); });
    if (!g_menu) return;
    EachText(g_menu->stage, set(false));
    g_menu->add.name.FontFamily(UiFont());
    if (g_menu->set.hex) g_menu->set.hex.FontFamily(UiFont());
    for (auto& s : g_menu->scrollers) {
        s->text.FontFamily(UiFont());                // a row's own is only there to measure by
        s->text.Measure(wf::Size{INFINITY, INFINITY});
        s->box.Height(s->text.DesiredSize().Height);
        RefreshScroll(*s);
    }
    for (auto& r : g_menu->set.row) for (auto& s : r.lines) RefreshScroll(*s);
    RefreshMenu();
    RefreshUpdates();
}

static std::vector<std::wstring> FontChoices() {
    std::vector<std::wstring> v;
    auto add = [&](const std::wstring& f) { if (v.size() < 5 && std::find(v.begin(), v.end(), f) == v.end()) v.push_back(f); };
    add(g_fontFamily);
    for (auto& [f, file] : g_addedFonts) add(f);
    for (auto f : {L"Google Sans Flex", L"Product Sans", L"Segoe UI Variable", L"Inter", L"Roboto", L"Aptos", L"Segoe UI", L"Bahnschrift"})
        if (FontInstalled(f) || FontSource(f) != f || (!wcscmp(f, L"Segoe UI Variable") && FontInstalled(L"Segoe UI Variable Text"))) add(f);   // GDI knows that one by its sizes
    std::sort(v.begin(), v.end());                     // so the list doesn't reorder itself when one is picked
    return v;
}

static void SetOption(OptionUi& o, bool on, bool animate) {
    if (o.on == on && animate) return;
    o.on = *o.lit = on;
    AnimateColor(o.bg, on ? cTileOn : Alpha(o.bg.Color(), 0), animate ? 200 : 1);
    AnimateColor(o.ink, on ? cTextOn : cTextOff, animate ? 200 : 1);
}
static void SetSwitch(SwitchUi& s, bool on, bool animate) {
    if (s.on == on && animate) return;
    s.on = on;
    int ms = animate && AnimScale() > 0 ? 200 : 1;
    AnimateColor(s.track, on ? cTileOn : Rgb(0x49454f), ms);
    AnimateColor(s.knob, on ? cTextOn : cSubOff, ms);
    double from = s.x.X(), to = on ? 18 : 0;
    s.x.X(to);
    if (ms == 1 || from == to) return;
    Anim::Storyboard sb;
    sb.Children().Append(DA(s.x, L"X", from, to, 200, 0, Anim::EasingMode::EaseInOut));
    sb.FillBehavior(Anim::FillBehavior::Stop);
    sb.Begin();
}

static void AddTrack(SwitchUi& w, Controls::Grid const& row, double right) {
    Controls::Border track, knob;
    track.Width(42);
    track.Height(24);
    track.CornerRadius(CornerRadius{12, 12, 12, 12});
    track.HorizontalAlignment(HorizontalAlignment::Right);
    track.VerticalAlignment(VerticalAlignment::Center);
    track.Margin(Thickness{0, 0, right, 0});
    w.track = Brush(cTileOff);
    track.Background(w.track);
    knob.Width(16);
    knob.Height(16);
    knob.CornerRadius(CornerRadius{8, 8, 8, 8});
    knob.HorizontalAlignment(HorizontalAlignment::Left);
    knob.VerticalAlignment(VerticalAlignment::Center);
    knob.Margin(Thickness{4, 0, 0, 0});
    w.knob = Brush(cSubOff);
    knob.Background(w.knob);
    w.x = Media::TranslateTransform();
    knob.RenderTransform(w.x);
    track.Child(knob);
    row.Children().Append(track);
}

static OptionUi MakeOption(const std::wstring& key, const std::wstring& text, double h, bool centre, std::function<void(std::wstring)> tap) {
    OptionUi o;
    o.key = key;
    o.bg = Brush(Alpha(cTileOn, 0));
    o.ink = Brush(cTextOff);
    o.box = Controls::Border();
    o.box.Height(h);
    o.box.CornerRadius(CornerRadius{h / 2, h / 2, h / 2, h / 2});
    o.box.Background(o.bg);
    o.text = MenuText(13, 500, cTextOff);
    o.text.Text(text);
    o.text.Foreground(o.ink);
    o.text.VerticalAlignment(VerticalAlignment::Center);
    if (centre) o.text.HorizontalAlignment(HorizontalAlignment::Center);
    else o.text.Margin(Thickness{14, 0, 14, 0});
    o.box.Child(o.text);
    auto bg = o.bg;
    // `on` lives in the settings' list, which a hover can't reach. (Not told by the ink's colour: that is still on its way when
    // the pointer leaves right after a click, and the hover then took the background from the one just picked.)
    auto lit = o.lit;
    o.box.PointerEntered([bg, lit](auto&&, auto&&) { if (!*lit) AnimateColor(bg, Color{0x14, 255, 255, 255}, 140); });
    o.box.PointerExited([bg, lit](auto&&, auto&&) { if (!*lit) AnimateColor(bg, Alpha(cTileOn, 0), 140); });
    o.box.Tapped([key, tap](auto&&, Input::TappedRoutedEventArgs const& e) { e.Handled(true); if (g_menu && g_menu->set.on) tap(key); });
    return o;
}

// a small button with a word on it
static std::pair<Controls::Border, Controls::TextBlock> MakeAction(const wchar_t* text, std::function<void()> tap) {
    Controls::Border b;
    b.CornerRadius(CornerRadius{16, 16, 16, 16});
    auto bg = Brush(Rgb(0x3a3740));
    b.Background(bg);
    auto t = MenuText(12, 600, cTextOff);
    t.Text(text);
    t.HorizontalAlignment(HorizontalAlignment::Center);
    t.VerticalAlignment(VerticalAlignment::Center);
    b.Child(t);
    b.PointerEntered([bg](auto&&, auto&&) { AnimateColor(bg, Rgb(0x4c4854), 140); });
    b.PointerExited([bg](auto&&, auto&&) { AnimateColor(bg, Rgb(0x3a3740), 140); });
    b.Tapped([tap](auto&&, Input::TappedRoutedEventArgs const& e) { e.Handled(true); if (g_menu && g_menu->set.on) tap(); });
    return {b, t};
}

// ---- Position's pills ----
static bool ManyDisplays() {
    std::wstring main;
    return Displays(main).size() > 1;
}
// smaller rather than under the arrows
static void StepperText(StepperUi& p) {
    auto fit = [](Controls::TextBlock const& t, const std::wstring& s, double size) {
        t.Text(s);
        t.FontSize(size);
        for (int i = 0; i < 3; i++) {
            t.Measure(wf::Size{INFINITY, INFINITY});
            double need = t.DesiredSize().Width;
            if (need <= 208) break;
            t.FontSize(std::max(9.0, t.FontSize() * 208 / need - 0.1));
        }
    };
    fit(p.title, p.wantTitle, 14);
    fit(p.sub, p.wantSub, 11);
    p.curTitle = p.wantTitle;
    p.curSub = p.wantSub;
}
static void StepperSlide(std::shared_ptr<StepperUi> const& p) {
    p->sliding = true;
    // another choice slides; "Applying…" under the same one only fades
    bool slide = p->wantTitle != p->curTitle;
    double x = slide ? 18.0 * p->dir : 0;
    UIElement what = slide ? p->mid.as<UIElement>() : p->sub.as<UIElement>();
    double full = slide ? 1 : 0.72;
    std::weak_ptr<StepperUi> weak = p;
    Anim::Storyboard out;
    out.Children().Append(DA(what, L"Opacity", full, 0, slide ? 220 : 160, 0, Anim::EasingMode::EaseInOut));
    out.Children().Append(DA(p->xf, L"TranslateX", 0, -x, 220, 0, Anim::EasingMode::EaseInOut));
    out.Completed([weak, what, full, x, slide](auto&&, auto&&) {
        auto p = weak.lock();
        if (!p) return;
        StepperText(*p);
        Anim::Storyboard in;
        in.Children().Append(DA(what, L"Opacity", 0, full, slide ? 240 : 200, 0, Anim::EasingMode::EaseInOut));
        in.Children().Append(DA(p->xf, L"TranslateX", x, 0, 240, 0, Anim::EasingMode::EaseInOut));
        in.Completed([weak](auto&&, auto&&) {
            auto p = weak.lock();
            if (!p) return;
            p->sliding = false;
            if (p->wantTitle != p->curTitle || p->wantSub != p->curSub) StepperSlide(p);     // changed again meanwhile
        });
        in.Begin();
    });
    out.Begin();
}
static bool StepperStep(int i, bool next) {
    auto p = i == 0 ? g_menu->set.where : g_menu->set.place;
    int to = p ? p->at + (next ? 1 : -1) : -1;
    if (!p || p->at < 0 || to < 0 || to >= (int)p->choices.size()) return false;
    FlashButton(next ? p->next : p->prev);
    p->dir = next ? 1 : -1;
    auto pick = p->pick;
    pick(std::wstring(p->choices[to].first));
    return true;
}
static void StepperRings() {
    auto& s = g_menu->set;
    for (int i = 0; i < 2; i++)
        if (auto& p = i == 0 ? s.where : s.place) FadeTo(p->ring, s.stepNav && s.stepOver < 0 && s.stepKey == i ? 1 : 0, 140);
}
static std::shared_ptr<StepperUi> MakeStepper(int i, std::function<void(const std::wstring&)> pick) {
    auto p = std::make_shared<StepperUi>();
    p->pick = std::move(pick);
    p->box = Controls::Border();
    p->box.Height(kStepH - 4);
    p->box.Margin(Thickness{4, 0, 4, 4});
    p->box.CornerRadius(CornerRadius{26, 26, 26, 26});
    p->box.Background(Brush(Rgb(0x3a3740)));
    Controls::Grid g;
    p->mid = Controls::StackPanel();
    p->mid.VerticalAlignment(VerticalAlignment::Center);
    p->mid.HorizontalAlignment(HorizontalAlignment::Center);
    p->xf = Media::CompositeTransform();
    p->mid.RenderTransform(p->xf);
    p->title = MenuText(14, 600, cTextOff);
    p->sub = MenuText(11, 400, cSubOff);
    p->sub.Opacity(0.72);
    for (auto& t : {p->title, p->sub}) { t.HorizontalAlignment(HorizontalAlignment::Center); p->mid.Children().Append(t); }
    g.Children().Append(p->mid);
    auto arrow = [&](bool next) {
        Controls::Border b;
        b.Width(36);
        b.Height(36);
        b.CornerRadius(CornerRadius{18, 18, 18, 18});
        auto bg = Brush(Color{0x10, 255, 255, 255});
        b.Background(bg);
        auto t = MenuText(13, 400, cTextOff);
        t.FontFamily(Media::FontFamily(kIconFont));
        t.Text(next ? L"\xE76C" : L"\xE76B");
        t.HorizontalAlignment(HorizontalAlignment::Center);
        t.VerticalAlignment(VerticalAlignment::Center);
        b.Child(t);
        b.HorizontalAlignment(next ? HorizontalAlignment::Right : HorizontalAlignment::Left);
        b.VerticalAlignment(VerticalAlignment::Center);
        b.Margin(Thickness{8, 0, 8, 0});
        b.PointerEntered([bg, b](auto&&, auto&&) { if (b.Opacity() > 0.9) AnimateColor(bg, Color{0x24, 255, 255, 255}, 140); });
        b.PointerExited([bg](auto&&, auto&&) { AnimateColor(bg, Color{0x10, 255, 255, 255}, 140); });
        b.Tapped([i, next](auto&&, Input::TappedRoutedEventArgs const& e) { e.Handled(true); if (g_menu && g_menu->set.on) StepperStep(i, next); });
        g.Children().Append(b);
        return b;
    };
    p->prev = arrow(false);
    p->next = arrow(true);
    p->ring = Controls::Border();                      // keyboard selection, as on the mode pills
    p->ring.CornerRadius(CornerRadius{26, 26, 26, 26});
    p->ring.BorderThickness(Thickness{2, 2, 2, 2});
    p->ring.BorderBrush(Brush(cTextOff));
    p->ring.Opacity(0);
    p->ring.IsHitTestVisible(false);
    g.Children().Append(p->ring);
    p->box.Child(g);
    p->box.PointerEntered([i](auto&&, auto&&) { if (g_menu) { g_menu->set.stepOver = i; StepperRings(); } });
    p->box.PointerExited([](auto&&, auto&&) { if (g_menu) g_menu->set.stepOver = -1; });
    p->box.PointerWheelChanged([i](auto&&, Input::PointerRoutedEventArgs const& e) {
        if (!g_menu || !g_menu->set.on) return;
        if (int d = SwipeDir(e)) StepperStep(i, d > 0);
    });
    return p;
}
static void SetStepper(std::shared_ptr<StepperUi> const& p, std::vector<std::pair<std::wstring, std::wstring>> choices, const std::wstring& now, const std::wstring& sub) {
    if (!p) return;
    p->choices = std::move(choices);
    int at = -1;
    for (size_t i = 0; i < p->choices.size(); i++) if (p->choices[i].first == now) at = (int)i;
    p->now = now;
    p->at = at;
    p->wantTitle = at >= 0 ? p->choices[at].second : L"";
    p->wantSub = sub;
    auto can = [](Controls::Border const& b, bool on) { b.Opacity(on ? 1 : 0.3); };
    can(p->prev, at > 0);
    can(p->next, at >= 0 && at + 1 < (int)p->choices.size());
    if (p->sliding || (p->wantTitle == p->curTitle && p->wantSub == p->curSub)) return;
    if (p->curTitle.empty() || !MenuSettled() || !g_menu->set.on || g_menu->set.open != 1) StepperText(*p);
    else StepperSlide(p);
}
static bool ServiceOn(const std::wstring& k) {
    if (k == L"smart") return g_shows == kSmart;
    return k == L"dual" ? g_dev.dual != L"off" : k == L"orbitUpdates" ? g_dev.orbitUpdates : k == L"appUpdates" ? g_dev.appUpdates : g_dev.queueUltimate;
}
static std::wstring ServiceText(const std::wstring& k) {
    if (k == L"queueUltimate") return g_menu->set.sure ? Tr(L"Untested here. Click again to turn on") : Tr(L"Written to firmware as Windows restarts");
    if (k == L"dual") return Tr(g_dev.dual == L"connected" ? L"Connected to Linux" : g_dev.dual == L"away" ? L"Sharing was switched off on Linux" : L"Sharing with Linux is off");
    return k == L"orbitUpdates" ? Tr(L"Checks GitHub once a day") : k == L"appUpdates" ? Tr(L"Checks winget and Windows every hour") : L"";
}
// what this laptop has a use for
// on both systems: then "Dual boot" is a switch
static bool DualBoth() { return g_dev.dual == L"connected" || g_dev.dual == L"off" || g_dev.dual == L"away"; }
static std::vector<std::pair<std::wstring, std::wstring>> Switches(int section) {
    std::vector<std::pair<std::wstring, std::wstring>> v;
    if (section == 1 && ManyDisplays()) v.push_back({L"smart", L"Smart"});
    if (section == 2) {
        if (DualBoth()) v.push_back({L"dual", L"Dual boot"});
        if (ORBIT_CHANNEL != 0) v.push_back({L"orbitUpdates", L"Orbit updates"});      // the dev build's come from orbit.ps1 widget
        v.push_back({L"appUpdates", L"App updates"});
        return v;
    }
    if (section == 3 && g_dev.canQueue) v.push_back({L"queueUltimate", L"Queue Ultimate"});
    return v;
}

// what this laptop can and can't do. has: 1 yes, 0 no, -1 not known yet
struct Feature { const wchar_t* name; int has; std::wstring how; };
static std::vector<Feature> Features() {
    const std::wstring no = Tr(L"Not on this laptop");
    const JVal& b = g_w->battery;
    auto& d = g_dev;
    bool battery = b[L"present"].boolean(false);
    // as with the key lights: none, the two that every model takes, or finer (G-Helper's list says which take only those)
    auto& l = d.limits;
    bool limit = battery && !d.noLimit;
    std::wstring limits = !battery ? std::wstring(Tr(L"No battery")) : d.noLimit ? std::wstring(Tr(L"Not supported"))
                        : l.size() == 2 ? TrF(L"Standard, {0}", Pct(std::to_wstring(l[0]) + L"/" + std::to_wstring(l[1])))
                        : TrF(L"Enhanced, {0}", Pct(std::to_wstring(l.front()) + L"\u2013" + std::to_wstring(l.back())));
    const std::wstring& k = d.keyboard;
    bool noMeter = b.o.count(L"meter") && !b[L"meter"].boolean(true), noType = b[L"source"].str() == L"charger";
    return {
        {L"dGPU", d.dgpu, !d.dgpu ? no : d.gpu.empty() ? std::wstring(Tr(L"Found")) : d.gpu},
        {Tr(L"Key animations"), d.Lights(), k == L"keys" ? Tr(L"Enhanced, per key") : d.Lights() ? Tr(L"Standard") : k == L"white" ? Tr(L"Single-colour keys") : k == L"firmware" ? Tr(L"Set by firmware") : Tr(L"No key lights")},
        {Tr(L"Eco"), d.eco, d.eco ? std::wstring(Tr(L"Switches live")) : no},
        {Tr(L"Charge limit"), limit, limits},
        {Tr(L"Ultimate"), d.mux, !d.mux ? no : std::wstring(d.queue ? Tr(L"After reboot") : Tr(L"Through G-Helper"))},
        {Tr(L"Charger type"), d.charger ? 1 : noType ? 0 : -1, d.charger ? Tr(L"Adapter or USB-C") : noType ? Tr(L"Not reported") : Tr(L"Plug in to find out")},
        {Tr(L"Fn Lock"), g_w->fnLock >= 0, g_w->fnLock >= 0 ? Tr(L"Available") : Tr(L"Not found")},
        {Tr(L"Power draw"), d.meter ? 1 : noMeter ? 0 : -1, d.meter ? Tr(L"Measured") : noMeter ? Tr(L"No power meter") : Tr(L"Not read yet")},
    };
}
// Another language, at once: what never changes is said again, the rest is refreshed; it all fades in.
static void SetLanguage(const std::wstring& code) {
    g_langPick = LangOf(code) < 0 ? L"" : code;
    Wh_SetStringValue(L"lang", g_langPick.c_str());    // for the next start, before the helper is there
    int n = g_langPick.empty() ? WindowsLang() : LangOf(g_langPick);
    if (n == g_lang) { RefreshSettings(); return; }
    g_lang = n;
    if (!g_w) return;
    EachCopy([&] {
        g_w->root.Language(kLangs[n].tag);             // which country's shape a Chinese character takes
        UpdateTooltip();
        if (g_w->busy) g_w->finText = ModeName(g_w->mode); // comes in at the end of what is playing
        else SetRest(ModeName(g_w->mode), ModeColor(g_w->mode));
    });
    if (!g_menu) return;
    auto& m = *g_menu;
    m.stage.Language(kLangs[n].tag);
    for (auto& [t, en] : m.said) t.Text(Tr(en));
    SetAnimText(m.set.copyText, Tr(L"Copy diagnostics"));
    RefreshMenu();
    RefreshUpdates();
    RefreshAction();
    RefreshSettings();
    RefreshAdd(false);
    if (!m.open || m.closing || AnimScale() == 0) return;
    Anim::Storyboard sb;
    for (auto g : {m.cardGroup, m.set.group}) if (g.Opacity() > 0.99) sb.Children().Append(DA(g, L"Opacity", 0.25, 1, 320, 0, Anim::EasingMode::EaseInOut));
    sb.FillBehavior(Anim::FillBehavior::Stop);
    sb.Begin();
}

static void ToggleService(const std::wstring& k) {
    auto& s = g_menu->set;
    bool on = !ServiceOn(k);
    if (k == L"smart") PickShows(on ? kSmart : kAll, nullptr);     // the widget's own. Off: one on every display
    else {
        if (!g_connected) return;                      // the helper keeps these
        bool ask = k == L"queueUltimate" && on && !g_dev.tested && !s.sure;
        s.sure = ask;
        if (!ask) {
            if (k == L"dual") g_dev.dual = on ? L"connected" : L"off";
            else (k == L"orbitUpdates" ? g_dev.orbitUpdates : k == L"appUpdates" ? g_dev.appUpdates : g_dev.queueUltimate) = on;
            SendCommand("service " + std::string(k.begin(), k.end()) + (on ? " 1" : " 0"));      // it answers with a new device record
        }
    }
    RefreshSettings();
}

static const std::pair<const wchar_t*, const wchar_t*> kPositions[] = {
    {L"beforeTrayIcons", L"Left of the tray icons"}, {L"beforeQuickSettings", L"Left of Wi-Fi and volume"}, {L"beforeClock", L"Left of the clock"}};
// down a side taskbar, "left of" is "above"
static const wchar_t* PositionName(const wchar_t* n) {
    if (!g_w || !g_w->sideways) return Tr(n);
    return Tr(n == kPositions[0].second ? L"Above the tray icons" : n == kPositions[1].second ? L"Above Wi-Fi and volume" : L"Above the clock");
}
static const std::pair<int, const wchar_t*> kWeights[] = {{400, L"Regular"}, {500, L"Medium"}, {600, L"Semi"}, {700, L"Bold"}};

static void PickPosition(const std::wstring& key) {
    if (key == g_position) return;
    g_position = key;
    SaveChoice(L"position", key, StringSetting(L"position", L"beforeTrayIcons"));
    PlaceSoon();
    RefreshSettings();
}

static void PickLanguage(const std::wstring& code) {
    if (code == g_langPick) return;
    SendCommand("language " + (code.empty() ? std::string("auto") : std::string(code.begin(), code.end())));     // kept there too: the setup sets it as well
    SetLanguage(code);
}

// Orbit's own setup, which stays next to the helper: at its dual boot page, or for removing Orbit. Started from here and not by the
// helper: the setup stops that one, and its logon task takes along what it has started. On a thread, as looking an exe over can take
// Windows a while.
static std::wstring SetupExe() {
    WCHAR f[MAX_PATH];
    DWORD n = ExpandEnvironmentStringsW(L"%LOCALAPPDATA%\\gpu-orbit\\bin\\OrbitSetup.exe", f, ARRAYSIZE(f));
    return n && n <= ARRAYSIZE(f) && GetFileAttributesW(f) != INVALID_FILE_ATTRIBUTES ? f : L"";
}
static bool SetupHere() { return !g_dev.sim && !SetupExe().empty(); }
static void OpenSetup(const wchar_t* args) {
    std::wstring exe = g_dev.sim ? L"" : SetupExe();
    if (exe.empty() || g_setupStarting.exchange(true)) return;
    if (g_setupThread.joinable()) g_setupThread.join();         // the one before, long done
    AllowSetForegroundWindow(ASFW_ANY);
    g_setupThread = std::thread([exe, cmd = L"\"" + exe + L"\" " + args]() mutable {
        STARTUPINFO si{sizeof(si)};
        PROCESS_INFORMATION pi{};
        if (CreateProcess(exe.c_str(), cmd.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi)) {
            CloseHandle(pi.hThread);
            CloseHandle(pi.hProcess);
        } else Wh_Log(L"setup: error %u", GetLastError());
        g_setupStarting = false;
    });
    CloseMenu();
}

// Position, under Smart's switch: which display (Smart: the main one, else one or all), where in the taskbar, and Windows' own settings
// for it, which say whether every display has one.
static void OpenTaskbarSettings();
static double FillPosition() {
    auto& s = g_menu->set;
    auto& body = s.row[1].body;
    double h = 0;
    s.where = nullptr;
    if (ManyDisplays()) {
        s.where = MakeStepper(0, [](const std::wstring& k) {
            if (k == L"all") PickShows(kAll, nullptr);
            else PickShows(g_shows == kSmart ? kSmart : kOne, &k);
            RefreshSettings();
        });
        body.Children().Append(s.where->box);
        h += kStepH;
    }
    s.place = MakeStepper(1, PickPosition);
    body.Children().Append(s.place->box);
    auto b = MakeAction(Tr(L"Taskbar settings"), [] { OpenTaskbarSettings(); }).first;
    b.Height(34);
    b.Margin(Thickness{4, 4, 4, 4});
    b.CornerRadius(CornerRadius{17, 17, 17, 17});
    body.Children().Append(b);
    return h + kStepH + 42;
}
// what is picked now; returns the row's line
static std::wstring RefreshPosition() {
    auto& s = g_menu->set;
    std::vector<std::pair<std::wstring, std::wstring>> places, where;
    for (auto& [k, n] : kPositions) places.push_back({k, PositionName(n)});
    SetStepper(s.place, places, g_position, g_placing ? Tr(L"Applying\u2026") : Tr(L"Placement"));
    std::wstring main, line;
    auto all = Displays(main);
    int shows = g_shows;
    for (auto& d : all) where.push_back({d.id, d.builtIn && d.name.find(L" (") == std::wstring::npos ? std::wstring(Tr(L"Built-in")) : d.name});
    if (shows != kSmart) where.push_back({L"all", Tr(L"All displays")});
    std::wstring now = shows == kAll ? L"all" : main;
    SetStepper(s.where, where, now, Tr(shows == kSmart ? L"Main display" : L"Displays"));
    if (all.size() < 2) { for (auto& [k, n] : places) if (k == g_position) return n; return L""; }
    if (shows == kSmart) return Tr(L"Smart");
    for (auto& [k, n] : where) if (k == now) return n;
    return L"";
}

// Windows' own page about the taskbar, on a thread as with the setup
static void OpenTaskbarSettings() {
    if (g_setupStarting.exchange(true)) return;
    if (g_setupThread.joinable()) g_setupThread.join();
    AllowSetForegroundWindow(ASFW_ANY);
    g_setupThread = std::thread([] {
        CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        using Open_t = HINSTANCE(WINAPI*)(HWND, LPCWSTR, LPCWSTR, LPCWSTR, LPCWSTR, INT);      // explorer always has shell32
        if (auto open = (Open_t)(void*)GetProcAddress(GetModuleHandleW(L"shell32.dll"), "ShellExecuteW")) open(nullptr, L"open", L"ms-settings:taskbar", nullptr, nullptr, SW_SHOWNORMAL);
        CoUninitialize();
        g_setupStarting = false;
    });
    CloseMenu();
}

// ---- Appearance: the colours ----
static std::vector<std::wstring> FontChoices();
static void RefreshAdd(bool animate);
static void PaintMain(int i, int ms);

// what the scheme colours, painted again. At once while one is being picked
static void ApplyScheme() {
    if (!TakeScheme() || !g_menu || !g_w) return;
    auto& m = *g_menu;
    auto& s = m.set;
    g_colorNow = s.pickDrag != 0;
    AnimateColor(m.onFill, cTileOn);
    AnimateColor(m.onInk, cTextOn);
    for (auto& b : m.onSoft) AnimateColor(b, Alpha(cTextOn, 0.12), 1);
    for (auto* list : {&s.fonts, &s.weights, &s.langs, &s.same}) for (auto& o : *list) if (o.on) SetOption(o, true, false);
    for (auto& w : s.switches) SetSwitch(w, w.on, false);
    for (auto* w : {&m.add.admin, &m.add.ask}) if (w->track) SetSwitch(*w, w->on, false);
    for (int i : {0, 1}) PaintMain(i, 350);
    if (s.on) { AnimateColor(s.gearBg, cTileOn); s.gearGlyph.Foreground(Brush(cTextOn)); }
    if (m.editing) { AnimateColor(m.editBg, cTileOn); m.editGlyph.Foreground(Brush(cTextOn)); }
    RefreshMenu();
    RefreshAdd(false);
    g_colorNow = false;
}
static void SetScheme(const std::wstring& v) {
    g_schemeTry.clear();
    g_scheme = v;
    SaveChoice(L"scheme", v, L"");
    ApplyScheme();
    RefreshSettings();
}
static bool OwnColor() {
    const std::wstring& v = g_schemeTry.empty() ? g_scheme : g_schemeTry;
    return !v.empty() && std::find(std::begin(kSchemes), std::end(kSchemes), v) == std::end(kSchemes);
}
static constexpr double kPickW = kInnerW - 20, kPickLow = 0.4;         // the darkest: darker ones would only be made lighter again
static void PlacePicker() {
    auto& s = g_menu->set;
    if (!s.picker) return;
    const Color c = Hsv(s.pickH, s.pickS, s.pickV);
    s.fieldBg.Color(Hsv(s.pickH, 1, 1));
    Controls::Canvas::SetLeft(s.fieldKnob, 6 + 2 + s.pickS * (kPickW - 24));
    Controls::Canvas::SetTop(s.fieldKnob, 10 + 2 + (1 - s.pickV) / (1 - kPickLow) * (s.field.Height() - 24));
    s.fieldKnob.Fill(Brush(c));
    s.hueKnob.Margin(Thickness{1 + s.pickH * (kPickW - 22), 0, 0, 0});
    s.hueKnob.Fill(Brush(Hsv(s.pickH, 1, 1)));
}
static std::wstring Upper(std::wstring v) { for (auto& c : v) c = (wchar_t)towupper(c); return v; }
static std::wstring Lower(std::wstring v) { for (auto& c : v) c = (wchar_t)towlower(c); return v; }
static void PickFrom(Color c) {
    auto& s = g_menu->set;
    ToHsv(c, s.pickH, s.pickS, s.pickV);
    s.pickV = std::max(kPickLow, s.pickV);
    PlacePicker();
}
// seen everywhere while the pointer is down, kept as it lets go
static void PickAt(int what, double x, double y) {
    auto& s = g_menu->set;
    if (what == 1) {
        s.pickS = std::clamp((x - 12) / (kPickW - 24), 0.0, 1.0);
        s.pickV = 1 - (1 - kPickLow) * std::clamp((y - 12) / (s.field.Height() - 24), 0.0, 1.0);
    } else {
        s.pickH = std::clamp((x - 11) / (kPickW - 22), 0.0, 0.9999);
        if (s.pickS < 0.02) s.pickS = 0.6;
    }
    s.pickDrag = what;
    PlacePicker();
    g_schemeTry = Hex24(Hsv(s.pickH, s.pickS, s.pickV));
    s.hex.Text(L"#" + Upper(g_schemeTry));
    ApplyScheme();
    RefreshColors();
}
static void PickKeep() {
    if (g_menu) g_menu->set.pickDrag = 0;
    if (!g_schemeTry.empty()) SetScheme(std::wstring(g_schemeTry));
}
static void SetPicking(bool on) {
    auto& s = g_menu->set;
    if (s.picking == on || !s.picker) return;
    if (!on) PickKeep();
    s.picking = on;
    if (on) {
        PickFrom(cTileOn);
        s.hex.Text(L"#" + Upper(Hex24(cTileOn)));
    } else if (g_menu->open) g_menu->host.Focus(FocusState::Programmatic);
    s.hex.IsTabStop(on);
    s.pickE.Set(on ? 1 : 0, 260, InOutCubic);
    RefreshColors();
    EnsureMenuTick();
}
static void RefreshColors() {
    auto& s = g_menu->set;
    const std::wstring& now = g_schemeTry.empty() ? g_scheme : g_schemeTry;
    const bool own = OwnColor();
    for (auto& o : s.same) SetOption(o, now.empty() && !s.picking, true);
    for (auto& [k, b] : s.dots) b.BorderBrush(Brush(Alpha(cTextOff, (k == L"own" ? s.picking || own : !s.picking && k == now) ? 1 : 0)));
    if (!s.ownDot) return;
    s.ownDot.Visibility(own ? Visibility::Visible : Visibility::Collapsed);
    if (own) s.ownDot.Fill(Brush(Rgb(Hex24(now))));
}
// all the hues, in a circle
static Media::Imaging::WriteableBitmap HueWheel(int side) {
    Media::Imaging::WriteableBitmap b(side, side);
    uint8_t* to = b.PixelBuffer().data();
    const double r = side / 2.0;
    for (int y = 0; y < side; y++)
        for (int x = 0; x < side; x++) {
            const double dx = x + 0.5 - r, dy = y + 0.5 - r, a = std::clamp(r - std::hypot(dx, dy) + 0.5, 0.0, 1.0);
            const Color c = Hsv(std::fmod(std::atan2(-dy, dx) / (2 * 3.14159265358979) + 1, 1.0), 0.62, 1);
            uint8_t* p = to + (y * side + x) * 4;
            p[0] = (uint8_t)(c.B * a); p[1] = (uint8_t)(c.G * a); p[2] = (uint8_t)(c.R * a); p[3] = (uint8_t)(255 * a);
        }
    b.Invalidate();
    return b;
}
// a text field in the menu's look
static Controls::TextBox MakeInput(double h, double size, int most) {
    Controls::TextBox t;
    t.Template(winrt::Windows::UI::Xaml::Markup::XamlReader::Load(std::wstring(
        LR"(<ControlTemplate xmlns="http://schemas.microsoft.com/winfx/2006/xaml/presentation" xmlns:x="http://schemas.microsoft.com/winfx/2006/xaml" TargetType="TextBox"><Grid>)"
        LR"(<Border Background="{TemplateBinding Background}" CornerRadius=")") + std::to_wstring((int)(h / 2)) + LR"("/><Grid Margin="16,0,16,0" VerticalAlignment="Center">)"
        LR"(<ScrollViewer x:Name="ContentElement" HorizontalScrollMode="Auto" HorizontalScrollBarVisibility="Hidden" VerticalScrollMode="Disabled" VerticalScrollBarVisibility="Disabled" IsTabStop="False" ZoomMode="Disabled"/>)"
        LR"(<TextBlock x:Name="PlaceholderTextContentPresenter" Text="{TemplateBinding PlaceholderText}" Foreground="#FF8D8892" IsHitTestVisible="False"/></Grid></Grid></ControlTemplate>)").as<Controls::ControlTemplate>());
    t.Height(h);
    t.MinWidth(0);
    t.MinHeight(0);
    t.MaxLength(most);
    t.Foreground(Brush(cTextOff));
    t.SelectionHighlightColor(Brush(Rgb(0x6f5aa8)));
    t.FontFamily(UiFont());
    t.FontSize(size);
    t.FontWeight(winrt::Windows::UI::Text::FontWeight{500});
    t.IsSpellCheckEnabled(false);
    t.UseSystemFocusVisuals(false);
    return t;
}
static Shapes::Ellipse Knob() {
    Shapes::Ellipse k;
    k.Width(20);
    k.Height(20);
    k.Stroke(Brush(cInk));
    k.StrokeThickness(2.5);
    k.IsHitTestVisible(false);
    return k;
}
// strength across and brightness down, the hues in a strip, the code to type, Done
static void BuildPicker(double high) {
    auto& s = g_menu->set;
    const double fieldH = high - 10 - 10 - 22 - 10 - 32;
    s.picker = Controls::Canvas();
    s.picker.Width(kInnerW - 8);
    s.picker.Height(high);
    s.picker.Opacity(0);
    auto kids = s.picker.Children();
    auto shade = [](Color from, Color to, bool across) {
        Media::LinearGradientBrush b;
        b.StartPoint(wf::Point{0, 0});
        b.EndPoint(across ? wf::Point{1, 0} : wf::Point{0, 1});
        for (int i : {0, 1}) {
            Media::GradientStop g;
            g.Offset(i);
            g.Color(i ? to : from);
            b.GradientStops().Append(g);
        }
        return b;
    };
    s.field = Controls::Border();
    s.field.Width(kPickW);
    s.field.Height(fieldH);
    s.field.CornerRadius(CornerRadius{14, 14, 14, 14});
    s.fieldBg = Brush(cTileOn);
    s.field.Background(s.fieldBg);
    Controls::Grid in;
    for (bool across : {true, false}) {
        Controls::Border b;
        b.CornerRadius(CornerRadius{14, 14, 14, 14});
        b.Background(across ? shade(Color{255, 255, 255, 255}, Color{0, 255, 255, 255}, true) : shade(Color{0, 0, 0, 0}, Color{(uint8_t)(255 * (1 - kPickLow)), 0, 0, 0}, false));
        b.IsHitTestVisible(false);
        in.Children().Append(b);
    }
    s.field.Child(in);
    Controls::Canvas::SetLeft(s.field, 6);
    Controls::Canvas::SetTop(s.field, 10);
    kids.Append(s.field);
    s.fieldKnob = Knob();
    kids.Append(s.fieldKnob);
    s.hue = Controls::Border();
    s.hue.Width(kPickW);
    s.hue.Height(22);
    s.hue.CornerRadius(CornerRadius{11, 11, 11, 11});
    Media::LinearGradientBrush rainbow;
    rainbow.StartPoint(wf::Point{0, 0});
    rainbow.EndPoint(wf::Point{1, 0});
    for (int i = 0; i <= 6; i++) {
        Media::GradientStop g;
        g.Offset(i / 6.0);
        g.Color(Hsv(i % 6 / 6.0, 1, 1));
        rainbow.GradientStops().Append(g);
    }
    s.hue.Background(rainbow);
    s.hueKnob = Knob();
    s.hueKnob.HorizontalAlignment(HorizontalAlignment::Left);
    s.hue.Child(s.hueKnob);
    Controls::Canvas::SetLeft(s.hue, 6);
    Controls::Canvas::SetTop(s.hue, 10 + fieldH + 10);
    kids.Append(s.hue);
    for (int what : {1, 2}) {
        auto el = what == 1 ? s.field : s.hue;
        auto at = [what](Input::PointerRoutedEventArgs const& e) {
            auto p = e.GetCurrentPoint(what == 1 ? g_menu->set.field : g_menu->set.hue).Position();
            PickAt(what, p.X, p.Y);
        };
        el.PointerPressed([at](wf::IInspectable const& o, Input::PointerRoutedEventArgs const& e) {
            e.Handled(true);
            if (g_menu && g_menu->set.picking && o.as<UIElement>().CapturePointer(e.Pointer())) at(e);
        });
        el.PointerMoved([at, what](auto&&, Input::PointerRoutedEventArgs const& e) { if (g_menu && g_menu->set.pickDrag == what) { e.Handled(true); at(e); } });
        el.PointerReleased([](wf::IInspectable const& o, Input::PointerRoutedEventArgs const& e) {
            e.Handled(true);
            PickKeep();
            o.as<UIElement>().ReleasePointerCapture(e.Pointer());
        });
        el.PointerCaptureLost([](auto&&, auto&&) { if (g_menu && g_menu->set.pickDrag) PickKeep(); });
    }
    Controls::Grid foot;
    foot.Width(kInnerW - 14);
    foot.ColumnSpacing(6);
    for (int c = 0; c < 2; c++) {
        Controls::ColumnDefinition cd;
        cd.Width(GridLengthHelper::FromValueAndType(1, GridUnitType::Star));
        foot.ColumnDefinitions().Append(cd);
    }
    s.hex = MakeInput(32, 13, 7);
    s.hex.Background(Brush(Rgb(0x1c1b1f)));
    s.hex.IsTabStop(false);
    s.hex.BeforeTextChanging([](auto&&, Controls::TextBoxBeforeTextChangingEventArgs const& e) {
        std::wstring t(e.NewText());
        if (!t.empty() && t[0] == L'#') t.erase(0, 1);
        if (t.size() > 6 || t.find_first_not_of(L"0123456789abcdefABCDEF") != std::wstring::npos) e.Cancel(true);
    });
    s.hex.TextChanged([](wf::IInspectable const& o, auto&&) {
        if (!g_menu || !g_menu->set.picking || g_menu->set.pickDrag) return;
        std::wstring t(o.as<Controls::TextBox>().Text());
        if (!t.empty() && t[0] == L'#') t.erase(0, 1);
        if (!IsHex24(t) || Lower(t) == Hex24(cTileOn) || Lower(t) == g_scheme) return;
        PickFrom(Rgb(Hex24(t)));
        SetScheme(Lower(t));
    });
    foot.Children().Append(s.hex);
    auto done = MakeAction(Tr(L"Done"), [] { SetPicking(false); }).first;
    done.Height(32);
    Controls::Grid::SetColumn(done, 1);
    foot.Children().Append(done);
    Controls::Canvas::SetLeft(foot, 3);
    Controls::Canvas::SetTop(foot, high - 32);
    kids.Append(foot);
}
// "Color scheme" and "Same as Windows" on one line, under it eight colours and one's own; returns its height
static double FillColors() {
    auto& s = g_menu->set;
    auto& body = s.row[0].body;
    s.same.clear();
    s.dots.clear();
    s.picking = false;
    s.pickE.Jump(0);
    Controls::Grid top;
    top.Height(32);
    for (auto w : {GridLengthHelper::FromValueAndType(1, GridUnitType::Star), GridLengthHelper::Auto()}) {
        Controls::ColumnDefinition cd;
        cd.Width(w);
        top.ColumnDefinitions().Append(cd);
    }
    auto label = MenuText(12, 400, cSubOff);
    label.Text(Tr(L"Color scheme"));
    label.VerticalAlignment(VerticalAlignment::Center);
    label.Margin(Thickness{14, 0, 8, 0});
    auto same = MakeOption(L"", Tr(L"Same as Windows"), kPairH, true, [](std::wstring) { SetPicking(false); SetScheme(L""); });
    same.text.Margin(Thickness{14, 0, 14, 0});
    Controls::Grid::SetColumn(same.box, 1);
    top.Children().Append(label);
    top.Children().Append(same.box);
    body.Children().Append(top);
    s.same.push_back(same);
    Controls::Grid dots;
    dots.Height(36);
    const int most = (int)ARRAYSIZE(kSchemes) + 1;
    for (int i = 0; i < most; i++) {
        Controls::ColumnDefinition cd;
        cd.Width(GridLengthHelper::FromValueAndType(1, GridUnitType::Star));
        dots.ColumnDefinitions().Append(cd);
        const std::wstring k = i < most - 1 ? kSchemes[i] : L"own";
        Controls::Border b;                            // the dot, in a ring when it is the one
        SizeRoundButton(b, 30);
        b.HorizontalAlignment(HorizontalAlignment::Center);
        b.VerticalAlignment(VerticalAlignment::Center);
        b.BorderThickness(Thickness{2, 2, 2, 2});
        b.Background(Brush(Color{0, 0, 0, 0}));
        if (k != L"own") {
            Shapes::Ellipse d;
            d.Width(20);
            d.Height(20);
            d.Fill(Brush(Rgb(Hex24(k))));
            b.Child(d);
        } else {
            Controls::Grid g;
            Controls::Image wheel;
            wheel.Width(20);
            wheel.Height(20);
            wheel.Source(HueWheel(60));
            s.ownDot = Shapes::Ellipse();
            s.ownDot.Width(12);
            s.ownDot.Height(12);
            s.ownDot.Stroke(Brush(cTileOff));
            s.ownDot.StrokeThickness(1.5);
            g.Children().Append(wheel);
            g.Children().Append(s.ownDot);
            b.Child(g);
        }
        b.PointerEntered([i](auto&&, auto&&) { if (g_menu) FadeTo(g_menu->set.dots[i].second.Child(), 0.8); });
        b.PointerExited([i](auto&&, auto&&) { if (g_menu) FadeTo(g_menu->set.dots[i].second.Child(), 1); });
        b.Tapped([k](auto&&, Input::TappedRoutedEventArgs const& e) {
            e.Handled(true);
            if (!g_menu || !g_menu->set.on) return;
            if (k == L"own") { SetPicking(!g_menu->set.picking); return; }
            SetPicking(false);
            SetScheme(k);
        });
        Controls::Grid::SetColumn(b, i);
        dots.Children().Append(b);
        s.dots.push_back({k, b});
    }
    body.Children().Append(dots);
    return 68;
}

// a section's inside, built again only when what is in it changes
static void FillSection(int i) {
    auto& s = g_menu->set;
    auto& body = s.row[i].body;
    std::wstring now;
    if (i == 0) for (auto& f : FontChoices()) now += f + L"|";
    for (auto& [k, n] : Switches(i)) now += k + L"|";
    if (i == 1) now += ManyDisplays() ? L"many|" : L"one|";
    if (i == 2 && !g_dev.dual.empty() && !DualBoth()) now += L"dual|";
    now += L"." + std::to_wstring(g_lang);
    if (now == s.row[i].filled) return;
    s.row[i].filled = now;
    body.Children().Clear();
    s.row[i].lines.clear();
    std::erase_if(s.switches, [i](auto& w) { return w.section == i; });
    double h = 8;
    if (i == 0) {
        h += FillColors();
        s.fonts.clear();
        s.weights.clear();
        s.fontPart = Controls::StackPanel();
        s.fontPart.Width(kInnerW - 8);
        auto part = s.fontPart.Children();
        auto label = MenuText(12, 400, cSubOff);
        label.Text(Tr(L"Font"));
        label.Height(22);
        label.Margin(Thickness{14, 1, 14, -1});
        part.Append(label);
        // two beside each other
        const auto all = FontChoices();
        const double fontsH = ((int)all.size() + 1) / 2 * kPairH;
        Controls::Grid pairs;
        pairs.Height(fontsH);
        for (int c = 0; c < 2; c++) {
            Controls::ColumnDefinition cd;
            cd.Width(GridLengthHelper::FromValueAndType(1, GridUnitType::Star));
            pairs.ColumnDefinitions().Append(cd);
        }
        for (int n = 0; n < (int)all.size(); n++) {
            auto& f = all[n];
            auto o = MakeOption(f, f, kPairH, false, [](std::wstring k) {
                g_fontFamily = k;
                SaveChoice(L"font", k, StringSetting(L"labelFont", L"Google Sans Flex"));
                ApplyFont();
                RefreshSettings();
            });
            o.text.FontFamily(Media::FontFamily(FontSource(f)));          // each in its own
            o.text.Tag(winrt::box_value(true));
            o.box.VerticalAlignment(VerticalAlignment::Top);
            o.box.Margin(Thickness{0, n / 2 * kPairH, 0, 0});
            Controls::Grid::SetColumn(o.box, n % 2);
            pairs.Children().Append(o.box);
            s.fonts.push_back(o);
        }
        part.Append(pairs);
        Controls::Grid g;
        g.Margin(Thickness{0, 4, 0, 0});
        for (int c = 0; c < 4; c++) {
            Controls::ColumnDefinition cd;
            cd.Width(GridLengthHelper::FromValueAndType(1, GridUnitType::Star));
            g.ColumnDefinitions().Append(cd);
            auto o = MakeOption(std::to_wstring(kWeights[c].first), Tr(kWeights[c].second), 30, true, [](std::wstring k) {
                g_fontWeight = (uint16_t)_wtoi(k.c_str());
                SaveChoice(L"weight", k, StringSetting(L"labelFontWeight", L"medium"));
                ApplyFont();
                RefreshSettings();
            });
            o.text.FontWeight(winrt::Windows::UI::Text::FontWeight{(uint16_t)kWeights[c].first});
            Controls::Grid::SetColumn(o.box, c);
            g.Children().Append(o.box);
            s.weights.push_back(o);
        }
        part.Append(g);
        // any other: Windows' own font list, or a file
        Controls::Grid two;
        two.Margin(Thickness{0, 6, 0, 0});
        two.ColumnSpacing(6);
        for (int c = 0; c < 2; c++) {
            Controls::ColumnDefinition cd;
            cd.Width(GridLengthHelper::FromValueAndType(1, GridUnitType::Star));
            two.ColumnDefinitions().Append(cd);
            auto b = MakeAction(Tr(c ? L"Import a file" : L"Choose installed"), [c] {
                if (!g_connected || (c && g_dev.sim)) return;
                AllowSetForegroundWindow(ASFW_ANY);
                int n = WideCharToMultiByte(CP_UTF8, 0, g_fontFamily.c_str(), -1, nullptr, 0, nullptr, nullptr);
                std::string now(n > 0 ? n - 1 : 0, '\0');
                WideCharToMultiByte(CP_UTF8, 0, g_fontFamily.c_str(), -1, now.data(), n, nullptr, nullptr);
                SendCommand(c ? "font import" : "font pick " + now);
                CloseMenu();                           // it comes back with the font (see FontAnswer)
            }).first;
            b.Height(32);
            Controls::Grid::SetColumn(b, c);
            two.Children().Append(b);
            (c ? s.importBtn : s.pickBtn) = b;
        }
        part.Append(two);
        // the picker lies over all of that: the pane stays as tall as it is
        const double partH = std::max(178.0, 22 + fontsH + 34 + 38);
        Controls::Grid hold;
        hold.Height(partH);
        s.fontPart.VerticalAlignment(VerticalAlignment::Top);
        hold.Children().Append(s.fontPart);
        BuildPicker(partH);
        hold.Children().Append(s.picker);
        body.Children().Append(hold);
        h += partH;
    } else if (i == 4) {
        // each in its own language, two beside each other
        s.langs.clear();
        Controls::Grid g;
        for (int c = 0; c < 2; c++) {
            Controls::ColumnDefinition cd;
            cd.Width(GridLengthHelper::FromValueAndType(1, GridUnitType::Star));
            g.ColumnDefinitions().Append(cd);
        }
        for (int n = 0; n <= kLangCount; n++) {
            auto o = MakeOption(n ? kLangs[n - 1].code : L"", n ? kLangs[n - 1].name : Tr(L"Same as Windows"), kFontH, false, [](std::wstring k) { PickLanguage(k); });
            if (n) o.text.Language(kLangs[n - 1].tag);
            o.box.VerticalAlignment(VerticalAlignment::Top);
            o.box.Margin(Thickness{0, (double)(n / 2) * kFontH, 0, 0});
            Controls::Grid::SetColumn(o.box, n % 2);
            g.Children().Append(o.box);
            s.langs.push_back(o);
        }
        g.Height((kLangCount + 2) / 2 * kFontH);
        body.Children().Append(g);
        h += (kLangCount + 2) / 2 * kFontH;
    } else if (i == 2) {
        s.dual = {};
        for (auto* v : {&s.ghelper, &s.helper, &s.dual}) {
            bool gh = v == &s.ghelper, dual = v == &s.dual;
            if (dual && (g_dev.dual.empty() || DualBoth())) continue;
            Controls::Grid row;
            row.Height(kSwitchH);
            v->light = Shapes::Ellipse();
            v->light.Width(8);
            v->light.Height(8);
            v->light.HorizontalAlignment(HorizontalAlignment::Left);
            v->light.VerticalAlignment(VerticalAlignment::Center);
            v->light.Margin(Thickness{14, 0, 0, 0});
            Controls::StackPanel txt;
            txt.VerticalAlignment(VerticalAlignment::Center);
            txt.Margin(Thickness{32, 0, dual ? 90.0 : 76.0, 0});
            auto t = MenuText(13, 600, cTextOff);
            t.Text(dual ? Tr(L"Dual boot") : gh ? L"G-Helper" : L"GPU Orbit Helper");
            v->desc = MenuText(11, 400, cSubOff);
            txt.Children().Append(t);
            txt.Children().Append(v->desc);
            auto [btn, act] = MakeAction(L"", [gh, dual] {
                if (dual) { OpenSetup(L"--page dual"); return; }
                if (gh && !g_connected) return;
                if (!gh) DoAction(L"helper");
                else if (g_w->issues.find(L"install") != std::wstring::npos) DoAction(L"install");
                else { AllowSetForegroundWindow(ASFW_ANY); DoAction(L"ghelper"); }
                if (gh) CloseMenu();
            });
            v->btn = btn;
            v->act = act;
            btn.Height(26);
            btn.Width(dual ? 72 : 58);                 // "Einrichten", "Configurar"
            btn.CornerRadius(CornerRadius{13, 13, 13, 13});
            btn.HorizontalAlignment(HorizontalAlignment::Right);
            btn.VerticalAlignment(VerticalAlignment::Center);
            btn.Margin(Thickness{0, 0, 8, 0});
            row.Children().Append(v->light);
            row.Children().Append(txt);
            row.Children().Append(btn);
            body.Children().Append(row);
            h += kSwitchH;
        }
    } else if (i == 3) {
        s.features.clear();
        Controls::Grid g;
        for (int c = 0; c < 2; c++) {
            Controls::ColumnDefinition cd;
            cd.Width(GridLengthHelper::FromValueAndType(1, GridUnitType::Star));
            g.ColumnDefinitions().Append(cd);
        }
        int n = 0;
        for (auto& f : Features()) {
            FeatureUi u;
            Controls::Grid cell;
            cell.Height(kFeatH);
            cell.VerticalAlignment(VerticalAlignment::Top);
            cell.Margin(Thickness{0, (n / 2) * kFeatH, 0, 0});
            u.mark = MenuText(11, 400, cSubOff);
            u.mark.FontFamily(Media::FontFamily(kIconFont));
            u.mark.VerticalAlignment(VerticalAlignment::Center);
            u.mark.HorizontalAlignment(HorizontalAlignment::Left);
            u.mark.Margin(Thickness{12, 0, 0, 0});
            Controls::StackPanel txt;
            txt.VerticalAlignment(VerticalAlignment::Center);
            txt.Margin(Thickness{32, 0, 2, 0});
            auto t = MenuText(12, 600, cTextOff);
            t.Text(f.name);
            u.how = MenuText(11, 400, cSubOff);
            txt.Children().Append(t);
            txt.Children().Append(u.how);
            cell.Children().Append(u.mark);
            cell.Children().Append(txt);
            Controls::Grid::SetColumn(cell, n % 2);
            g.Children().Append(cell);
            s.features.push_back(u);
            n++;
        }
        g.Height((n + 1) / 2 * kFeatH);
        body.Children().Append(g);
        h += (n + 1) / 2 * kFeatH;
    }
    {
        for (auto& [k, n] : Switches(i)) {
            SwitchUi w;
            w.key = k;
            w.section = i;
            Controls::Grid row;
            row.Height(kSwitchH);
            row.Background(Brush(Color{0, 0, 0, 0}));
            Controls::StackPanel txt;
            txt.VerticalAlignment(VerticalAlignment::Center);
            txt.Margin(Thickness{14, 0, 60, 0});
            auto t = MenuText(13, 600, cTextOff);
            t.Text(Tr(n));
            auto line = MakeLine(s.row[i].lines, 11, 400, cSubOff);
            w.desc = line->text;
            if (ServiceText(k).empty()) line->box.Visibility(Visibility::Collapsed);
            txt.Children().Append(t);
            txt.Children().Append(line->box);
            row.Children().Append(txt);
            AddTrack(w, row, 10);
            row.Tapped([k = k](auto&&, Input::TappedRoutedEventArgs const& e) { e.Handled(true); if (g_menu && g_menu->set.on) ToggleService(k); });
            body.Children().Append(row);
            w.row = row;
            w.on = !ServiceOn(k);
            SetSwitch(w, ServiceOn(k), false);
            s.switches.push_back(w);
            h += kSwitchH;
        }
    }
    if (i == 1) h += FillPosition();
    for (auto* list : {&s.fonts, &s.weights, &s.langs, &s.same}) for (auto& o : *list) if (!o.set) { o.set = true; SetOption(o, false, false); }
    s.row[i].h = h + 8;                                // 4 px above and below
    body.Height(h - 8);
}

static void RefreshSettings() {
    if (!g_menu || !g_w || !g_menu->set.shown) return;
    auto& s = g_menu->set;
    for (int i = 0; i < 5; i++) FillSection(i);
    for (auto& o : s.fonts) SetOption(o, o.key == g_fontFamily, true);
    for (auto& o : s.weights) SetOption(o, o.key == std::to_wstring(g_fontWeight), true);
    for (auto& o : s.langs) SetOption(o, o.key == g_langPick, true);
    RefreshColors();
    s.chipText.Text(kLangs[g_lang].name);
    s.chipText.Language(kLangs[g_lang].tag);
    for (auto& w : s.switches) {
        bool is = ServiceOn(w.key);
        SetSwitch(w, is, true);
        w.desc.Text(ServiceText(w.key));
        w.desc.Foreground(Brush(w.key == L"queueUltimate" && s.sure ? cBurnt : cSubOff));
        w.row.Opacity(g_connected || w.key == L"smart" ? 1 : 0.38);
    }
    std::wstring weight;
    for (auto& [n, name] : kWeights) if (n == g_fontWeight) weight = std::wstring(L" \u00B7 ") + Tr(n == 600 ? L"Semibold" : name);
    auto sub = [&](int i, const std::wstring& t, bool bad = false) { s.row[i].sub.Text(t); s.row[i].sub.Foreground(Brush(bad ? cFail : cSubOff)); };
    sub(0, s.note.empty() ? g_fontFamily + weight : Tr(s.note), !s.note.empty());
    sub(1, RefreshPosition());
    s.importBtn.Opacity(g_connected && !g_dev.sim ? 1 : 0.38);
    s.pickBtn.Opacity(g_connected ? 1 : 0.38);
    // the two programs behind the widget
    bool missing = g_w->issues.find(L"install") != std::wstring::npos, stopped = g_w->issues.find(L"ghelper") != std::wstring::npos;
    auto show = [](ServiceUi& v, int how, const std::wstring& desc, const wchar_t* act) {       // how: 1 fine, 0 not, -1 can't tell
        v.light.Fill(Brush(how > 0 ? cSilent : how == 0 ? cFail : cSubOff));
        v.desc.Text(desc);
        v.act.Text(act);
        v.btn.Visibility(*act ? Visibility::Visible : Visibility::Collapsed);
    };
    auto running = [](const std::wstring& v) { return Tr(std::wstring(Tr(L"Running"))) + (v.empty() ? L"" : L" \u00B7 " + v); };
    if (!g_connected) show(s.ghelper, -1, Tr(L"Can\u2019t tell without the helper"), L"");
    else if (missing) show(s.ghelper, 0, Tr(L"Not installed"), Tr(L"Get"));
    else if (stopped) show(s.ghelper, 0, Tr(L"Not running"), Tr(L"Start"));
    else show(s.ghelper, 1, running(g_dev.ghelper), Tr(L"Open"));
    if (g_connected) show(s.helper, 1, g_dev.sim ? std::wstring(Tr(L"Running \u00B7 simulating")) : running(g_dev.helper), L"");
    else show(s.helper, 0, Tr(L"Stopped"), Tr(L"Start"));
    if (s.dual.btn) {
        const std::wstring& d = g_dev.dual;
        show(s.dual, -1, Tr(d == L"next" ? L"Install Orbit on Linux next" : d == L"begun" ? L"Begun on Linux: finish it here" : L"Not set up"), Tr(d == L"next" ? L"Open" : L"Set up"));
        s.dual.btn.Opacity(SetupHere() ? 1 : 0.38);
    }
    s.remove.Opacity(SetupHere() ? 1 : 0.38);
    if (!g_connected) sub(2, Tr(L"The helper has stopped"), true);
    else if (missing || stopped) sub(2, missing ? Tr(L"G-Helper isn\u2019t installed") : Tr(L"G-Helper isn\u2019t running"), true);
    else sub(2, Tr(L"All running"));
    auto feats = Features();
    int has = 0;
    for (size_t i = 0; i < feats.size() && i < s.features.size(); i++) {
        auto& f = feats[i];
        has += f.has > 0;
        s.features[i].mark.Text(f.has > 0 ? L"\xE73E" : f.has == 0 ? L"\xE711" : L"\xE9CE");      // tick | cross | question mark
        s.features[i].mark.Foreground(Brush(f.has > 0 ? cSilent : cSubOff));
        s.features[i].how.Text(f.how);
    }
    sub(3, TrF(L"{0} of {1} on this laptop", std::to_wstring(has), std::to_wstring(feats.size())));
    auto or_ = [](const std::wstring& v) { return v.empty() ? std::wstring(L"\u2013") : v; };
    const std::wstring lines[4] = {WidgetName(WH_MOD_VERSION), or_(g_dev.helper), or_(g_dev.model), or_(g_dev.windows)};
    for (int i = 0; i < 4; i++) s.value[i].Text(lines[i]);
    s.laptop.Text(g_dev.sim ? Tr(L"Simulated") : Tr(L"Laptop"));
    s.copy.Opacity(g_connected ? 1 : 0.38);
    EnsureMenuTick();
}

static void PlaceSettings(MenuUi& m) {
    auto& s = m.set;
    double body = 0;
    for (auto& r : s.row) {
        double h = r.e.value * r.h;
        r.wrap.Height(h);
        r.clip.Rect(wf::Rect{0, 0, (float)kInnerW, (float)std::max(0.0, h - 8)});
        r.wrap.Opacity(r.e.value);
        r.wrap.IsHitTestVisible(r.e.value > 0.99);
        if (r.turn) r.turn.Angle(180 * r.e.value);
        body += h;
    }
    if (s.picker) {
        const double e = s.pickE.value;
        s.fontPart.Opacity(1 - e);
        s.picker.Opacity(e);
        s.fontPart.IsHitTestVisible(!s.picking);
        s.picker.IsHitTestVisible(s.picking);
        s.picker.Visibility(e > 0 || s.picking ? Visibility::Visible : Visibility::Collapsed);
    }
    double h = std::max(CardH(m) * m.fit.value, kPadTop + 4 * (kHeadH + 8) + body + 4 + kSetInfoH + kCardPad), top = TopOf(m, h);
    Controls::Canvas::SetTop(s.plate, top);
    s.plate.Height(h);
    Controls::Canvas::SetTop(s.caption, top + 14);
    Controls::Canvas::SetTop(s.chip, top + 9);
    Controls::Canvas::SetTop(s.rows, top + kPadTop);
    Controls::Canvas::SetTop(s.info, top + h - kCardPad - kSetInfoH);
    Controls::Canvas::SetTop(s.gear, CardTop(m) - 10);
}

static void OpenSection(int i) {
    auto& s = g_menu->set;
    s.sure = false;
    s.note.clear();
    SetPicking(false);
    s.open = s.open == i ? -1 : i;
    for (int k = 0; k < 5; k++) s.row[k].e.Set(k == s.open ? 1 : 0, 260, InOutCubic);
    RefreshSettings();
    EnsureMenuTick();
}

static void SetSettings(bool on) {
    if (!g_menu || g_menu->set.on == on) return;
    auto& m = *g_menu;
    auto& s = m.set;
    if (on) {
        SetEditing(false);
        LeaveLimitSlider();
    }
    s.on = s.shown = true;
    s.sure = false;
    SetPicking(false);
    if (on) RefreshSettings();
    s.on = on;
    s.gearGlyph.Text(on ? L"\xE711" : L"\xE713");      // cross | gear
    s.gearGlyph.Foreground(Brush(on ? cTextOn : cTextOff));
    AnimateColor(s.gearBg, on ? cTileOn : cTileOff, 200);
    PlaceSlots(m);
    SlideSide(m, s.group, s.xf, on, [] {
        if (!g_menu || g_menu->set.on) return;
        auto& s = g_menu->set;
        s.shown = false;
        s.group.Visibility(Visibility::Collapsed);
        s.open = -1;
        for (auto& r : s.row) r.e.Jump(0);
    });
}

// the helper's answer to "font pick" and "font import": use it, and show it where it was asked for
static void FontAnswer(const JVal& m) {
    std::wstring family = m[L"family"].str(), error = m[L"error"].str();
    if (!family.empty()) {
        AddFont(family, m[L"file"].str());
        g_fontFamily = family;
        SaveChoice(L"font", family, StringSetting(L"labelFont", L"Google Sans Flex"));
        if (int w = (int)m[L"weight"].num(0); w >= 100 && w <= 900) {      // the style picked with it
            g_fontWeight = (uint16_t)w;
            SaveChoice(L"weight", std::to_wstring(w), StringSetting(L"labelFontWeight", L"medium"));
        }
        ApplyFont();
    }
    if (!g_menu || !g_menu->open || g_menu->closing) OpenMenu();
    if (!g_menu) return;
    SetSettings(true);
    if (g_menu->set.open != 0) OpenSection(0);
    g_menu->set.note = error;
    RefreshSettings();
}

// as the menu opens and closes: away, at once
static void ResetSettings(MenuUi& m) {
    auto& s = m.set;
    SetPicking(false);
    s.pickE.Jump(0);
    s.on = s.shown = s.sure = s.stepNav = false;
    s.stepOver = -1;
    s.open = -1;
    for (auto& r : s.row) r.e.Jump(0);
    s.group.Visibility(Visibility::Collapsed);
    s.group.Opacity(0);
    s.gearGlyph.Text(L"\xE713");
    s.gearGlyph.Foreground(Brush(cTextOff));
    AnimateColor(s.gearBg, cTileOff, 1);
}

// the helper's answer to "diagnostics"
static void CopiedDiagnostics(bool ok) {
    if (!g_menu) return;
    auto& s = g_menu->set;
    SetAnimText(s.copyText, ok ? Tr(L"Copied") : Tr(L"Couldn\u2019t copy, try again"));
    if (s.copyTimer) s.copyTimer.Stop();
    s.copyTimer = DispatcherTimer();
    s.copyTimer.Interval(std::chrono::milliseconds(2200));
    s.copyTimer.Tick([](auto&&, auto&&) {
        if (!g_menu || !g_menu->set.copyTimer) return;
        g_menu->set.copyTimer.Stop();
        g_menu->set.copyTimer = nullptr;
        SetAnimText(g_menu->set.copyText, Tr(L"Copy diagnostics"));
    });
    s.copyTimer.Start();
}

static void BuildSettings(MenuUi& m, Controls::Border plate) {
    auto& s = m.set;
    s.group = Controls::Canvas();
    s.xf = Media::TranslateTransform();
    s.group.RenderTransform(s.xf);
    s.group.Opacity(0);
    s.group.Visibility(Visibility::Collapsed);
    s.plate = plate;
    s.group.Children().Append(plate);
    s.caption = MenuText(12, 400, cSubOff);
    Say(s.caption, L"Settings");
    s.caption.Opacity(0.8);
    s.group.Children().Append(s.caption);

    s.rows = Controls::StackPanel();
    s.rows.Width(kInnerW);
    auto dropDown = [&s](SettingRow& r) {
        r.wrap = Controls::Border();
        r.wrap.Height(0);
        r.clip = Media::RectangleGeometry();
        r.wrap.Clip(r.clip);
        Controls::Border card;                         // the drop-down
        card.CornerRadius(CornerRadius{22, 22, 22, 22});
        card.Background(Brush(cTileOff));
        card.VerticalAlignment(VerticalAlignment::Top);
        r.body = Controls::StackPanel();
        card.Child(r.body);
        // in a canvas: as tall as it likes, while the clip uncovers it
        Controls::Canvas free;
        card.Width(kInnerW);
        card.Padding(Thickness{4, 4, 4, 4});
        free.Children().Append(card);
        r.wrap.Child(free);
        s.rows.Children().Append(r.wrap);
    };
    // the language, across from the caption: its list opens right below, above the rows
    s.chip = Controls::Border();
    {
        Controls::Grid hold;                           // as wide as the longest could be, the chip at its right end
        hold.Width(200);
        Controls::Border b;
        b.Height(22);
        b.CornerRadius(CornerRadius{11, 11, 11, 11});
        b.HorizontalAlignment(HorizontalAlignment::Right);
        b.Padding(Thickness{10, 0, 9, 0});
        auto bg = Brush(cTileOff);
        b.Background(bg);
        Controls::StackPanel line;
        line.Orientation(Controls::Orientation::Horizontal);
        auto globe = MenuText(11, 400, cSubOff), chev = MenuText(8, 400, cSubOff);
        for (auto& t : {globe, chev}) { t.FontFamily(Media::FontFamily(kIconFont)); t.VerticalAlignment(VerticalAlignment::Center); }
        globe.Text(L"\xE774");
        chev.Text(L"\xE70D");
        chev.Margin(Thickness{6, 1, 0, 0});
        s.row[4].turn = Media::RotateTransform();
        chev.RenderTransform(s.row[4].turn);
        chev.RenderTransformOrigin(wf::Point{0.5f, 0.5f});
        s.chipText = MenuText(12, 500, cTextOff);
        s.chipText.Margin(Thickness{6, 0, 0, 0});
        s.chipText.VerticalAlignment(VerticalAlignment::Center);
        for (auto& t : {globe, s.chipText, chev}) line.Children().Append(t);
        b.Child(line);
        b.PointerEntered([bg](auto&&, auto&&) { AnimateColor(bg, Rgb(0x35323b), 140); });
        b.PointerExited([bg](auto&&, auto&&) { AnimateColor(bg, cTileOff, 140); });
        b.Tapped([](auto&&, Input::TappedRoutedEventArgs const& e) { e.Handled(true); if (g_menu && g_menu->set.on) OpenSection(4); });
        hold.Children().Append(b);
        s.chip.Child(hold);
    }
    s.group.Children().Append(s.chip);
    dropDown(s.row[4]);

    static const wchar_t* const names[4][2] = {{L"\xE790", L"Appearance"}, {L"\xE7C2", L"Position"}, {L"\xE9F5", L"Services"}, {L"\xE9D5", L"Features"}};
    for (int i = 0; i < 4; i++) {
        auto& r = s.row[i];
        r.head = Controls::Border();
        r.head.Height(kHeadH);
        r.head.Margin(Thickness{0, 0, 0, 8});
        r.head.CornerRadius(CornerRadius{25, 25, 25, 25});
        auto bg = Brush(cTileOff);
        r.head.Background(bg);
        Controls::Grid g;
        auto icon = MenuText(18, 400, cTextOff), title = MenuText(14, 600, cTextOff);
        icon.FontFamily(Media::FontFamily(kIconFont));
        icon.Text(names[i][0]);
        icon.VerticalAlignment(VerticalAlignment::Center);
        icon.HorizontalAlignment(HorizontalAlignment::Left);
        icon.Margin(Thickness{16, 0, 0, 0});
        Say(title, names[i][1]);
        r.subLine = MakeLine(m.scrollers, 12, 400, cSubOff);
        r.sub = r.subLine->text;
        Controls::StackPanel txt;
        txt.VerticalAlignment(VerticalAlignment::Center);
        txt.Margin(Thickness{46, 0, 44, 0});
        txt.Children().Append(title);
        txt.Children().Append(r.subLine->box);
        auto chev = MenuText(12, 400, cSubOff);
        chev.FontFamily(Media::FontFamily(kIconFont));
        chev.Text(L"\xE70D");
        chev.HorizontalAlignment(HorizontalAlignment::Right);
        chev.VerticalAlignment(VerticalAlignment::Center);
        chev.Margin(Thickness{0, 0, 18, 0});
        r.turn = Media::RotateTransform();
        chev.RenderTransform(r.turn);
        chev.RenderTransformOrigin(wf::Point{0.5f, 0.5f});
        for (auto& e : {icon.as<UIElement>(), txt.as<UIElement>(), chev.as<UIElement>()}) g.Children().Append(e);
        r.head.Child(g);
        auto paint = [bg, line = r.subLine](Color c) { AnimateColor(bg, c, 140); SetScrollEdge(*line, c, true, 140); };
        r.head.PointerEntered([paint](auto&&, auto&&) { paint(Rgb(0x35323b)); });
        r.head.PointerExited([paint](auto&&, auto&&) { paint(cTileOff); });
        r.head.Tapped([i](auto&&, Input::TappedRoutedEventArgs const& e) { e.Handled(true); if (g_menu && g_menu->set.on) OpenSection(i); });
        s.rows.Children().Append(r.head);
        dropDown(r);
    }
    s.group.Children().Append(s.rows);

    s.info = Controls::StackPanel();
    s.info.Width(kInnerW);
    static const wchar_t* const labels[4] = {kBuildName, L"Helper", L"Laptop", L"Windows"};
    for (int i = 0; i < 4; i++) {
        Controls::Grid line;
        line.Height(18);
        auto l = MenuText(12, 400, cSubOff);
        Say(l, labels[i]);
        if (i == 2) s.laptop = l;
        l.Opacity(0.7);
        l.Margin(Thickness{8, 0, 0, 0});
        auto value = MakeLine(m.scrollers, 12, 400, cSubOff, cCard);
        s.value[i] = value->text;
        value->box.VerticalAlignment(VerticalAlignment::Top);
        value->box.Margin(Thickness{84, 0, 8, 0});
        line.Children().Append(l);
        line.Children().Append(value->box);
        if (i == 0) {
            line.Background(Brush(Color{0, 0, 0, 0}));     // takes clicks between the letters too
            line.IsDoubleTapEnabled(false);                    // every click on its own
            line.Tapped([](auto&&, Input::TappedRoutedEventArgs const& e) {
                static double first = 0;
                static int n = 0;
                double now = NowMs();
                if (now - first > 3000) { first = now; n = 0; }
                if (++n < 5 || !g_w || AnimScale() == 0) return;
                e.Handled(true);
                n = 0;
                g_w->orrery.Jump(0);
                g_w->orrery.Set(1, 12000, Linear);
                EnsureRendering();
            });
        }
        s.info.Children().Append(line);
    }
    s.copy = Controls::Border();
    s.copy.Height(34);
    s.copy.CornerRadius(CornerRadius{17, 17, 17, 17});
    auto cb = Brush(cTileOff);
    s.copy.Background(cb);
    s.copyText = MakeAnimText(13, 600);
    s.copyText->tb.Foreground(Brush(cTextOff));
    s.copyText->tb.TextTrimming(TextTrimming::CharacterEllipsis);     // it has half the width: long ones get smaller
    s.copyText->tb.Margin(Thickness{10, 0, 10, 0});
    s.copyText->tb.HorizontalAlignment(HorizontalAlignment::Center);
    s.copyText->tb.VerticalAlignment(VerticalAlignment::Center);
    s.copyText->cur = s.copyText->want = Tr(L"Copy diagnostics");
    s.copyText->tb.Text(Tr(L"Copy diagnostics"));
    s.copy.Child(s.copyText->tb);
    s.copy.PointerEntered([cb](auto&&, auto&&) { AnimateColor(cb, Rgb(0x35323b), 140); });
    s.copy.PointerExited([cb](auto&&, auto&&) { AnimateColor(cb, cTileOff, 140); });
    s.copy.Tapped([](auto&&, Input::TappedRoutedEventArgs const& e) { e.Handled(true); if (g_menu && g_menu->set.on && g_connected) SendCommand("diagnostics"); });
    // the setup's Remove page asks, not this
    s.remove = Controls::Border();
    s.remove.Height(34);
    s.remove.CornerRadius(CornerRadius{17, 17, 17, 17});
    auto rb = Brush(cTileOff);
    s.remove.Background(rb);
    auto rt = MenuText(13, 600, cFail);
    Say(rt, L"Remove Orbit");
    rt.Margin(Thickness{10, 0, 10, 0});
    rt.HorizontalAlignment(HorizontalAlignment::Center);
    rt.VerticalAlignment(VerticalAlignment::Center);
    s.remove.Child(rt);
    s.remove.PointerEntered([rb](auto&&, auto&&) { AnimateColor(rb, Rgb(0x35323b), 140); });
    s.remove.PointerExited([rb](auto&&, auto&&) { AnimateColor(rb, cTileOff, 140); });
    s.remove.Tapped([](auto&&, Input::TappedRoutedEventArgs const& e) { e.Handled(true); if (g_menu && g_menu->set.on) OpenSetup(L"--uninstall"); });
    Controls::Grid ends;
    ends.Margin(Thickness{0, 10, 0, 0});
    ends.ColumnSpacing(8);
    for (int c = 0; c < 2; c++) {
        Controls::ColumnDefinition cd;
        cd.Width(GridLengthHelper::FromValueAndType(1, GridUnitType::Star));
        ends.ColumnDefinitions().Append(cd);
        Controls::Grid::SetColumn(c ? s.remove : s.copy, c);
        ends.Children().Append(c ? s.remove : s.copy);
    }
    s.info.Children().Append(ends);
    s.group.Children().Append(s.info);

    // the gear, on the card's top-right corner
    s.gear = Controls::Border();
    SizeRoundButton(s.gear, 26);
    s.gearBg = Brush(cTileOff);
    s.gear.Background(s.gearBg);
    s.gear.BorderBrush(Brush(Color{0x22, 0xff, 0xff, 0xff}));
    s.gear.BorderThickness(Thickness{1, 1, 1, 1});
    s.gearGlyph = MenuText(12, 400, cTextOff);
    s.gearGlyph.FontFamily(Media::FontFamily(kIconFont));
    s.gearGlyph.Text(L"\xE713");
    s.gearGlyph.HorizontalAlignment(HorizontalAlignment::Center);
    s.gearGlyph.VerticalAlignment(VerticalAlignment::Center);
    s.gear.Child(s.gearGlyph);
    s.gear.PointerEntered([](auto&&, auto&&) { if (g_menu && !g_menu->set.on) AnimateColor(g_menu->set.gearBg, Rgb(0x3a3740), 140); });
    s.gear.PointerExited([](auto&&, auto&&) { if (g_menu && !g_menu->set.on) AnimateColor(g_menu->set.gearBg, cTileOff, 140); });
    s.gear.Tapped([](auto&&, Input::TappedRoutedEventArgs const& e) { e.Handled(true); if (g_menu) SetSettings(!g_menu->set.on); });
    Controls::Canvas::SetZIndex(s.gear, 60);
}


// ---- Pending actions ----
// Tux, after the text it ends; comes and goes with it (150 ms out, 170 ms in). The setup has the same outline (Dual.cs).
static Controls::Canvas MakeTux(double high) {
    Controls::Canvas c;
    double k = high / 120;
    c.Width(100 * k);
    c.Height(high);
    c.IsHitTestVisible(false);
    for (auto d : {L"F0 M50,2 C35,2 29,13 29,27 C29,39 25,45 19,56 C12,69 10,80 13,91 C15,99 22,104 31,104 L69,104 C78,104 85,99 87,91 C90,80 88,69 81,56 C75,45 71,39 71,27 C71,13 65,2 50,2 Z M42,17 A4.2,5.2 0 1 1 41.99,17 Z M58,17 A4.2,5.2 0 1 1 57.99,17 Z M50,30 L58,34.5 C55,40 45,40 42,34.5 Z M50,48 C39,48 31,64 31,77 C31,88 39,94 50,94 C61,94 69,88 69,77 C69,64 61,48 50,48 Z",
                   L"M18,109 H43 A5,5 0 0 1 43,119 H18 A5,5 0 0 1 18,109 Z M57,109 H82 A5,5 0 0 1 82,119 H57 A5,5 0 0 1 57,109 Z"}) {
        auto p = winrt::Windows::UI::Xaml::Markup::XamlReader::Load(std::wstring(L"<Path xmlns=\"http://schemas.microsoft.com/winfx/2006/xaml/presentation\" Data=\"") + d + L"\"/>").as<Shapes::Path>();
        p.Fill(Brush(cInk));
        Media::ScaleTransform s;
        s.ScaleX(k);
        s.ScaleY(k);
        p.RenderTransform(s);
        c.Children().Append(p);
    }
    return c;
}
static void SetTux(ActionUi& a, bool on) {
    if (on == a.tuxOn) return;
    a.tuxOn = on;
    if (a.tuxSb) { a.tuxSb.Stop(); a.tuxSb = nullptr; }
    if (!MenuSettled()) { a.tux.Visibility(on ? Visibility::Visible : Visibility::Collapsed); a.tux.Opacity(1); a.tuxY.Y(0); return; }
    a.tuxSb = Anim::Storyboard();
    if (on) {
        a.tux.Opacity(0);
        a.tux.Visibility(Visibility::Visible);
        a.tuxSb.Children().Append(DA(a.tux, L"Opacity", 0, 1, 170, 150, Anim::EasingMode::EaseInOut));
        a.tuxSb.Children().Append(DA(a.tuxY, L"Y", 6, 0, 170, 150, Anim::EasingMode::EaseInOut));
    } else {
        a.tuxSb.Children().Append(DA(a.tux, L"Opacity", 1, 0, 150, 0, Anim::EasingMode::EaseInOut));
        a.tuxSb.Children().Append(DA(a.tuxY, L"Y", 0, -6, 150, 0, Anim::EasingMode::EaseInOut));
    }
    a.tuxSb.Completed([on](auto&&, auto&&) {
        if (!g_menu || !g_menu->action.tuxSb || g_menu->action.tuxOn != on) return;
        auto& a = g_menu->action;
        a.tuxSb.Stop();
        a.tuxSb = nullptr;
        a.tux.Visibility(on ? Visibility::Visible : Visibility::Collapsed);
        a.tux.Opacity(1);
        a.tuxY.Y(0);
    });
    a.tuxSb.Begin();
}

// only the words that change move: shared leading words stay put, the rest goes out up / in from below
static void SetActionText(ActionUi& a, const std::wstring& t) {
    if (t == a.cur) { SetTux(a, a.item.key == L"linux" && !a.asking); return; }
    std::wstring head;
    if (MenuSettled() && a.tail->phase == 0 && !a.line->sb) {      // while it scrolls, all of it changes
        size_t n = 0;                                      // length of the shared leading words
        for (size_t i = 0; i < a.cur.size() && i < t.size() && a.cur[i] == t[i]; i++)
            if (t[i] == L' ') n = i;
        head = t.substr(0, n);
    }
    size_t cut = head.empty() ? 0 : head.size() + 1;
    std::wstring rest = a.cur.size() > cut ? a.cur.substr(cut) : L"";
    if (a.tail->phase == 0) {
        a.head.Text(head);
        a.head.Margin(Thickness{0, 0, head.empty() ? 0.0 : 4.0, 0});   // a trailing space has no width
        a.tail->cur = rest;
        a.tail->tb.Text(rest);
        SetAnimText(a.tail, t.substr(cut));
    } else {
        // still changing from the last one: hand it the whole of the new text after the words already in place
        std::wstring h = a.head.Text().c_str();
        bool fits = h.empty() || t.rfind(h + L" ", 0) == 0;
        if (!fits) { a.head.Text(L""); a.head.Margin(Thickness{0, 0, 0, 0}); }
        SetAnimText(a.tail, fits && !h.empty() ? t.substr(h.size() + 1) : t);
    }
    a.cur = t;
    SetTux(a, a.item.key == L"linux" && !a.asking);
}

static void ArmFlip();
static void SetAsking(bool on) {
    auto& a = g_menu->action;
    if (a.asking == on) return;
    a.asking = on;
    FadeTo(a.chev, on ? 0 : 1, 260);
    FadeTo(a.ask, on ? 1 : 0, 260);
    a.ask.IsHitTestVisible(on);
    if (AnimScale() > 0) {
        Anim::Storyboard sb;
        sb.Children().Append(DA(a.askX, L"X", on ? 12 : 0, on ? 0 : 12, 260, 0, Anim::EasingMode::EaseInOut));
        sb.FillBehavior(Anim::FillBehavior::Stop);
        sb.Begin();
    }
    a.askX.X(on ? 0 : 12);
    a.line->box.Margin(Thickness{40, 0, on ? 68.0 : 34.0, 0});
    SetActionText(a, on ? a.item.ask : a.text);
    ArmFlip();
}

static void PulseWarn(ActionUi& a, double delay);
static void GrowAction(ActionUi& a, double delay) {
    a.e.Jump(0);
    a.turn.Jump(0);
    a.e.Set(1, 360, InOutCubic);
    if (AnimScale() > 0) {
        a.turn.Jump(-360);                              // the glyph turns once as the bar appears
        a.turn.Set(0, 900, InOutCubic);
        a.e.t0 += delay * AnimScale();
        a.turn.t0 += delay * AnimScale();
        PulseWarn(a, delay + 260);
    }
    PlaceSlots(*g_menu);
    EnsureMenuTick();
}

// everything the bar has to say, the most serious first: errors, then a queued mode, then advice
static std::vector<ActionItem> ActionItems() {
    auto& w = *g_w;
    std::vector<ActionItem> v;
    auto has = [](const std::wstring& list, const wchar_t* one) { return (L"," + list + L",").find(L"," + std::wstring(one) + L",") != std::wstring::npos; };
    if (g_connected && g_menu && g_menu->action.ultimate && g_dev.linuxEco && w.mode == L"hybrid" && w.pending != L"ultimate" && w.switching.empty()) {
        std::wstring t = Tr(L"Switch anyway? Eco is still waiting on Linux. Start Linux once first, or its screen may come up wrong.");
        v.push_back({L"ultimate", t, t, L"pending reboot"});
    }
    if (g_connected && g_menu && g_menu->action.install < 0) {
        std::wstring name = w.updates[L"yoursName"].str();
        v.push_back({L"updyours " + w.updates[L"yoursId"].str(), name, TrF(L"Update {0} yourself?", name), L"app update"});
    } else if (g_connected && g_menu && g_menu->action.install) {
        int n = g_menu->action.install;
        v.push_back({L"updrun", TrN(L"1 update", L"{0} updates", n), TrN(L"Install 1 update?", L"Install {0} updates?", n), L"app update"});
    }
    if (!g_connected) {
        // the rest comes from the helper, so none of it is current
        v.push_back({L"helper", Tr(L"GPU Orbit Helper stopped"), Tr(L"Start it?"), L"helper error", true});
    } else {
        if (!w.cooling.empty()) v.push_back({L"cooling", CoolingText(w.cooling), Tr(L"Show how?"), L"cooling fault", true});
        if (has(w.issues, L"ghelper")) v.push_back({L"ghelper", Tr(L"G-Helper isn\u2019t running"), Tr(L"Start it?"), L"G-Helper error", true});
        if (has(w.issues, L"install")) v.push_back({L"install", Tr(L"G-Helper isn\u2019t installed"), Tr(L"Get it?"), L"G-Helper error", true});
        if (has(w.issues, L"hardware")) v.push_back({L"hardware", Tr(L"Can\u2019t read the GPU mode"), Tr(L"Open G-Helper?"), L"GPU mode error", true});
        if (has(w.issues, L"settings")) v.push_back({L"settings", Tr(L"Can\u2019t read G-Helper\u2019s settings"), Tr(L"Open G-Helper?"), L"settings error", true});
        auto stat = [&](const std::wstring& name, const wchar_t* what) {
            v.push_back({L"stats " + name, Tr(what), Tr(L"Try again?"), L"statistic error", true});
        };
        std::wstring faults = w.battery[L"faults"].str();
        if (has(faults, L"battery")) stat(L"battery", Tr(L"Can\u2019t read the battery"));
        if (has(w.issues, L"dgpu")) stat(L"dgpu", Tr(L"Can\u2019t read the dGPU state"));
        if (has(faults, L"health")) stat(L"health", Tr(L"Can\u2019t read battery health"));
        if (has(faults, L"rate")) stat(L"rate", Tr(L"Can\u2019t read charging speed"));
        if (has(faults, L"charger")) stat(L"charger", Tr(L"Can\u2019t read charger type"));
        if (has(faults, L"draw")) stat(L"draw", Tr(L"Can\u2019t read power draw"));
        if (w.updates[L"phase"].str() == L"failed") {
            int n = (int)w.updates[L"failed"].num(1);
            v.push_back({L"updfail", TrN(L"1 app update failed", L"{0} app updates failed", n), Tr(L"Show log?"), L"update error", true});
        }
        if (w.pending.empty() && w.updates[L"reboot"].boolean(false))          // a queued mode's restart does both
            v.push_back({L"updreboot", Tr(L"Reboot to finish updating"), Tr(L"Reboot now?"), L"pending reboot"});
        std::wstring widget = WidgetName(w.updates[L"widget"].str()), wphase = w.updates[L"widgetPhase"].str();
        if (wphase == L"failed")
            v.insert(v.begin() + std::count_if(v.begin(), v.end(), [](const ActionItem& i) { return i.error; }),
                     {L"widgetfail", TrF(L"Orbit {0} failed", widget), Tr(L"Try again?"), L"update error", true});
        if (!w.pending.empty())
            v.push_back({L"reboot", TrF(L"Reboot to switch to {0}", w.optPending ? std::wstring(Tr(L"Optimized")) : ModeName(w.pending)), Tr(L"Reboot now?"), L"pending reboot"});
        if (g_dev.linux && w.pending.empty())          // a queued mode goes first: it is written as Windows restarts
            v.push_back({L"linux", Tr(L"Reboot to install Orbit on"), Tr(L"Reboot now?"), L"pending reboot"});
        if (wphase == L"ready")                        // no reboot: Windhawk swaps the widget in place
            v.push_back({L"widget", TrF(L"Update Orbit to {0}", widget), Tr(L"Update it now?"), L"Orbit update"});
        if (g_dev.sim) v.push_back({L"sim", Tr(L"This laptop is simulated"), Tr(L"Stop it?"), L"simulation"});
    }
    if (w.backup) v.push_back({L"backup", Tr(L"Windows changed the taskbar"), Tr(L"Try again?"), L"taskbar warning"});
    return v;
}

// what the bar flips through: the worst item in full, then "+ 2 statistic errors", one per type. Each keeps
// its own question, so a click always acts on what is showing.
static std::wstring WidgetName(const std::wstring& v);
static bool WidgetBusy(const std::wstring& phase) { return phase == L"download" || phase == L"compile" || phase == L"approve" || phase == L"apply"; }
static std::vector<ActionItem> ActionFrames() {
    // the widget's own update under way has the bar to itself; it only tells, there is nothing to click
    std::wstring wphase = g_w->updates[L"widgetPhase"].str(), wver = WidgetName(g_w->updates[L"widget"].str());
    if (g_connected && WidgetBusy(wphase) && !(g_menu && (g_menu->action.ultimate || g_menu->action.install)))
        return {{L"widgetbusy", TrF(wphase == L"download" ? L"Downloading Orbit {0}" : wphase == L"compile" ? L"Compiling Orbit {0}" : wphase == L"approve" ? L"Approve Orbit {0}" : L"Updating Orbit to {0}", wver), L"", L"Orbit update"}};
    auto items = ActionItems();
    std::vector<ActionItem> v;
    std::vector<int> n;
    for (auto& it : items) {
        if (v.empty()) { v.push_back(it); n.push_back(0); continue; }
        size_t i = 1;
        while (i < v.size() && v[i].type != it.type) i++;
        if (i == v.size()) { v.push_back(it); n.push_back(0); }
        n[i]++;
    }
    for (size_t i = 1; i < v.size(); i++) {
        v[i].text = L"+ " + std::to_wstring(n[i]) + L" " + Tr(v[i].type + (n[i] > 1 ? L"s" : L""));
        if (v[i].type == L"statistic error") v[i].key = L"stats";      // the same frame whichever they are
    }
    return v;
}

static bool IsReboot(const std::wstring& key) { return key == L"reboot" || key == L"updreboot" || key == L"linux"; }
// the reboot glyph (0), the Updates tile's download icon, or the warning triangle
static wchar_t MarkOf(const std::wstring& key) { return IsReboot(key) ? 0 : key == L"widget" || key == L"widgetbusy" || key == L"updrun" || key.starts_with(L"updyours") ? 0xE896 : 0xE7BA; }
static void DoAction(const std::wstring& key) {
    if (IsReboot(key)) SendCommand(key == L"linux" ? "reboot linux" : "reboot");     // the helper reboots only when it knows a reason too
    else if (key == L"widget" || key == L"widgetfail") UpdateWidget();
    else if (key == L"updrun") { AllowSetForegroundWindow(ASFW_ANY); SendCommand("updates run"); }
    else if (key.starts_with(L"updyours ")) { AllowSetForegroundWindow(ASFW_ANY); SendCommand("updates yours " + winrt::to_string(key.substr(9))); }
    else if (key == L"updfail") { AllowSetForegroundWindow(ASFW_ANY); SendCommand("updates log"); }
    else if (key == L"ghelper" || key == L"hardware" || key == L"settings") SendCommand("open");      // starts it if it isn't running
    else if (key == L"install") { AllowSetForegroundWindow(ASFW_ANY); SendCommand("ghelper get"); }
    else if (key == L"cooling") { AllowSetForegroundWindow(ASFW_ANY); SendCommand("cooling help"); }
    else if (key == L"sim") SendCommand("sim stop");
    else if (key == L"ultimate") SendCommand("mux ultimate");
    else if (key == L"backup") g_retry = true;
    else if (key.starts_with(L"stats")) SendCommand("stats");
    else if (key == L"helper") {                          // its own logon task, as at sign-in
        WCHAR cmd[] = L"schtasks.exe /run /tn \"GPU Orbit Helper\"";
        WCHAR exe[MAX_PATH];
        GetSystemDirectory(exe, ARRAYSIZE(exe));
        wcscat_s(exe, L"\\schtasks.exe");
        STARTUPINFO si{sizeof(si)};
        PROCESS_INFORMATION pi{};
        if (CreateProcess(exe, cmd, nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) {
            CloseHandle(pi.hThread);
            CloseHandle(pi.hProcess);
        }
    }
}

// the bar's glyph: out and in with the text, only when it changes
static void SetMark(ActionUi& a, wchar_t glyph) {
    auto swap = [](ActionUi& a) {
        a.turnGlyph.Visibility(a.markGlyph ? Visibility::Collapsed : Visibility::Visible);
        a.warn.Visibility(a.markGlyph ? Visibility::Visible : Visibility::Collapsed);
        if (a.markGlyph) a.warn.Text(winrt::hstring(&a.markGlyph, 1));
    };
    bool same = a.markGlyph == glyph;
    a.markGlyph = glyph;
    if (!MenuSettled() || !a.on) {
        if (a.markSb) { a.markSb.Stop(); a.markSb = nullptr; }
        swap(a);
        return;
    }
    if (same || a.markSb) return;                          // on its way: the swap picks up markGlyph
    a.markSb = Anim::Storyboard();
    a.markSb.Children().Append(DA(a.mark, L"Opacity", 1, 0, 150, 0, Anim::EasingMode::EaseInOut));
    a.markSb.Children().Append(DA(a.markY, L"Y", 0, -6, 150, 0, Anim::EasingMode::EaseInOut));
    a.markSb.Completed([swap](auto&&, auto&&) {
        if (!g_menu || !g_menu->action.markSb) return;
        auto& a = g_menu->action;
        swap(a);
        wchar_t shown = a.markGlyph;
        if (!shown) {                                      // the reboot glyph turns once, as when the bar appears
            a.turn.Jump(-360);
            a.turn.Set(0, 900, InOutCubic);
            EnsureMenuTick();
        }
        a.markSb = Anim::Storyboard();
        a.markSb.Children().Append(DA(a.mark, L"Opacity", 0, 1, 170, 0, Anim::EasingMode::EaseInOut));
        a.markSb.Children().Append(DA(a.markY, L"Y", 6, 0, 170, 0, Anim::EasingMode::EaseInOut));
        a.markSb.FillBehavior(Anim::FillBehavior::Stop);
        a.markSb.Completed([shown](auto&&, auto&&) {
            if (!g_menu || !g_menu->action.markSb) return;
            auto& a = g_menu->action;
            a.markSb = nullptr;
            if (a.markGlyph != shown) { wchar_t want = a.markGlyph; a.markGlyph = shown; SetMark(a, want); }
        });
        a.markSb.Begin();
    });
    a.markSb.Begin();
}

// a warning's triangle pulses twice as it comes up (the widget's 1 -> 0.4 -> 1, 280 ms a half)
static void PulseWarn(ActionUi& a, double delay) {
    if (AnimScale() == 0 || MarkOf(a.item.key) != 0xE7BA) return;
    if (a.warnSb) a.warnSb.Stop();
    auto d = DA(a.warn, L"Opacity", 1, 0.4, 280, delay, Anim::EasingMode::EaseInOut);
    d.EasingFunction(Anim::SineEase());
    d.EasingFunction().as<Anim::EasingFunctionBase>().EasingMode(Anim::EasingMode::EaseInOut);
    d.AutoReverse(true);
    d.RepeatBehavior(Anim::RepeatBehaviorHelper::FromCount(2));
    a.warnSb = Anim::Storyboard();
    a.warnSb.Children().Append(d);
    a.warnSb.FillBehavior(Anim::FillBehavior::Stop);
    a.warnSb.Begin();
}

// the bar's colour, and with it the soft edges of a text that scrolls there
static void PaintAction(ActionUi& a, Color to, int ms) {
    AnimateColor(a.bg, to, ms);
    SetScrollEdge(*a.line, to, true, ms);
}
static void ShowFrame(ActionUi& a, const ActionItem& item) {
    bool fresh = item.key != a.item.key;
    a.item = item;
    if (fresh && a.on && MenuSettled()) PulseWarn(a, 260);
    Color base = item.error ? cFail : cBurnt;
    if (base.G != a.base.G) PaintAction(a, base, a.on ? 260 : 1);
    a.base = base;
    bool busy = item.key == L"widgetbusy";
    a.chev.Visibility(busy ? Visibility::Collapsed : Visibility::Visible);
    if (busy && !a.pulse && AnimScale() > 0) {
        a.pulse = MakePulse(a.txt);
        a.pulse.Begin();
    } else if (!busy && a.pulse) {
        a.pulse.Stop();
        a.pulse = nullptr;
        a.txt.Opacity(1);
    }
    a.text = item.text;
    SetMark(a, MarkOf(item.key));
    if (!a.asking) SetActionText(a, a.text);
}

// which frame is showing (0: the worst one)
static size_t FrameAt(const ActionUi& a) {
    for (size_t i = 0; i < a.frames.size(); i++) if (a.frames[i].key == a.item.key) return i;
    return 0;
}

// the next flip: 4 s on the worst one, 2.6 s on each count. Runs only while the menu is open, and waits while the
// bar asks or has the pointer on it.
static void ArmFlip() {
    if (!g_menu) return;
    auto& a = g_menu->action;
    if (a.flip) a.flip.Stop();
    if (!g_menu->open || g_menu->closing || a.frames.size() < 2 || a.asking || a.hover) return;
    if (!a.flip) {
        a.flip = DispatcherTimer();
        a.flip.Tick([](auto&&, auto&&) {
            if (!g_menu || !g_menu->action.flip) return;
            auto& m = *g_menu;
            auto& a = m.action;
            a.flip.Stop();
            if (!m.open || m.closing || a.asking || a.hover || a.frames.size() < 2) return;
            double left = a.line->sb ? a.line->startMs + a.line->onceMs - NowMs() : 0;
            if (left > 0) {                                // a long one first scrolls to its end
                a.flip.Interval(std::chrono::milliseconds((int)left + 20));
                a.flip.Start();
                return;
            }
            if (!m.editing) ShowFrame(a, a.frames[(FrameAt(a) + 1) % a.frames.size()]);
            ArmFlip();
        });
    }
    a.flip.Interval(std::chrono::milliseconds(FrameAt(a) == 0 ? 4000 : 2600));
    a.flip.Start();
}

// what is waiting; called with every state
static void RefreshAction() {
    if (!g_menu || !g_w) return;
    auto& m = *g_menu;
    auto& a = m.action;
    if (a.install && (!g_connected || g_w->updates[L"phase"].str() == L"run" || (a.install < 0 ? g_w->updates[L"yours"].num(0) == 0 : (int)g_w->updates[L"apps"].num(0) != a.install))) {
        a.install = 0;                                     // begun elsewhere, or not as many any more
        RefreshUpdates();
    }
    auto frames = ActionFrames();
    bool on = !frames.empty();
    if (on) {
        // stay on the frame showing while it lasts; a new worst one takes over at once
        bool lead = a.frames.empty() || a.frames[0].key != frames[0].key;
        size_t before = a.frames.size();
        std::wstring was = a.item.key;
        size_t at = 0;
        bool still = false;
        for (size_t i = 0; i < frames.size(); i++) if (frames[i].key == was) { if (!lead || a.asking) at = i; still = true; }
        if (a.asking && !still) SetAsking(false);          // never answer a question that changed
        a.frames = std::move(frames);
        ShowFrame(a, a.frames[at]);
        if (a.item.key != was || a.frames.size() != before) ArmFlip();
    } else {
        a.frames.clear();
        if (a.flip) a.flip.Stop();
        if (a.pulse) { a.pulse.Stop(); a.pulse = nullptr; a.txt.Opacity(1); a.item.key = L""; }
    }
    if (on == a.on) return;
    a.on = on;
    if (!on && a.asking) SetAsking(false);
    bool show = m.open && !m.closing && AnimScale() > 0;
    if (on && show) GrowAction(a, 0);
    else if (show) { a.e.Set(0, 360, InOutCubic); EnsureMenuTick(); }
    else a.e.Jump(on ? 1 : 0);
    LayoutMenu(show);
}
// the arrow to Ultimate while Eco waits on Linux: the question comes up at once, in place of what the bar said
static void AskUltimate(bool on) {
    auto& a = g_menu->action;
    if (a.ultimate == on) return;
    if (a.asking) SetAsking(false);
    a.ultimate = on;
    RefreshAction();
    if (on && a.on && a.item.key == L"ultimate") SetAsking(true);
}
// the Updates tile, in the same way: how many apps to install, 0 to drop the question
static void AskInstall(int apps) {
    auto& a = g_menu->action;
    if (a.install == apps) return;
    if (a.ultimate) AskUltimate(false);
    if (a.asking) SetAsking(false);
    a.install = apps;
    RefreshAction();
    RefreshUpdates();
    if (apps && a.on && (a.item.key == L"updrun" || a.item.key.starts_with(L"updyours"))) SetAsking(true);
}
// a new version of the widget is in the bar already: turn it to that one and ask
static void AskWidget() {
    auto& a = g_menu->action;
    if (a.asking) return;
    for (auto& f : a.frames)
        if (f.key == L"widget" || f.key == L"widgetfail") {
            ActionItem item = f;                           // ShowFrame may change the list
            ShowFrame(a, item);
            SetAsking(true);
            return;
        }
}
// the bar's question is answered with no, or left
static void EndAsking() {
    if (g_menu->action.ultimate) AskUltimate(false);
    else if (g_menu->action.install) AskInstall(0);
    else SetAsking(false);
}
static void BuildAction(MenuUi& m) {
    auto& a = m.action;
    a.root = Controls::Grid();
    a.root.Width(kInnerW);
    a.root.Height(32);
    a.bar = Controls::Border();
    a.bar.CornerRadius(CornerRadius{16, 16, 16, 16});
    a.bg = Brush(cBurnt);
    a.bar.Background(a.bg);
    a.root.Children().Append(a.bar);
    a.bar.PointerEntered([](auto&&, auto&&) {
        if (g_menu) { g_menu->action.hover = true; ArmFlip(); }
        if (g_menu && !g_menu->action.asking) PaintAction(g_menu->action, Mix(g_menu->action.base, Color{255, 255, 255, 255}, 0.12), 140);
    });
    a.bar.PointerExited([](auto&&, auto&&) {
        if (!g_menu) return;
        g_menu->action.hover = false;
        ArmFlip();
        PaintAction(g_menu->action, g_menu->action.base, 140);
    });
    a.bar.Tapped([](auto&&, Input::TappedRoutedEventArgs const& e) {
        e.Handled(true);
        if (g_menu && !g_menu->editing && g_menu->action.on && g_menu->action.item.key != L"widgetbusy") SetAsking(true);
    });

    a.mark = Controls::Grid();
    a.mark.HorizontalAlignment(HorizontalAlignment::Left);
    a.mark.IsHitTestVisible(false);
    a.markY = Media::TranslateTransform();
    a.mark.RenderTransform(a.markY);
    a.root.Children().Append(a.mark);
    // the widget's reboot glyph: arc and arrowhead in a 14-unit box, drawn at 18 px
    {
        Controls::Canvas g;
        g.Width(18);
        g.Height(18);
        g.HorizontalAlignment(HorizontalAlignment::Left);
        g.VerticalAlignment(VerticalAlignment::Center);
        g.Margin(Thickness{13, 0, 0, 0});
        g.IsHitTestVisible(false);
        a.rot = Media::RotateTransform();
        a.rot.CenterX(9);
        a.rot.CenterY(9);
        g.RenderTransform(a.rot);
        a.turnGlyph = g;
        const double k = 18.0 / 14;
        auto P = [&](double x, double y) { return wf::Point{(float)(x * k), (float)(y * k)}; };
        auto on = [&](double deg) { double r = deg * kPi / 180; return P(7 + 5 * std::cos(r), 7 + 5 * std::sin(r)); };
        Media::PathFigure arc, head;
        arc.StartPoint(on(-40));
        arc.IsClosed(false);
        arc.IsFilled(false);
        Media::ArcSegment s;
        s.Point(on(250));
        s.Size(wf::Size{(float)(5 * k), (float)(5 * k)});
        s.IsLargeArc(true);
        s.SweepDirection(Media::SweepDirection::Clockwise);
        arc.Segments().Append(s);
        head.StartPoint(P(2.9, 1.4));
        head.IsClosed(false);
        head.IsFilled(false);
        Media::LineSegment l1, l2;
        l1.Point(P(5.3, 2.3));
        l2.Point(P(4.1, 4.6));
        head.Segments().Append(l1);
        head.Segments().Append(l2);
        Media::PathGeometry geo;
        geo.Figures().Append(arc);
        geo.Figures().Append(head);
        Shapes::Path p;
        p.Data(geo);
        p.Stroke(Brush(cInk));
        p.StrokeThickness(1.6 * k);
        p.StrokeStartLineCap(Media::PenLineCap::Round);
        p.StrokeEndLineCap(Media::PenLineCap::Round);
        p.StrokeLineJoin(Media::PenLineJoin::Round);
        g.Children().Append(p);
        a.mark.Children().Append(g);
    }
    a.warn = Controls::TextBlock();
    a.warn.Text(L"\xE7BA");
    a.warn.FontFamily(Media::FontFamily(kIconFont));
    a.warn.FontSize(16);
    a.warn.Foreground(Brush(cInk));
    a.warn.HorizontalAlignment(HorizontalAlignment::Left);
    a.warn.VerticalAlignment(VerticalAlignment::Center);
    a.warn.Margin(Thickness{14, 0, 0, 0});
    a.warn.IsHitTestVisible(false);
    a.warn.Visibility(Visibility::Collapsed);
    a.mark.Children().Append(a.warn);
    Controls::StackPanel txt;
    a.txt = txt;
    txt.Orientation(Controls::Orientation::Horizontal);
    txt.VerticalAlignment(VerticalAlignment::Center);
    txt.IsHitTestVisible(false);
    a.head = MenuText(13, 600, cInk);
    a.tail = MakeAnimText(13, 600);
    txt.Children().Append(a.head);
    txt.Children().Append(a.tail->tb);
    a.tux = MakeTux(20);
    a.tux.Margin(Thickness{7, 0, 0, 0});
    a.tux.VerticalAlignment(VerticalAlignment::Center);
    a.tux.Visibility(Visibility::Collapsed);
    a.tuxY = Media::TranslateTransform();
    a.tux.RenderTransform(a.tuxY);
    txt.Children().Append(a.tux);
    Controls::Grid hold;
    hold.Height(28);                       // the soft edges reach 2 px past it, up to the bar's own edge
    hold.Children().Append(txt);
    a.line = MakeScroller(13, 600, cInk, hold);
    a.line->full = 13;
    a.line->size = [h = a.head, t = a.tail->tb](double v) { h.FontSize(v); t.FontSize(v); };
    a.line->box.Height(28);
    a.line->box.VerticalAlignment(VerticalAlignment::Center);
    a.line->box.Margin(Thickness{40, 0, 34, 0});
    SetScrollEdge(*a.line, a.base);
    std::weak_ptr<Scroller> weak = a.line;
    std::weak_ptr<AnimText> tail = a.tail;
    hold.SizeChanged([weak, tail](auto&&, auto&&) {
        auto t = tail.lock();
        if (auto s = weak.lock(); s && t && t->phase != 1) RefreshScroll(*s);      // not while the old text is on its way out
    });
    a.root.Children().Append(a.line->box);
    a.chev = Controls::TextBlock();
    a.chev.Text(L"\xE76C");
    a.chev.FontFamily(Media::FontFamily(kIconFont));
    a.chev.FontSize(11);
    a.chev.Foreground(Brush(cInk));
    a.chev.HorizontalAlignment(HorizontalAlignment::Right);
    a.chev.VerticalAlignment(VerticalAlignment::Center);
    a.chev.Margin(Thickness{0, 0, 14, 0});
    a.chev.IsHitTestVisible(false);
    a.root.Children().Append(a.chev);
    // cross (back) and tick (restart), in the chevron's place while asking
    a.ask = Controls::StackPanel();
    a.ask.Orientation(Controls::Orientation::Horizontal);
    a.ask.Spacing(4);
    a.ask.HorizontalAlignment(HorizontalAlignment::Right);
    a.ask.VerticalAlignment(VerticalAlignment::Center);
    a.ask.Margin(Thickness{0, 0, 3, 0});
    a.ask.Opacity(0);
    a.ask.IsHitTestVisible(false);
    a.askX = Media::TranslateTransform();
    a.askX.X(12);
    a.ask.RenderTransform(a.askX);
    auto button = [&](bool tick, std::function<void()> tap) {
        Controls::Border b;
        SizeRoundButton(b, 26);
        auto bg = Brush(Color{0x1F, 0, 0, 0});
        b.Background(bg);
        Media::PathGeometry geo;
        geo.Figures().Append(tick ? BatPoly({{8.2, 13.6}, {11.4, 16.8}, {18, 9.6}}, 1, false) : BatPoly({{8.8, 8.8}, {17.2, 17.2}}, 1, false));
        if (!tick) geo.Figures().Append(BatPoly({{17.2, 8.8}, {8.8, 17.2}}, 1, false));
        Shapes::Path p;
        p.Data(geo);
        p.Stroke(Brush(cInk));
        p.StrokeThickness(1.8);
        p.StrokeStartLineCap(Media::PenLineCap::Round);
        p.StrokeEndLineCap(Media::PenLineCap::Round);
        p.StrokeLineJoin(Media::PenLineJoin::Round);
        p.IsHitTestVisible(false);
        b.Child(p);
        b.PointerEntered([bg](auto&&, auto&&) { AnimateColor(bg, Color{0x38, 0, 0, 0}, 140); });
        b.PointerExited([bg](auto&&, auto&&) { AnimateColor(bg, Color{0x1F, 0, 0, 0}, 140); });
        b.Tapped([tap](auto&&, Input::TappedRoutedEventArgs const& e) {
            e.Handled(true);
            // only while it asks: a hidden button never does anything
            if (g_menu && g_menu->action.asking && !g_menu->editing) tap();
        });
        a.ask.Children().Append(b);
    };
    button(false, [] { EndAsking(); });
    button(true, [] {
        std::wstring key = g_menu->action.item.key;
        EndAsking();
        if (key != L"widget" && key != L"widgetfail" && key != L"ultimate" && key != L"updrun") CloseMenu();        // stays open to show how that one gets on
        DoAction(key);
    });
    a.root.Children().Append(a.ask);
}

// ---- "Add your own" ----
// A pill at the foot of the pad that grows into a form of two pages: what the button is like, then its script. What is chosen
// is in g_add; RefreshAdd draws it. The script itself is picked, read, kept and run by the helper.
static const wchar_t* const kScriptIcons[] = {L"E756", L"E8BB", L"E774", L"E945", L"E768", L"E895", L"E74D", L"E8B7", L"E7FC", L"E714", L"E8D6", L"E767", L"E7E8", L"E701", L"E702", L"E7F4"};
static const wchar_t* const kScriptColors[] = {L"", L"none", L"d0bcff", L"f2f4f7", L"f5d361", L"b5dc5a", L"5fdcec", L"ff5c60"};      // "": the scheme's; none: grey
static constexpr double kFormW = kInnerW - 2 * kFormPad;
static const Color cField = cCard, cBtn = Rgb(0x3a3740), cBtnOver = Rgb(0x4c4854);

static std::wstring GlyphOf(const std::wstring& hex) { return std::wstring(1, (wchar_t)wcstol(hex.c_str(), nullptr, 16)); }
static Color HexColor(const std::wstring& hex) { return Rgb((uint32_t)wcstoul(hex.c_str(), nullptr, 16)); }
static std::string Utf8(const std::wstring& w) {
    int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), nullptr, 0, nullptr, nullptr);
    std::string s(n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), s.data(), n, nullptr, nullptr);
    return s;
}
// a light colour for each point of the strip (0..1), and back (-1: not one of them)
static Color Pastel(double at) {
    auto ch = [&](double n) {
        double k = std::fmod(n + at * 12, 12.0), l = 0.77, a = 0.85 * (1 - l);
        return (uint32_t)std::lround(255 * (l - a * std::clamp(std::min(k - 3, 9 - k), -1.0, 1.0)));
    };
    return Rgb(ch(0) << 16 | ch(8) << 8 | ch(4));
}
static double PastelAt(Color c) {
    double best = 1e9, at = -1;
    for (int i = 0; i < 240; i++) {
        Color p = Pastel(i / 240.0);
        double d = std::abs(p.R - c.R) + std::abs(p.G - c.G) + std::abs(p.B - c.B);
        if (d < best) { best = d; at = i / 240.0; }
    }
    return best <= 6 ? at : -1;
}

// an icon is a sign of the icon font (4 hex digits) or one the user brought
static bool OwnIcon(const std::wstring& icon) { return icon.size() == 9 && icon[0] == L'i'; }
static void SetIcon(Controls::TextBlock const& glyph, Controls::Image const& pic, const std::wstring& icon, Color ink) {
    auto* own = OwnIcon(icon) ? IconOf(icon) : nullptr;
    const std::wstring sign = own ? L"" : GlyphOf(OwnIcon(icon) ? L"E756" : icon);
    if (std::wstring_view(glyph.Text()) != sign) glyph.Text(sign);
    glyph.Foreground(Brush(ink));
    pic.Visibility(own ? Visibility::Visible : Visibility::Collapsed);
    if (!own) { pic.Source(nullptr); return; }
    wchar_t key[24];
    swprintf(key, 24, L"%ls %02x%02x%02x", icon.c_str(), own->tint ? ink.R : 0, own->tint ? ink.G : 0, own->tint ? ink.B : 0);
    auto& b = g_menu->pics.try_emplace(key, nullptr).first->second;
    if (!b) {
        b = Media::Imaging::WriteableBitmap(kIconSide, kIconSide);
        uint8_t* to = b.PixelBuffer().data();
        for (int i = 0; i < kIconSide * kIconSide; i++) {
            if (!own->tint) { memcpy(to + i * 4, own->px.data() + i * 4, 4); continue; }
            const int a = own->px[i];
            to[i * 4] = (uint8_t)(ink.B * a / 255); to[i * 4 + 1] = (uint8_t)(ink.G * a / 255); to[i * 4 + 2] = (uint8_t)(ink.R * a / 255); to[i * 4 + 3] = (uint8_t)a;
        }
        b.Invalidate();
    }
    pic.Source(b);
}
static Controls::Image MakePic(double size) {
    Controls::Image p;
    p.Width(size);
    p.Height(size);
    p.VerticalAlignment(VerticalAlignment::Center);
    p.IsHitTestVisible(false);
    p.Visibility(Visibility::Collapsed);
    return p;
}

static void RefreshAdd(bool animate);
static int IconRows() { return 2 + (g_iconsKnown ? (int)g_icons.size() / 8 + 1 : 0); }       // the built-in ones; the user's and the plus
static double LookH() { return 10 + IconRows() * 38 + 46 + 24; }
static constexpr double kFormEnds = 2 * kFormPad + 28 + 10 + 44 + 8 + 40;        // the first page without its middle: name above, buttons below
// the form's height as it will be, whatever is still moving
static double AddHeight(MenuUi& m) {
    if (!FormOpen()) return 32;
    auto& a = m.add;
    const double room = FormRoom(m);
    a.midIn.Measure(wf::Size{(float)kFormW, INFINITY});
    a.base[0] = kFormEnds + a.midIn.DesiredSize().Height - a.lookBox.Height();
    a.read.MaxHeight(190);
    a.page[1].Measure(wf::Size{(float)kInnerW, INFINITY});
    a.base[1] = a.page[1].DesiredSize().Height;
    if (a.base[1] > room) {                            // the script is what gives way
        a.read.MaxHeight(std::max(36.0, a.read.DesiredSize().Height - (a.base[1] - room)));
        a.page[1].Measure(wf::Size{(float)kInnerW, INFINITY});
        a.base[1] = a.page[1].DesiredSize().Height;
    }
    return std::min(room, a.base[g_add.step] + (g_add.step == 0 && g_add.look ? LookH() : 0));
}
// Pill and form for this moment: one box at the pad's foot, with the form standing at the foot of the box while that grows round it
static void PlaceAdd(MenuUi& m, double padTop, double padH) {
    auto& a = m.add;
    if (!a.shown) return;
    // in whole pixels of the screen, as layout rounds them, or what stands still would tremble
    const auto root = m.stage.XamlRoot();
    const double px = root ? root.RasterizationScale() : 1;
    auto whole = [&](double v) { return std::round(v * px) / px; };
    const double e = a.e.value, h = whole(a.h.value), foot = padTop + padH - kCardPad, look = whole(a.lookE.value * LookH());
    const double away = std::clamp(1 - e / 0.45, 0.0, 1.0), in = std::clamp((e - 0.4) / 0.6, 0.0, 1.0);
    Controls::Canvas::SetTop(a.pill, foot - 32);
    a.pill.Opacity(away);
    a.lookBox.Height(look);
    a.lookBox.Opacity(a.lookE.value);
    a.lookClip.Rect(wf::Rect{0, 0, (float)kInnerW, (float)look});
    const double r = 16 + 6 * e, mid = std::min(a.base[0] - kFormEnds + look, FormRoom(m) - kFormEnds);
    for (auto& b : {a.box, a.edge}) {
        Controls::Canvas::SetTop(b, foot - h);
        b.Height(h);
        b.CornerRadius(CornerRadius{r, r, r, r});
    }
    a.line.Color(Color{(BYTE)std::lround(255 * 0.14 * e), 255, 255, 255});
    a.clip.Rect(wf::Rect{0, 0, (float)kInnerW, (float)h});
    a.mid.Height(std::max(0.0, mid));
    a.pages.Opacity(in);
    a.shift.X(a.x.value);
    const double turn = std::clamp(-a.x.value / kInnerW, 0.0, 1.0);
    for (int i = 0; i < 2; i++) {
        Controls::Canvas::SetTop(a.page[i], h - (i ? a.base[1] : kFormEnds + std::max(0.0, mid)));
        a.page[i].Opacity(std::clamp(1 - 1.7 * (i ? 1 - turn : turn), 0.0, 1.0));
    }
}
static void AddFocus() {
    if (!g_menu) return;
    if (g_add.open && g_add.step == 0 && g_add.phase.empty()) g_menu->add.name.Focus(FocusState::Programmatic);
    else g_menu->host.Focus(FocusState::Programmatic);
}
static void AddOpen(const std::wstring& id) {
    if (!g_menu || !g_connected || !g_scriptsMost || g_add.phase == L"approve") return;
    g_add = {};
    if (!id.empty()) {
        auto* s = ScriptOf(L"s:" + id);
        if (!s) return;
        g_add.id = id; g_add.name = s->name; g_add.icon = s->icon; g_add.color = s->color; g_add.admin = s->admin; g_add.ask = s->ask;
        SendCommand("script load " + Utf8(id));
    } else if ((int)g_scripts.size() >= g_scriptsMost) return;
    g_add.open = true;
    g_menu->trash.clear();
    RefreshAdd(true);
    g_menu->add.name.SelectionStart((int)g_add.name.size());
    AddFocus();
}
static void AddClose() {
    g_add = {};
    RefreshAdd(true);
    AddFocus();
}
static void AddStep(int n) {
    if (!g_add.open || !g_add.phase.empty() || n == g_add.step) return;
    g_add.step = n;
    g_add.look = g_add.sure = false;
    g_add.iconError.clear();
    RefreshAdd(true);
    AddFocus();
}
static void AddBrowse(bool icon = false) {
    if (!g_connected || !g_add.phase.empty()) return;
    AllowSetForegroundWindow(ASFW_ANY);
    SendCommand(icon ? std::string("script icon") : std::string("script pick ") + (g_add.admin ? "1" : "0"));
    g_add.phase = L"pick";
    CloseMenu();                                   // it comes back with the file (see ScriptAnswer)
}

// the icons: ours, then the user's, then a plus for another
static void FillIcons() {
    auto& a = g_menu->add;
    auto kids = a.iconGrid.Children();
    while (kids.Size() > ARRAYSIZE(kScriptIcons)) kids.RemoveAtEnd();
    a.icons.resize(std::min(a.icons.size(), (size_t)ARRAYSIZE(kScriptIcons)));
    a.iconX = nullptr;
    a.iconGrid.Height(IconRows() * 38);
    auto put = [&](FrameworkElement const& b, int i) {
        b.HorizontalAlignment(HorizontalAlignment::Center);
        b.VerticalAlignment(VerticalAlignment::Top);
        b.Margin(Thickness{0, (i / 8) * 38.0, 0, 0});
        Controls::Grid::SetColumn(b, i % 8);
        kids.Append(b);
    };
    auto cell = [](Color bg) {
        Controls::Border b;
        SizeRoundButton(b, 36);
        b.Background(Brush(bg));
        return b;
    };
    auto sign = [](const wchar_t* g, double size, Color c) {
        Controls::TextBlock t;
        t.Text(g);
        t.FontFamily(Media::FontFamily(kIconFont));
        t.FontSize(size);
        t.Foreground(Brush(c));
        t.HorizontalAlignment(HorizontalAlignment::Center);
        t.VerticalAlignment(VerticalAlignment::Center);
        t.IsHitTestVisible(false);
        return t;
    };
    int i = (int)ARRAYSIZE(kScriptIcons);
    if (i > (int)a.icons.size()) {                     // first time
        for (int n = 0; n < i; n++) {
            std::wstring k = kScriptIcons[n];
            auto b = cell(Alpha(cTileOn, 0));
            b.Child(sign(GlyphOf(k).c_str(), 16, cTextOff));
            b.Tapped([k](auto&&, Input::TappedRoutedEventArgs const& e) { e.Handled(true); g_add.icon = k; g_add.iconError.clear(); RefreshAdd(true); });
            put(b, n);
            a.icons.push_back({k, b});
        }
    }
    if (!g_iconsKnown) return;
    for (auto& icon : g_icons) {
        std::wstring k = icon.id;
        auto b = cell(Alpha(cTileOn, 0));
        Controls::Grid in;
        auto pic = MakePic(20);
        pic.HorizontalAlignment(HorizontalAlignment::Center);
        in.Children().Append(sign(L"", 16, cTextOff));
        in.Children().Append(pic);
        b.Child(in);
        b.Tapped([k](auto&&, Input::TappedRoutedEventArgs const& e) { e.Handled(true); g_add.icon = k; g_add.iconError.clear(); RefreshAdd(true); });
        put(b, i++);
        a.icons.push_back({k, b});
    }
    auto more = cell(cBtn);
    more.Child(sign(L"\xE710", 12, cTextOff));
    more.Tapped([](auto&&, Input::TappedRoutedEventArgs const& e) { e.Handled(true); if (g_menu && FormOpen()) AddBrowse(true); });
    put(more, i);
    // on the picked one, if it is the user's and no button has it: away with it
    a.iconX = cell(cBtnOver);
    SizeRoundButton(a.iconX, 16);
    a.iconX.Child(sign(L"\xE711", 7, cTextOff));
    a.iconX.Visibility(Visibility::Collapsed);
    a.iconX.Tapped([](auto&&, Input::TappedRoutedEventArgs const& e) {
        e.Handled(true);
        if (!g_menu || !FormOpen() || !OwnIcon(g_add.icon)) return;
        SendCommand("script unicon " + Utf8(g_add.icon));
        g_add.icon = L"E756";
        RefreshAdd(true);
    });
    kids.Append(a.iconX);
}
static void TakeIcons(const JVal& m) {
    std::vector<IconPic> v;
    std::wstring ids = m[L"items"].str();
    for (size_t i = 0; i < ids.size(); i += 10) {
        std::wstring id = ids.substr(i, 9);
        const JVal& b = m[L"b"][id.c_str()];
        if (!OwnIcon(id) || b.t != JVal::Obj) continue;
        IconPic p{id, b[L"tint"].boolean(), FromBase64(b[L"px"].str())};
        if (p.px.size() == (size_t)kIconSide * kIconSide * (p.tint ? 1 : 4)) v.push_back(std::move(p));
    }
    g_icons = std::move(v);
    g_iconsKnown = true;
    if (!g_menu || !g_w) return;
    FillIcons();
    RefreshScripts();
    RefreshAdd(MenuSettled());
}

// ---- the trash can: the pill, while one of the user's buttons is dragged or was right-clicked in the pad ----
static bool CanTrash(const std::wstring& key) { auto* s = ScriptOf(key); return s && g_connected && s->phase != L"run"; }
static void RefreshTrash(bool animate) {
    if (!g_menu) return;
    auto& m = *g_menu;
    auto& a = m.add;
    if (!m.trash.empty() && !CanTrash(m.trash)) m.trash.clear();
    const bool on = !FormOpen() && g_add.phase.empty() && (m.trashDrag || !m.trash.empty()), hot = on && (m.trashDrag ? m.trashHot : a.over);
    const Color ink = hot ? cInk : Rgb(0xff8a83);
    a.trashGlyph.Foreground(Brush(ink));
    a.trashText.Foreground(Brush(ink));
    if (on != (a.trash.Visibility() == Visibility::Visible)) {
        a.trash.Visibility(on ? Visibility::Visible : Visibility::Collapsed);
        a.rest.Visibility(on ? Visibility::Collapsed : Visibility::Visible);
        if (animate) { auto e = on ? a.trash : a.rest; const double to = e.Opacity(); e.Opacity(0); FadeTo(e, to, 180); }
    }
    if (g_add.phase.empty() || g_add.phase == L"pick") AnimateColor(a.bg, !on ? (a.over && !g_add.open ? cBtn : cTileOff) : hot ? cFail : Mix(cTileOff, cFail, 0.28), animate ? 140 : 1);
}
static void ArmTrash(const std::wstring& key) {        // for 6 s
    if (!g_menu || (key.empty() && g_menu->trash.empty())) return;
    auto& m = *g_menu;
    if (m.trashTimer) m.trashTimer.Stop();
    m.trash = CanTrash(key) && !FormOpen() ? key : L"";
    if (!m.trash.empty()) {
        if (!m.trashTimer) {
            m.trashTimer = DispatcherTimer();
            m.trashTimer.Interval(std::chrono::seconds(6));
            m.trashTimer.Tick([](auto&&, auto&&) { ArmTrash(L""); });
        }
        m.trashTimer.Start();
    }
    RefreshTrash(true);
    LayoutMenu(true);
}
static void TrashScript(const std::wstring& key) {
    if (!g_menu || !CanTrash(key)) return;
    auto& m = *g_menu;
    if (m.trashTimer) m.trashTimer.Stop();
    m.trash.clear();
    SendCommand("script remove " + Utf8(key.substr(2)));
    for (auto* v : {&m.layout.shown, &m.layout.spare}) v->erase(std::remove(v->begin(), v->end(), key), v->end());
    g_scripts.erase(std::remove_if(g_scripts.begin(), g_scripts.end(), [&](auto& s) { return key.compare(2, 8, s.id) == 0; }), g_scripts.end());
    if (auto* s = FindSlot(key)) if (AnimScale() > 0) { s->going = true; s->lift.Set(-20, 200, InOutCubic); }
    SaveMenuLayout();
    RefreshAdd(true);
}
static void AddSave() {
    if (!g_connected || !g_add.phase.empty() || g_add.file.empty()) return;
    if (g_add.admin) AllowSetForegroundWindow(ASFW_ANY);           // Windows asks
    g_add.error.clear();
    g_add.refused = false;
    SendCommand("script save " + Utf8(g_add.id) + "|" + Utf8(g_add.icon) + "|" + Utf8(g_add.color) + "|" + (g_add.admin ? "1|" : "0|") + (g_add.ask ? "1|" : "0|") + Utf8(g_add.name));
}

// Next, and Add
static void PaintMain(int i, int ms) {
    auto& b = g_menu->mainBg[i];
    const Color c = i == 1 && g_menu->add.saveBadWant ? cFail : cTileOn;
    if (b) AnimateColor(b, g_menu->mainOver[i] ? Mix(c, Color{255, 255, 255, 255}, 0.25) : c, ms);
}
// What Add says. To and from a refusal (red, with a sign that pulses twice) it changes as an action's bar does: out up, in from below.
static void SaveLooks(AddUi& a) {
    a.saveNow = a.saveWant;
    a.saveBad = a.saveBadWant;
    a.saveText.Text(Tr(a.saveNow));
    a.saveText.Foreground(a.saveBad ? Brush(cInk) : g_menu->onInk);
    a.saveWarn.Visibility(a.saveBad ? Visibility::Visible : Visibility::Collapsed);
}
static void SaveRoll() {
    auto& a = g_menu->add;
    if (a.saveRolls || (a.saveNow == a.saveWant && a.saveBad == a.saveBadWant)) return;
    if (AnimScale() == 0 || !(a.saveBad || a.saveBadWant)) { SaveLooks(a); return; }
    a.saveRolls = true;
    const double wait = a.saveBadWant ? 260 : 0;
    Anim::Storyboard out;
    out.Children().Append(DA(a.saveIn, L"Opacity", 1, 0, 150, wait, Anim::EasingMode::EaseIn));
    out.Children().Append(DA(a.saveY, L"Y", 0, -6, 150, wait, Anim::EasingMode::EaseIn));
    out.Completed([](auto&&, auto&&) {
        if (!g_menu) return;
        SaveLooks(g_menu->add);
        auto& a = g_menu->add;
        Anim::Storyboard in;
        in.Children().Append(DA(a.saveIn, L"Opacity", 0, 1, 170, 0, Anim::EasingMode::EaseOut));
        in.Children().Append(DA(a.saveY, L"Y", 6, 0, 170, 0, Anim::EasingMode::EaseOut));
        if (a.saveBad) {
            Anim::DoubleAnimationUsingKeyFrames k;
            for (int i = 0; i < 5; i++) {
                Anim::EasingDoubleKeyFrame f;
                f.KeyTime(Anim::KeyTimeHelper::FromTimeSpan(std::chrono::milliseconds((int)((170 + 280 * i) * AnimScale()))));
                f.Value(i % 2 ? 0.4 : 1);
                Anim::SineEase s;
                s.EasingMode(Anim::EasingMode::EaseInOut);
                f.EasingFunction(s);
                k.KeyFrames().Append(f);
            }
            Anim::Storyboard::SetTarget(k, a.saveWarn);
            Anim::Storyboard::SetTargetProperty(k, L"Opacity");
            in.Children().Append(k);
        }
        in.Completed([](auto&&, auto&&) {
            if (!g_menu) return;
            g_menu->add.saveRolls = false;
            SaveRoll();
        });
        in.Begin();
    });
    out.Begin();
}

static void VerifyWait();
static void RefreshAdd(bool animate) {
    if (!g_menu) return;
    auto& m = *g_menu;
    auto& a = m.add;
    auto show = [](UIElement const& e, bool on) { e.Visibility(on ? Visibility::Visible : Visibility::Collapsed); };
    const bool said = g_add.phase == L"approve" || g_add.phase == L"done", form = FormOpen(), fresh = g_add.id.empty();
    const bool can = g_connected && (g_add.open || (int)g_scripts.size() < g_scriptsMost);
    a.rest.IsHitTestVisible(!g_add.open && can);
    a.pill.IsHitTestVisible(!form);
    a.box.IsHitTestVisible(form);
    a.name.IsTabStop(form);
    // what is on the pill changes at once while the pill itself is away
    const bool soft = animate && a.e.value < 0.5;
    auto fade = [&](UIElement const& e, double to) { if (soft) FadeTo(e, to, 180); else e.Opacity(to); };
    fade(a.rest, said ? 0 : can ? 1 : 0.38);
    if (!said && a.pulse) { a.pulse.Stop(); a.pulse = nullptr; }
    if (said) {
        a.sayGlyph.Text(g_add.phase == L"approve" ? L"\xEA18" : L"\xE73E");      // shield | tick
        a.sayText.Text(Tr(g_add.phase == L"approve" ? L"Approve in Windows" : fresh ? L"Added" : L"Saved"));
        if (g_add.phase == L"approve" && !a.pulse && AnimScale() > 0) { a.say.Opacity(1); a.pulse = MakePulse(a.say); a.pulse.Begin(); }
        if (g_add.phase == L"done" && a.pulse) { a.pulse.Stop(); a.pulse = nullptr; }
    }
    if (!a.pulse) fade(a.say, said ? 1 : 0);
    if (said) AnimateColor(a.bg, g_add.phase == L"approve" ? cBurnt : cSilent, soft ? 200 : 1);
    RefreshTrash(soft);

    if (g_add.open) {
        a.head[0].Text(fresh ? std::wstring(Tr(L"Add your own")) : g_add.name);
        a.head[1].Text(!g_add.name.empty() ? g_add.name : fresh ? std::wstring(Tr(L"Add your own")) : g_add.file);
        a.name.PlaceholderText(Tr(L"Name"));
        if (std::wstring_view(a.name.Text()) != g_add.name) a.name.Text(g_add.name);
        const bool own = g_add.color.empty(), plain = own || g_add.color == L"none";
        const Color c = own ? cTileOn : plain ? cBtn : HexColor(g_add.color);
        SetIcon(a.glyph, a.pic, g_add.icon, own ? cTextOn : plain ? cTextOff : cInk);
        a.roundBg.Color(c);
        a.look.IsHitTestVisible(g_add.look);
        if (a.iconX) a.iconX.Visibility(Visibility::Collapsed);
        for (auto& [k, b] : a.icons) {
            bool on = k == g_add.icon;
            b.Background(Brush(on ? cTileOn : Alpha(cTileOn, 0)));
            const Color ink = on ? cTextOn : cTextOff;
            if (auto t = b.Child().try_as<Controls::TextBlock>()) { t.Foreground(Brush(ink)); continue; }
            auto in = b.Child().as<Controls::Grid>().Children();
            SetIcon(in.GetAt(0).as<Controls::TextBlock>(), in.GetAt(1).as<Controls::Image>(), k, ink);
            if (!on || !a.iconX || std::any_of(g_scripts.begin(), g_scripts.end(), [&](auto& s) { return s.icon == k; })) continue;
            a.iconX.Visibility(Visibility::Visible);
            a.iconX.HorizontalAlignment(HorizontalAlignment::Center);
            a.iconX.VerticalAlignment(VerticalAlignment::Top);
            a.iconX.Margin(Thickness{26, b.Margin().Top - 2, 0, 0});
            Controls::Grid::SetColumn(a.iconX, Controls::Grid::GetColumn(b));
        }
        show(a.iconError, !g_add.iconError.empty());
        a.iconError.Text(Tr(g_add.iconError));
        for (auto& [k, b] : a.colors) b.BorderBrush(Brush(k == g_add.color ? cTextOff : Alpha(cTextOff, 0)));
        double at = plain ? -1 : PastelAt(c);
        for (auto k : kScriptColors) if (g_add.color == k) at = -1;       // that one has its own dot
        a.knob.Opacity(at < 0 ? 0 : 1);
        if (at >= 0) { a.knob.Margin(Thickness{at * (kFormW - 24) + 2, 0, 0, 0}); a.knob.Fill(Brush(c)); }
        SetSwitch(a.admin, g_add.admin, animate);
        SetSwitch(a.ask, g_add.ask, animate);
        auto* now = fresh ? nullptr : ScriptOf(L"s:" + g_add.id);
        bool busy = now && now->phase == L"run";
        show(a.remove, !fresh);
        a.remove.Opacity(busy ? 0.38 : 1);
        a.remove.IsHitTestVisible(!busy);
        a.removeText.Text(Tr(g_add.sure ? L"Confirm?" : L"Remove"));
        a.nextText.Text(Tr(fresh && g_add.file.empty() ? L"Choose a script" : L"Next"));
        const bool have = !g_add.file.empty();
        show(a.drop, !have);
        show(a.fileRow, have);
        show(a.read, have);
        show(a.save, have);
        show(a.full, have && g_add.admin);
        a.types.Text(g_add.admin ? L".ps1  .cmd  .bat" : L".ps1  .cmd  .bat  .exe  .lnk");
        a.file.Text(g_add.file);
        if (std::wstring_view(a.script.Text()) != g_add.text) { a.script.Text(g_add.text); a.read.ChangeView(nullptr, 0.0, nullptr, true); }
        const bool was = a.saveBadWant;
        const wchar_t* usual = fresh ? L"Add" : L"Save";
        a.saveWant = g_add.refused ? L"Authentication failed" : g_add.again ? L"Try again" : usual;
        a.saveBadWant = g_add.refused;
        if (a.saveBadWant && !a.saveBad && !a.saveRolls && AnimScale() > 0) { a.saveNow = usual; a.saveText.Text(Tr(usual)); }        // what it turns red from
        if (was != a.saveBadWant) PaintMain(1, 260);
        SaveRoll();
        show(a.error, !g_add.error.empty());
        a.error.Text(Tr(g_add.error));
    }
    LayoutMenu(animate);
}

// the helper's answers: a file was picked (or not), Windows is asking, the button was saved (or not)
static void ScriptAnswer(const JVal& m) {
    if (!g_add.open) return;
    std::wstring what = m[L"what"].str(), error = m[L"error"].str();
    bool back = false;
    if (what == L"file") {
        if (g_add.phase == L"pick") { back = true; g_add.phase.clear(); g_add.step = 1; }
        if (!m[L"cancelled"].boolean()) {
            g_add.error = error;
            if (error.empty()) { g_add.file = m[L"file"].str(); g_add.text = m[L"text"].str(); while (!g_add.text.empty() && g_add.text.back() == L'\n') g_add.text.pop_back(); g_add.program = m[L"program"].boolean(); }
        }
    } else if (what == L"icon") {
        if (g_add.phase == L"pick") { back = true; g_add.phase.clear(); }
        g_add.step = 0;
        g_add.look = true;
        g_add.iconError = error;
        if (OwnIcon(m[L"icon"].str())) g_add.icon = m[L"icon"].str();
    } else if (what == L"approve") g_add.phase = L"approve";
    else if (what == L"saved") {
        back = true;
        g_add.refused = g_add.again = error == L"Not approved";
        g_add.error = g_add.refused ? L"" : error;
        g_add.phase = error.empty() ? L"done" : L"";
        g_add.step = 1;
    }
    VerifyWait();
    bool was = true;                                   // else it comes in as it is, with the pad
    if (back) {
        was = MenuIsOpen() && g_menu->editing;
        if (!MenuIsOpen()) OpenMenu();
        if (!g_menu) return;
        SetEditing(true);
        if (g_add.refused) {
            auto& t = g_menu->add.refusedTimer;
            if (!t) {
                t = DispatcherTimer();
                t.Interval(std::chrono::seconds(3));
                t.Tick([](auto&&, auto&&) {
                    if (!g_menu) return;
                    g_menu->add.refusedTimer.Stop();
                    g_add.refused = false;
                    RefreshAdd(true);
                });
            }
            t.Stop();
            t.Start();
        }
        if (g_add.phase == L"done") {
            auto& t = g_menu->add.timer;
            if (!t) {
                t = DispatcherTimer();
                t.Interval(std::chrono::milliseconds(1400));
                t.Tick([](auto&&, auto&&) {
                    if (!g_menu) return;
                    g_menu->add.timer.Stop();
                    if (g_add.phase == L"done") AddClose();
                });
            }
            t.Stop();
            t.Start();
        }
    }
    RefreshAdd(was);
}

static void BuildAdd(MenuUi& m) {
    auto& a = m.add;
    a.pill = Controls::Border();
    a.pill.Width(kInnerW);
    a.pill.Height(32);
    a.pill.CornerRadius(CornerRadius{16, 16, 16, 16});
    a.pill.Background(Brush(Color{0, 0, 0, 0}));       // the box under it has the colour
    a.bg = Brush(cTileOff);
    a.line = Brush(Color{0, 0, 0, 0});
    a.edge = Controls::Border();
    a.edge.Width(kInnerW);
    a.edge.BorderThickness(Thickness{1, 1, 1, 1});
    a.edge.BorderBrush(a.line);
    a.edge.IsHitTestVisible(false);
    Controls::Grid all;
    a.pill.Child(all);
    a.pill.PointerEntered([](auto&&, auto&&) { if (g_menu) { g_menu->add.over = true; RefreshTrash(true); } });
    a.pill.PointerExited([](auto&&, auto&&) { if (g_menu) { g_menu->add.over = false; RefreshTrash(true); } });
    a.box = Controls::Border();
    a.box.Width(kInnerW);
    a.box.Background(a.bg);
    a.clip = Media::RectangleGeometry();
    a.box.Clip(a.clip);
    a.h.Jump(32);
    a.box.PointerWheelChanged([](auto&&, Input::PointerRoutedEventArgs const& e) {
        if (int d = SwipeDir(e)) AddStep(d > 0 ? 1 : 0);
        e.Handled(true);                               // the items behind it stay where they are
    });

    auto glyph = [](const wchar_t* g, double size, Color c) {
        Controls::TextBlock t;
        t.Text(g);
        t.FontFamily(Media::FontFamily(kIconFont));
        t.FontSize(size);
        t.Foreground(Brush(c));
        t.HorizontalAlignment(HorizontalAlignment::Center);
        t.VerticalAlignment(VerticalAlignment::Center);
        t.IsHitTestVisible(false);
        return t;
    };
    auto button = [](double w, double h, Color base, Color over, UIElement const& child, std::function<void()> tap) {
        Controls::Border b;
        if (w > 0) b.Width(w);
        b.Height(h);
        b.CornerRadius(CornerRadius{h / 2, h / 2, h / 2, h / 2});
        auto bg = Brush(base);
        b.Background(bg);
        b.Child(child);
        b.PointerEntered([bg, over](auto&&, auto&&) { AnimateColor(bg, over, 140); });
        b.PointerExited([bg, base](auto&&, auto&&) { AnimateColor(bg, base, 140); });
        b.Tapped([tap](auto&&, Input::TappedRoutedEventArgs const& e) {
            e.Handled(true);
            if (g_menu && g_add.open && g_add.phase.empty()) tap();
        });
        return b;
    };
    auto mainButton = [](int i, UIElement const& child, std::function<void()> tap) {
        Controls::Border b;
        b.Height(40);
        b.CornerRadius(CornerRadius{20, 20, 20, 20});
        g_menu->mainBg[i] = Brush(cTileOn);
        b.Background(g_menu->mainBg[i]);
        b.Child(child);
        b.PointerEntered([i](auto&&, auto&&) { if (g_menu) { g_menu->mainOver[i] = true; PaintMain(i, 140); } });
        b.PointerExited([i](auto&&, auto&&) { if (g_menu) { g_menu->mainOver[i] = false; PaintMain(i, 140); } });
        b.Tapped([tap](auto&&, Input::TappedRoutedEventArgs const& e) {
            e.Handled(true);
            if (g_menu && g_add.open && g_add.phase.empty()) tap();
        });
        return b;
    };
    auto centred = [](double size, Color c) {
        auto t = MenuText(size, 600, c);
        t.HorizontalAlignment(HorizontalAlignment::Center);
        t.VerticalAlignment(VerticalAlignment::Center);
        t.Margin(Thickness{12, 0, 12, 0});
        return t;
    };
    auto columns = [](Controls::Grid const& g, std::initializer_list<double> w) {      // 0: what is left, -1: as wide as it is
        for (double x : w) {
            Controls::ColumnDefinition cd;
            cd.Width(x > 0 ? GridLengthHelper::FromPixels(x) : x < 0 ? GridLengthHelper::Auto() : GridLengthHelper::FromValueAndType(1, GridUnitType::Star));
            g.ColumnDefinitions().Append(cd);
        }
    };

    // the pill
    a.rest = Controls::Grid();
    a.rest.Height(32);
    a.rest.VerticalAlignment(VerticalAlignment::Top);
    a.rest.Background(Brush(Color{0, 0, 0, 0}));
    auto plus = glyph(L"\xE710", 12, cTextOff), chev = glyph(L"\xE70E", 10, cSubOff);
    plus.HorizontalAlignment(HorizontalAlignment::Left);
    plus.Margin(Thickness{15, 0, 0, 0});
    chev.HorizontalAlignment(HorizontalAlignment::Right);
    chev.Margin(Thickness{0, 0, 15, 0});
    auto t = MenuText(13, 600, cTextOff);
    Say(t, L"Add your own");
    t.VerticalAlignment(VerticalAlignment::Center);
    t.Margin(Thickness{38, 0, 34, 0});
    for (auto& e : {plus, chev, t}) a.rest.Children().Append(e);
    a.rest.Tapped([](auto&&, Input::TappedRoutedEventArgs const& e) {
        e.Handled(true);
        if (g_menu && g_menu->editing && !g_add.open) AddOpen(L"");
    });
    // the trash can it is while one of the user's buttons may go
    a.trash = Controls::Grid();
    a.trash.Background(Brush(Color{0, 0, 0, 0}));
    a.trash.Visibility(Visibility::Collapsed);
    Controls::StackPanel can;
    can.Orientation(Controls::Orientation::Horizontal);
    can.HorizontalAlignment(HorizontalAlignment::Center);
    a.trashGlyph = glyph(L"\xE74D", 14, cTextOff);
    a.trashText = MenuText(13, 600, cTextOff);
    Say(a.trashText, L"Remove");
    a.trashText.VerticalAlignment(VerticalAlignment::Center);
    a.trashText.Margin(Thickness{9, 0, 0, 0});
    can.Children().Append(a.trashGlyph);
    can.Children().Append(a.trashText);
    a.trash.Children().Append(can);
    a.trash.Tapped([](auto&&, Input::TappedRoutedEventArgs const& e) {
        e.Handled(true);
        if (g_menu && !g_menu->trash.empty()) TrashScript(std::wstring(g_menu->trash));
    });
    // what it says while Windows asks, and when it is done
    a.say = Controls::StackPanel();
    a.say.Orientation(Controls::Orientation::Horizontal);
    a.say.HorizontalAlignment(HorizontalAlignment::Center);
    a.say.VerticalAlignment(VerticalAlignment::Center);
    a.sayGlyph = glyph(L"", 14, cInk);
    a.sayText = MenuText(13, 600, cInk);
    a.sayText.VerticalAlignment(VerticalAlignment::Center);
    a.sayText.Margin(Thickness{8, 0, 0, 0});
    a.say.Children().Append(a.sayGlyph);
    a.say.Children().Append(a.sayText);
    a.say.Opacity(0);

    a.pages = Controls::Canvas();
    a.pages.Width(kInnerW);
    a.pages.HorizontalAlignment(HorizontalAlignment::Left);
    a.pages.VerticalAlignment(VerticalAlignment::Top);
    a.pages.Opacity(0);
    a.shift = Media::TranslateTransform();
    a.pages.RenderTransform(a.shift);
    for (int i = 0; i < 2; i++) {
        a.page[i] = Controls::StackPanel();
        a.page[i].Width(kInnerW);
        a.page[i].Padding(Thickness{kFormPad, kFormPad, kFormPad, kFormPad});
        Controls::Canvas::SetLeft(a.page[i], i * kInnerW);
        a.pages.Children().Append(a.page[i]);
        // its name, and the way out: a cross on the first, back on the second
        Controls::Grid row;
        row.Height(28);
        row.Margin(Thickness{0, 0, 0, 10});
        a.head[i] = MenuText(15, 600, cTextOff);
        a.head[i].VerticalAlignment(VerticalAlignment::Center);
        a.head[i].Margin(i ? Thickness{38, 0, 6, 0} : Thickness{6, 0, 38, 0});
        auto b = button(28, 28, cBtn, cBtnOver, glyph(i ? L"\xE76B" : L"\xE711", 11, cTextOff), [i] { if (i) AddStep(0); else AddClose(); });
        b.HorizontalAlignment(i ? HorizontalAlignment::Left : HorizontalAlignment::Right);
        row.Children().Append(a.head[i]);
        row.Children().Append(b);
        a.page[i].Children().Append(row);
    }
    auto one = a.page[0].Children(), two = a.page[1].Children();

    // ---- what it is like: the round button (icon and colour) and the name
    Controls::Grid name;
    columns(name, {52, 0});
    a.glyph = glyph(L"", 18, cTextOff);
    Controls::Border round;
    SizeRoundButton(round, 44);
    round.HorizontalAlignment(HorizontalAlignment::Left);
    a.roundBg = Brush(cBtn);
    round.Background(a.roundBg);
    Controls::Grid in;
    a.pic = MakePic(22);
    a.pic.HorizontalAlignment(HorizontalAlignment::Center);
    in.Children().Append(a.glyph);
    in.Children().Append(a.pic);
    round.Child(in);
    a.round = round;                                   // (a handler that holds its own element keeps both for good)
    round.PointerEntered([](auto&&, auto&&) { if (g_menu) FadeTo(g_menu->add.round, 0.86); });
    round.PointerExited([](auto&&, auto&&) { if (g_menu) FadeTo(g_menu->add.round, 1); });
    round.Tapped([](auto&&, Input::TappedRoutedEventArgs const& e) {
        e.Handled(true);
        g_add.look = !g_add.look;
        g_add.iconError.clear();
        RefreshAdd(true);
    });
    name.Children().Append(round);
    a.name = MakeInput(44, 14, 24);
    a.name.Background(Brush(cField));
    a.name.TextChanged([](wf::IInspectable const& o, auto&&) {
        if (!g_menu || !g_add.open) return;
        g_add.name = o.as<Controls::TextBox>().Text();
        if (!g_add.name.empty()) g_menu->add.head[1].Text(g_add.name);
    });
    Controls::Grid::SetColumn(a.name, 1);
    name.Children().Append(a.name);
    one.Append(name);
    a.midIn = Controls::StackPanel();
    a.mid = Controls::ScrollViewer();
    a.mid.ZoomMode(Controls::ZoomMode::Disabled);
    a.mid.HorizontalScrollMode(Controls::ScrollMode::Disabled);
    a.mid.VerticalScrollBarVisibility(Controls::ScrollBarVisibility::Auto);
    a.mid.Content(a.midIn);
    one.Append(a.mid);
    auto middle = a.midIn.Children();

    a.look = Controls::StackPanel();
    a.look.Margin(Thickness{0, 10, 0, 0});
    a.look.VerticalAlignment(VerticalAlignment::Top);
    a.iconGrid = Controls::Grid();
    columns(a.iconGrid, {0, 0, 0, 0, 0, 0, 0, 0});
    FillIcons();
    a.look.Children().Append(a.iconGrid);
    Controls::Grid colors;
    columns(colors, {0, 0, 0, 0, 0, 0, 0, 0});
    colors.Margin(Thickness{0, 6, 0, 8});
    for (int i = 0; i < (int)ARRAYSIZE(kScriptColors); i++) {
        std::wstring k = kScriptColors[i];
        Controls::Border b;                            // the dot, in a ring when it is the one
        SizeRoundButton(b, 32);
        b.HorizontalAlignment(HorizontalAlignment::Center);
        b.BorderThickness(Thickness{2, 2, 2, 2});
        b.Background(Brush(Color{0, 0, 0, 0}));
        Shapes::Ellipse d;
        d.Width(22);
        d.Height(22);
        d.Fill(k.empty() ? m.onFill : Brush(k == L"none" ? cBtnOver : HexColor(k)));
        b.Child(d);
        b.Tapped([k](auto&&, Input::TappedRoutedEventArgs const& e) { e.Handled(true); g_add.color = k; RefreshAdd(true); });
        Controls::Grid::SetColumn(b, i);
        colors.Children().Append(b);
        a.colors.push_back({k, b});
    }
    a.look.Children().Append(colors);
    a.hue = Controls::Border();
    a.hue.Height(24);
    a.hue.CornerRadius(CornerRadius{12, 12, 12, 12});
    Media::LinearGradientBrush rainbow;
    rainbow.StartPoint(wf::Point{0, 0});
    rainbow.EndPoint(wf::Point{1, 0});
    for (int i = 0; i <= 12; i++) {
        Media::GradientStop s;
        s.Offset((12 + i / 12.0 * (kFormW - 24)) / kFormW);
        s.Color(Pastel(i / 12.0));
        rainbow.GradientStops().Append(s);
    }
    a.hue.Background(rainbow);
    a.knob = Shapes::Ellipse();
    a.knob.Width(20);
    a.knob.Height(20);
    a.knob.Stroke(Brush(cInk));
    a.knob.StrokeThickness(2.5);
    a.knob.HorizontalAlignment(HorizontalAlignment::Left);
    a.knob.IsHitTestVisible(false);
    a.hue.Child(a.knob);
    auto slide = [](Input::PointerRoutedEventArgs const& e) {
        double x = e.GetCurrentPoint(g_menu->add.hue).Position().X;
        Color c = Pastel(std::clamp((x - 12) / (kFormW - 24), 0.0, 0.995));
        wchar_t hex[8];
        swprintf(hex, 8, L"%02x%02x%02x", c.R, c.G, c.B);
        g_add.color = hex;
        RefreshAdd(false);
    };
    a.hue.PointerPressed([slide](wf::IInspectable const& o, Input::PointerRoutedEventArgs const& e) {
        e.Handled(true);
        if (!g_menu || !o.as<UIElement>().CapturePointer(e.Pointer())) return;
        g_menu->add.dragHue = true;
        slide(e);
    });
    a.hue.PointerMoved([slide](auto&&, Input::PointerRoutedEventArgs const& e) { if (g_menu && g_menu->add.dragHue) { e.Handled(true); slide(e); } });
    a.hue.PointerReleased([](wf::IInspectable const& o, Input::PointerRoutedEventArgs const& e) {
        e.Handled(true);
        if (g_menu) g_menu->add.dragHue = false;
        o.as<UIElement>().ReleasePointerCapture(e.Pointer());
    });
    a.hue.PointerCaptureLost([](auto&&, auto&&) { if (g_menu) g_menu->add.dragHue = false; });
    a.look.Children().Append(a.hue);
    // it opens between the name and the switches as tall as lookE says; a canvas, so that it isn't squeezed meanwhile
    a.lookBox = Controls::Grid();
    a.lookBox.Height(0);
    a.lookClip = Media::RectangleGeometry();
    a.lookBox.Clip(a.lookClip);
    Controls::Canvas hold;
    a.look.Width(kFormW);
    hold.Children().Append(a.look);
    a.lookBox.Children().Append(hold);
    middle.Append(a.lookBox);
    a.iconError = MenuText(12, 500, Rgb(0xff7a72));
    a.iconError.Margin(Thickness{6, 10, 6, 0});
    a.iconError.Visibility(Visibility::Collapsed);
    middle.Append(a.iconError);

    for (int i = 0; i < 2; i++) {
        auto& w = i ? a.ask : a.admin;
        Controls::Grid row;
        row.Height(42);
        row.Background(Brush(Color{0, 0, 0, 0}));
        if (!i) row.Margin(Thickness{0, 6, 0, 0});
        auto t = MenuText(13, 600, cTextOff);
        Say(t, i ? L"Ask before running" : L"Run as admin");
        t.VerticalAlignment(VerticalAlignment::Center);
        t.Margin(Thickness{6, 0, 60, 0});
        row.Children().Append(t);
        AddTrack(w, row, 4);
        row.Tapped([i](auto&&, Input::TappedRoutedEventArgs const& e) {
            e.Handled(true);
            (i ? g_add.ask : g_add.admin) ^= true;
            RefreshAdd(true);
        });
        w.on = true;
        SetSwitch(w, false, false);
        middle.Append(row);
    }
    Controls::Grid acts;
    columns(acts, {-1, 0});
    acts.Margin(Thickness{0, 8, 0, 0});
    a.removeText = centred(13, cTextOff);
    a.removeText.Margin(Thickness{20, 0, 20, 0});
    a.remove = button(0, 40, cBtn, cBtnOver, a.removeText, [] {
        if (!g_add.sure) { g_add.sure = true; RefreshAdd(true); return; }
        SendCommand("script remove " + Utf8(g_add.id));
        AddClose();
    });
    a.remove.Margin(Thickness{0, 0, 8, 0});
    a.nextText = centred(13, cTextOn);
    a.nextText.Foreground(m.onInk);
    auto next = mainButton(0, a.nextText, [] { AddStep(1); });
    Controls::Grid::SetColumn(next, 1);
    acts.Children().Append(a.remove);
    acts.Children().Append(next);
    one.Append(acts);

    // ---- the script: to be picked, or here to be read
    Controls::StackPanel pick;
    pick.VerticalAlignment(VerticalAlignment::Center);
    auto browse = centred(13, cTextOff);
    Say(browse, L"Browse");
    browse.Margin(Thickness{12, 6, 12, 3});
    a.types = centred(12, cSubOff);
    a.types.FontWeight(winrt::Windows::UI::Text::FontWeight{400});
    pick.Children().Append(glyph(L"\xE8E5", 20, cTextOff));
    pick.Children().Append(browse);
    pick.Children().Append(a.types);
    a.drop = button(0, 104, cField, cBtn, pick, [] { AddBrowse(); });
    a.drop.CornerRadius(CornerRadius{20, 20, 20, 20});
    two.Append(a.drop);
    a.fileRow = Controls::Grid();
    columns(a.fileRow, {0, -1});
    a.fileRow.Height(28);
    a.fileRow.Margin(Thickness{6, 0, 0, 8});
    a.file = MenuText(13, 500, cTextOff);
    a.file.VerticalAlignment(VerticalAlignment::Center);
    a.file.Margin(Thickness{0, 0, 10, 0});
    auto change = centred(12, cTextOff);
    Say(change, L"Change");
    auto other = button(0, 28, cBtn, cBtnOver, change, [] { AddBrowse(); });
    Controls::Grid::SetColumn(other, 1);
    a.fileRow.Children().Append(a.file);
    a.fileRow.Children().Append(other);
    two.Append(a.fileRow);
    a.script = Controls::TextBlock();
    a.script.FontFamily(Media::FontFamily(L"Cascadia Mono, Consolas"));
    a.script.Tag(winrt::box_value(1));                 // keeps its font (see ApplyFont)
    a.script.FontSize(12);
    a.script.LineHeight(17);
    a.script.Foreground(Brush(Rgb(0xd9d4dc)));
    a.script.TextWrapping(TextWrapping::Wrap);
    a.script.Margin(Thickness{14, 10, 14, 10});
    a.read = Controls::ScrollViewer();
    a.read.Background(Brush(Rgb(0x121114)));
    a.read.CornerRadius(CornerRadius{16, 16, 16, 16});
    a.read.MaxHeight(190);
    a.read.ZoomMode(Controls::ZoomMode::Disabled);
    a.read.HorizontalScrollMode(Controls::ScrollMode::Disabled);
    a.read.VerticalScrollBarVisibility(Controls::ScrollBarVisibility::Auto);
    a.read.Content(a.script);
    two.Append(a.read);
    a.full = Controls::StackPanel();
    a.full.Orientation(Controls::Orientation::Horizontal);
    a.full.Margin(Thickness{6, 10, 6, 0});
    auto warn = glyph(L"\xE7BA", 13, Rgb(0xf0b46a));
    auto full = MenuText(12, 500, Rgb(0xf0b46a));
    Say(full, L"Full access to this PC");
    full.Margin(Thickness{8, 0, 0, 0});
    a.full.Children().Append(warn);
    a.full.Children().Append(full);
    two.Append(a.full);
    a.error = MenuText(12, 500, Rgb(0xff7a72));
    a.error.TextWrapping(TextWrapping::Wrap);
    a.error.Margin(Thickness{6, 10, 6, 0});
    two.Append(a.error);
    a.saveText = MenuText(13, 600, cTextOn);
    a.saveText.VerticalAlignment(VerticalAlignment::Center);
    a.saveText.Foreground(m.onInk);
    a.saveWarn = glyph(L"\xE7BA", 14, cInk);
    a.saveWarn.Margin(Thickness{0, 0, 8, 0});
    a.saveWarn.Visibility(Visibility::Collapsed);
    a.saveIn = Controls::StackPanel();
    a.saveIn.Orientation(Controls::Orientation::Horizontal);
    a.saveIn.HorizontalAlignment(HorizontalAlignment::Center);
    a.saveIn.VerticalAlignment(VerticalAlignment::Center);
    a.saveY = Media::TranslateTransform();
    a.saveIn.RenderTransform(a.saveY);
    a.saveIn.Children().Append(a.saveWarn);
    a.saveIn.Children().Append(a.saveText);
    a.save = mainButton(1, a.saveIn, [] { AddSave(); });
    a.save.Margin(Thickness{0, 12, 0, 0});
    two.Append(a.save);

    all.Children().Append(a.rest);
    all.Children().Append(a.trash);
    all.Children().Append(a.say);
    a.say.IsHitTestVisible(false);
    a.box.Child(a.pages);
    m.padGroup.Children().Append(a.box);
    m.padGroup.Children().Append(a.edge);
    m.padGroup.Children().Append(a.pill);
}

// ---- their tiles ----
static void ArmScript(const std::wstring& key) {       // "Confirm?" or "Stop?" for 4 s
    if (!g_menu) return;
    auto& m = *g_menu;
    if (m.armTimer) m.armTimer.Stop();
    if (m.armed == key) return;
    m.armed = key;
    if (!key.empty()) {
        if (!m.armTimer) {
            m.armTimer = DispatcherTimer();
            m.armTimer.Interval(std::chrono::seconds(4));
            m.armTimer.Tick([](auto&&, auto&&) { ArmScript(L""); });
        }
        m.armTimer.Start();
    }
    RefreshScripts();
}
static void TapScript(const std::wstring& key) {
    auto* s = ScriptOf(key);
    if (!s || !g_menu || !g_connected || s->phase == L"done") return;
    std::string id = Utf8(s->id);
    bool run = s->phase == L"run";
    if (s->phase == L"failed") {                       // what it said
        AllowSetForegroundWindow(ASFW_ANY);
        SendCommand("script log " + id);
        CloseMenu();
        return;
    }
    if ((run || s->ask) && g_menu->armed != key) { ArmScript(key); return; }
    ArmScript(L"");
    AllowSetForegroundWindow(ASFW_ANY);                // what it opens may come to the front
    SendCommand((run ? "script stop " : "script run ") + id);
}
static void RefreshScripts() {
    if (!g_menu) return;
    auto& m = *g_menu;
    for (auto& [key, tile] : m.own) {
        auto* s = ScriptOf(key);
        auto* slot = FindSlot(key);
        if (!s || !slot) { SetTilePulse(*tile, false); continue; }
        auto& t = *tile;
        auto word = [](Controls::TextBlock const& b, const std::wstring& w) { if (std::wstring_view(b.Text()) != w) b.Text(w); };
        word(t.title, s->name);
        word(slot->entryName, s->name);
        SetIcon(slot->entryIcon, slot->entryPic, s->icon, cTextOff);
        word(slot->entryLine->text, s->file);
        const bool run = s->phase == L"run", bad = s->phase == L"failed" || s->phase == L"gone", armed = m.armed == key;
        const bool plain = s->color.empty() || s->color == L"none", lit = plain && (s->color.empty() || run || s->phase == L"done");
        const Color bg = bad ? cFail : lit ? cTileOn : plain ? cTileOff : HexColor(s->color), ink = bad ? cInk : lit ? cTextOn : plain ? cTextOff : cInk;
        PaintTile(t, bg, ink, lit || bad || !plain ? Alpha(ink, 0.8) : cSubOff, g_connected,
                  armed ? Tr(run ? L"Stop?" : L"Confirm?") : run ? Tr(L"Running\u2026") : s->phase == L"done" ? Tr(L"Done") : s->phase == L"gone" ? Tr(L"File not found")
                  : bad ? std::wstring(Tr(L"Failed")) + L" \u00B7 " + Tr(L"Show log") : std::wstring(Tr(s->admin ? L"Run as admin" : L"Run")));
        SetIcon(t.icon, t.pic, s->icon, ink);
        SetTilePulse(t, g_connected && (run || armed));
    }
}

// what to draw as an item: icon, name, what it does; and its live self
static void AddSlot(MenuUi& m, const std::wstring& key, const wchar_t* icon, const wchar_t* title, const wchar_t* desc);

// tiles for all of them, and none for those that are gone. A new one goes last on the card, or in the pad when that is full
static void SyncScripts() {
    if (!g_menu || !g_scriptsMost) return;
    auto& m = *g_menu;
    auto& l = m.layout;
    std::wstring was = FormatLayout(l);
    for (auto& s : g_scripts) {
        std::wstring key = L"s:" + s.id;
        bool fresh = !HasKey(l.shown, key) && !HasKey(l.spare, key);
        if (fresh) {
            MenuLayout before = l;
            l.shown.push_back(key);
            if (!Roomy(l, before, m.batAvail, false)) { l = before; l.spare.push_back(key); }
        }
        if (m.own.count(key)) continue;
        auto& t = *(m.own[key] = std::make_unique<TileUi>());
        t = MakeTile(L"", nullptr, [key] { TapScript(key); });
        t.pic = MakePic(20);
        t.pic.Margin(Thickness{-1, 0, 11, 0});
        t.tile.Child().as<Controls::Grid>().Children().Append(t.pic);
        WireTile(t);
        m.scrollers.push_back(t.titleS);
        m.scrollers.push_back(t.subS);
        AddSlot(m, key, L"", nullptr, nullptr);
        auto* slot = FindSlot(key);
        ApplySlotWidth(*slot);
        if (fresh && m.editing) {                      // it comes out of the pill it was made in
            const auto from = ToCard(m, {(float)(PadLeft(m) + kCardPad), (float)(PadTopY(m) + PadH(m) - kCardPad - 44)});
            slot->side[0].x.Jump(from.X - m.cardX - kCardPad);
            slot->side[0].y.Jump(ItemsBottom(m) - from.Y);
        }
    }
    if (!g_dev.sim)                                    // a simulated laptop has its own: the real ones keep their places
        for (auto* v : {&l.shown, &l.spare}) v->erase(std::remove_if(v->begin(), v->end(), [](auto& k) { return ScriptKey(k) && !ScriptOf(k); }), v->end());
    if (FormatLayout(l) != was) SaveMenuLayout();
}

static void TakeScripts(const JVal& m) {
    std::vector<ScriptInfo> v;
    std::wstring ids = m[L"items"].str();
    for (size_t i = 0; i < ids.size(); i += 9) {
        std::wstring id = ids.substr(i, 8);
        const JVal& b = m[L"b"][id.c_str()];
        if (!ScriptKey(L"s:" + id) || b.t != JVal::Obj) continue;
        ScriptInfo s{id, b[L"name"].str(), b[L"icon"].str(), b[L"color"].str(), b[L"file"].str(), b[L"phase"].str(), b[L"admin"].boolean(), b[L"ask"].boolean()};
        if (g_menu && g_menu->armed == L"s:" + id) if (auto* old = ScriptOf(L"s:" + id)) if (old->phase != s.phase) ArmScript(L"");
        v.push_back(s);
    }
    g_scripts = v;
    g_scriptsMost = (int)m[L"most"].num(0);
    if (!g_menu || !g_w) return;
    SyncScripts();
    RefreshScripts();
    RefreshAdd(MenuSettled());
}

// ---- building it ----
struct EntryInfo { const wchar_t* key; const wchar_t* icon; const wchar_t* title; const wchar_t* desc; };
static const EntryInfo kEntries[] = {
    {L"gpu", L"\xE950", L"GPU mode", L"Eco, Hybrid or Ultimate"},
    {L"prof", L"\xEC4A", L"Power profile", L"Silent, Balanced or Turbo"},
    {L"health", L"\xEB52", L"Battery health", L"Wear, and the charge limit"},
    {L"power", L"\xEBB5", L"Power", L"Charger, charge rate and time left"},
    {L"kb", L"\xE765", L"Keyboard sync", L"Keyboard lights follow the widget"},
    {L"flash", L"\xE706", L"dGPU flash", L"Flash as the dGPU wakes or sleeps"},
    {L"opt", L"\xE945", L"Optimized", L"Eco on battery, Hybrid plugged in"},
    {L"fn", L"\xE72E", L"Fn Lock", L"F1 to F12 without holding Fn (Fn+Esc)"},
    {L"upd", L"\xE896", L"Updates", L"App and Windows updates"},
    {L"gh", L"\xE8A7", L"G-Helper", L"Open G-Helper\u2019s window"},
};

static void AddSlot(MenuUi& m, const std::wstring& key, const wchar_t* icon, const wchar_t* title, const wchar_t* desc) {
    auto s = std::make_unique<MenuSlot>();
    s->key = key;
    double h = KeyH(s->key), r = h / 2;
    FrameworkElement live{nullptr};
    if (s->key == L"gpu") s->pill = &m.gpu;
    else if (s->key == L"prof") s->pill = &m.prof;
    else if (s->key == L"health") s->bar = &m.health;
    else if (s->key == L"power") s->bar = &m.power;
    else if (s->key == L"upd") s->bar = &m.upd;
    else if (auto own = m.own.find(key); own != m.own.end()) s->tile = own->second.get();
    else s->tile = s->key == L"kb" ? &m.kb : s->key == L"flash" ? &m.flash : s->key == L"opt" ? &m.opt : s->key == L"fn" ? &m.fn : &m.gh;
    live = s->pill ? s->pill->pill : s->bar ? s->bar->pill : s->tile->tile;

    // the entry: icon, name, what it does
    Controls::Border look;
    look.CornerRadius(CornerRadius{28, 28, 28, 28});
    look.Background(Brush(cTileOff));
    Controls::Grid row;
    row.VerticalAlignment(VerticalAlignment::Center);
    for (auto w : {GridLengthHelper::Auto(), GridLengthHelper::FromValueAndType(1, GridUnitType::Star)}) {
        Controls::ColumnDefinition cd;
        cd.Width(w);
        row.ColumnDefinitions().Append(cd);
    }
    s->entryIcon = Controls::TextBlock();
    s->entryIcon.Text(icon);
    s->entryIcon.FontFamily(Media::FontFamily(kIconFont));
    s->entryIcon.FontSize(18);
    s->entryIcon.Foreground(Brush(cTextOff));
    s->entryIcon.VerticalAlignment(VerticalAlignment::Center);
    s->entryText = Controls::StackPanel();
    s->entryText.VerticalAlignment(VerticalAlignment::Center);
    s->entryText.Margin(Thickness{0, 0, 16, 0});
    auto t1 = MenuText(14, 600, cTextOff);
    auto t2 = MakeLine(m.scrollers, 12, 400, cSubOff);
    s->entryName = t1;
    s->entryLine = t2;
    if (title) {
        Say(t1, title);
        Say(t2->text, desc);
    }
    s->entryText.Children().Append(t1);
    s->entryText.Children().Append(t2->box);
    Controls::Grid::SetColumn(s->entryText, 1);
    row.Children().Append(s->entryIcon);
    if (!title) row.Children().Append(s->entryPic = MakePic(20));
    row.Children().Append(s->entryText);
    look.Child(row);

    for (int i = 0; i < 2; i++) {
        auto& sd = s->side[i];
        sd.box = Controls::Grid();
        sd.box.Height(h);
        sd.xf = Media::CompositeTransform();
        sd.box.RenderTransform(sd.xf);
        sd.box.RenderTransformOrigin(wf::Point{0.5f, 0.5f});
        if (i == 0) sd.box.Children().Append(live);
        else sd.box.Children().Append(look);
        sd.ring = Controls::Border();
        sd.ring.CornerRadius(CornerRadius{r, r, r, r});
        sd.ring.BorderThickness(Thickness{1.5, 1.5, 1.5, 1.5});
        sd.cover = Controls::Border();
        sd.cover.CornerRadius(CornerRadius{r, r, r, r});
        sd.cover.Background(Brush(Color{0, 0, 0, 0}));
        sd.cover.Child(sd.ring);
        sd.cover.Visibility(Visibility::Collapsed);
        sd.box.Children().Append(sd.cover);
        sd.tab = SizeTab(sd.tabArc);
        sd.tab.Visibility(Visibility::Collapsed);
        sd.box.Children().Append(sd.tab);
        (i == 0 ? m.cardGroup : m.padItems).Children().Append(sd.box);
        WireSlot(s.get(), i);
        if (title) continue;
        sd.pencil = Controls::Border();                // to change it
        SizeRoundButton(sd.pencil, 24);
        sd.pencil.HorizontalAlignment(HorizontalAlignment::Right);
        sd.pencil.VerticalAlignment(VerticalAlignment::Top);
        sd.pencil.Margin(Thickness{0, i ? -1.0 : -6.0, -4, 0});        // in the pad there is the caption above
        sd.pencil.Background(m.onFill);
        Controls::TextBlock p;
        p.Text(L"\xE70F");
        p.FontFamily(Media::FontFamily(kIconFont));
        p.FontSize(11);
        p.Foreground(m.onInk);
        p.HorizontalAlignment(HorizontalAlignment::Center);
        p.VerticalAlignment(VerticalAlignment::Center);
        p.IsHitTestVisible(false);
        sd.pencil.Child(p);
        sd.pencil.Visibility(Visibility::Collapsed);
        sd.pencil.Tapped([key](auto&&, Input::TappedRoutedEventArgs const& e) {
            e.Handled(true);
            if (g_menu && g_menu->editing) AddOpen(key.substr(2));
        });
        sd.box.Children().Append(sd.pencil);
    }
    s->w.Jump(SpanW(SpanOf(m.layout, s->key)));
    m.slots.push_back(std::move(s));
}

static void BuildStage(MenuUi& m) {
    wchar_t saved[512] = L"";
    Wh_GetStringValue(L"menuLayout", saved, ARRAYSIZE(saved));
    m.layout = ParseLayout(saved);

    m.stage = Controls::Canvas();
    m.stage.Language(kLangs[g_lang].tag);
    m.stage.Width(kStageW);
    m.stage.Height(kStageH);
    m.stage.Background(Brush(Color{0, 0, 0, 0}));
    m.cardXf = Media::CompositeTransform();
    m.stage.RenderTransform(m.cardXf);
    m.stage.PointerPressed([](winrt::Windows::Foundation::IInspectable const& s, Input::PointerRoutedEventArgs const& e) {
        if (e.OriginalSource() == s) { e.Handled(true); CloseMenu(); }       // beside the cards: outside
    });
    m.padGroup = Controls::Canvas();
    m.cardGroup = Controls::Canvas();
    m.cardFit = Media::ScaleTransform();
    m.cardGroup.RenderTransform(m.cardFit);
    m.fit.Jump(1);
    m.padXf = Media::TranslateTransform();
    m.padGroup.RenderTransform(m.padXf);
    m.padGroup.Opacity(0);
    m.padGroup.Visibility(Visibility::Collapsed);
    m.stage.Children().Append(m.padGroup);

    auto plate = [] {
        Controls::Border b;
        b.Width(kCardW);
        b.CornerRadius(CornerRadius{28, 28, 28, 28});
        b.Background(Brush(cCard));
        b.BorderBrush(Brush(Color{0x18, 0xff, 0xff, 0xff}));
        b.BorderThickness(Thickness{1, 1, 1, 1});
        return b;
    };
    BuildSettings(m, plate());
    m.stage.Children().Append(m.set.group);
    m.stage.Children().Append(m.cardGroup);
    m.cardGroup.Children().Append(m.set.gear);
    m.card = plate();
    m.cardGroup.Children().Append(m.card);
    m.pad = plate();
    m.padGroup.Children().Append(m.pad);
    m.padCaption = MenuText(12, 400, cSubOff);
    Say(m.padCaption, L"Hidden \u00B7 drag here to hide, out to show");
    m.padCaption.Opacity(0.8);
    m.padGroup.Children().Append(m.padCaption);
    m.padPlus = Controls::Canvas();
    m.padPlus.IsHitTestVisible(false);
    for (bool up : {false, true}) {
        Shapes::Rectangle r;
        r.Width(up ? 2.6 : 30);
        r.Height(up ? 30 : 2.6);
        r.RadiusX(1.3);
        r.RadiusY(1.3);
        r.Fill(Brush(cSubOff));
        Controls::Canvas::SetLeft(r, up ? 13.7 : 0);
        Controls::Canvas::SetTop(r, up ? 0 : 13.7);
        m.padPlus.Children().Append(r);
    }
    m.padGroup.Children().Append(m.padPlus);
    m.padItems = Controls::Canvas();
    m.padClip = Media::RectangleGeometry();
    m.padItems.Clip(m.padClip);
    m.padGroup.Children().Append(m.padItems);
    m.padBar = Shapes::Rectangle();
    m.padBar.Width(3);
    m.padBar.RadiusX(1.5);
    m.padBar.RadiusY(1.5);
    m.padBar.Fill(Brush(Rgb(0x5a5560)));
    m.padBar.IsHitTestVisible(false);
    m.padGroup.Children().Append(m.padBar);
    m.padGroup.PointerWheelChanged([](auto&&, Input::PointerRoutedEventArgs const& e) {
        if (!g_menu || !g_menu->editing) return;
        auto props = e.GetCurrentPoint(nullptr).Properties();
        if (props.IsHorizontalMouseWheel()) return;
        e.Handled(true);
        PadWheel(props.MouseWheelDelta());
    });
    BuildAdd(m);

    BuildAction(m);
    m.cardGroup.Children().Append(m.action.root);

    for (auto& info : kEntries) AddSlot(m, info.key, info.icon, info.title, info.desc);

    // the edit circle on the card's top-left corner
    m.editBtn = Controls::Border();
    SizeRoundButton(m.editBtn, 26);
    m.editBg = Brush(cTileOff);
    m.editBtn.Background(m.editBg);
    m.editBtn.BorderBrush(Brush(Color{0x22, 0xff, 0xff, 0xff}));
    m.editBtn.BorderThickness(Thickness{1, 1, 1, 1});
    m.editGlyph = Controls::TextBlock();
    m.editGlyph.Text(L"\xE70F");
    m.editGlyph.FontFamily(Media::FontFamily(kIconFont));
    m.editGlyph.FontSize(12);
    m.editGlyph.Foreground(Brush(cTextOff));
    m.editGlyph.HorizontalAlignment(HorizontalAlignment::Center);
    m.editGlyph.VerticalAlignment(VerticalAlignment::Center);
    m.editGlyph.IsHitTestVisible(false);
    m.editBtn.Child(m.editGlyph);
    m.editBtn.PointerEntered([](auto&&, auto&&) { if (g_menu && !g_menu->editing) AnimateColor(g_menu->editBg, Rgb(0x3a3740), 140); });
    m.editBtn.PointerExited([](auto&&, auto&&) { if (g_menu && !g_menu->editing) AnimateColor(g_menu->editBg, cTileOff, 140); });
    m.editBtn.Tapped([](auto&&, Input::TappedRoutedEventArgs const& e) {
        e.Handled(true);
        if (g_menu) SetEditing(!g_menu->editing);
    });
    Controls::Canvas::SetZIndex(m.editBtn, 60);
    m.cardGroup.Children().Append(m.editBtn);
    for (auto& s : m.slots) ApplySlotWidth(*s);
}

// which side the pad goes, for a card whose left edge is drawn at `left` in a window `width` wide
static void PlaceStage(MenuUi& m, double left, double width) {
    bool onLeft = left - kPadGap - kCardW - kStageEm >= 0 || left + kCardW * m.fit.value + kPadGap + kCardW > width;
    if (m.edge == kLeft || m.edge == kRight) onLeft = m.edge == kRight;       // away from the taskbar
    m.padX = onLeft ? kStageEm : kStageEm + kCardW + kPadGap;
    m.cardX = onLeft ? kStageEm + kCardW + kPadGap : kStageEm;
    Controls::Canvas::SetLeft(m.card, m.cardX);
    Controls::Canvas::SetLeft(m.pad, m.padX);
    Controls::Canvas::SetLeft(m.padCaption, m.padX + 20);
    Controls::Canvas::SetLeft(m.padPlus, m.padX + kCardW / 2 - 15);
    Controls::Canvas::SetLeft(m.add.box, m.padX + kCardPad);
    Controls::Canvas::SetLeft(m.add.pill, m.padX + kCardPad);
    Controls::Canvas::SetLeft(m.add.edge, m.padX + kCardPad);
    Controls::Canvas::SetLeft(m.padBar, m.padX + kCardW - 7);
    Controls::Canvas::SetLeft(m.action.root, m.cardX + kCardPad);
    Controls::Canvas::SetLeft(m.editBtn, m.cardX - 10);
    Controls::Canvas::SetLeft(m.set.gear, m.cardX + kCardW - 16);
    Controls::Canvas::SetLeft(m.set.plate, m.padX);
    Controls::Canvas::SetLeft(m.set.caption, m.padX + 20);
    Controls::Canvas::SetLeft(m.set.chip, m.padX + kCardW - kCardPad - 200);
    Controls::Canvas::SetLeft(m.set.rows, m.padX + kCardPad);
    Controls::Canvas::SetLeft(m.set.info, m.padX + kCardPad);
    m.set.xf.X(onLeft ? 60 : -60);
    m.padXf.X(onLeft ? 60 : -60);
}

static void BuildMenu() {
    g_menu = std::make_unique<MenuUi>();
    auto& m = *g_menu;
    m.gpu = MakePill(true);
    m.prof = MakePill(false);
    m.kb = MakeTile(L"\xE765", L"Keyboard sync", [] {
        if (!g_w) return;
        g_w->kbSync = !g_w->kbSync;
        SendCommand(std::string("set keyboardSync ") + (g_w->kbSync ? "1" : "0"));
        RefreshMenu();
    });
    m.flash = MakeTile(L"\xE706", L"dGPU flash", [] {      // brightness (sun): a flash of light, not a bolt
        if (!g_w) return;
        g_w->dgpuKbd = !g_w->dgpuKbd;
        SendCommand(std::string("set dgpuKeyboard ") + (g_w->dgpuKbd ? "1" : "0"));
        RefreshMenu();
    });
    m.gh = MakeTile(L"\xE8A7", L"G-Helper", [] {
        AllowSetForegroundWindow(ASFW_ANY);
        SendCommand(g_w && g_w->issues.find(L"install") != std::wstring::npos ? "ghelper get" : "open");
        CloseMenu();
    });
    m.opt = MakeTile(L"\xE945", L"Optimized", [] {
        if (!g_w) return;
        if (g_w->mode == L"ultimate" && !g_dev.queue) { AllowSetForegroundWindow(ASFW_ANY); SendCommand("open"); CloseMenu(); return; }
        SendCommand((g_w->autoOpt || g_w->optPending) ? "optimized 0" : "optimized 1");
    });
    // Fn Lock: the helper changes G-Helper's setting and restarts it, like the charge limit; a few seconds
    m.fn = MakeTile(L"\xE72E", L"Fn Lock", [] {
        if (!g_w || g_w->fnBusy || g_w->fnLock < 0) return;
        SendCommand(g_w->fnLock == 1 ? "fnlock 0" : "fnlock 1");
        g_w->fnBusy = true;
        RefreshMenu();
    });
    WireTile(m.fn);
    UseBoltIcon(m.opt);           // the widget's own Optimized bolt, for consistency
    WireTile(m.kb);
    WireTile(m.flash);
    WireTile(m.gh);
    WireTile(m.opt);
    for (TileUi* tl : {&m.kb, &m.flash, &m.gh, &m.opt, &m.fn}) {
        m.scrollers.push_back(tl->titleS);
        m.scrollers.push_back(tl->subS);
    }

    BuildBatteryPills(m);
    BuildUpdatesPill(m);
    for (auto* p : {&m.gpu, &m.prof}) for (auto& s : {p->name, p->small}) m.scrollers.push_back(s);
    for (auto* p : {&m.health, &m.power, &m.upd}) for (auto& s : p->line) m.scrollers.push_back(s);
    BuildStage(m);
    SyncScripts();

    // pointer over a pill: the arrow keys drive that pill (and it becomes the keyboard pick)
    PillUi* pills[2] = {&m.gpu, &m.prof};
    for (int i = 0; i < 2; i++) {
        pills[i]->pill.PointerEntered([i](auto&&, auto&&) {
            if (!g_menu) return;
            g_menu->overPill = i;
            g_menu->keyPill = i;
            UpdateRings();
        });
        pills[i]->pill.PointerExited([i](auto&&, auto&&) {
            if (!g_menu) return;
            if (g_menu->overPill == i) g_menu->overPill = -1;
            UpdateRings();
        });
    }

    // the stage sits in a focusable ContentControl, so the open menu gets the keyboard
    m.host = Controls::ContentControl();
    m.host.Content(m.stage);
    m.host.IsTabStop(true);
    m.host.UseSystemFocusVisuals(false);
    m.host.HorizontalContentAlignment(HorizontalAlignment::Stretch);
    m.host.VerticalContentAlignment(VerticalAlignment::Stretch);

    m.popup = Controls::Primitives::Popup();
    m.popup.Child(m.host);
    m.popup.IsLightDismissEnabled(true);
    m.popup.Closed([](auto&&, auto&&) {
        SendCommand("pad 0");
        if (!g_menu) return;
        if (g_menu->open && !g_menu->closing && AnimScale() > 0 && !g_unloading) {
            // light-dismissed (click elsewhere): it closes instantly, so put it back for the close animation
            g_menu->popup.IsOpen(true);
            CloseMenu();
            return;
        }
        g_menu->open = false;
        g_menu->closing = false;
        for (auto& s : g_menu->scrollers) StopScroll(*s);
        g_menu->batSlider = false;          // an unapplied slider is dropped with the menu
        g_menu->batDragging = false;
        g_menu->batConfirm = false;
        if (g_menu->sizing || !g_menu->dragKey.empty()) { g_menu->sizing = false; g_menu->dragKey.clear(); }
        g_menu->editing = false;
        g_menu->set.on = false;
        SaveMenuLayout();
        if (g_add.phase != L"pick" && g_add.phase != L"approve") g_add = {};       // those two come back to it
        ArmScript(L"");
        for (auto& s : g_scripts) if (s.phase == L"failed" || s.phase == L"gone") SendCommand("script clear " + Utf8(s.id));      // seen
    });
    // keys: Escape closes; Left/Right switch the pill under the pointer (or the picked one, showing the
    // ring); Up/Down pick a pill. Same as clicking the arrow: the button flashes; nothing happens while
    // the pill is busy or at the end of its row.
    m.host.KeyDown([](auto&&, Input::KeyRoutedEventArgs const& e) {
        using VK = winrt::Windows::System::VirtualKey;
        if (!g_menu) return;
        auto& mm = *g_menu;
        VK k = e.Key();
        // slider mode: Left/Right step the limit, Enter applies, Escape leaves the slider
        if (mm.batConfirm) {               // 100 % prompt: Escape goes back to the slider
            if (k == VK::Escape) { e.Handled(true); mm.batConfirm = false; RefreshBattery(); return; }
        }
        if (mm.batSlider && !mm.batConfirm) {
            if (k == VK::Left || k == VK::Right) {
                e.Handled(true);
                mm.batSliderVal = LimitStep(mm.batSliderVal, k == VK::Right);
                RefreshBattery();
                return;
            }
            if (k == VK::Enter) { e.Handled(true); ApplyLimit(); return; }
            if (k == VK::Escape) { e.Handled(true); LeaveLimitSlider(); return; }
        }
        if (mm.editing && g_add.open) {                // the form: Escape goes back, Enter on; arrows turn the page unless they move in the name
            const bool typing = e.OriginalSource().try_as<Controls::TextBox>() != nullptr;
            if (k == VK::Escape || k == VK::Enter || (!typing && (k == VK::Left || k == VK::Right))) {
                e.Handled(true);
                if (e.KeyStatus().WasKeyDown || !g_add.phase.empty()) return;
                if (k == VK::Escape && g_add.step == 0) AddClose();
                else AddStep(k == VK::Enter || k == VK::Right ? 1 : 0);
            }
            return;
        }
        if (mm.set.picking) {                          // the colour picker: both are done with it; the other keys are the code's
            if (k == VK::Escape || k == VK::Enter) { e.Handled(true); SetPicking(false); }
            return;
        }
        if (k == VK::Escape && mm.set.on) { e.Handled(true); SetSettings(false); return; }
        if (k == VK::Escape && mm.editing) { e.Handled(true); SetEditing(false); return; }
        if (k == VK::Escape && mm.action.asking) { e.Handled(true); EndAsking(); return; }
        if (k == VK::Escape) { e.Handled(true); CloseMenu(); return; }
        if (mm.editing) return;
        // Position's pills, while they are out: left and right step the one under the pointer or the picked one
        if (mm.set.on && mm.set.open == 1 && (k == VK::Left || k == VK::Right || k == VK::Up || k == VK::Down)) {
            e.Handled(true);
            auto& s = mm.set;
            if (k == VK::Up || k == VK::Down) { s.stepKey = k == VK::Up && s.where ? 0 : 1; s.stepNav = true; }
            else {
                if (s.stepOver >= 0) s.stepKey = s.stepOver;
                else s.stepNav = true;
                if (s.stepKey == 0 && !s.where) s.stepKey = 1;
                StepperStep(s.stepKey, k == VK::Right);
            }
            StepperRings();
            return;
        }
        if (k == VK::Left || k == VK::Right) {
            e.Handled(true);
            if (!g_dev.dgpu) mm.keyPill = 1;
            if (mm.overPill >= 0) mm.keyPill = mm.overPill;
            else mm.keyNav = true;
            bool next = k == VK::Right;
            PillUi& p = mm.keyPill == 0 ? mm.gpu : mm.prof;
            if (!(next ? p.nextKey : p.prevKey).empty()) FlashButton(next ? p.next : p.prev);
            StepPill(mm.keyPill == 0, next);
            UpdateRings();
        } else if (k == VK::Up || k == VK::Down) {
            e.Handled(true);
            mm.keyPill = k == VK::Up && g_dev.dgpu ? 0 : 1;
            mm.keyNav = true;
            UpdateRings();
        }
    });
}

// it comes from the taskbar's side, and goes back there
static const wchar_t* SlideAxis(MenuUi& m) { return m.edge == kLeft || m.edge == kRight ? L"TranslateX" : L"TranslateY"; }
static double SlideSign(MenuUi& m) { return m.edge == kTop || m.edge == kLeft ? -1 : 1; }
static bool MenuIsOpen() { return g_menu && g_menu->open && !g_menu->closing; }

// items at rest (after the opening, or when it's cut short)
static void SettleRows() {
    for (auto& s : g_menu->slots) {
        s->side[0].box.Opacity(1);
        s->side[0].xf.TranslateY(0);
    }
}

static void OpenMenu() {
    if (!g_w) return;
    if (!g_menu) BuildMenu();
    auto& m = *g_menu;
    auto& w = *g_w;
    if (m.sb) { m.sb.Stop(); SettleRows(); }
    m.closing = false;
    ApplyScheme();                                 // Windows' accent may be another one by now
    RefreshMenu();

    m.popup.XamlRoot(w.root.XamlRoot());
    m.popup.ShouldConstrainToRootBounds(false);   // a separate window, so it can sit above the taskbar
    Layout();                                      // where the taskbar is now
    m.edge = w.edge;
    MONITORINFO mi{sizeof(mi)};
    m.screenH = GetMonitorInfo(MonitorFromWindow(w.bar, MONITOR_DEFAULTTONEAREST), &mi) ? (mi.rcMonitor.bottom - mi.rcMonitor.top) / w.root.XamlRoot().RasterizationScale() : 0;
    LayoutMenu(false);                             // for how large the card is drawn
    const double cardW = kCardW * m.fit.value;
    auto at = [](FrameworkElement const& e) { return e.TransformToVisual(nullptr).TransformBounds(wf::Rect{0, 0, (float)e.ActualWidth(), (float)e.ActualHeight()}); };
    wf::Rect me = at(w.root), tray = at(w.parent);
    double winW = w.root.XamlRoot().Size().Width, winH = w.root.XamlRoot().Size().Height;
    double x, y;                                    // the card's left edge; the stage's top
    if (m.edge == kLeft || m.edge == kRight) {
        // beside the taskbar, its foot level with the widget's; the whole stage stays on the screen
        x = m.edge == kLeft ? std::max(tray.X + tray.Width, me.X + me.Width) + 10 : std::min(tray.X, me.X) - 10 - cardW;
        double foot = std::max(8.0, winH - 8);
        y = std::clamp((double)me.Y + me.Height, std::min(kStageH, foot), foot) - kStageH;
    } else {
        x = std::clamp(me.X + me.Width / 2 - cardW / 2, kStageEm, std::max(kStageEm, winW - cardW - kStageEm));
        y = m.edge == kTop ? me.Y + me.Height + 14 - kStageEm : me.Y - kStageH - 10;
    }
    PlaceStage(m, x, winW);
    // it grows out of the widget
    m.stage.RenderTransformOrigin(m.edge == kLeft || m.edge == kRight
        ? wf::Point{(float)(DrawnX(m, m.cardX + (m.edge == kRight ? kCardW : 0)) / kStageW), (float)std::clamp((me.Y + me.Height / 2 - y) / kStageH, 0.0, 1.0)}
        : wf::Point{(float)(DrawnX(m, m.cardX + kCardW / 2) / kStageW), m.edge == kTop ? (float)(kStageEm / kStageH) : 1.0f});
    // a fresh start: not editing, the pad away, nothing asked
    ResetSettings(m);
    m.editing = m.padShown = m.sizing = m.settled = false;
    m.dragKey.clear();
    m.lastHover.clear();
    for (auto& s : m.slots) {                  // closed in the middle of a drag: put it down
        s->lift.Jump(0);
        for (auto& sd : s->side) sd.box.Opacity(1);
    }
    m.padGroup.Visibility(Visibility::Collapsed);
    m.padGroup.Opacity(0);
    m.editGlyph.Text(L"\xE70F");
    m.editGlyph.Foreground(Brush(cTextOff));
    AnimateColor(m.editBg, cTileOff, 1);
    if (m.action.asking || m.action.ultimate || m.action.install) EndAsking();
    m.action.hover = false;
    if (!m.action.frames.empty()) ShowFrame(m.action, m.action.frames[0]);      // the worst one first, every time
    if (m.tailTimer) { m.tailTimer.Stop(); m.tailTimer = nullptr; }
    m.lastSource.clear();
    SetTail(m.power, false, false);
    m.action.e.Jump(m.action.on ? 1 : 0);
    RefreshAdd(false);                             // and everything where the layout says
    m.popup.HorizontalOffset(x - DrawnX(m, m.cardX));
    m.popup.VerticalOffset(y);
    m.popup.IsOpen(true);
    m.open = true;
    SendCommand("pad 1");
    // keyboard: GPU pill picked, no ring until the arrow keys are used
    m.keyPill = g_dev.dgpu ? 0 : 1;
    m.overPill = -1;
    m.keyNav = false;
    UpdateRings();
    m.host.Focus(FocusState::Programmatic);
    // Each bar fills from empty as its own row rises: starting 60 ms into the row's entrance (rows come in
    // bottom first, 45 ms apart), 480 ms, the same cubic ease-in-out as the rest. Chevrons follow once
    // the fill has settled. Text is just set until the rows are up (see MenuSettled).
    m.openT0 = NowMs();
    for (BarPill* p : {&m.health, &m.power, &m.upd}) {
        double rowDelay = 40 + 45 * RowTurn(m, FindSlot(p == &m.health ? L"health" : p == &m.power ? L"power" : L"upd")->row);
        if (p->fillClip) { p->fillClip.StopAnimation(L"RightInset"); p->fillClip.RightInset((float)p->W); }
        p->fillTarget = -1;
        p->fillPx = 0;                         // the text colour starts from an empty bar
        p->slideDur = 0;
        p->openDelay = rowDelay + 60;
        p->openMs = 480;
        p->chevOn = false;
        if (p->chevFade) { p->chevFade.Stop(); p->chevFade = nullptr; }
        p->chev.Opacity(0);
        if (p->overClip) { p->overClip.StopAnimation(L"LeftInset"); p->overClip.LeftInset((float)p->W); }
        p->overTarget = -1;
        p->overX0 = -1;
        p->overShown = false;
        p->overFresh = true;                   // the hatch is placed at once; the fill's sweep reveals it
        p->sweepOpen = true;                   // one front sweeps the fill, hatch and chevrons in
        if (p->sweep) { p->sweep.StopAnimation(L"F"); p->sweep.InsertScalar(L"F", 0.0f); }
        if (p->chevInset) { p->chevInset.StopAnimation(L"RightInset"); p->chevInset.RightInset((float)p->W); }
    }
    RefreshBattery();
    RefreshUpdates();
    m.health.sweepOpen = m.power.sweepOpen = m.upd.sweepOpen = false;

    const double rowOff = m.edge == kTop ? -10 : 10;
    // rise + fade, rows following each other
    Anim::Storyboard sb;
    sb.Children().Append(DA(m.stage, L"Opacity", 0, 1, 180, 0, Anim::EasingMode::EaseInOut));
    sb.Children().Append(DA(m.cardXf, SlideAxis(m), 18 * SlideSign(m), 0, 320, 0, Anim::EasingMode::EaseInOut));
    sb.Children().Append(DA(m.cardXf, L"ScaleX", 0.94, 1, 320, 0, Anim::EasingMode::EaseInOut));
    sb.Children().Append(DA(m.cardXf, L"ScaleY", 0.94, 1, 320, 0, Anim::EasingMode::EaseInOut));
    for (auto& s : m.slots) {
        if (!HasKey(m.layout.shown, s->key) || !Available(s->key, m.batAvail)) continue;
        int i = RowTurn(m, s->row);                  // it grows out from the widget
        auto& sd = s->side[0];
        // A delayed animation leaves the property alone until it starts, so each row is hidden and
        // lowered first; otherwise it showed at full strength until its turn, then blinked out and in.
        if (AnimScale() > 0) {
            sd.box.Opacity(0);
            sd.xf.TranslateY(rowOff);
        }
        sb.Children().Append(DA(sd.box, L"Opacity", 0, 1, 220, 40 + 45 * i, Anim::EasingMode::EaseInOut));
        sb.Children().Append(DA(sd.xf, L"TranslateY", rowOff, 0, 260, 40 + 45 * i, Anim::EasingMode::EaseInOut));
    }
    sb.Completed([](auto&&, auto&&) {
        if (!g_menu || !g_menu->open || g_menu->closing) return;
        // plain values first, then let go of the animated ones (no frame in between), so edit mode can fade
        // and lift items directly
        SettleRows();
        if (g_menu->sb) { g_menu->sb.Stop(); g_menu->sb = nullptr; }
        g_menu->settled = true;
        RefreshBattery();                            // the rating slides in now
    });
    // the action bar plays again after the rows
    if (m.action.on) GrowAction(m.action, 40 + 45 * m.rowCount + 80);
    ArmFlip();
    m.sb = sb;
    sb.Begin();
    for (auto& s : m.scrollers) RefreshScroll(*s);
    for (auto& r : m.set.row) for (auto& s : r.lines) RefreshScroll(*s);
    if (m.action.line) RefreshScroll(*m.action.line);
}

static void CloseMenu(bool animate) {
    if (!g_menu || !g_menu->open || g_menu->closing) return;
    auto& m = *g_menu;
    for (bool gpu : {true, false})                 // closed right after a step: it was meant
        if (!(gpu ? m.gpu : m.prof).sent) ApplyPick(gpu);
    if (m.sb) { m.sb.Stop(); SettleRows(); }
    if (!animate || AnimScale() == 0) {
        m.popup.IsOpen(false);
        m.open = false;
        return;
    }
    m.closing = true;
    Anim::Storyboard sb;
    sb.Children().Append(DA(m.stage, L"Opacity", 1, 0, 150, 0, Anim::EasingMode::EaseInOut));
    sb.Children().Append(DA(m.cardXf, SlideAxis(m), 0, 12 * SlideSign(m), 160, 0, Anim::EasingMode::EaseInOut));
    sb.Children().Append(DA(m.cardXf, L"ScaleX", 1, 0.96, 160, 0, Anim::EasingMode::EaseInOut));
    sb.Children().Append(DA(m.cardXf, L"ScaleY", 1, 0.96, 160, 0, Anim::EasingMode::EaseInOut));
    sb.Completed([](auto&&, auto&&) {
        if (g_menu && g_menu->closing) {
            g_menu->popup.IsOpen(false);
            g_menu->open = false;
            g_menu->closing = false;
        }
    });
    m.sb = sb;
    sb.Begin();
}

static void ToggleMenu() {
    if (MenuIsOpen()) CloseMenu();
    else OpenMenu();
}

static void DestroyMenu() {
    if (!g_menu) return;
    if (g_menu->open) SendCommand("pad 0");
    StopMenuTick();
    try {
        for (auto* p : {&g_menu->gpu, &g_menu->prof}) if (p->pickTimer) p->pickTimer.Stop();
        if (g_menu->tailTimer) g_menu->tailTimer.Stop();
        if (g_menu->set.copyTimer) g_menu->set.copyTimer.Stop();
        if (g_menu->add.timer) g_menu->add.timer.Stop();
        if (g_menu->add.pulse) g_menu->add.pulse.Stop();
        if (g_menu->armTimer) g_menu->armTimer.Stop();
        for (auto& [k, t] : g_menu->own) SetTilePulse(*t, false);
        if (g_menu->action.flip) g_menu->action.flip.Stop();
        if (g_menu->action.markSb) g_menu->action.markSb.Stop();
        if (g_menu->action.warnSb) g_menu->action.warnSb.Stop();
        if (g_menu->action.pulse) g_menu->action.pulse.Stop();
        if (g_menu->sb) g_menu->sb.Stop();
        HideStripes(g_menu->gpu);
        HideStripes(g_menu->prof);
        SetTilePulse(g_menu->fn, false);
        g_menu->popup.IsOpen(false);
        g_menu->popup.Child(nullptr);
    } catch (...) {
    }
    g_menu.reset();
}

static void ApplyDevice(const JVal& m) {
    g_dev = ParseDevice(m);
    if (g_dev.hasLang && g_dev.lang != g_langPick) SetLanguage(g_dev.lang);
    EachCopy([] { UpdateTooltip(); });
    if (!g_menu) return;
    RefreshMenu();
    LayoutMenu(MenuSettled());
    RefreshSettings();
}

static void OnPipeLine(std::wstring line) {
    JVal m;
    if (!ParseJson(line, m)) return;
    std::wstring t = m[L"t"].str();
    if (t == L"state") {
        std::lock_guard<std::mutex> lk(g_lastStateMutex);
        g_lastStateLine = line;
    }
    if (t == L"icons") { TakeIcons(m); return; }
    if (t == L"scripts") { TakeScripts(m); return; }   // kept for a widget that comes later, too
    if (!g_w) return;
    if (t == L"state") { EachCopy([&] { ApplyState(m); }); RefreshSettings(); }
    else if (t == L"font") FontAnswer(m);
    else if (t == L"script") ScriptAnswer(m);
    else if (t == L"device") ApplyDevice(m);
    else if (t == L"reply") {
        if (m[L"cmd"].str() == L"diagnostics") CopiedDiagnostics(m[L"msg"].str() == L"copied");
    }
    else if (t == L"snap") EachCopy([] { Snap(); });
    else if (t == L"job") EachCopy([&] { Enqueue(m[L"job"]); });
    else if (t == L"swipe") {                    // a swipe the helper saw (1 right, -1 left)
        PadSwipe(m[L"dir"].num(0) > 0);
    }
    else if (t == L"updates") {
        // the helper is about to ask Windows for approval: let the prompt come to the front
        if (m[L"widgetPhase"].str() == L"approve" && g_w->updates[L"widgetPhase"].str() != L"approve") AllowSetForegroundWindow(ASFW_ANY);
        g_updatesNow = m;
        EachCopy([&] { g_w->updates = m; });
        VerifyWait();
        RefreshUpdates();
        RefreshAction();
    }
    else if (t == L"battery") {
        EachCopy([&] { g_w->battery = m; g_w->batApplying = m[L"applying"].num(-1) >= 0; });
        RefreshBattery();
        RefreshAction();
        RefreshSettings();
        EachCopy([] { UpdatePowerBar(); MaybeStartLimitWait(); });
    }
}

// What the helper sent before there was a widget (see PostToUi, which has nowhere to post then).
static void TakeEarly() {
    auto take = [](const wchar_t* t, JVal& m) {
        std::lock_guard<std::mutex> lk(g_lastStateMutex);
        return g_early.count(t) && ParseJson(g_early[t], m);
    };
    JVal u, i, s;
    if (g_updatesNow.t != JVal::Obj && take(L"updates", u)) g_updatesNow = u;
    if (!g_iconsKnown && take(L"icons", i)) TakeIcons(i);
    if (!g_scriptsMost && take(L"scripts", s)) TakeScripts(s);
}

static void RunKept() {
    if (!g_w) return;                          // Attach calls this once it is there
    std::deque<std::pair<ULONGLONG, std::wstring>> kept;
    {
        std::lock_guard<std::mutex> lk(g_keptMutex);
        kept.swap(g_kept);
    }
    for (auto& [at, line] : kept)
        if (GetTickCount64() - at < 60000) OnPipeLine(line);
}

static void OnConnectionChanged(bool) {
    if (!g_w) return;
    EachCopy([] {
        UpdateGlyphTarget();
        EnsureRendering();
        UpdateTooltip();
        Render();
    });
    if (!g_connected && g_add.phase != L"done") g_add.phase.clear();      // no answer will come
    RefreshMenu();
    RefreshSettings();
    RefreshAdd(MenuSettled());
}

// ============================================================================================
// Taskbar access (taskbar.dll symbols; XamlRoot from the taskbar window)
// ============================================================================================

using GetTaskbarHost_t = void*(WINAPI*)(void* pThis, void** result);
static GetTaskbarHost_t CTaskBand_GetTaskbarHost;
static GetTaskbarHost_t CSecondaryTaskBand_GetTaskbarHost;
static void* CSecondaryTaskBand_ITaskListWndSite_vftable;
static void* CTaskBand_ITaskListWndSite_vftable;
static void* TaskbarHost_FrameHeight;
using Decref_t = void(WINAPI*)(void* pThis);
static Decref_t RefCountBase_Decref;

// ---- resilience: Windows updates change what's below ----
// Nothing here may take explorer down or fail silently. Every address is checked before it is read, every
// lookup has a second way, and what still fails gets a code (SetProblem) that the helper turns into a
// notification, or the menu into a line in its Pending actions bar:
//   symbols   T1  the taskbar's details couldn't be looked up (offline right after an update): retried
//   taskband  T2  they are gone or have moved: no way in
//   place     T3  no tray area to sit in, not even a backup spot
//   error     T4  an exception while joining
//   paused    T5  explorer closed twice while the widget was joining: off until asked
//   backup    B1  in the taskbar, but not in its usual spot
static std::atomic<int> g_symbols{1};            // 0 found, 1 couldn't be looked up, 2 not in this Windows
static std::atomic<bool> g_useFallback{false};   // the usual way failed for 10 s: try the others too
static std::atomic<const char*> g_attachFail{"taskband"};
static std::atomic<bool> g_paused{false};
static std::atomic<double> g_guardAt{0};

static bool Readable(const void* p, size_t n) {
    MEMORY_BASIC_INFORMATION mi{};
    if (!p || !VirtualQuery(p, &mi, sizeof(mi)) || mi.State != MEM_COMMIT || (mi.Protect & (PAGE_NOACCESS | PAGE_GUARD))) return false;
    return (const BYTE*)p + n <= (const BYTE*)mi.BaseAddress + mi.RegionSize;
}
static bool IsCode(const void* p) {
    MEMORY_BASIC_INFORMATION mi{};
    return p && VirtualQuery(p, &mi, sizeof(mi)) && mi.State == MEM_COMMIT && mi.Type == MEM_IMAGE &&
           (mi.Protect & (PAGE_EXECUTE | PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY));
}
// An object whose methods can be called. strict: all six of IInspectable's, in a module that has XAML objects.
static bool IsComObject(void* obj, bool strict) {
    if (!Readable(obj, sizeof(void*))) return false;
    void** vt = *(void***)obj;
    if (!Readable(vt, 6 * sizeof(void*)) || !IsCode(vt[0])) return false;
    if (!strict) return true;
    HMODULE first = nullptr;
    for (int i = 0; i < 6; i++) {
        HMODULE m = nullptr;
        if (!IsCode(vt[i]) || !GetModuleHandleEx(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                                                 (LPCWSTR)vt[i], &m) || (i && m != first)) return false;
        first = m;
    }
    for (auto n : {L"Taskbar.View.dll", L"ExplorerExtensions.dll", L"Windows.UI.Xaml.dll"})
        if (first == GetModuleHandle(n)) return true;
    return false;
}

// Two explorer crashes in a row while joining, on the same Windows and mod version: stay out until asked.
// Marked before each risky try, cleared once explorer has lived 10 s past it. Explorer also dies when Windows
// restarts or signs out, which is no crash: marks count only within one sign-in, and none are made while
// Windows is ending (before 0.37.0, restarting within 10 s of joining could keep the widget out of the next boot).
static std::wstring SessionKey() {
    // when this boot began (the key is made afresh each time), and this sign-in's own number
    FILETIME ft{};
    HKEY k;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"HARDWARE\\DESCRIPTION\\System\\CentralProcessor\\0", 0, KEY_READ, &k) == ERROR_SUCCESS) {
        RegQueryInfoKeyW(k, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, &ft);
        RegCloseKey(k);
    }
    TOKEN_STATISTICS ts{};
    DWORD n = 0;
    HANDLE t;
    if (OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &t)) {
        GetTokenInformation(t, TokenStatistics, &ts, sizeof(ts), &n);
        CloseHandle(t);
    }
    WCHAR b[64];
    swprintf(b, ARRAYSIZE(b), L"%08x%08x-%x", (unsigned)ft.dwHighDateTime, (unsigned)ft.dwLowDateTime, (unsigned)ts.AuthenticationId.LowPart);
    return b;
}
static bool WindowsEnding() { return GetSystemMetrics(SM_SHUTTINGDOWN) != 0; }
static std::wstring GuardKey() {
    WCHAR build[32]{};
    DWORD ubr = 0, n = sizeof(build), n2 = sizeof(ubr);
    const wchar_t* k = L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion";
    RegGetValueW(HKEY_LOCAL_MACHINE, k, L"CurrentBuildNumber", RRF_RT_REG_SZ, nullptr, build, &n);
    RegGetValueW(HKEY_LOCAL_MACHINE, k, L"UBR", RRF_RT_REG_DWORD, nullptr, &ubr, &n2);
    return std::wstring(build) + L"." + std::to_wstring(ubr) + L" " WH_MOD_VERSION L" " + SessionKey() + L" ";
}
static int GuardCount() {
    WCHAR v[128]{};
    Wh_GetStringValue(L"joining", v, ARRAYSIZE(v));
    std::wstring s = v, key = GuardKey();
    return s.size() > key.size() && s.rfind(key, 0) == 0 ? _wtoi(s.c_str() + key.size()) : 0;
}
static void GuardMark() {
    if (WindowsEnding()) return;
    if (g_guardAt == 0) Wh_SetStringValue(L"joining", (GuardKey() + std::to_wstring(GuardCount() + 1)).c_str());
    g_guardAt = NowMs();
}
static void GuardClear() {
    g_guardAt = 0;
    Wh_SetStringValue(L"joining", L"");
}

// 0 found, 1 couldn't be looked up, 2 not in this Windows
static int HookTaskbarDllSymbols() {
    HMODULE module = LoadLibraryExW(L"taskbar.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!module) {
        Wh_Log(L"taskbar.dll not loaded");
        return 1;
    }
    WindhawkUtils::SYMBOL_HOOK hooks[] = {
        {{LR"(const CTaskBand::`vftable'{for `ITaskListWndSite'})"}, (void**)&CTaskBand_ITaskListWndSite_vftable, nullptr, true},
        {{LR"(public: virtual class std::shared_ptr<class TaskbarHost> __cdecl CTaskBand::GetTaskbarHost(void)const )"},
         (void**)&CTaskBand_GetTaskbarHost, nullptr, true},
        // secondary taskbars (other displays) have their own task band class; optional
        {{LR"(const CSecondaryTaskBand::`vftable'{for `ITaskListWndSite'})"}, (void**)&CSecondaryTaskBand_ITaskListWndSite_vftable, nullptr, true},
        {{LR"(public: virtual class std::shared_ptr<class TaskbarHost> __cdecl CSecondaryTaskBand::GetTaskbarHost(void)const )"},
         (void**)&CSecondaryTaskBand_GetTaskbarHost, nullptr, true},
        {{LR"(public: int __cdecl TaskbarHost::FrameHeight(void)const )"}, (void**)&TaskbarHost_FrameHeight, nullptr, true},
        {{LR"(public: void __cdecl std::_Ref_count_base::_Decref(void))"}, (void**)&RefCountBase_Decref, nullptr, true},
    };
    // all optional, to tell "couldn't look" (try again later) from "looked, not there" (a changed Windows)
    if (!WindhawkUtils::HookSymbols(module, hooks, ARRAYSIZE(hooks))) return 1;
    return CTaskBand_ITaskListWndSite_vftable && CTaskBand_GetTaskbarHost ? 0 : 2;
}

static size_t TaskbarElementOffset() {
    // TaskbarHost::FrameHeight starts with: sub rsp,imm8 ; add rcx,<offset> -> the stored element's offset
    const BYTE* b = (const BYTE*)TaskbarHost_FrameHeight;
    if (b && b[0] == 0x48 && b[1] == 0x83 && b[2] == 0xEC && b[4] == 0x48 && b[5] == 0x83 && b[6] == 0xC1 && b[7] <= 0x7F)
        return b[7];
    return 0x10;
}

static XamlRoot GetTaskbarXamlRoot(HWND hTaskbar) {
    // The primary taskbar's task band hangs off its "TaskbandHWND" property (CTaskBand); a secondary
    // taskbar's is the WorkerW child of its window (CSecondaryTaskBand). Either one hands out the
    // TaskbarHost that holds the XAML.
    WCHAR cls[32]{};
    GetClassName(hTaskbar, cls, ARRAYSIZE(cls));
    bool secondary = _wcsicmp(cls, L"Shell_SecondaryTrayWnd") == 0;
    void* vft = secondary ? CSecondaryTaskBand_ITaskListWndSite_vftable : CTaskBand_ITaskListWndSite_vftable;
    GetTaskbarHost_t getHost = secondary ? CSecondaryTaskBand_GetTaskbarHost : CTaskBand_GetTaskbarHost;
    if (!vft || !getHost) return nullptr;
    HWND hTaskSw = secondary ? FindWindowEx(hTaskbar, nullptr, L"WorkerW", nullptr) : (HWND)GetProp(hTaskbar, L"TaskbandHWND");
    if (!hTaskSw) return nullptr;
    void* taskBand = (void*)GetWindowLongPtr(hTaskSw, 0);
    if (!taskBand) return nullptr;
    void** p = (void**)taskBand;
    for (int i = 0;; i++, p++) {
        if (i > 20 || !Readable(p, sizeof(void*))) return nullptr;
        if (*p == vft) break;
    }
    void* host[2]{};
    getHost(p, host);
    if (!host[0]) return nullptr;
    XamlRoot result{nullptr};
    auto tryAt = [&](size_t offset, bool strict) {
        void** at = (void**)((BYTE*)host[0] + offset);
        if (!Readable(at, sizeof(void*)) || !IsComObject(*at, strict)) return false;
        FrameworkElement el{nullptr};
        if (SUCCEEDED(((IUnknown*)*at)->QueryInterface(winrt::guid_of<FrameworkElement>(), winrt::put_abi(el))) && el)
            result = el.XamlRoot();
        return result != nullptr;
    };
    if (!tryAt(TaskbarElementOffset(), false) && g_useFallback)       // it moved: look through the start of the object
        for (size_t o = 0x08; o <= 0x80; o += 8)
            if (tryAt(o, true)) { Wh_Log(L"taskbar element found at 0x%X", (unsigned)o); break; }
    if (host[1] && RefCountBase_Decref) RefCountBase_Decref(host[1]);
    return result;
}

// ---- which taskbars: see "where Orbit shows" ----
// Windows has one taskbar on each display (with its own setting "show my taskbar on all displays"). The watch thread
// works out which of them should have Orbit (MakePlan), and the taskbars' thread puts it there (ApplyPlan).
// Smart: on the main display; while a full-screen app covers that one's taskbar, on the next display's that is free. It
// is checked four times a second, and Orbit appears there at once. When the full-screen app ends, it is back on the main
// display at once too, but full screen is often left for a moment only (Task View, another window, a look at the
// desktop), so the other one stays kLinger longer: full screen again by then, and it never left.
// A secondary taskbar that can't take it (no tray area) is left out after two tries.
static constexpr double kLinger = 4000;              // ms
static std::atomic<HWND> g_targetTaskbar{nullptr};   // where the first one goes (null: primary)
static std::atomic<HWND> g_leadBar{nullptr};         // the leading one's taskbar
static std::atomic<HWND> g_otherBar{nullptr};        // where one is staying on for a moment
static std::atomic<bool> g_unsettled{false};         // some are still to go, or to come
static std::atomic<bool> g_closely{false};           // Smart, with somewhere to go
static std::atomic<bool> g_animateIn{false};         // the next one to join arrives: animate it in

static void EnumTaskbars(std::vector<HWND>& primary, std::vector<HWND>& secondary) {
    struct L { std::vector<HWND>* p; std::vector<HWND>* s; } l{&primary, &secondary};
    EnumWindows(
        [](HWND h, LPARAM lp) -> BOOL {
            DWORD pid = 0;
            WCHAR cls[32];
            if (!GetWindowThreadProcessId(h, &pid) || pid != GetCurrentProcessId()) return TRUE;
            if (!GetClassName(h, cls, ARRAYSIZE(cls))) return TRUE;
            auto* l = (L*)lp;
            if (_wcsicmp(cls, L"Shell_TrayWnd") == 0) l->p->push_back(h);
            else if (_wcsicmp(cls, L"Shell_SecondaryTrayWnd") == 0) l->s->push_back(h);
            return TRUE;
        },
        (LPARAM)&l);
}

static HWND PrimaryTaskbar() {
    std::vector<HWND> p, s;
    EnumTaskbars(p, s);
    return p.empty() ? nullptr : p[0];
}

// Is this the explorer with the taskbar (or was it)? Another one leaves the helper and the crash count alone.
static bool OwnTaskbar() {
    static std::atomic<bool> own{false};
    if (!own && PrimaryTaskbar()) own = true;
    return own;
}

// where the first one goes
static HWND FindTaskbarWnd() {
    HWND t = g_targetTaskbar.load();
    if (t && IsWindow(t)) return t;
    return PrimaryTaskbar();
}

// invisible although "visible": another virtual desktop, a suspended Store app, a hidden shell overlay
static bool IsCloaked(HWND h) {
    using Get_t = HRESULT(WINAPI*)(HWND, DWORD, PVOID, DWORD);
    static Get_t get = [] {
        HMODULE m = LoadLibraryExW(L"dwmapi.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        return m ? (Get_t)GetProcAddress(m, "DwmGetWindowAttribute") : nullptr;
    }();
    DWORD v = 0;
    return get && SUCCEEDED(get(h, 14 /* DWMWA_CLOAKED */, &v, sizeof(v))) && v != 0;
}

// Is a full-screen window over this taskbar? Decided by the stacking order, not by which window is active:
// Windows drops a display's taskbar below a full-screen app and leaves it there while you work on another
// display. (Watching the active window brought the widget back behind the app as soon as something on the
// other display was clicked.) Windows are listed top to bottom, so whichever comes first decides.
static bool TaskbarCovered(HWND taskbar) {
    MONITORINFO mi{sizeof(mi)};
    if (!GetMonitorInfo(MonitorFromWindow(taskbar, MONITOR_DEFAULTTONEAREST), &mi)) return false;
    struct S { HWND taskbar; RECT m; bool covered; } s{taskbar, mi.rcMonitor, false};
    EnumWindows(
        [](HWND h, LPARAM lp) -> BOOL {
            auto& s = *(S*)lp;
            if (h == s.taskbar) return FALSE;                       // nothing over it
            RECT r;
            if (!IsWindowVisible(h) || IsIconic(h) || !GetWindowRect(h, &r)) return TRUE;
            const RECT& m = s.m;
            if (r.left > m.left || r.top > m.top || r.right < m.right || r.bottom < m.bottom) return TRUE;
            // screen-wide overlays (recorders, chat, Windows' own) are click-through, tool or no-activate
            // windows; explorer's own (Task View) don't count either
            if (GetWindowLong(h, GWL_EXSTYLE) & (WS_EX_TRANSPARENT | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE)) return TRUE;
            DWORD pid = 0;
            GetWindowThreadProcessId(h, &pid);
            if (pid == GetCurrentProcessId() || IsCloaked(h)) return TRUE;
            // a captioned window reaching past the monitor's edges is a maximised one (auto-hide taskbar)
            if ((GetWindowLong(h, GWL_STYLE) & WS_CAPTION) == WS_CAPTION && !EqualRect(&r, &m)) return TRUE;
            s.covered = true;
            return FALSE;
        },
        (LPARAM)&s);
    return s.covered;
}

// what Windows calls the displays these taskbars are on
static std::vector<Display> ReadDisplays(std::vector<HWND> const& bars) {
    std::vector<Display> v;
    std::vector<DISPLAYCONFIG_PATH_INFO> paths;
    std::vector<DISPLAYCONFIG_MODE_INFO> modes;
    UINT32 np = 0, nm = 0;
    if (GetDisplayConfigBufferSizes(QDC_ONLY_ACTIVE_PATHS, &np, &nm) == ERROR_SUCCESS) {
        paths.resize(np);
        modes.resize(nm);
        if (QueryDisplayConfig(QDC_ONLY_ACTIVE_PATHS, &np, paths.data(), &nm, modes.data(), nullptr) != ERROR_SUCCESS) np = 0;
        paths.resize(np);
    }
    for (HWND h : bars) {
        MONITORINFOEXW mi{};
        mi.cbSize = sizeof(mi);
        GetMonitorInfoW(MonitorFromWindow(h, MONITOR_DEFAULTTONEAREST), &mi);
        Display d{h, mi.szDevice, L"", false};
        for (auto& p : paths) {
            DISPLAYCONFIG_SOURCE_DEVICE_NAME src{};
            src.header = {DISPLAYCONFIG_DEVICE_INFO_GET_SOURCE_NAME, sizeof(src), p.sourceInfo.adapterId, p.sourceInfo.id};
            if (DisplayConfigGetDeviceInfo(&src.header) != ERROR_SUCCESS || wcscmp(src.viewGdiDeviceName, mi.szDevice)) continue;
            DISPLAYCONFIG_TARGET_DEVICE_NAME t{};
            t.header = {DISPLAYCONFIG_DEVICE_INFO_GET_TARGET_NAME, sizeof(t), p.targetInfo.adapterId, p.targetInfo.id};
            if (DisplayConfigGetDeviceInfo(&t.header) != ERROR_SUCCESS) continue;
            if (*t.monitorDevicePath) d.id = t.monitorDevicePath;
            d.name = t.monitorFriendlyDeviceName;
            d.builtIn = t.outputTechnology == DISPLAYCONFIG_OUTPUT_TECHNOLOGY_INTERNAL || t.outputTechnology == DISPLAYCONFIG_OUTPUT_TECHNOLOGY_DISPLAYPORT_EMBEDDED ||
                        t.outputTechnology == DISPLAYCONFIG_OUTPUT_TECHNOLOGY_LVDS || t.outputTechnology == DISPLAYCONFIG_OUTPUT_TECHNOLOGY_UDI_EMBEDDED;
            break;
        }
        if (d.name.empty()) d.name = d.id.substr(d.id.find_last_of(L'\\') + 1).substr(0, 24);
        v.push_back(d);
    }
    // two alike: numbered
    for (size_t i = 0; i < v.size(); i++) {
        int same = 0, at = 0;
        for (size_t k = 0; k < v.size(); k++) if (v[k].name == v[i].name && v[k].builtIn == v[i].builtIn) { same++; if (k <= i) at++; }
        if (same > 1 && at > 1) v[i].name += L" (" + std::to_wstring(at) + L")";
    }
    return v;
}

struct Plan {
    std::vector<HWND> want, covered;       // the taskbars to be on; those under a full-screen app
    HWND pick = nullptr;                   // the leading one's
    bool smart = false, chosen = false;
    std::wstring displays;
};
static bool Same(Plan const& a, Plan const& b) { return a.want == b.want && a.covered == b.covered && a.pick == b.pick && a.smart == b.smart && a.displays == b.displays; }

static Plan MakePlan() {
    Plan plan;
    plan.chosen = g_chosen.exchange(false);
    std::vector<HWND> p, s;
    EnumTaskbars(p, s);
    if (p.empty()) return plan;
    HWND primary = p[0];
    // the others from left to right; one on a thread of its own couldn't share anything with the rest
    std::vector<HWND> bars{primary};
    auto left = [](HWND h) { RECT r{}; GetWindowRect(h, &r); return r.left; };
    std::sort(s.begin(), s.end(), [&](HWND a, HWND b) { return left(a) < left(b); });
    {
        std::lock_guard<std::mutex> lk(g_displayMutex);
        for (HWND h : s)
            if (IsWindowVisible(h) && !g_noPlace.count(h) && GetWindowThreadProcessId(h, nullptr) == GetWindowThreadProcessId(primary, nullptr)) bars.push_back(h);
    }
    static std::wstring known;                         // read again only when they change
    std::wstring now;
    for (HWND h : bars) {
        MONITORINFOEXW mi{};
        mi.cbSize = sizeof(mi);
        GetMonitorInfoW(MonitorFromWindow(h, MONITOR_DEFAULTTONEAREST), &mi);
        now += std::to_wstring((ULONG_PTR)h) + mi.szDevice + std::to_wstring(mi.rcMonitor.left) + L"," + std::to_wstring(mi.rcMonitor.right) + L"|";
    }
    if (now != known) {
        auto d = ReadDisplays(bars);
        std::lock_guard<std::mutex> lk(g_displayMutex);
        g_displays = d;
        known = now;
    }
    plan.displays = known;
    std::wstring mainId;
    HWND main = primary;
    for (auto& d : Displays(mainId)) if (d.id == mainId) main = d.bar;

    int shows = g_shows;
    plan.smart = shows == kSmart;
    plan.pick = main;
    g_closely = plan.smart && bars.size() > 1;
    if (shows == kAll) { plan.want = bars; return plan; }
    if (g_closely) {
        for (HWND h : bars) if (TaskbarCovered(h)) plan.covered.push_back(h);
        auto free = [&](HWND h) { return std::find(plan.covered.begin(), plan.covered.end(), h) == plan.covered.end(); };
        if (!free(main)) {
            // where it is already, or still is, before any other
            std::vector<HWND> order{g_leadBar.load(), g_otherBar.load()};
            order.insert(order.end(), bars.begin(), bars.end());
            for (HWND h : order) if (h && std::find(bars.begin(), bars.end(), h) != bars.end() && free(h)) { plan.pick = h; break; }
        }
    }
    plan.want = {plan.pick};
    return plan;
}

using RunProc = void(WINAPI*)(void*);
static bool RunFromWindowThread(HWND hWnd, RunProc proc, void* param) {
    static const UINT msg = RegisterWindowMessage(L"Windhawk_RunFromWindowThread_" WH_MOD_ID);
    struct P { RunProc proc; void* param; } p{proc, param};
    DWORD tid = GetWindowThreadProcessId(hWnd, nullptr);
    if (!tid) return false;
    if (tid == GetCurrentThreadId()) {
        proc(param);
        return true;
    }
    HHOOK hook = SetWindowsHookEx(
        WH_CALLWNDPROC,
        [](int code, WPARAM wp, LPARAM lp) -> LRESULT {
            if (code == HC_ACTION) {
                auto* cwp = (CWPSTRUCT*)lp;
                if (cwp->message == msg) {
                    auto* pp = (P*)cwp->lParam;
                    pp->proc(pp->param);
                }
            }
            return CallNextHookEx(nullptr, code, wp, lp);
        },
        nullptr, tid);
    if (!hook) return false;
    SendMessage(hWnd, msg, 0, (LPARAM)&p);
    UnhookWindowsHookEx(hook);
    return true;
}

// ============================================================================================
// Visual tree: find the tray, insert / remove the widget
// ============================================================================================

static FrameworkElement FindByName(DependencyObject e, const wchar_t* name, int depth = 0) {
    if (!e || depth > 40) return nullptr;
    int n = Media::VisualTreeHelper::GetChildrenCount(e);
    for (int i = 0; i < n; i++) {
        auto c = Media::VisualTreeHelper::GetChild(e, i);
        if (auto fe = c.try_as<FrameworkElement>(); fe && fe.Name() == name) return fe;
        if (auto r = FindByName(c, name, depth + 1)) return r;
    }
    return nullptr;
}

static FrameworkElement FindByClass(DependencyObject e, const wchar_t* cls, int depth = 0) {
    if (!e || depth > 40) return nullptr;
    int n = Media::VisualTreeHelper::GetChildrenCount(e);
    for (int i = 0; i < n; i++) {
        auto c = Media::VisualTreeHelper::GetChild(e, i);
        if (auto fe = c.try_as<FrameworkElement>(); fe && winrt::get_class_name(fe) == cls) return fe;
        if (auto r = FindByClass(c, cls, depth + 1)) return r;
    }
    return nullptr;
}

// Where the widget goes: the tray's grid, by its name. If Windows renames it: the first grid with something in
// it inside the tray, by the tray's type. If that is gone too: over the taskbar's own grid, left of where the
// tray's window says it starts (backup).
static Controls::Panel FindPlace(FrameworkElement const& content, bool fallback, bool& backup) {
    backup = false;
    if (auto p = FindByName(content, L"SystemTrayFrameGrid").try_as<Controls::Panel>()) return p;
    if (!fallback) return nullptr;
    if (auto tray = FindByClass(content, L"SystemTray.SystemTrayFrame")) {
        auto g = FindByClass(tray, L"Windows.UI.Xaml.Controls.Grid").try_as<Controls::Panel>();
        if (g && g.Children().Size() > 1) return g;
    }
    backup = true;
    if (auto g = content.try_as<Controls::Grid>()) return g;
    return FindByClass(content, L"Windows.UI.Xaml.Controls.Grid").try_as<Controls::Panel>();
}
static void PlaceBackup() {
    auto& w = *g_w;
    if (!w.backup) return;
    if (w.sideways) {                              // above where the tray's window says it starts
        double up = 420;
        RECT bar, tray;
        HWND t = w.bar ? FindWindowEx(w.bar, nullptr, L"TrayNotifyWnd", nullptr) : nullptr;
        if (t && GetWindowRect(w.bar, &bar) && GetWindowRect(t, &tray) && tray.top > bar.top && tray.bottom > tray.top)
            up = (bar.bottom - tray.top) / w.xamlRoot.RasterizationScale() + 8;
        w.root.HorizontalAlignment(HorizontalAlignment::Center);
        w.root.VerticalAlignment(VerticalAlignment::Bottom);
        w.root.Margin(Thickness{0, 0, 0, up});
        return;
    }
    double right = 420;
    RECT bar, tray;
    HWND h = w.bar, t = h ? FindWindowEx(h, nullptr, L"TrayNotifyWnd", nullptr) : nullptr;
    if (t && GetWindowRect(h, &bar) && GetWindowRect(t, &tray) && tray.left > bar.left && tray.right > tray.left)
        right = (bar.right - tray.left) / w.xamlRoot.RasterizationScale() + 8;
    w.root.HorizontalAlignment(HorizontalAlignment::Right);
    w.root.VerticalAlignment(VerticalAlignment::Center);
    w.root.Margin(Thickness{0, 0, right, 0});
}

static std::atomic<bool> g_attached{false};
static void WINAPI InjectProc(void*);
static DispatcherTimer g_placeTimer{nullptr};        // another place was picked: they move a moment after the last step
int g_placing = 0;                            // 1 picked, 2 folded away, on its way to the new place

static Widget* CopyOn(HWND bar) {
    for (auto& c : g_copies) if (c->bar == bar) return c.get();
    return nullptr;
}

// after any change: what the watch thread needs to know
static void NoteCopies() {
    g_attached = !g_copies.empty();
    g_leadBar = g_lead ? g_lead->bar : nullptr;
    HWND other = nullptr;
    for (auto& c : g_copies) if (c->leaveAt > 0) { other = c->bar; g_unsettled = true; }
    g_otherBar = other;
}

static void SetLead(Widget* w) {
    if (w == g_lead) return;
    DestroyMenu();                                     // it belongs to the taskbar it was opened from
    g_lead = g_w = w;
    NoteCopies();
}

// out of its place in the tray, which gets its column back
static void Unplace(Widget& w) {
    if (!w.parent) return;
    if (w.sizeToken) w.parent.SizeChanged(w.sizeToken);
    w.sizeToken = {};
    if (auto sp = w.parent.try_as<Controls::StackPanel>(); sp && w.orientToken)
        sp.UnregisterPropertyChangedCallback(Controls::StackPanel::OrientationProperty(), w.orientToken);
    w.orientToken = 0;
    auto kids = w.parent.Children();
    uint32_t idx;
    if (kids.IndexOf(w.root, idx)) kids.RemoveAt(idx);
    if (auto grid = w.parent.try_as<Controls::Grid>(); grid && w.column) {
        auto cols = grid.ColumnDefinitions();
        if (cols.IndexOf(w.column, idx)) {
            cols.RemoveAt(idx);
            for (auto& [fe, c] : w.shifted)            // unless Windows has moved it since
                if (Controls::Grid::GetColumn(fe) == c) Controls::Grid::SetColumn(fe, c - 1);
        }
    }
    w.column = nullptr;
    w.shifted.clear();
}

static void RemoveWidget() {
    if (!g_w) return;
    auto& w = *g_w;
    try {
        if (w.rendering) Media::CompositionTarget::Rendering(w.renderToken);
        w.rendering = false;
        if (w.glyphPulse) { w.glyphPulse.Stop(); w.glyphPulse = nullptr; }
        if (w.root && w.tapToken) w.root.Tapped(w.tapToken);
        if (w.root && w.rightTapToken) w.root.RightTapped(w.rightTapToken);
        Unplace(w);
    } catch (...) {
        Wh_Log(L"remove: exception");
    }
    if (Leads()) DestroyMenu();
    bool led = Leads();
    std::erase_if(g_copies, [&w](auto& c) { return c.get() == &w; });
    if (led) {
        g_lead = g_copies.empty() ? nullptr : g_copies[0].get();
        for (auto& c : g_copies) if (c->leaveAt == 0) { g_lead = c.get(); break; }
    }
    g_w = g_lead;
    if (g_copies.empty()) {
        if (g_placeTimer) { g_placeTimer.Stop(); g_placeTimer = nullptr; }
        g_placing = 0;
    }
    NoteCopies();
    Wh_Log(L"widget removed (%d left)", (int)g_copies.size());
}
static void RemoveAll() { while (!g_copies.empty()) { On on(g_copies.back().get()); RemoveWidget(); } }

// a secondary taskbar couldn't take the widget: left out after two tries
static void InjectFailedOn(HWND h) {
    if (!h || h == PrimaryTaskbar()) return;
    static std::map<HWND, int> fails;
    if (++fails[h] < 2) return;
    fails.erase(h);
    std::lock_guard<std::mutex> lk(g_displayMutex);
    g_noPlace.insert(h);
    Wh_Log(L"a secondary taskbar has no place for the widget");
}

// a taskbar with the widget in it (for running something on their thread)
static HWND CurrentTaskbarWnd() {
    HWND c = g_leadBar.load();
    return c && IsWindow(c) ? c : FindTaskbarWnd();
}

// w.root into the tray, at the place that is picked
static const wchar_t* Place(Widget& w, Controls::Panel const& panel) {
    // beforeTrayIcons: the very first slot of the tray (left of the ^ arrow and the icons)
    const wchar_t* targetName = g_position == L"beforeClock"           ? L"NotificationCenterButton"
                                : g_position == L"beforeQuickSettings" ? L"ControlCenterButton"
                                                                       : L"(first)";
    FrameworkElement target{nullptr};
    auto kids = panel.Children();
    for (auto k : kids)
        if (auto fe = k.try_as<FrameworkElement>(); fe && fe.Name() == targetName) target = fe;
    // a taskbar without Wi-Fi and volume (every one but the main one's): left of its clock then
    if (!target && g_position == L"beforeQuickSettings")
        for (auto k : kids)
            if (auto fe = k.try_as<FrameworkElement>(); fe && fe.Name() == L"NotificationCenterButton") target = fe;
    if (w.backup) {
        if (auto grid = panel.try_as<Controls::Grid>()) {
            Controls::Grid::SetColumnSpan(w.root, std::max<int>(1, grid.ColumnDefinitions().Size()));
            Controls::Grid::SetRowSpan(w.root, std::max<int>(1, grid.RowDefinitions().Size()));
        }
        PlaceBackup();
        kids.Append(w.root);
    } else if (auto grid = panel.try_as<Controls::Grid>()) {
        int col = target ? Controls::Grid::GetColumn(target) : 0;
        for (auto k : kids) {
            auto fe = k.try_as<FrameworkElement>();
            if (!fe) continue;
            int c = Controls::Grid::GetColumn(fe);
            if (c >= col) { Controls::Grid::SetColumn(fe, c + 1); w.shifted.push_back({fe, c + 1}); }
        }
        w.column = Controls::ColumnDefinition();
        w.column.Width(GridLengthHelper::Auto());
        auto cols = grid.ColumnDefinitions();
        if ((int)cols.Size() >= col) cols.InsertAt(col, w.column);
        else cols.Append(w.column);
        w.columnIndex = col;
        Controls::Grid::SetColumn(w.root, col);
        Controls::Grid::SetRowSpan(w.root, std::max<int>(1, grid.RowDefinitions().Size()));
        kids.Append(w.root);
    } else {
        uint32_t idx = 0;
        if (!target || !kids.IndexOf(target, idx)) idx = 0;
        kids.InsertAt(idx, w.root);
    }
    w.parent = panel;
    w.placedAt = NowMs();
    w.sizeToken = panel.SizeChanged([p = &w](auto&&, auto&&) {
        if (Here(p)) { On on(p); Layout(); }
    });
    // moved to another edge: the tray turns, and the widget with it, before anything is measured
    if (auto sp = panel.try_as<Controls::StackPanel>())
        w.orientToken = sp.RegisterPropertyChangedCallback(Controls::StackPanel::OrientationProperty(), [p = &w](auto&&, auto&&) {
            try { if (Here(p)) { On on(p); Layout(); } } catch (...) { Wh_Log(L"turning: exception"); }
        });
    return targetName;
}

// Another place in the tray was picked: they fold away and come out there, a moment after the last step. The menu stays.
static void PlaceSoon() {
    if (g_copies.empty()) return;
    if (g_placeTimer) g_placeTimer.Stop();
    g_placeTimer = DispatcherTimer();
    g_placing = std::max(g_placing, 1);
    g_placeTimer.Interval(std::chrono::milliseconds(700));
    g_placeTimer.Tick([](auto&&, auto&&) {
        if (!g_placeTimer) return;
        g_placeTimer.Stop();
        if (g_placing == 1) {
            g_placing = 2;
            EachCopy([] { if (!g_w->leaving) { g_w->appear.Set(0, 420, InOutSine); EnsureRendering(); } });
            g_placeTimer.Interval(std::chrono::milliseconds((int)(440 * AnimScale()) + 1));
            g_placeTimer.Start();
            return;
        }
        g_placing = 0;
        g_placeTimer = nullptr;
        EachCopy([] {
            auto& w = *g_w;
            if (w.leaving) return;
            try {
                auto panel = w.parent;
                Unplace(w);
                Place(w, panel);
                w.appear.Set(1, 600, InOutSine);
                EnsureRendering();
                Layout();
            } catch (...) {
                Wh_Log(L"placing: exception");
                HWND h = w.bar;
                RemoveWidget();
                InjectProc(h);
            }
        });
        RefreshSettings();
    });
    g_placeTimer.Start();
}

// puts one in the taskbar at (null: the first one's)
static void WINAPI InjectProc(void* at) {
    HWND hTaskbar = at ? (HWND)at : FindTaskbarWnd();
    if (g_unloading || !hTaskbar || CopyOn(hTaskbar)) return;
    Widget* made = nullptr;
    try {
        g_attachFail = "taskband";
        XamlRoot xr = GetTaskbarXamlRoot(hTaskbar);
        if (!xr) { InjectFailedOn(hTaskbar); return; }
        g_attachFail = "place";
        auto content = xr.Content().try_as<FrameworkElement>();
        if (!content) { InjectFailedOn(hTaskbar); return; }
        bool backup = false;
        auto panel = FindPlace(content, g_useFallback, backup);
        if (!panel) { InjectFailedOn(hTaskbar); return; }
        g_attachFail = "error";

        g_copies.push_back(std::make_unique<Widget>());
        made = g_copies.back().get();
        if (!g_lead) g_lead = made;
        On on(made);
        auto& w = *made;
        w.xamlRoot = xr;
        w.backup = backup;
        w.bar = hTaskbar;
        Build(w);
        // arriving on another display: grow in; otherwise just be there
        if (g_animateIn.exchange(false) && AnimScale() > 0) { w.appear.Jump(0); w.appear.Set(1, 800, InOutSine); EnsureRendering(); }
        else w.appear.Jump(1);
        const wchar_t* where = Place(w, panel);
        {
            std::lock_guard<std::mutex> lk(g_dispatcherMutex);
            g_dispatcher = panel.Dispatcher();
        }
        Layout();
        std::wstring last;
        {
            std::lock_guard<std::mutex> lk(g_lastStateMutex);
            last = g_lastStateLine;
        }
        {
            std::wstring dl;
            {
                std::lock_guard<std::mutex> lk(g_lastStateMutex);
                dl = g_lastDeviceLine;
            }
            JVal dev;
            if (!dl.empty() && ParseJson(dl, dev)) g_dev = ParseDevice(dev);
        }
        TakeEarly();
        w.updates = g_updatesNow;
        JVal st;
        if (!last.empty() && ParseJson(last, st)) ApplyState(st);
        {
            std::wstring bl;
            {
                std::lock_guard<std::mutex> lk(g_lastStateMutex);
                bl = g_lastBatteryLine;
            }
            JVal bat;
            if (!bl.empty() && ParseJson(bl, bat)) { w.battery = bat; UpdatePowerBar(); }
        }
        Snap();
        // starting up here: the ring and the power bar fill from empty, like the widget is coming to life
        if (AnimScale() > 0) {
            w.lv.Jump(-1);
            if (w.profId < 3) w.hue.Jump(-1);
            FillRing(1600);
            double pf = w.pwrFrac.active ? w.pwrFrac.to : w.pwrFrac.value;
            w.pwrFrac.Jump(0);
            w.pwrFrac.Set(pf, 1600, InOutSine);
            EnsureRendering();
        }
        UpdateTooltip();
        Render();
        NoteCopies();
        if (g_copies.size() == 1) RunKept();
        SetProblem(std::any_of(g_copies.begin(), g_copies.end(), [](auto& c) { return c->backup; }) ? "backup" : "none");
        Wh_Log(L"widget injected (%s, parent is a %s, %d in all)", backup ? L"backup spot" : where, panel.try_as<Controls::Grid>() ? L"Grid" : L"Panel", (int)g_copies.size());
        return;
    } catch (winrt::hresult_error const& e) {
        Wh_Log(L"inject failed: %08X %s", (unsigned)e.code(), e.message().c_str());
    } catch (...) {
        Wh_Log(L"inject failed");
    }
    if (made && Here(made)) { On on(made); RemoveWidget(); }
    InjectFailedOn(hTaskbar);
}

// On the taskbars' thread: Orbit onto the taskbars it should be on, and off the others.
static void ApplyPlan(Plan const& p) {
    if (g_unloading) return;
    if (g_copies.empty()) { g_unsettled = false; return; }       // the first one: see WatchThread
    double now = NowMs();
    auto wanted = [&](HWND h) { return std::find(p.want.begin(), p.want.end(), h) != p.want.end(); };
    bool later = false;
    // the new ones first, so that Orbit is never nowhere
    static double failedAt = -1e9;
    bool any = false;
    for (HWND h : p.want) {
        Widget* w = CopyOn(h);
        if (!w && now - failedAt < 5000) { later = true; continue; }
        if (!w) {
            g_animateIn = true;
            InjectProc(h);
            g_animateIn = false;
            w = CopyOn(h);
            if (!w) { failedAt = now; later = true; continue; }
        }
        any = true;
        w->leaveAt = 0;
        if (!w->leaving) continue;
        w->leaving = false;                            // turned round on its way out
        On on(w);
        w->appear.Set(1, 500, InOutSine);
        EnsureRendering();
    }
    bool open = g_menu && g_menu->open;
    if (any) EachCopy([&] {
        auto& w = *g_w;
        if (wanted(w.bar)) return;
        if (w.leaveAt == 0) w.leaveAt = now + (p.smart && !p.chosen ? kLinger : 0);
        bool gone = !IsWindow(w.bar) || !IsWindowVisible(w.bar);      // its display was unplugged
        if (!gone && open && Leads()) return;          // not from under its own menu
        bool unseen = gone || std::find(p.covered.begin(), p.covered.end(), w.bar) != p.covered.end();
        if (!unseen && (w.leaving || now < w.leaveAt)) return;
        if (unseen || AnimScale() == 0) { RemoveWidget(); return; }
        w.leaving = true;
        w.appear.Set(0, 600, InOutSine);
        EnsureRendering();
    });
    if (Widget* best = CopyOn(p.pick); best && !open && (!g_lead || !wanted(g_lead->bar))) SetLead(best);
    // only now: the watch thread looks at it while this runs
    g_unsettled = later || std::any_of(g_copies.begin(), g_copies.end(), [](auto& c) { return c->leaveAt > 0; });
    NoteCopies();
    RefreshSettings();                                 // the displays there are
}

// leave the taskbars and join them again
static void Reattach() {
    HWND lead = g_lead ? g_lead->bar : nullptr;
    std::vector<HWND> bars;
    for (auto& c : g_copies) if (c->leaveAt == 0) bars.push_back(c->bar);
    RemoveAll();
    if (g_symbols != 0 || g_paused) return;
    for (HWND h : bars) InjectProc(h);
    if (bars.empty()) InjectProc(nullptr);
    if (Widget* w = CopyOn(lead)) SetLead(w);
}

// on the taskbars' thread: are they still in their live taskbars? (a taskbar can be re-created)
static void CheckAttached() {
    EachCopy([] {
        bool ok = false;
        try {
            bool in = g_w->root.IsLoaded();
            if (!in && NowMs() - g_w->placedAt < 2000) return;         // only just put there
            ok = in && g_w->root.XamlRoot() != nullptr;
        } catch (...) {
        }
        if (!ok) {
            Wh_Log(L"widget detached from the taskbar, re-injecting");
            HWND h = g_w->bar;
            RemoveWidget();
            if (IsWindow(h)) InjectProc(h);
            g_unsettled = true;
        } else {
            try {                                            // left to right, or top to bottom: nothing turns
                RECT r{};
                Edge was = g_w->edge;
                bool lay = g_w->sideways;
                FindEdge(*g_w, r, BarThickness(*g_w, r) > 0);
                if (g_w->edge != was || g_w->sideways != lay) Layout();
                if (g_w->backup) PlaceBackup();
            } catch (...) {}
            if (!g_connected && !g_w->warn) {                // has the helper been gone long enough to warn about?
                UpdateGlyphTarget();
                if (g_w->warn) EnsureRendering();
            }
        }
    });
}

// "Try again", from the notification or the menu: everything from the start, the other ways included
static void RetryAttach() {
    Wh_Log(L"trying again");
    GuardClear();
    g_paused = false;
    { std::lock_guard<std::mutex> lk(g_displayMutex); g_noPlace.clear(); }
    g_chosen = true;
    g_useFallback = true;
    if (g_symbols != 0) g_symbols = HookTaskbarDllSymbols();
    if (g_attached)
        if (HWND h = CurrentTaskbarWnd()) RunFromWindowThread(h, [](void*) { EachCopy([] { if (g_w->backup) RemoveWidget(); }); }, nullptr);
}

static void WatchThread() {
    int tick = 0, tries = 0, wait = 0;
    double second = 0;
    Plan last;
    while (!g_unloading) {
        bool closely = g_attached && (g_closely || g_unsettled);
        HANDLE ev[2] = {g_stopEvent, g_kickEvent};
        DWORD woke = WaitForMultipleObjects(2, ev, FALSE, closely ? 250 : 1000);
        if (woke == WAIT_OBJECT_0 || g_unloading) break;
        if (g_attached) {
            Plan p = MakePlan();
            if (g_unsettled || p.chosen || !Same(p, last)) {
                if (p.pick != last.pick) Wh_Log(L"on %d taskbar(s), %d covered", (int)p.want.size(), (int)p.covered.size());
                last = p;
                g_unsettled = true;                               // until ApplyPlan says it is done: the next look comes soon
                PostToUi([p] { ApplyPlan(p); });
            }
        } else last = {};
        if (NowMs() - second < 950) continue;                      // the rest once a second
        second = NowMs();
        if (g_guardAt != 0 && NowMs() - g_guardAt > 10000) GuardClear();
        if (g_retry.exchange(false)) { RetryAttach(); tries = wait = 0; }
        if (!g_attached) {
            if (!OwnTaskbar()) continue;
            if (g_paused) { SetProblem("paused"); continue; }
            if (WindowsEnding()) continue;
            if (--wait > 0) continue;
            // every second at first (the taskbar may still be starting), then ever slower
            tries++;
            wait = tries < 30 ? 1 : tries < 60 ? 5 : 30;
            if (g_symbols != 0) {
                SetProblem(g_symbols == 1 ? "symbols" : "taskband");
                wait = 300;                                      // a lookup can be a download
                if (g_symbols == 1 && tries > 1) { g_symbols = HookTaskbarDllSymbols(); if (g_symbols == 0) wait = 1; }
                continue;
            }
            if (tries == 10) g_useFallback = true;
            if (tries == 1 || tries == 10) GuardMark();
            g_targetTaskbar = MakePlan().pick;
            if (HWND h = FindTaskbarWnd()) {
                RunFromWindowThread(h, InjectProc, nullptr);
                if (!g_attached && tries >= 20) SetProblem(g_attachFail);
            }
            continue;
        }
        tries = wait = 0;
        if (++tick % 2 == 0) PostToUi([] { CheckAttached(); });
    }
}

// ============================================================================================
// Windhawk entry points
// ============================================================================================

BOOL Wh_ModInit() {
    Wh_Log(L"init");
    g_unloading = false;                              // the same DLL again, if it had to stay (see LetGo)
    LoadSettings();
    // whatever is wrong, stay loaded: the watch thread retries, and the pipe says what it is
    g_symbols = HookTaskbarDllSymbols();
    g_paused = GuardCount() >= 2;
    if (g_symbols != 0) Wh_Log(L"taskbar symbols: %s", g_symbols == 1 ? L"couldn't be looked up" : L"not in this Windows");
    return TRUE;
}

void Wh_ModAfterInit() {
    g_stopEvent = CreateEvent(nullptr, TRUE, FALSE, nullptr);
    g_sendEvent = CreateEvent(nullptr, TRUE, FALSE, nullptr);
    g_kickEvent = CreateEvent(nullptr, FALSE, FALSE, nullptr);
    g_targetTaskbar = MakePlan().pick;
    if (HWND h = FindTaskbarWnd(); h && g_symbols == 0 && !g_paused && !WindowsEnding()) {
        GuardMark();
        RunFromWindowThread(h, InjectProc, nullptr);
    }
    g_pipeThread = std::thread(PipeThread);
    g_watchThread = std::thread(WatchThread);
}

// XAML lets go of what was taken out a moment later, with every handler it had, and those are code in this DLL. Unloaded
// before that, the taskbar crashed: at each update, if the menu had been open. C++/WinRT counts them, so wait for the last.
static void LetGo() {
    int n;
    for (double t = NowMs(); (n = (int)(uint32_t)winrt::get_module_lock()) > 0 && NowMs() - t < 3000;) Sleep(10);
    if (n <= 0) {                                      // and until the taskbar's thread is out of the last one
        if (HWND h = PrimaryTaskbar()) RunFromWindowThread(h, [](void*) {}, nullptr);
        return;
    }
    HMODULE m;
    GetModuleHandleEx(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN, (LPCWSTR)(void*)LetGo, &m);
    Wh_Log(L"XAML still has %d handlers: this version stays in memory until explorer restarts", n);
}

void Wh_ModBeforeUninit() {
    Wh_Log(L"before uninit");
    g_unloading = true;
    if (g_stopEvent) SetEvent(g_stopEvent);
    if (g_watchThread.joinable()) g_watchThread.join();
    if (g_pipeThread.joinable()) g_pipeThread.join();
    if (g_setupThread.joinable()) g_setupThread.join();
    if (g_guardAt != 0) GuardClear();             // unloaded cleanly
    if (g_attached) {
        if (HWND h = CurrentTaskbarWnd()) RunFromWindowThread(h, [](void*) { RemoveAll(); }, nullptr);
    }
    {
        std::lock_guard<std::mutex> lk(g_dispatcherMutex);
        g_dispatcher = nullptr;
    }
    LetGo();
}

void Wh_ModUninit() {
    Wh_Log(L"uninit");
    if (g_stopEvent) CloseHandle(g_stopEvent);
    if (g_sendEvent) CloseHandle(g_sendEvent);
    if (g_kickEvent) CloseHandle(g_kickEvent);
    g_stopEvent = g_sendEvent = g_kickEvent = nullptr;
}

void Wh_ModSettingsChanged() {
    LoadSettings();
    if (HWND h = CurrentTaskbarWnd()) {
        RunFromWindowThread(
            h,
            [](void*) { Reattach(); },
            nullptr);
    }
    Kick();
}

#pragma clang attribute pop
