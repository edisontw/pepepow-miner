#include <QApplication>
#include <QAction>
#include <QBoxLayout>
#include <QCheckBox>
#include <QColor>
#include <QComboBox>
#include <QCloseEvent>
#include <QDir>
#include <QDateTime>
#include <QElapsedTimer>
#include <QFile>
#include <QEventLoop>
#include <QFormLayout>
#include <QFileDialog>
#include <QFileInfo>
#include <QFontMetricsF>
#include <QFrame>
#include <QHash>
#include <QGroupBox>
#include <QGridLayout>
#include <QHideEvent>
#include <QHBoxLayout>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMainWindow>
#include <QPainter>
#include <QPainterPath>
#include <QPlainTextEdit>
#include <QPen>
#include <QProcess>
#include <QPushButton>
#include <QRegularExpression>
#include <QSaveFile>
#include <QResizeEvent>
#include <QScrollArea>
#include <QStandardPaths>
#include <QSettings>
#include <QSizePolicy>
#include <QSpinBox>
#include <QShowEvent>
#include <QStyle>
#include <QSystemTrayIcon>
#include <QTimer>
#include <QTemporaryDir>
#include <QTemporaryFile>
#include <QToolButton>
#include <QTranslator>
#include <QVBoxLayout>
#include <QWidget>
#include <QSignalBlocker>

#include "live_cli_backend.h"

#include <functional>
#include <cmath>
#include <cstdio>
#include <cstdint>
#include <limits>
#include <optional>
#include <utility>

namespace {
constexpr qint64 maximum_diagnostic_spool_bytes = 4 * 1024 * 1024;
constexpr qint64 diagnostic_rotation_target_bytes = 3 * 1024 * 1024;
constexpr qsizetype maximum_diagnostic_record_bytes = 64 * 1024;
bool isolated_settings_test = false;

QSettings::Format application_settings_format() {
  return isolated_settings_test ? QSettings::IniFormat : QSettings::defaultFormat();
}

QString find_component_in_directory(const QString& directory,
                                   const QString& executable_name) {
  const QDir application_directory(directory);
  const QStringList relative_paths{
      executable_name,
      QStringLiteral("bin/") + executable_name,
      QStringLiteral("cuda/") + executable_name};
  for (const auto& relative_path : relative_paths) {
    const auto candidate = application_directory.filePath(relative_path);
    if (QFileInfo(candidate).isFile()) return QFileInfo(candidate).absoluteFilePath();
  }
  return {};
}

QString find_bundled_component(const QString& executable_name) {
  return find_component_in_directory(QCoreApplication::applicationDirPath(),
                                     executable_name);
}

QString native_executable_name(const QString& stem) {
#if defined(Q_OS_WIN)
  return stem + QStringLiteral(".exe");
#else
  return stem;
#endif
}

QString find_nvidia_smi() {
  auto executable = QStandardPaths::findExecutable(QStringLiteral("nvidia-smi.exe"));
  if (executable.isEmpty()) executable = QStandardPaths::findExecutable(QStringLiteral("nvidia-smi"));
#if defined(Q_OS_WIN)
  if (executable.isEmpty()) {
    const auto program_files = qEnvironmentVariable("ProgramFiles");
    if (!program_files.isEmpty()) {
      const auto candidate = QDir(program_files).filePath(
          QStringLiteral("NVIDIA Corporation/NVSMI/nvidia-smi.exe"));
      if (QFileInfo(candidate).isFile()) executable = QFileInfo(candidate).absoluteFilePath();
    }
  }
#endif
  return executable;
}

QStringList parse_nvidia_smi_row(const QString& row) {
  const auto fields = row.trimmed().split(QLatin1Char(','));
  if (fields.size() != 5) return {};
  QStringList parsed;
  for (const auto& field : fields) {
    const auto value = field.trimmed();
    if (value.compare(QStringLiteral("N/A"), Qt::CaseInsensitive) == 0 ||
        value.compare(QStringLiteral("[Not Supported]"), Qt::CaseInsensitive) == 0) {
      parsed.append(QStringLiteral("N/A"));
      continue;
    }
    bool valid = false;
    const auto number = value.toDouble(&valid);
    if (!valid || !std::isfinite(number) || number < 0) return {};
    parsed.append(QString::number(number, 'f', number == std::floor(number) ? 0 : 1));
  }
  return parsed;
}

QString format_hashrate(double hps) {
  if (!std::isfinite(hps) || hps < 0.0) return QStringLiteral("N/A");
  double divisor = 1.0;
  QString unit = QStringLiteral("H/s");
  if (hps >= 1.0e9) { divisor = 1.0e9; unit = QStringLiteral("GH/s"); }
  else if (hps >= 1.0e6) { divisor = 1.0e6; unit = QStringLiteral("MH/s"); }
  else if (hps >= 1.0e3) { divisor = 1.0e3; unit = QStringLiteral("kH/s"); }
  return QStringLiteral("%1 %2").arg(hps / divisor, 0, 'f', 2).arg(unit);
}

QString restored_component_path(QSettings& settings, const QString& key,
                                const QString& executable_name,
                                bool prefer_bundled_component) {
  const auto saved = settings.value(key).toString();
  if (!prefer_bundled_component && !saved.isEmpty() && QFileInfo(saved).isFile())
    return QFileInfo(saved).absoluteFilePath();
  const auto bundled = find_bundled_component(executable_name);
  if (!bundled.isEmpty()) return bundled;
  return saved;
}

bool same_directory_path(const QString& first, const QString& second) {
  const auto normalized_first = QDir::cleanPath(QFileInfo(first).absoluteFilePath());
  const auto normalized_second = QDir::cleanPath(QFileInfo(second).absoluteFilePath());
#if defined(Q_OS_WIN)
  return normalized_first.compare(normalized_second, Qt::CaseInsensitive) == 0;
#else
  return normalized_first == normalized_second;
#endif
}

constexpr char simulation_banner[] =
    "MOCK BACKEND - simulation only; no mining and no network connection.";
constexpr char live_cli_banner[] =
    "CLI BACKEND - Start launches the selected miner process; no mining starts automatically.";

class DesktopTranslator final : public QTranslator {
 public:
  void set_traditional_chinese(bool enabled) { traditional_chinese_ = enabled; }

  QString translate(const char*, const char* source_text, const char*, int) const override {
    if (!traditional_chinese_ || source_text == nullptr) return {};
    return translations().value(QString::fromUtf8(source_text));
  }

 private:
  static const QHash<QString, QString>& translations() {
    static const QHash<QString, QString> table{
        {QStringLiteral("PEPEPOW Miner - Desktop Alpha"), QStringLiteral("PEPEPOW Miner - 桌面 Alpha")},
        {QStringLiteral("Desktop Alpha v0.1.3"), QStringLiteral("桌面 Alpha v0.1.3")},
        {QStringLiteral("MOCK BACKEND - simulation only; no mining and no network connection."), QStringLiteral("模擬後端：僅供模擬，不挖礦、不連線。")},
        {QStringLiteral("CLI BACKEND - Start launches the selected miner process; no mining starts automatically."), QStringLiteral("CLI 後端：按下開始才會執行所選礦工；不會自動挖礦。")},
        {QStringLiteral("Mining settings"), QStringLiteral("挖礦設定")},
        {QStringLiteral("Mining setup"), QStringLiteral("挖礦設定")},
        {QStringLiteral("Mining run"), QStringLiteral("挖礦模式")},
        {QStringLiteral("Continuous mining"), QStringLiteral("持續挖礦")},
        {QStringLiteral("Bounded test"), QStringLiteral("限時測試")},
        {QStringLiteral("Reconnect attempts"), QStringLiteral("重連次數")},
        {QStringLiteral("Local miner with clear start and stop controls."), QStringLiteral("提供明確啟動與停止控制的本機礦工。")},
        {QStringLiteral("Backend"), QStringLiteral("後端")},
        {QStringLiteral("Miner CLI"), QStringLiteral("礦工 CLI")},
        {QStringLiteral("Mock simulation"), QStringLiteral("模擬後端")},
        {QStringLiteral("Mode"), QStringLiteral("模式")},
        {QStringLiteral("Endpoint"), QStringLiteral("礦池端點")},
        {QStringLiteral("Pool preset"), QStringLiteral("礦池預設")},
        {QStringLiteral("PEPEPOW LAB"), QStringLiteral("PEPEPOW LAB")},
        {QStringLiteral("Custom endpoint"), QStringLiteral("自訂端點")},
        {QStringLiteral("LAB endpoint follows POOL/SOLO mode; Custom keeps your endpoint."), QStringLiteral("LAB 端點會依 POOL/SOLO 模式切換；自訂端點會保留原值。")},
        {QStringLiteral("Payout address"), QStringLiteral("收款地址")},
        {QStringLiteral("Remember public payout address on this device"), QStringLiteral("在此裝置記住公開收款地址")},
        {QStringLiteral("Saved only in local user settings; excluded from logs and diagnostics."), QStringLiteral("僅儲存於本機使用者設定，不會寫入記錄或診斷資訊。")},
        {QStringLiteral("CPU recheck threads"), QStringLiteral("CPU 複核執行緒")},
        {QStringLiteral("Active"), QStringLiteral("執行中")},
        {QStringLiteral("Idle"), QStringLiteral("閒置")},
        {QStringLiteral("Advanced settings"), QStringLiteral("進階設定")},
        {QStringLiteral("Developer options"), QStringLiteral("開發者選項")},
        {QStringLiteral("Diagnostics"), QStringLiteral("診斷資訊")},
        {QStringLiteral("Advanced CLI paths"), QStringLiteral("進階 CLI 路徑")},
        {QStringLiteral("CLI process paths"), QStringLiteral("CLI 程式路徑")},
        {QStringLiteral("Show window"), QStringLiteral("顯示視窗")},
        {QStringLiteral("Hide window"), QStringLiteral("隱藏視窗")},
        {QStringLiteral("Stop mining"), QStringLiteral("停止挖礦")},
        {QStringLiteral("Exit"), QStringLiteral("結束")},
        {QStringLiteral("PEPEPOW Miner Desktop Alpha"), QStringLiteral("PEPEPOW Miner 桌面 Alpha")},
        {QStringLiteral("Mining remains active while hidden. Use Stop mining to end it."), QStringLiteral("隱藏視窗時挖礦仍會繼續；請使用「停止挖礦」結束。")},
        {QStringLiteral("Mock simulation continues while hidden."), QStringLiteral("隱藏視窗時模擬仍會繼續。")},
        {QStringLiteral("Initial extranonce2 (hex)"), QStringLiteral("初始 extranonce2（十六進位）")},
        {QStringLiteral("Must match the byte width advertised by the pool."), QStringLiteral("長度須符合礦池公布的位元組數。")},
        {QStringLiteral("Public payout address"), QStringLiteral("公開收款地址")},
        {QStringLiteral("Device"), QStringLiteral("裝置")},
        {QStringLiteral("NVIDIA CUDA (simulation)"), QStringLiteral("NVIDIA CUDA（模擬）")},
        {QStringLiteral("CPU threads"), QStringLiteral("CPU 執行緒")},
        {QStringLiteral("Minimum submit interval"), QStringLiteral("最小提交間隔")},
        {QStringLiteral("Submit interval"), QStringLiteral("提交間隔")},
        {QStringLiteral(" ms"), QStringLiteral(" 毫秒")},
        {QStringLiteral(" s"), QStringLiteral(" 秒")},
        {QStringLiteral("Answered response limit"), QStringLiteral("已回應份額數上限")},
        {QStringLiteral("Max answered shares"), QStringLiteral("已回應份額上限")},
        {QStringLiteral("Runtime limit"), QStringLiteral("執行時間上限")},
        {QStringLiteral("Maximum run time"), QStringLiteral("最長執行時間")},
        {QStringLiteral("5 minutes"), QStringLiteral("5 分鐘")},
        {QStringLiteral("15 minutes"), QStringLiteral("15 分鐘")},
        {QStringLiteral("30 minutes"), QStringLiteral("30 分鐘")},
        {QStringLiteral("60 minutes"), QStringLiteral("60 分鐘")},
        {QStringLiteral("CUDA batch size"), QStringLiteral("CUDA 批次大小")},
        {QStringLiteral("CUDA engine mode"), QStringLiteral("CUDA 引擎模式")},
        {QStringLiteral("One-shot (default)"), QStringLiteral("單次啟動（預設）")},
        {QStringLiteral("Persistent (experimental)"), QStringLiteral("持續程序（實驗性）")},
        {QStringLiteral("Persistent mode keeps one CUDA child alive across search requests. It is experimental and does not fall back automatically."), QStringLiteral("持續模式會讓同一個 CUDA 子程序跨搜尋請求運作。此功能仍屬實驗性，失敗時不會自動切換後端。")},
        {QStringLiteral("Select one-shot or persistent CUDA engine mode."), QStringLiteral("請選擇單次或持續 CUDA 引擎模式。")},
        {QStringLiteral("CUDA engine: %1 · matrix cache: %2"), QStringLiteral("CUDA 引擎：%1 · 矩陣快取：%2")},
        {QStringLiteral("cache pending"), QStringLiteral("等待快取結果")},
        {QStringLiteral("cache hit"), QStringLiteral("快取命中")},
        {QStringLiteral("cache miss"), QStringLiteral("快取未命中")},
        {QStringLiteral("not applicable"), QStringLiteral("不適用")},
        {QStringLiteral("Language"), QStringLiteral("語言")},
        {QStringLiteral("CPU miner"), QStringLiteral("CPU 礦工")},
        {QStringLiteral("CUDA miner"), QStringLiteral("CUDA 礦工")},
        {QStringLiteral("CUDA engine"), QStringLiteral("CUDA 搜尋引擎")},
        {QStringLiteral("CPU recheck"), QStringLiteral("CPU 複核程式")},
        {QStringLiteral("Uptime"), QStringLiteral("執行時間")},
        {QStringLiteral("Selected device"), QStringLiteral("所選裝置")},
        {QStringLiteral("Utilization %1% · Temperature %2 °C · Power %3 W\nCore clock %4 MHz · Memory clock %5 MHz"), QStringLiteral("使用率 %1% · 溫度 %2 °C · 功耗 %3 W\n核心時脈 %4 MHz · 記憶體時脈 %5 MHz")},
        {QStringLiteral("Select NVIDIA CUDA to view read-only telemetry."), QStringLiteral("選擇 NVIDIA CUDA 以查看唯讀監測資料。")},
        {QStringLiteral("NVIDIA telemetry unavailable; install a compatible driver or check nvidia-smi."), QStringLiteral("無法取得 NVIDIA 監測資料；請安裝相容驅動或檢查 nvidia-smi。")},
        {QStringLiteral("NVIDIA GPU telemetry (read-only)"), QStringLiteral("NVIDIA GPU 監測（唯讀）")},
        {QStringLiteral("Average active search rate"), QStringLiteral("平均有效搜尋速度")},
        {QStringLiteral("N/A (timing unavailable)"), QStringLiteral("N/A（無計時資料）")},
        {QStringLiteral("Oversized miner JSONL line suppressed."), QStringLiteral("礦工 JSONL 行超過大小上限，已略過。")},
        {QStringLiteral("Oversized miner diagnostic line suppressed."), QStringLiteral("礦工診斷行超過大小上限，已略過。")},
        {QStringLiteral("Whole-session hash rate"), QStringLiteral("整段工作階段平均算力")},
        {QStringLiteral("Rejected / rate"), QStringLiteral("拒絕數 / 比率")},
        {QStringLiteral("Stale candidates"), QStringLiteral("過期候選份額")},
        {QStringLiteral("Export cleaned diagnostics…"), QStringLiteral("匯出清理後診斷…")},
        {QStringLiteral("Save cleaned diagnostics"), QStringLiteral("儲存清理後診斷")},
        {QStringLiteral("JSONL files (*.jsonl);;All files (*)"), QStringLiteral("JSONL 檔案 (*.jsonl);;所有檔案 (*)")},
        {QStringLiteral("No diagnostic session is available to export."), QStringLiteral("目前沒有可匯出的診斷工作階段。")},
        {QStringLiteral("Could not write the diagnostics file."), QStringLiteral("無法寫入診斷檔案。")},
        {QStringLiteral("Cleaned diagnostics exported."), QStringLiteral("清理後診斷已匯出。")},
        {QStringLiteral("Active search rate uses measured CPU search time or CUDA kernel time. Missing timing is shown as N/A. Whole-session rate includes connection and idle time; accepted work rate is difficulty-weighted pool work, not a local hash measurement."), QStringLiteral("有效搜尋速度依實測 CPU 搜尋時間或 CUDA 核心執行時間計算；缺少計時資料時顯示 N/A。整段工作階段算力包含連線與閒置時間；有效工作速度依礦池接受難度加權，並非本機雜湊測量值。")},
        {QStringLiteral("Connection"), QStringLiteral("連線")},
        {QStringLiteral("Job"), QStringLiteral("工作")},
        {QStringLiteral("Average search rate (H/s)"), QStringLiteral("平均搜尋速度（H/s）")},
        {QStringLiteral("Accepted work rate (H/s)"), QStringLiteral("有效接受工作速度（H/s）")},
        {QStringLiteral("Average search rate"), QStringLiteral("平均搜尋速度")},
        {QStringLiteral("Difficulty-weighted accepted work per session second."), QStringLiteral("每秒接受難度加權工作量。")},
        {QStringLiteral("Search speed is measured while hashing; accepted work rate uses pool-accepted difficulty."), QStringLiteral("搜尋速度取自本機雜湊；有效速度依礦池接受的難度計算。")},
        {QStringLiteral("Last 120 samples"), QStringLiteral("最近 120 筆")},
        {QStringLiteral("Search"), QStringLiteral("搜尋")},
        {QStringLiteral("Accepted work"), QStringLiteral("接受工作量")},
        {QStringLiteral("No accepted shares yet"), QStringLiteral("尚無接受的份額")},
        {QStringLiteral("Not available"), QStringLiteral("尚無資料")},
        {QStringLiteral("Not connected"), QStringLiteral("尚未連線")},
        {QStringLiteral("Live status"), QStringLiteral("即時狀態")},
        {QStringLiteral("Hashrate history"), QStringLiteral("算力歷史")},
        {QStringLiteral("Search rate"), QStringLiteral("搜尋速度")},
        {QStringLiteral("Accepted work rate"), QStringLiteral("有效工作速度")},
        {QStringLiteral("Elapsed time"), QStringLiteral("經過時間")},
        {QStringLiteral("Waiting for samples"), QStringLiteral("等待速度樣本")},
        {QStringLiteral("Running — history updates once per second."), QStringLiteral("執行中 — 每秒更新歷史資料。")},
        {QStringLiteral("Stopped — final history is retained."), QStringLiteral("已停止 — 保留最後一段歷史資料。")},
        {QStringLiteral("Mock simulation — no mining history."), QStringLiteral("模擬模式 — 不會產生挖礦歷史資料。")},
        {QStringLiteral("Continuous mining is active; press Stop to finish."), QStringLiteral("持續挖礦中；按「停止」結束。")},
        {QStringLiteral("Bounded test is running."), QStringLiteral("限時測試執行中。")},
        {QStringLiteral("Bounded test finished after reaching its response goal."), QStringLiteral("限時測試已達回應份額數目標並完成。")},
        {QStringLiteral("Bounded test reached its runtime limit."), QStringLiteral("限時測試已達執行時間上限。")},
        {QStringLiteral("Mining stopped by the user."), QStringLiteral("使用者已停止挖礦。")},
        {QStringLiteral("Mining stopped by an operating system interrupt."), QStringLiteral("挖礦因作業系統中斷訊號停止。")},
        {QStringLiteral("The miner exhausted its reconnect attempts."), QStringLiteral("礦工已用完重連次數。")},
        {QStringLiteral("Mining stopped after an unrecoverable connection or protocol error."), QStringLiteral("挖礦因無法復原的連線或通訊協定錯誤停止。")},
        {QStringLiteral("Mining stopped because the stop-file watcher failed."), QStringLiteral("挖礦因停止檔監看器錯誤而停止。")},
        {QStringLiteral("Mining stopped because the nonce space was exhausted."), QStringLiteral("Nonce 空間耗盡，挖礦已停止。")},
        {QStringLiteral("Mining stopped because the nonce cursor failed."), QStringLiteral("Nonce 游標錯誤，挖礦已停止。")},
        {QStringLiteral("Mining stopped because the CUDA search engine failed."), QStringLiteral("CUDA 搜尋引擎錯誤，挖礦已停止。")},
        {QStringLiteral("Mining stopped because the pool job was invalid."), QStringLiteral("礦池工作資料無效，挖礦已停止。")},
        {QStringLiteral("Mining stopped to prevent replay after too many unresolved submissions."), QStringLiteral("未確認的提交數過多，為避免重複提交，挖礦已安全停止。")},
        {QStringLiteral("Miner process exited without a stop reason (exit %1)."), QStringLiteral("礦工程序未提供停止原因即結束（代碼 %1）。")},
        {QStringLiteral("Mining stopped: %1."), QStringLiteral("挖礦停止原因：%1。")},
        {QStringLiteral("Starting"), QStringLiteral("啟動中")},
        {QStringLiteral("Connecting"), QStringLiteral("連線中")},
        {QStringLiteral("Authorized"), QStringLiteral("已授權")},
        {QStringLiteral("Reconnecting"), QStringLiteral("重新連線中")},
        {QStringLiteral("Stopped"), QStringLiteral("已停止")},
        {QStringLiteral("Connection failed"), QStringLiteral("連線失敗")},
        {QStringLiteral("Simulation"), QStringLiteral("模擬")},
        {QStringLiteral("Select pepepow-live-cpu-miner"), QStringLiteral("選擇 pepepow-live-cpu-miner")},
        {QStringLiteral("Select pepepow-live-miner"), QStringLiteral("選擇 pepepow-live-miner")},
        {QStringLiteral("Select the CUDA search engine"), QStringLiteral("選擇 CUDA 搜尋引擎")},
        {QStringLiteral("Select the pinned-Core CPU oracle"), QStringLiteral("選擇 pinned-Core CPU 複核程式")},
        {QStringLiteral("Select CPU miner"), QStringLiteral("選擇 CPU 礦工")},
        {QStringLiteral("Select CUDA miner"), QStringLiteral("選擇 CUDA 礦工")},
        {QStringLiteral("Select CUDA engine"), QStringLiteral("選擇 CUDA 搜尋引擎")},
        {QStringLiteral("Select CPU recheck executable"), QStringLiteral("選擇 CPU 複核程式")},
        {QStringLiteral("CUDA candidates are rechecked by the CLI with the pinned-Core CPU path."), QStringLiteral("CUDA 候選會由 CLI 使用 pinned-Core CPU 路徑重新核對。")},
        {QStringLiteral("Browse…"), QStringLiteral("瀏覽…")},
        {QStringLiteral("Start mock session"), QStringLiteral("開始模擬")},
        {QStringLiteral("Start mining"), QStringLiteral("開始挖礦")},
        {QStringLiteral("Stop"), QStringLiteral("停止")},
        {QStringLiteral("Session status (simulated)"), QStringLiteral("工作狀態（模擬）")},
        {QStringLiteral("Miner CLI status"), QStringLiteral("礦工 CLI 狀態")},
        {QStringLiteral("Ready — no process started"), QStringLiteral("就緒 — 尚未啟動程序")},
        {QStringLiteral("N/A (mock backend)"), QStringLiteral("不適用（模擬後端）")},
        {QStringLiteral("Connection / job"), QStringLiteral("連線 / 工作")},
        {QStringLiteral("Hashrate"), QStringLiteral("算力")},
        {QStringLiteral("Accepted"), QStringLiteral("接受")},
        {QStringLiteral("Rejected"), QStringLiteral("拒絕")},
        {QStringLiteral("Sanitized JSONL events appear here."), QStringLiteral("清理後的 JSONL 事件會顯示於此。")},
        {QStringLiteral("Sanitized CLI event JSONL appears here. Payout addresses and login values are excluded."), QStringLiteral("清理後的 CLI JSONL 事件會顯示於此；收款地址與登入值不會包含在內。")},
        {QStringLiteral("Show sanitized event stream"), QStringLiteral("展開清理後的事件串流")},
        {QStringLiteral("Hide sanitized event stream"), QStringLiteral("收合清理後的事件串流")},
        {QStringLiteral("Miner CLI is selected. Press Start mining to launch it; startup never begins mining."), QStringLiteral("目前選用 Miner CLI。按下「開始挖礦」才會啟動；程式啟動時不會自動挖礦。")},
        {QStringLiteral("Mock simulation only. It never contacts a pool or mines."), QStringLiteral("僅為模擬，不連線礦池也不挖礦。")},
        {QStringLiteral("A Stratum endpoint is required."), QStringLiteral("必須指定 Stratum 端點。")},
        {QStringLiteral("Enter a valid stratum+tcp:// endpoint."), QStringLiteral("請輸入有效的 stratum+tcp:// 端點。")},
        {QStringLiteral("No miner process has started."), QStringLiteral("尚未啟動礦工程序。")},
        {QStringLiteral("Enter a mock endpoint."), QStringLiteral("請輸入模擬端點。")},
        {QStringLiteral(" (simulated)"), QStringLiteral("（模擬）")},
        {QStringLiteral(" (CLI)"), QStringLiteral("（CLI）")},
        {QStringLiteral("Connected"), QStringLiteral("已連線")},
        {QStringLiteral("Stratum subscribe/authorize handshake failed%1"), QStringLiteral("Stratum 訂閱 / 授權交握失敗%1")},
        {QStringLiteral("Stratum handshake failed at %1%2"), QStringLiteral("Stratum 交握於 %1 階段失敗%2")},
        {QStringLiteral("Could not connect to the configured Stratum endpoint; check the endpoint and network.%1"), QStringLiteral("無法連線至設定的 Stratum 端點；請檢查端點及網路。%1")},
        {QStringLiteral("Connection failed (%1: %2)%3"), QStringLiteral("連線失敗（%1：%2）%3")},
        {QStringLiteral("Reconnecting in %1 ms (retry %2)%3"), QStringLiteral("將於 %1 毫秒後重試連線（第 %2 次）%3")},
        {QStringLiteral("Searching job %1%2"), QStringLiteral("正在搜尋工作 %1%2")},
        {QStringLiteral("New job received%1"), QStringLiteral("已收到新工作%1")},
        {QStringLiteral("%1 H/s%2"), QStringLiteral("%1 H/s%2")},
        {QStringLiteral("Stopped (mock simulation)"), QStringLiteral("已停止（模擬）")},
        {QStringLiteral("A miner process is already running."), QStringLiteral("礦工程序已在執行。")},
        {QStringLiteral("Could not create a miner process containment job."), QStringLiteral("無法建立礦工程序生命週期管理工作。")},
        {QStringLiteral("Could not prepare miner process containment."), QStringLiteral("無法準備礦工程序生命週期管理。")},
        {QStringLiteral("Could not close miner containment job; child cleanup may be incomplete."), QStringLiteral("無法關閉礦工程序管理工作物件；子程序清理可能不完整。")},
        {QStringLiteral("Waiting for cooperative miner stop before closing."), QStringLiteral("等待礦工合作式停止後再關閉。")},
        {QStringLiteral("Starting configured miner process…"), QStringLiteral("正在啟動設定的礦工程序…")},
        {QStringLiteral("Miner CLI process running"), QStringLiteral("礦工 CLI 程序執行中")},
        {QStringLiteral("Stopped (exit %1)"), QStringLiteral("已停止（結束碼 %1）")},
        {QStringLiteral("Miner process stopped after an error (exit %1)"), QStringLiteral("礦工程序發生錯誤後停止（結束碼 %1）")},
        {QStringLiteral("Miner process failed to start: %1"), QStringLiteral("礦工程序無法啟動：%1")},
        {QStringLiteral("Cannot create a private stop-file directory."), QStringLiteral("無法建立私有停止檔目錄。")},
        {QStringLiteral("Select an existing miner executable for this device."), QStringLiteral("請為此裝置選擇現有的礦工執行檔。")},
        {QStringLiteral("Select an existing miner executable for this device or keep it in the Alpha bundle's bin folder."), QStringLiteral("請為此裝置選擇現有的礦工執行檔，或將它放在 Alpha 封裝的 bin 資料夾。")},
        {QStringLiteral("CUDA engine executable was not found. Keep it beside the Desktop Alpha app or choose it with Browse."), QStringLiteral("找不到 CUDA 搜尋引擎。請將它放在 Desktop Alpha 程式旁，或使用「瀏覽」選取。")},
        {QStringLiteral("CPU recheck executable was not found. Keep it beside the Desktop Alpha app or choose it with Browse."), QStringLiteral("找不到 CPU 複核程式。請將它放在 Desktop Alpha 程式旁，或使用「瀏覽」選取。")},
        {QStringLiteral("Persistent CUDA requires an executable pepepow-v014-ipc-child-guard beside the selected CUDA miner."), QStringLiteral("持續 CUDA 模式需要與所選 CUDA miner 同目錄的可執行 pepepow-v014-ipc-child-guard。")},
        {QStringLiteral("Endpoint and public payout address are required."), QStringLiteral("端點與公開收款地址為必填。")},
        {QStringLiteral("Select POOL or SOLO mode."), QStringLiteral("請選擇 POOL 或 SOLO 模式。")},
        {QStringLiteral("CUDA mode requires an engine and CPU recheck executable."), QStringLiteral("CUDA 模式需要搜尋引擎及 CPU 複核執行檔。")},
        {QStringLiteral("Select CPU or NVIDIA CUDA."), QStringLiteral("請選擇 CPU 或 NVIDIA CUDA。")},
        {QStringLiteral("One or more resource limits are outside CLI bounds."), QStringLiteral("一項以上的資源限制超出 CLI 範圍。")},
        {QStringLiteral("Initial extranonce2 must contain 1 to 32 bytes of hexadecimal data."), QStringLiteral("初始 extranonce2 必須是 1 至 32 位元組的十六進位資料。")},
        {QStringLiteral("Cannot clear a stale stop request."), QStringLiteral("無法清除舊的停止請求。")},
        {QStringLiteral("Could not request cooperative stop; miner is still running."), QStringLiteral("無法送出合作式停止請求；礦工仍在執行。")},
        {QStringLiteral("Cooperative stop requested."), QStringLiteral("已送出合作式停止請求。")},
        {QStringLiteral("Miner emitted malformed JSONL; output line suppressed."), QStringLiteral("礦工輸出格式錯誤的 JSONL；已略過該行。")},
        {QStringLiteral("Miner emitted an event without a name; output line suppressed."), QStringLiteral("礦工事件缺少名稱；已略過該行。")},
        {QStringLiteral("Miner event was suppressed by the local redactor."), QStringLiteral("礦工事件已由本機遮罩器略過。")},
    };
    return table;
  }

  bool traditional_chinese_ = false;
};

class InstalledTranslatorGuard final {
 public:
  InstalledTranslatorGuard(QCoreApplication& application, QTranslator& translator)
      : application_(application), translator_(translator) {}
  ~InstalledTranslatorGuard() { application_.removeTranslator(&translator_); }

 private:
  QCoreApplication& application_;
  QTranslator& translator_;
};

class MockMinerBackend final : public QObject {
 public:
  using EventHandler = std::function<void(const QJsonObject&)>;

  explicit MockMinerBackend(EventHandler handler, QObject* parent = nullptr)
      : QObject(parent), event_handler_(std::move(handler)) {
    timer_.setInterval(120);
    QObject::connect(&timer_, &QTimer::timeout, this, [this] { advance(); });
  }

  void set_tick_interval_for_test(int milliseconds) {
    timer_.setInterval(milliseconds);
  }

  void start(const QString& mode, const QString& device, int threads,
             int submit_interval_ms) {
    if (running_) return;
    running_ = true;
    tick_ = 0;
    accepted_ = 0;
    rejected_ = 0;
    emit_event("run_started", {{"mode", mode}, {"device", device},
                                {"threads", threads},
                                {"submit_interval_ms", submit_interval_ms}});
    timer_.start();
  }

  void stop(const QString& reason = QStringLiteral("user_stop")) {
    if (!running_) return;
    running_ = false;
    timer_.stop();
    emit_event("summary", {{"accepted", accepted_}, {"rejected", rejected_},
                            {"stop_reason", reason}});
  }

 private:
  void advance() {
    switch (tick_++) {
      case 0: emit_event("connected", {{"transport", "mock"}}); break;
      case 1: emit_event("authorized", {{"transport", "mock"}}); break;
      case 2: emit_event("search_started", {{"job_id", "mock-job"}}); break;
      case 3: emit_event("candidate", {{"simulated", true}}); break;
      case 4:
        ++accepted_;
        emit_event("share_accepted", {{"count", 1}, {"simulated", true}});
        break;
      case 5:
        ++rejected_;
        emit_event("share_rejected", {{"count", 1}, {"simulated", true}});
        running_ = false;
        timer_.stop();
        emit_event("summary", {{"accepted", accepted_}, {"rejected", rejected_},
                                {"stop_reason", "mock_sequence_complete"}});
        break;
      default: timer_.stop(); break;
    }
  }

  void emit_event(const char* name, QJsonObject fields = {}) {
    fields.insert(QStringLiteral("event"), QString::fromLatin1(name));
    fields.insert(QStringLiteral("backend"), QStringLiteral("mock"));
    fields.insert(QStringLiteral("simulated"), true);
    if (event_handler_) event_handler_(fields);
  }

  EventHandler event_handler_;
  QTimer timer_;
  int tick_ = 0;
  int accepted_ = 0;
  int rejected_ = 0;
  bool running_ = false;
};

class HashrateHistoryChart final : public QWidget {
 public:
  struct Sample {
    qint64 elapsed_seconds = 0;
    double search_hps = 0;
    double accepted_hps = std::numeric_limits<double>::quiet_NaN();
  };

  explicit HashrateHistoryChart(QWidget* parent = nullptr) : QWidget(parent) {
    const QFontMetricsF metrics(font());
    const qreal font_height = metrics.height();
    const qreal panel_height = metrics.height() + 5.0 +
        2.0 * (font_height / 2.0 + 2.0) + 2.0 * font_height;
    const qreal required_height = 4.0 + 2.0 * panel_height +
        qMax(8.0, font_height * 0.6) + 2.0 * font_height + 10.0;
    setMinimumHeight(qMax(300, static_cast<int>(std::ceil(required_height))));
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    setObjectName(QStringLiteral("hashrateHistoryChart"));
  }

  static constexpr qsizetype max_samples = 3600;

  void append_sample(qint64 elapsed_seconds, double search_hps, double accepted_hps) {
    if (!std::isfinite(search_hps) || search_hps < 0) search_hps = 0;
    if (!std::isfinite(accepted_hps) || accepted_hps < 0)
      accepted_hps = std::numeric_limits<double>::quiet_NaN();
    if (!samples_.isEmpty() && elapsed_seconds < samples_.back().elapsed_seconds) return;
    if (!samples_.isEmpty() && elapsed_seconds == samples_.back().elapsed_seconds) {
      samples_.back() = {elapsed_seconds, search_hps, accepted_hps};
      update();
      return;
    }
    samples_.append({elapsed_seconds, search_hps, accepted_hps});
    while (samples_.size() > max_samples) samples_.removeFirst();
    update();
  }

  void set_window_minutes(int minutes) {
    if (minutes != 5 && minutes != 15 && minutes != 30 && minutes != 60) return;
    if (window_minutes_ == minutes) return;
    window_minutes_ = minutes;
    update();
  }

  int window_minutes() const { return window_minutes_; }

  void clear_samples() {
    samples_.clear();
    update();
  }

  qsizetype sample_count() const { return samples_.size(); }

  bool layout_fits_for_test(const QSize& test_size) const {
    const auto layout = calculate_layout(test_size, QFontMetricsF(font()));
    const QRectF bounds(QPointF(0, 0), QSizeF(test_size));
    return layout.search.plot.width() > 0 && layout.accepted.plot.width() > 0 &&
        layout.search.plot.height() >= QFontMetricsF(font()).height() * 2 &&
        layout.accepted.plot.height() >= QFontMetricsF(font()).height() * 2 &&
        bounds.contains(layout.search.title) && bounds.contains(layout.accepted.title) &&
        bounds.contains(layout.search.plot) && bounds.contains(layout.accepted.plot) &&
        bounds.contains(layout.search.y_labels) && bounds.contains(layout.accepted.y_labels) &&
        bounds.contains(QRectF(0, layout.time_tick_top, test_size.width(),
                              QFontMetricsF(font()).height())) &&
        bounds.contains(layout.elapsed_title);
  }

  bool units_scale_for_test() const {
    return unit_name(unit_scale(999.9)) == QStringLiteral("H/s") &&
        unit_name(unit_scale(1000.0)) == QStringLiteral("kH/s") &&
        unit_name(unit_scale(1.0e6)) == QStringLiteral("MH/s") &&
        unit_name(unit_scale(1.0e9)) == QStringLiteral("GH/s");
  }

 protected:
  void paintEvent(QPaintEvent*) override {
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.fillRect(rect(), QColor(QStringLiteral("#ffffff")));

    const QFontMetricsF metrics(painter.font());
    const auto layout = calculate_layout(size(), metrics);
    draw_panel(painter, metrics, layout.search, tr("Search rate"), QColor(QStringLiteral("#2563eb")),
               false);
    draw_panel(painter, metrics, layout.accepted, tr("Accepted work rate"),
               QColor(QStringLiteral("#d97706")), true);
    painter.setPen(QColor(QStringLiteral("#475467")));
    const auto last_elapsed = samples_.isEmpty() ? 0 : samples_.back().elapsed_seconds;
    const auto first_elapsed = qMax<qint64>(0, last_elapsed - window_minutes_ * 60);
    const auto interval = qMax<qint64>(1, last_elapsed - first_elapsed);
    for (int tick = 0; tick <= 2; ++tick) {
      const auto elapsed = first_elapsed + interval * tick / 2;
      const auto text = format_elapsed(elapsed);
      const auto x = layout.search.plot.left() +
          layout.search.plot.width() * static_cast<qreal>(tick) / 2.0;
      const auto width = metrics.horizontalAdvance(text) + 4.0;
      QRectF label(x - (tick == 0 ? 0 : tick == 2 ? width : width / 2.0),
                   layout.time_tick_top, width, metrics.height());
      painter.drawText(label, (tick == 0 ? Qt::AlignLeft : tick == 2 ? Qt::AlignRight
                                                                  : Qt::AlignHCenter) |
                                   Qt::AlignVCenter,
                       text);
    }
    painter.drawText(layout.elapsed_title, Qt::AlignHCenter | Qt::AlignVCenter,
                     tr("Elapsed time"));
  }

 private:
  struct PanelLayout {
    QRectF title;
    QRectF plot;
    QRectF y_labels;
    double maximum = 1.0;
    double scale = 1.0;
    QString unit;
  };

  struct ChartLayout {
    PanelLayout search;
    PanelLayout accepted;
    QRectF elapsed_title;
    qreal time_tick_top = 0;
  };

  static double unit_scale(double maximum) {
    if (maximum >= 1.0e9) return 1.0e9;
    if (maximum >= 1.0e6) return 1.0e6;
    if (maximum >= 1.0e3) return 1.0e3;
    return 1.0;
  }

  static QString unit_name(double scale) {
    if (scale >= 1.0e9) return QStringLiteral("GH/s");
    if (scale >= 1.0e6) return QStringLiteral("MH/s");
    if (scale >= 1.0e3) return QStringLiteral("kH/s");
    return QStringLiteral("H/s");
  }

  static QString format_elapsed(qint64 seconds) {
    const auto hours = seconds / 3600;
    const auto minutes = (seconds / 60) % 60;
    const auto remainder = seconds % 60;
    return QStringLiteral("%1:%2:%3")
        .arg(hours, 2, 10, QLatin1Char('0'))
        .arg(minutes, 2, 10, QLatin1Char('0'))
        .arg(remainder, 2, 10, QLatin1Char('0'));
  }

  double series_maximum(bool accepted) const {
    const auto last_elapsed = samples_.isEmpty() ? 0 : samples_.back().elapsed_seconds;
    const auto first_elapsed = qMax<qint64>(0, last_elapsed - window_minutes_ * 60);
    double maximum = 0.0;
    for (const auto& sample : samples_) {
      if (sample.elapsed_seconds < first_elapsed) continue;
      const auto value = accepted ? sample.accepted_hps : sample.search_hps;
      if (std::isfinite(value)) maximum = qMax(maximum, value);
    }
    return qMax(maximum, 1.0);
  }

  ChartLayout calculate_layout(const QSizeF& area, const QFontMetricsF& metrics) const {
    const qreal font_height = metrics.height();
    const qreal outer_top = 4.0;
    const qreal outer_bottom = font_height * 2.0 + 10.0;
    const qreal panel_gap = qMax(8.0, font_height * 0.6);
    const qreal panel_title_height = font_height + 5.0;
    const qreal tick_padding = font_height / 2.0 + 2.0;
    const double search_maximum = series_maximum(false);
    const double accepted_maximum = series_maximum(true);
    const double search_scale = unit_scale(search_maximum);
    const double accepted_scale = unit_scale(accepted_maximum);
    const auto search_tick = QString::number(search_maximum / search_scale, 'g', 4);
    const auto accepted_tick = QString::number(accepted_maximum / accepted_scale, 'g', 4);
    const qreal y_label_width = qMax(metrics.horizontalAdvance(search_tick),
                                     metrics.horizontalAdvance(accepted_tick)) + 12.0;
    const qreal plot_left = y_label_width;
    const qreal plot_right = qMax(plot_left + 10.0, area.width() - 8.0);
    const qreal panel_height = qMax(0.0,
        (area.height() - outer_top - outer_bottom - panel_gap) / 2.0);
    const auto make_panel = [&](int index, double maximum, double scale) {
      PanelLayout panel;
      const qreal panel_top = outer_top + index * (panel_height + panel_gap);
      panel.title = QRectF(plot_left, panel_top,
                           qMax(0.0, plot_right - plot_left), panel_title_height);
      const qreal plot_top = panel_top + panel_title_height + tick_padding;
      const qreal plot_bottom = panel_top + panel_height - tick_padding;
      panel.plot = QRectF(plot_left, plot_top, qMax(0.0, plot_right - plot_left),
                          qMax(0.0, plot_bottom - plot_top));
      panel.y_labels = QRectF(0, plot_top - font_height / 2.0,
                             qMax(0.0, y_label_width - 5.0),
                             qMax(0.0, plot_bottom - plot_top + font_height));
      panel.maximum = maximum;
      panel.scale = scale;
      panel.unit = unit_name(scale);
      return panel;
    };
    ChartLayout layout;
    layout.search = make_panel(0, search_maximum, search_scale);
    layout.accepted = make_panel(1, accepted_maximum, accepted_scale);
    layout.time_tick_top = area.height() - outer_bottom + 1.0;
    layout.elapsed_title = QRectF(plot_left, area.height() - font_height - 3.0,
                                  qMax(0.0, plot_right - plot_left), font_height);
    return layout;
  }

  void draw_panel(QPainter& painter, const QFontMetricsF& metrics,
                  const PanelLayout& panel, const QString& caption,
                  const QColor& color, bool accepted) const {
    painter.setPen(color);
    painter.drawText(panel.title, Qt::AlignLeft | Qt::AlignVCenter, caption);
    painter.drawText(panel.title, Qt::AlignRight | Qt::AlignVCenter, panel.unit);
    painter.setPen(QPen(QColor(QStringLiteral("#d8dee9")), 1));
    for (int tick = 0; tick <= 3; ++tick) {
      const qreal fraction = static_cast<qreal>(tick) / 3.0;
      const auto y = panel.plot.top() + panel.plot.height() * fraction;
      painter.drawLine(QPointF(panel.plot.left(), y), QPointF(panel.plot.right(), y));
      const auto value = panel.maximum * (3.0 - tick) / 3.0 / panel.scale;
      const auto label = QString::number(value, 'g', 4);
      const auto label_rect = QRectF(panel.y_labels.left(), y - metrics.height() / 2.0,
                                     panel.y_labels.width(), metrics.height());
      painter.setPen(QColor(QStringLiteral("#667085")));
      painter.drawText(label_rect, Qt::AlignRight | Qt::AlignVCenter, label);
      painter.setPen(QPen(QColor(QStringLiteral("#d8dee9")), 1));
    }

    const auto last_elapsed = samples_.isEmpty() ? 0 : samples_.back().elapsed_seconds;
    const auto first_elapsed = qMax<qint64>(0, last_elapsed - window_minutes_ * 60);
    const auto elapsed_range = qMax<qint64>(1, last_elapsed - first_elapsed);
    QPainterPath path;
    bool segment_started = false;
    QPointF only_point;
    int point_count = 0;
    for (const auto& sample : samples_) {
      if (sample.elapsed_seconds < first_elapsed) continue;
      const double raw_value = accepted ? sample.accepted_hps : sample.search_hps;
      if (!std::isfinite(raw_value)) {
        segment_started = false;
        continue;
      }
      const auto x_fraction = static_cast<qreal>(sample.elapsed_seconds - first_elapsed) /
          static_cast<qreal>(elapsed_range);
      const auto y_fraction = qBound(0.0, raw_value / panel.maximum, 1.0);
      const QPointF point(panel.plot.left() + panel.plot.width() * x_fraction,
                          panel.plot.bottom() - panel.plot.height() * y_fraction);
      if (!segment_started) path.moveTo(point);
      else path.lineTo(point);
      segment_started = true;
      only_point = point;
      ++point_count;
    }
    painter.save();
    painter.setClipRect(panel.plot);
    painter.setPen(QPen(color, 2));
    painter.drawPath(path);
    if (point_count == 1) painter.drawEllipse(only_point, 2.5, 2.5);
    painter.restore();
    if (point_count == 0) {
      painter.setPen(QColor(QStringLiteral("#667085")));
      painter.drawText(panel.plot, Qt::AlignCenter, tr("Waiting for samples"));
    }
  }

  QVector<Sample> samples_;
  int window_minutes_ = 5;
};

class MainWindow final : public QMainWindow {
 public:
  explicit MainWindow(bool persist_settings = true, bool enable_gpu_telemetry = true,
                      QWidget* parent = nullptr)
      : QMainWindow(parent), persist_settings_(persist_settings),
        enable_gpu_telemetry_(enable_gpu_telemetry),
        backend_([this](const QJsonObject& event) {
          handle_event(event);
        }),
        cli_backend_([this](const QJsonObject& event) { handle_event(event); },
                     [this](const QString& message) { log_diagnostic(message); },
                     [this] { on_cli_started(); },
                     [this](int code, QProcess::ExitStatus status) {
                       on_cli_finished(code, status);
                     }) {
    setWindowTitle(tr("PEPEPOW Miner - Desktop Alpha"));
    build_ui();
    build_tray();
    if (persist_settings_) restore_settings();
  }

  ~MainWindow() override {
    gpu_telemetry_timer_.stop();
    if (!gpu_telemetry_process_) return;
    QObject::disconnect(gpu_telemetry_process_, nullptr, this, nullptr);
    if (gpu_telemetry_process_->state() != QProcess::NotRunning) {
      gpu_telemetry_process_->kill();
      gpu_telemetry_process_->waitForFinished(1000);
    }
  }

  void set_mock_tick_interval_for_test(int milliseconds) {
    backend_.set_tick_interval_for_test(milliseconds);
  }

  bool run_cli_start_failure_self_test() {
    QTemporaryDir fixture;
    if (!fixture.isValid()) return false;
    auto* start = findChild<QPushButton*>(QStringLiteral("startButton"));
    auto* stop = findChild<QPushButton*>(QStringLiteral("stopButton"));
    if (!start || !stop) return false;

    backend_selector_->setCurrentIndex(backend_selector_->findData(QStringLiteral("cli")));
    device_->setCurrentIndex(device_->findData(QStringLiteral("cpu")));
    endpoint_->setText(QStringLiteral("stratum+tcp://127.0.0.1:1"));
    payout_->setText(QStringLiteral("synthetic-public-address"));
    cpu_executable_->setText(QDir(fixture.path()).filePath(QStringLiteral("missing.exe")));
    start->click();
    const bool missing_rejected = start->isEnabled() && !stop->isEnabled() &&
        connection_status_->text() == tr("Connection failed") &&
        status_->text() == tr("Select an existing miner executable for this device or keep it in the Alpha bundle's bin folder.");

    // A deliberately invalid local file exercises QProcess's failed-start path.
    const auto invalid_path = QDir(fixture.path()).filePath(QStringLiteral("invalid-fixture.exe"));
    QFile invalid(invalid_path);
    if (!invalid.open(QIODevice::WriteOnly) || invalid.write("invalid fixture") != 15) return false;
    invalid.close();
    cpu_executable_->setText(invalid_path);
    start->click();
    bool completed = false;
    QEventLoop loop;
    QTimer poll;
    poll.setInterval(5);
    QObject::connect(&poll, &QTimer::timeout, &loop, [&] {
      if (!session_active_ && !cli_backend_.is_running()) {
        completed = true;
        loop.quit();
      }
    });
    QTimer::singleShot(2000, &loop, &QEventLoop::quit);
    poll.start();
    loop.exec();
    const auto error_prefix = tr("Miner process failed to start: %1")
                                  .section(QStringLiteral("%1"), 0, 0);
    const bool passed = missing_rejected && completed && isVisible() && start->isEnabled() &&
        !stop->isEnabled() && connection_status_->text() == tr("Connection failed") &&
        status_->text().startsWith(error_prefix);
    if (!passed)
      std::fprintf(stderr, "CLI start failure: missing=%d completed=%d visible=%d status=%s\n",
                   missing_rejected, completed, isVisible(), status_->text().toUtf8().constData());
    return passed;
  }

  bool run_mock_self_test(bool expect_traditional_chinese = false) {
    auto* start = findChild<QPushButton*>(QStringLiteral("startButton"));
    auto* stop = findChild<QPushButton*>(QStringLiteral("stopButton"));
    auto* log = findChild<QPlainTextEdit*>(QStringLiteral("eventLog"));
    auto* payout = findChild<QLineEdit*>(QStringLiteral("payoutAddressInput"));
    auto* status_box = findChild<QGroupBox*>(QStringLiteral("statusBox"));
    auto* paths_toggle = findChild<QToolButton*>(QStringLiteral("advancedCliPathsToggle"));
    auto* paths_box = findChild<QGroupBox*>(QStringLiteral("cliPathsBox"));
    auto* developer_toggle = findChild<QToolButton*>(QStringLiteral("developerOptionsToggle"));
    auto* diagnostics_toggle = findChild<QToolButton*>(QStringLiteral("diagnosticsToggle"));
    if (!start || !stop || !log || !payout || !status_box || !paths_toggle || !paths_box) {
      std::fprintf(stderr, "mock self-test: required UI object missing\n");
      return false;
    }
    const bool default_cli_and_no_auto_start =
        backend_selector_->currentData().toString() == QStringLiteral("cli") &&
        start->isEnabled() && !stop->isEnabled() && !cli_backend_.is_running();
    const bool developer_and_diagnostics_collapsed = developer_toggle && diagnostics_toggle &&
        !developer_toggle->isChecked() && !developer_options_box_->isVisible() &&
        !diagnostics_toggle->isChecked() && log->isHidden();
    if (developer_toggle) developer_toggle->setChecked(true);
    backend_selector_->setCurrentIndex(backend_selector_->findData(QStringLiteral("mock")));
    const bool cli_paths_hidden_in_mock = paths_toggle->isHidden() && paths_box->isHidden();

    payout->setText(QStringLiteral("synthetic-public-address"));
    QEventLoop loop;
    bool second_start_scheduled = false;
    bool user_stop_scheduled = false;
    bool repeated_start_ignored = false;
    QTimer poll;
    poll.setInterval(5);
    QObject::connect(&poll, &QTimer::timeout, &loop, [&] {
      const auto current_events = log->toPlainText();
      const auto summaries = current_events.count(QStringLiteral("\"event\":\"summary\""));
      if (summaries >= 2) {
        loop.quit();
        return;
      }
      if (summaries == 1 && !second_start_scheduled) {
        second_start_scheduled = true;
        QTimer::singleShot(0, start, &QPushButton::click);
      }
      if (current_events.count(QStringLiteral("\"event\":\"run_started\"")) >= 2 &&
          !user_stop_scheduled) {
        user_stop_scheduled = true;
        QTimer::singleShot(50, stop, [stop] {
          stop->click();
          stop->click();
        });
      }
    });
    QTimer::singleShot(0, start, [&] {
      start->click();
      repeated_start_ignored = !start->isEnabled() && stop->isEnabled();
      start->click();
    });
    QTimer::singleShot(4000, &loop, &QEventLoop::quit);
    poll.start();
    loop.exec();
    poll.stop();

    const QString events = log->toPlainText();
    const bool passed = default_cli_and_no_auto_start && developer_and_diagnostics_collapsed &&
           repeated_start_ignored &&
           cli_paths_hidden_in_mock &&
           events.count(QStringLiteral("\"event\":\"run_started\"")) == 2 &&
           events.contains(QStringLiteral("\"event\":\"connected\"")) &&
           events.contains(QStringLiteral("\"event\":\"authorized\"")) &&
           events.contains(QStringLiteral("\"event\":\"search_started\"")) &&
           events.contains(QStringLiteral("\"event\":\"share_accepted\"")) &&
           events.contains(QStringLiteral("\"event\":\"share_rejected\"")) &&
           events.count(QStringLiteral("\"event\":\"summary\"")) == 2 &&
           events.contains(QStringLiteral("\"stop_reason\":\"user_stop\"")) &&
           !events.contains(QStringLiteral("synthetic-public-address")) &&
           (!expect_traditional_chinese ||
            (start->text() == QStringLiteral("開始模擬") &&
             status_box->title() == QStringLiteral("工作狀態（模擬）")));
    if (!passed) std::fprintf(stderr,
        "mock self-test flags: default-cli=%d collapsed=%d paths-hidden=%d active=%d stopped=%d backend=%s start=%s title=%s translated=%d\nmock self-test event log: %s\n",
        default_cli_and_no_auto_start, developer_and_diagnostics_collapsed,
        cli_paths_hidden_in_mock, session_active_, start->isEnabled(),
        backend_selector_->currentData().toString().toUtf8().constData(),
        start->text().toUtf8().constData(), status_box->title().toUtf8().constData(),
        expect_traditional_chinese, events.toUtf8().constData());
    return passed;
  }

  bool run_tray_self_test(bool expect_traditional_chinese = false) {
    auto* show_action = findChild<QAction*>(QStringLiteral("trayShowAction"));
    auto* hide_action = findChild<QAction*>(QStringLiteral("trayHideAction"));
    auto* stop_action = findChild<QAction*>(QStringLiteral("trayStopAction"));
    auto* exit_action = findChild<QAction*>(QStringLiteral("trayExitAction"));
    if (!tray_icon_ || !show_action || !hide_action || !stop_action || !exit_action ||
        tray_icon_->contextMenu() == nullptr || stop_action->isEnabled())
      return false;
    if (expect_traditional_chinese &&
        (show_action->text() != QStringLiteral("顯示視窗") ||
         hide_action->text() != QStringLiteral("隱藏視窗") ||
         stop_action->text() != QStringLiteral("停止挖礦") ||
         exit_action->text() != QStringLiteral("結束")))
      return false;

    hide_action->trigger();
    const bool hidden = isHidden() && show_action->isEnabled() && !hide_action->isEnabled();
    show_action->trigger();
    const bool shown = isVisible() && !show_action->isEnabled() && hide_action->isEnabled();
    const bool tray_host_available = QSystemTrayIcon::isSystemTrayAvailable();
    const bool tray_registered = tray_icon_->isVisible();
    std::fprintf(stderr, "tray actions passed; native host available=%d icon registered=%d\n",
                 tray_host_available, tray_registered);
    return hidden && shown && !stop_action->isEnabled() && exit_action->isEnabled() &&
           tray_host_available == tray_registered;
  }

  bool run_cli_self_test(const QString& fake_executable) {
    auto* start = findChild<QPushButton*>(QStringLiteral("startButton"));
    auto* stop = findChild<QPushButton*>(QStringLiteral("stopButton"));
    auto* log = findChild<QPlainTextEdit*>(QStringLiteral("eventLog"));
    auto* payout = findChild<QLineEdit*>(QStringLiteral("payoutAddressInput"));
    auto* extranonce2 = findChild<QLineEdit*>(QStringLiteral("extranonce2Input"));
    auto* paths_toggle = findChild<QToolButton*>(QStringLiteral("advancedCliPathsToggle"));
    auto* paths_box = findChild<QGroupBox*>(QStringLiteral("cliPathsBox"));
    auto* tray_stop = findChild<QAction*>(QStringLiteral("trayStopAction"));
    auto* diagnostics_toggle = findChild<QToolButton*>(QStringLiteral("diagnosticsToggle"));
    auto* diagnostics_export = findChild<QPushButton*>(QStringLiteral("diagnosticsExportButton"));
    if (!start || !stop || !log || !payout || !extranonce2 || !paths_toggle ||
        !paths_box || !tray_stop || !diagnostics_toggle || !diagnostics_export ||
        !QFileInfo(fake_executable).isFile()) {
      std::fprintf(stderr, "CLI self-test: required UI object or fixture missing\n");
      return false;
    }
    backend_selector_->setCurrentIndex(backend_selector_->findData(QStringLiteral("cli")));
    history_timer_.setInterval(20);
    select_custom_endpoint_for_test();
    const bool paths_start_collapsed = !paths_toggle->isChecked() && paths_box->isHidden();
    paths_toggle->click();
    const bool paths_expand_on_demand = paths_toggle->isChecked() && !paths_box->isHidden();
    paths_toggle->click();
    const bool paths_collapse_on_demand = !paths_toggle->isChecked() && paths_box->isHidden();
    diagnostics_toggle->click();
    const bool diagnostics_export_available = diagnostics_export->isVisible();
    diagnostics_toggle->click();
    endpoint_->setText(QStringLiteral("stratum+tcp://127.0.0.1:39333"));
    payout->setText(QStringLiteral("synthetic-public-address"));
    extranonce2->setText(QStringLiteral("a1b2c3d4"));
    cpu_executable_->setText(fake_executable);
    device_->setCurrentIndex(device_->findData(QStringLiteral("cpu")));
    threads_->setValue(2);
    extranonce2->setText(QStringLiteral("xyz"));
    start->click();
    const bool invalid_extranonce_rejected = start->isEnabled() && !stop->isEnabled() &&
        !log->toPlainText().contains(QStringLiteral("\"event\":\"run_started\""));
    extranonce2->setText(QStringLiteral("a1b2c3d4"));

    QEventLoop loop;
    bool stop_scheduled = false;
    bool saw_hashrate = false;
    QTimer poll;
    poll.setInterval(5);
    QObject::connect(&poll, &QTimer::timeout, &loop, [&] {
      const auto events = log->toPlainText();
      const auto* current_hashrate = findChild<QLabel*>(QStringLiteral("hashrateValue"));
      if (current_hashrate && current_hashrate->text().contains(QStringLiteral("15.00")))
        saw_hashrate = true;
      if (!stop_scheduled && events.contains(QStringLiteral("\"event\":\"share_rejected\""))) {
        if (backend_selector_->isEnabled()) {
          loop.quit();
          return;
        }
        // Simulate a stale selector value: Stop must still target the running CLI.
        backend_selector_->setCurrentIndex(
            backend_selector_->findData(QStringLiteral("mock")));
        stop_scheduled = true;
        QTimer::singleShot(0, tray_stop, &QAction::trigger);
      }
      if (events.contains(QStringLiteral("\"stop_reason\":\"stop_file\"")) &&
          start->isEnabled())
        loop.quit();
    });
    QTimer::singleShot(0, &loop, [start] {
      qputenv("PEPEPOW_FAKE_DIAGNOSTIC_STRESS", "1");
      start->click();
      qunsetenv("PEPEPOW_FAKE_DIAGNOSTIC_STRESS");
    });
    QTimer::singleShot(5000, &loop, &QEventLoop::quit);
    poll.start();
    loop.exec();
    poll.stop();

    const QString events = log->toPlainText();
    const auto* status = findChild<QLabel*>(QStringLiteral("statusValue"));
    const auto* accepted = findChild<QLabel*>(QStringLiteral("acceptedValue"));
    const auto* rejected = findChild<QLabel*>(QStringLiteral("rejectedValue"));
    const auto* whole_session_hashrate = findChild<QLabel*>(QStringLiteral("wholeSessionHashrateValue"));
    const auto* accepted_rate = findChild<QLabel*>(QStringLiteral("effectiveHashrateValue"));
    const auto* stale_candidates = findChild<QLabel*>(QStringLiteral("staleCandidatesValue"));
    const auto* connection = findChild<QLabel*>(QStringLiteral("connectionStatusValue"));
    const auto* job = findChild<QLabel*>(QStringLiteral("jobStatusValue"));
    for (int index = 0; index < 4000; ++index) {
      append_diagnostic_record(QJsonObject{
          {QStringLiteral("event"), QStringLiteral("diagnostic_rotation_self_test")},
          {QStringLiteral("sequence"), index},
          {QStringLiteral("payload"), QString(1400, QLatin1Char('x'))}});
    }
    append_diagnostic_record(QJsonObject{
        {QStringLiteral("event"), QStringLiteral("diagnostic_oversize_self_test")},
        {QStringLiteral("payload"), QString(128 * 1024, QLatin1Char('x'))}});
    append_diagnostic_record(QJsonObject{
        {QStringLiteral("event"), QStringLiteral("diagnostic_redaction_self_test")},
        {QStringLiteral("message"), QStringLiteral("synthetic-public-address")}});
    const auto diagnostics = diagnostic_spool_contents_for_test();
    const auto diagnostic_spool_size = diagnostic_spool_size_for_test();
    const bool passed = paths_start_collapsed && paths_expand_on_demand &&
           paths_collapse_on_demand && invalid_extranonce_rejected && stop_scheduled &&
           diagnostics_export_available &&
           start->isEnabled() &&
           backend_selector_->isEnabled() &&
           events.contains(QStringLiteral("\"event\":\"connected\"")) &&
           events.contains(QStringLiteral("\"event\":\"authorized\"")) &&
           events.contains(QStringLiteral("\"event\":\"search_started\"")) &&
           events.contains(QStringLiteral("\"event\":\"share_accepted\"")) &&
           events.contains(QStringLiteral("\"event\":\"share_rejected\"")) &&
           events.contains(QStringLiteral("\"event\":\"post_oversized_line\"")) &&
           events.contains(QStringLiteral("Oversized miner JSONL line suppressed.")) &&
           events.contains(QStringLiteral("Oversized miner diagnostic line suppressed.")) &&
           events.contains(QStringLiteral("post oversized stderr line")) &&
           events.contains(QStringLiteral("\"event\":\"summary\"")) &&
           events.contains(QStringLiteral("\"stop_reason\":\"stop_file\"")) &&
           events.contains(QStringLiteral("[redacted]")) &&
           !events.contains(QStringLiteral("synthetic-public-address")) &&
           !events.contains(QStringLiteral("P11111111111111111111111111")) &&
           status && status->text().contains(tr("Mining stopped by the user.")) &&
           connection && connection->text() == tr("Stopped") &&
           job && job->text() == QStringLiteral("—") &&
           accepted && accepted->text() == QStringLiteral("2") &&
           rejected && rejected->text().startsWith(QStringLiteral("1 (33.33%")) &&
           accepted_rate && accepted_rate->text().contains(QStringLiteral("4.00")) &&
           whole_session_hashrate && whole_session_hashrate->text().contains(QStringLiteral("2.50")) &&
           stale_candidates && stale_candidates->text() == QStringLiteral("1") &&
           diagnostics.contains("\"source\":\"Desktop Alpha sanitized GUI event stream\"") &&
           diagnostics.contains("\"event\":\"diagnostic_history_rotated\"") &&
           diagnostics.contains("\"sequence\":3999") &&
           diagnostics.contains("\"event\":\"diagnostic_record_suppressed\"") &&
           diagnostics.contains("\"event\":\"diagnostic_redaction_self_test\"") &&
           diagnostic_spool_size <= maximum_diagnostic_spool_bytes &&
           !diagnostics.contains("synthetic-public-address") &&
           !diagnostics.contains("P11111111111111111111111111") &&
           diagnostics.contains("[redacted]") &&
           history_chart_->sample_count() > 0 && saw_hashrate;
    return passed;
  }

  bool run_cli_cuda_persistent_mode_self_test(const QString& fake_executable) {
    auto* start = findChild<QPushButton*>(QStringLiteral("startButton"));
    auto* stop = findChild<QPushButton*>(QStringLiteral("stopButton"));
    auto* log = findChild<QPlainTextEdit*>(QStringLiteral("eventLog"));
    auto* payout = findChild<QLineEdit*>(QStringLiteral("payoutAddressInput"));
    auto* mode = findChild<QComboBox*>(QStringLiteral("cudaEngineModeInput"));
    auto* engine_status = findChild<QLabel*>(QStringLiteral("cudaEngineDiagnosticsValue"));
    if (!start || !stop || !log || !payout || !mode || !engine_status ||
        !QFileInfo(fake_executable).isFile()) {
      std::fprintf(stderr, "CUDA engine mode self-test: required UI object or fixture missing\n");
      return false;
    }
    QString test_cuda_executable = fake_executable;
    QString expected_process_guard;
#ifndef Q_OS_WIN
    QTemporaryDir process_guard_fixture;
    if (!process_guard_fixture.isValid()) return false;
    test_cuda_executable = process_guard_fixture.filePath(QStringLiteral("fake-live-miner"));
    expected_process_guard = process_guard_fixture.filePath(
        QStringLiteral("pepepow-v014-ipc-child-guard"));
    const auto fake_permissions = QFileInfo(fake_executable).permissions();
    if (!QFile::copy(fake_executable, test_cuda_executable) ||
        !QFile::copy(fake_executable, expected_process_guard) ||
        !QFile::setPermissions(test_cuda_executable, fake_permissions) ||
        !QFile::setPermissions(expected_process_guard, fake_permissions)) {
      std::fprintf(stderr, "CUDA engine mode self-test: could not create process-guard fixtures\n");
      return false;
    }
#endif
    backend_selector_->setCurrentIndex(backend_selector_->findData(QStringLiteral("cli")));
    select_custom_endpoint_for_test();
    endpoint_->setText(QStringLiteral("stratum+tcp://127.0.0.1:39333"));
    mode_->setCurrentIndex(mode_->findData(QStringLiteral("POOL")));
    payout->setText(QStringLiteral("synthetic-public-address"));
    extranonce2_->setText(QStringLiteral("a1b2c3d4"));
    cuda_executable_->setText(test_cuda_executable);
    cuda_engine_->setText(fake_executable);
    cpu_oracle_->setText(fake_executable);
    device_->setCurrentIndex(device_->findData(QStringLiteral("cuda")));
    mode->setCurrentIndex(mode->findData(QStringLiteral("persistent")));
    threads_->setValue(2);
    run_mode_->setCurrentIndex(run_mode_->findData(QStringLiteral("continuous")));
    retries_->setValue(10);
    submit_interval_->setValue(1000);
    cuda_batch_size_->setValue(1);
    log->clear();

    QEventLoop loop;
    bool stop_scheduled = false;
    QTimer poll;
    poll.setInterval(5);
    QObject::connect(&poll, &QTimer::timeout, &loop, [&] {
      const auto events = log->toPlainText();
      if (!stop_scheduled && events.contains(QStringLiteral("\"event\":\"share_rejected\""))) {
        stop_scheduled = true;
        stop->click();
      }
      if (events.contains(QStringLiteral("\"stop_reason\":\"stop_file\"")) &&
          start->isEnabled())
        loop.quit();
    });
    qputenv("PEPEPOW_FAKE_EXPECT_CUDA_ENGINE_MODE", "persistent");
#ifndef Q_OS_WIN
    qputenv("PEPEPOW_FAKE_EXPECT_CUDA_PROCESS_GUARD",
            expected_process_guard.toUtf8());
#endif
    QTimer::singleShot(0, start, &QPushButton::click);
    QTimer::singleShot(5000, &loop, &QEventLoop::quit);
    poll.start();
    loop.exec();
    poll.stop();
    qunsetenv("PEPEPOW_FAKE_EXPECT_CUDA_ENGINE_MODE");
#ifndef Q_OS_WIN
    qunsetenv("PEPEPOW_FAKE_EXPECT_CUDA_PROCESS_GUARD");
#endif

    const auto events = log->toPlainText();
    const auto* device_status = findChild<QLabel*>(QStringLiteral("selectedDeviceValue"));
    const bool passed = stop_scheduled && start->isEnabled() &&
        events.contains(QStringLiteral("\"cuda_engine_mode\":\"persistent\"")) &&
        events.contains(QStringLiteral("\"persistent_cuda_request\":{")) &&
        device_status && device_status->text().contains(tr("Persistent (experimental)")) &&
        engine_status->text().contains(tr("cache hit")) &&
        events.contains(QStringLiteral("\"stop_reason\":\"stop_file\"")) &&
        !events.contains(QStringLiteral("synthetic-public-address"));
    if (!passed)
      std::fprintf(stderr, "CUDA engine mode self-test: stop=%d start=%d status=%s\n%s\n",
                   stop_scheduled, start->isEnabled(), engine_status->text().toUtf8().constData(),
                   events.toUtf8().constData());
    return passed;
  }

  bool start_cli_orphan_self_test(const QString& fake_executable,
                                  const QString& child_pid_file) {
    if (!QFileInfo(fake_executable).isFile() || child_pid_file.trimmed().isEmpty())
      return false;
    QFile::remove(child_pid_file);
    LiveCliSettings settings;
    settings.endpoint = QStringLiteral("stratum+tcp://127.0.0.1:39333");
    settings.login = QStringLiteral("synthetic-public-address");
    settings.extranonce2 = QStringLiteral("a1b2c3d4");
    settings.mode = QStringLiteral("POOL");
    settings.device = QStringLiteral("cpu");
    settings.cpu_executable = fake_executable;
    settings.threads = 2;
    settings.continuous = true;
    settings.retries = 10;
    settings.submit_interval_ms = 1000;
    qputenv("PEPEPOW_FAKE_CHILD_PID_FILE", child_pid_file.toUtf8());
    qputenv("PEPEPOW_FAKE_GRANDCHILD_PID_FILE",
            (child_pid_file + QStringLiteral(".grandchild")).toUtf8());
    const bool started = cli_backend_.start(settings);
    qunsetenv("PEPEPOW_FAKE_CHILD_PID_FILE");
    qunsetenv("PEPEPOW_FAKE_GRANDCHILD_PID_FILE");
    return started;
  }

  bool run_cli_repeated_session_self_test(const QString& fake_executable) {
    auto* start = findChild<QPushButton*>(QStringLiteral("startButton"));
    auto* stop = findChild<QPushButton*>(QStringLiteral("stopButton"));
    auto* log = findChild<QPlainTextEdit*>(QStringLiteral("eventLog"));
    auto* payout = findChild<QLineEdit*>(QStringLiteral("payoutAddressInput"));
    if (!start || !stop || !log || !payout || !QFileInfo(fake_executable).isFile())
      return false;
    backend_selector_->setCurrentIndex(backend_selector_->findData(QStringLiteral("cli")));
    select_custom_endpoint_for_test();
    endpoint_->setText(QStringLiteral("stratum+tcp://127.0.0.1:39333"));
    payout->setText(QStringLiteral("synthetic-public-address"));
    extranonce2_->setText(QStringLiteral("a1b2c3d4"));
    cpu_executable_->setText(fake_executable);
    device_->setCurrentIndex(device_->findData(QStringLiteral("cpu")));
    threads_->setValue(2);

    for (int session = 0; session < 3; ++session) {
      log->clear();
      bool stop_requested = false;
      QEventLoop loop;
      QTimer poll;
      poll.setInterval(5);
      QObject::connect(&poll, &QTimer::timeout, &loop, [&] {
        const auto events = log->toPlainText();
        if (!stop_requested && stop->isEnabled() &&
            events.contains(QStringLiteral("\"event\":\"share_rejected\""))) {
          stop_requested = true;
          stop->click();
        }
        if (stop_requested && start->isEnabled() &&
            events.contains(QStringLiteral("\"stop_reason\":\"stop_file\"")))
          loop.quit();
      });
      QTimer::singleShot(0, start, &QPushButton::click);
      QTimer::singleShot(5000, &loop, &QEventLoop::quit);
      poll.start();
      loop.exec();
      poll.stop();
      const auto events = log->toPlainText();
      if (!stop_requested || !start->isEnabled() || stop->isEnabled() ||
          !events.contains(QStringLiteral("\"event\":\"run_started\"")) ||
          !events.contains(QStringLiteral("\"stop_reason\":\"stop_file\""))) {
        std::fprintf(stderr, "CLI repeated-session self-test failed at session %d: %s\n",
                     session + 1, events.toUtf8().constData());
        return false;
      }
    }
    return true;
  }

  bool run_cli_reconnect_self_test(const QString& fake_executable,
                                   bool expect_traditional_chinese = false,
                                   bool expect_search_failure = false) {
    auto* start = findChild<QPushButton*>(QStringLiteral("startButton"));
    auto* stop = findChild<QPushButton*>(QStringLiteral("stopButton"));
    auto* log = findChild<QPlainTextEdit*>(QStringLiteral("eventLog"));
    auto* payout = findChild<QLineEdit*>(QStringLiteral("payoutAddressInput"));
    auto* status = findChild<QLabel*>(QStringLiteral("statusValue"));
    if (!start || !stop || !log || !payout || !status ||
        !QFileInfo(fake_executable).isFile()) {
      std::fprintf(stderr, "CLI reconnect self-test: required UI object or fixture missing\n");
      return false;
    }
    backend_selector_->setCurrentIndex(backend_selector_->findData(QStringLiteral("cli")));
    select_custom_endpoint_for_test();
    endpoint_->setText(expect_search_failure
        ? QStringLiteral("stratum+tcp://127.0.0.1:39335")
        : QStringLiteral("stratum+tcp://127.0.0.1:39334"));
    payout->setText(QStringLiteral("synthetic-public-address"));
    extranonce2_->setText(QStringLiteral("a1b2c3d4"));
    cpu_executable_->setText(fake_executable);
    device_->setCurrentIndex(device_->findData(QStringLiteral("cpu")));
    threads_->setValue(2);

    QEventLoop loop;
    QTimer poll;
    bool saw_retry_one_status = false;
    bool saw_retry_two_status = false;
    poll.setInterval(5);
    QObject::connect(&poll, &QTimer::timeout, &loop, [&] {
      const auto retry_one_status = expect_traditional_chinese
          ? QStringLiteral("第 1 次")
          : QStringLiteral("Reconnecting in 100 ms (retry 1)");
      const auto retry_two_status = expect_traditional_chinese
          ? QStringLiteral("第 2 次")
          : QStringLiteral("Reconnecting in 200 ms (retry 2)");
      saw_retry_one_status = saw_retry_one_status || status->text().contains(retry_one_status);
      saw_retry_two_status = saw_retry_two_status || status->text().contains(retry_two_status);
      if (start->isEnabled() && log->toPlainText().contains(
              QStringLiteral("\"event\":\"summary\"")))
        loop.quit();
    });
    QTimer::singleShot(0, start, &QPushButton::click);
    QTimer::singleShot(5000, &loop, &QEventLoop::quit);
    poll.start();
    loop.exec();
    poll.stop();

    const auto events = log->toPlainText();
    const auto expected_status = expect_traditional_chinese
        ? QStringLiteral("礦工已用完重連次數。")
        : QStringLiteral("The miner exhausted its reconnect attempts.");
    const auto expected_search_failure_status = expect_traditional_chinese
        ? QStringLiteral("挖礦因無法復原的連線或通訊協定錯誤停止。")
        : QStringLiteral("Mining stopped after an unrecoverable connection or protocol error.");
    const bool events_are_search_failure =
        events.contains(QStringLiteral("\"event\":\"connected\"")) &&
        events.contains(QStringLiteral("\"event\":\"authorized\"")) &&
        events.contains(QStringLiteral("\"stop_reason\":\"transport_or_protocol\"")) &&
        !events.contains(QStringLiteral("\"event\":\"connect_failed\"")) &&
        !events.contains(QStringLiteral("\"event\":\"retry_wait\""));
    if (expect_search_failure) {
      const bool passed = start->isEnabled() && !stop->isEnabled() &&
          events_are_search_failure && status->text().contains(expected_search_failure_status) &&
          !status->text().contains(expected_status) &&
          !events.contains(QStringLiteral("synthetic-public-address"));
      if (!passed)
        std::fprintf(stderr, "CLI search failure self-test status: %s\nCLI events: %s\n",
                     status->text().toUtf8().constData(), events.toUtf8().constData());
      return passed;
    }
    const bool passed = start->isEnabled() && !stop->isEnabled() &&
        events.contains(QStringLiteral("\"event\":\"connected\"")) &&
        events.contains(QStringLiteral("\"event\":\"authorized\"")) &&
        events.contains(QStringLiteral("\"event\":\"connect_failed\"")) &&
        events.contains(QStringLiteral("\"event\":\"retry_wait\"")) &&
        events.contains(QStringLiteral("\"stop_reason\":\"transport_or_protocol\"")) &&
        saw_retry_one_status && saw_retry_two_status && status->text().contains(expected_status) &&
        status->text().contains(QStringLiteral("refused")) &&
        !events.contains(QStringLiteral("synthetic-public-address"));
    if (!passed)
      std::fprintf(stderr, "CLI reconnect self-test status: %s\nCLI reconnect events: %s\n",
                   status->text().toUtf8().constData(), events.toUtf8().constData());
    return passed;
  }

  bool run_cli_exit_self_test(const QString& fake_executable) {
    auto* start = findChild<QPushButton*>(QStringLiteral("startButton"));
    auto* log = findChild<QPlainTextEdit*>(QStringLiteral("eventLog"));
    auto* payout = findChild<QLineEdit*>(QStringLiteral("payoutAddressInput"));
    auto* extranonce2 = findChild<QLineEdit*>(QStringLiteral("extranonce2Input"));
    auto* tray_exit = findChild<QAction*>(QStringLiteral("trayExitAction"));
    if (!start || !log || !payout || !extranonce2 || !tray_exit ||
        !QFileInfo(fake_executable).isFile()) {
      std::fprintf(stderr, "CLI exit self-test: required UI object or fixture missing\n");
      return false;
    }
    backend_selector_->setCurrentIndex(backend_selector_->findData(QStringLiteral("cli")));
    select_custom_endpoint_for_test();
    endpoint_->setText(QStringLiteral("stratum+tcp://127.0.0.1:39333"));
    payout->setText(QStringLiteral("synthetic-public-address"));
    extranonce2->setText(QStringLiteral("a1b2c3d4"));
    cpu_executable_->setText(fake_executable);
    device_->setCurrentIndex(device_->findData(QStringLiteral("cpu")));
    threads_->setValue(2);

    QEventLoop loop;
    bool exit_requested = false;
    QTimer poll;
    poll.setInterval(5);
    QObject::connect(&poll, &QTimer::timeout, &loop, [&] {
      const auto events = log->toPlainText();
      if (!exit_requested && events.contains(QStringLiteral("\"event\":\"share_rejected\""))) {
        exit_requested = true;
        QTimer::singleShot(0, tray_exit, &QAction::trigger);
      }
      if (exit_requested && isHidden() && start->isEnabled() &&
          !cli_backend_.is_running() &&
          events.contains(QStringLiteral("\"stop_reason\":\"stop_file\"")))
        loop.quit();
    });
    QTimer::singleShot(0, start, &QPushButton::click);
    QTimer::singleShot(8000, &loop, &QEventLoop::quit);
    poll.start();
    loop.exec();
    poll.stop();

    const auto events = log->toPlainText();
    const bool passed = exit_requested && isHidden() && start->isEnabled() &&
        !cli_backend_.is_running() &&
        events.contains(QStringLiteral("\"event\":\"summary\"")) &&
        events.contains(QStringLiteral("\"stop_reason\":\"stop_file\"")) &&
        !events.contains(QStringLiteral("synthetic-public-address"));
    if (!passed)
      std::fprintf(stderr, "CLI exit self-test: exit=%d hidden=%d start=%d running=%d\n%s\n",
                   exit_requested, isHidden(), start->isEnabled(), cli_backend_.is_running(),
                   events.toUtf8().constData());
    return passed;
  }

  bool run_cli_share_loopback_self_test(const QString& miner_executable,
                                        const QString& endpoint) {
    auto* start = findChild<QPushButton*>(QStringLiteral("startButton"));
    auto* stop = findChild<QPushButton*>(QStringLiteral("stopButton"));
    auto* log = findChild<QPlainTextEdit*>(QStringLiteral("eventLog"));
    auto* payout = findChild<QLineEdit*>(QStringLiteral("payoutAddressInput"));
    auto* accepted = findChild<QLabel*>(QStringLiteral("acceptedValue"));
    if (!start || !stop || !log || !payout || !accepted ||
        !QFileInfo(miner_executable).isFile() || endpoint.isEmpty()) {
      std::fprintf(stderr, "CLI handshake self-test: required input missing\n");
      return false;
    }
    backend_selector_->setCurrentIndex(backend_selector_->findData(QStringLiteral("cli")));
    select_custom_endpoint_for_test();
    endpoint_->setText(endpoint);
    payout->setText(QStringLiteral("synthetic-public-address"));
    cpu_executable_->setText(miner_executable);
    mode_->setCurrentIndex(mode_->findData(QStringLiteral("POOL")));
    device_->setCurrentIndex(device_->findData(QStringLiteral("cpu")));
    threads_->setValue(1);
    run_mode_->setCurrentIndex(run_mode_->findData(QStringLiteral("continuous")));
    response_goal_->setValue(10);
    max_runtime_->setValue(30);
    submit_interval_->setValue(1000);

    QEventLoop loop;
    bool stop_scheduled = false;
    QTimer poll;
    poll.setInterval(5);
    QObject::connect(&poll, &QTimer::timeout, &loop, [&] {
      const auto events = log->toPlainText();
      if (!stop_scheduled && events.contains(QStringLiteral("\"event\":\"share_accepted\""))) {
        stop_scheduled = true;
        QTimer::singleShot(0, stop, &QPushButton::click);
      }
      if (events.contains(QStringLiteral("\"stop_reason\":\"stop_file\"")) &&
          start->isEnabled())
        loop.quit();
    });
    QTimer::singleShot(0, start, &QPushButton::click);
    QTimer::singleShot(8000, &loop, &QEventLoop::quit);
    poll.start();
    loop.exec();
    poll.stop();

    const auto events = log->toPlainText();
    const auto* status = findChild<QLabel*>(QStringLiteral("statusValue"));
    const bool passed = stop_scheduled && start->isEnabled() &&
           events.contains(QStringLiteral("\"event\":\"connected\"")) &&
           events.contains(QStringLiteral("\"event\":\"authorized\"")) &&
           events.contains(QStringLiteral("\"event\":\"candidate\"")) &&
           events.contains(QStringLiteral("\"device\":\"cpu\"")) &&
           events.contains(QStringLiteral("\"event\":\"submit_sent\"")) &&
           events.contains(QStringLiteral("\"event\":\"share_accepted\"")) &&
           events.contains(QStringLiteral("\"event\":\"summary\"")) &&
           events.contains(QStringLiteral("\"stop_reason\":\"stop_file\"")) &&
           events.contains(QStringLiteral("\"continuous\":true")) &&
           !events.contains(QStringLiteral("synthetic-public-address")) &&
           accepted->text() == QStringLiteral("1") &&
           status && status->text().contains(tr("Mining stopped by the user."));
    if (!passed)
      std::fprintf(stderr, "CPU CLI share loopback status: %s accepted=%s stop=%d\nCPU CLI events: %s\n",
                   status ? status->text().toUtf8().constData() : "missing",
                   accepted->text().toUtf8().constData(), stop_scheduled,
                   events.toUtf8().constData());
    return passed;
  }

  bool run_cli_cuda_handshake_self_test(const QString& miner_executable,
                                        const QString& cuda_engine,
                                        const QString& cpu_oracle,
                                        const QString& endpoint) {
    auto* start = findChild<QPushButton*>(QStringLiteral("startButton"));
    auto* log = findChild<QPlainTextEdit*>(QStringLiteral("eventLog"));
    auto* payout = findChild<QLineEdit*>(QStringLiteral("payoutAddressInput"));
    if (!start || !log || !payout || !QFileInfo(miner_executable).isFile() ||
        !QFileInfo(cuda_engine).isFile() || !QFileInfo(cpu_oracle).isFile() ||
        endpoint.isEmpty()) {
      std::fprintf(stderr, "CUDA CLI handshake self-test: required input missing\n");
      return false;
    }
    backend_selector_->setCurrentIndex(backend_selector_->findData(QStringLiteral("cli")));
    select_custom_endpoint_for_test();
    mode_->setCurrentIndex(mode_->findData(QStringLiteral("POOL")));
    endpoint_->setText(endpoint);
    payout->setText(QStringLiteral("synthetic-public-address"));
    cuda_executable_->setText(miner_executable);
    cuda_engine_->setText(cuda_engine);
    cpu_oracle_->setText(cpu_oracle);
    device_->setCurrentIndex(device_->findData(QStringLiteral("cuda")));
    threads_->setValue(1);
    run_mode_->setCurrentIndex(run_mode_->findData(QStringLiteral("bounded")));
    response_goal_->setValue(1);
    max_runtime_->setValue(30);
    submit_interval_->setValue(1000);
    cuda_batch_size_->setValue(1);

    QEventLoop loop;
    QTimer poll;
    poll.setInterval(5);
    QObject::connect(&poll, &QTimer::timeout, &loop, [&] {
      const auto events = log->toPlainText();
      if (events.contains(QStringLiteral("\"stop_reason\":\"response_goal\"")) &&
          start->isEnabled())
        loop.quit();
    });
    QTimer::singleShot(0, start, &QPushButton::click);
    QTimer::singleShot(45000, &loop, &QEventLoop::quit);
    poll.start();
    loop.exec();
    poll.stop();

    const auto events = log->toPlainText();
    const auto* status = findChild<QLabel*>(QStringLiteral("statusValue"));
    const auto* accepted = findChild<QLabel*>(QStringLiteral("acceptedValue"));
    const bool passed = start->isEnabled() &&
        events.contains(QStringLiteral("\"event\":\"connected\"")) &&
        events.contains(QStringLiteral("\"event\":\"authorized\"")) &&
        events.contains(QStringLiteral("\"event\":\"candidate\"")) &&
        events.contains(QStringLiteral("\"device\":\"cuda\"")) &&
        events.contains(QStringLiteral("\"cpu_recheck\":\"passed\"")) &&
        events.contains(QStringLiteral("\"event\":\"submit_sent\"")) &&
        events.contains(QStringLiteral("\"event\":\"share_accepted\"")) &&
        events.contains(QStringLiteral("\"stop_reason\":\"response_goal\"")) &&
        !events.contains(QStringLiteral("synthetic-public-address")) &&
        status && status->text().contains(
            tr("Bounded test finished after reaching its response goal.")) &&
        accepted && accepted->text() == QStringLiteral("1");
    if (!passed)
      std::fprintf(stderr, "CUDA CLI handshake self-test status: %s\nCUDA CLI events: %s\n",
                   status ? status->text().toUtf8().constData() : "missing",
                   events.toUtf8().constData());
    return passed;
  }

  bool run_layout_self_test(bool expect_traditional_chinese) {
    const QList<QSize> sizes{QSize(1280, 860), QSize(960, 680), QSize(760, 540),
                             QSize(560, 400)};
    auto* chart_widget = findChild<QWidget*>(QStringLiteral("hashrateHistoryChart"));
    auto* chart = dynamic_cast<HashrateHistoryChart*>(chart_widget);
    auto* chart_box = findChild<QGroupBox*>(QStringLiteral("hashrateHistoryBox"));
    const QStringList metric_names{QStringLiteral("hashrateValue"),
                                   QStringLiteral("wholeSessionHashrateValue"),
                                   QStringLiteral("effectiveHashrateValue"),
                                   QStringLiteral("acceptedValue"),
                                   QStringLiteral("rejectedValue"),
                                   QStringLiteral("staleCandidatesValue")};
    if (!chart || !chart_box || !settings_scroll_ || !dashboard_scroll_ || !body_layout_)
      return false;
    const QString expected_chart_title = expect_traditional_chinese
        ? QStringLiteral("算力歷史") : QStringLiteral("Hashrate history");
    const auto* telemetry_box = findChild<QGroupBox*>(QStringLiteral("gpuTelemetryBox"));
    const QString expected_telemetry_title = expect_traditional_chinese
        ? QStringLiteral("NVIDIA GPU 監測（唯讀）")
        : QStringLiteral("NVIDIA GPU telemetry (read-only)");
    bool passed = chart_box->title() == expected_chart_title && chart->units_scale_for_test() &&
        telemetry_box && telemetry_box->title() == expected_telemetry_title;
    for (const auto& size : sizes) {
      resize(size);
      QCoreApplication::processEvents();
      const bool expected_vertical = size.width() < 980;
      passed = passed &&
          ((body_layout_->direction() == QBoxLayout::TopToBottom) == expected_vertical) &&
          chart->height() >= chart->minimumHeight() &&
          chart->layout_fits_for_test(chart->size());
      for (const auto& name : metric_names) {
        auto* value = findChild<QLabel*>(name);
        auto* card = value ? qobject_cast<QFrame*>(value->parentWidget()) : nullptr;
        passed = passed && value && card && card->rect().contains(value->geometry()) &&
            value->height() >= QFontMetrics(value->font()).height();
      }
      if (!passed) {
        std::fprintf(stderr,
            "layout self-test failed at %dx%d: chart=%dx%d minimum=%d\n",
            size.width(), size.height(), chart->width(), chart->height(),
            chart->minimumHeight());
        break;
      }
    }
    return passed;
  }

  bool run_gpu_telemetry_self_test() const {
    const auto parsed = parse_nvidia_smi_row(QStringLiteral("25, 57, 68.5, 1845, 810"));
    const auto partial = parse_nvidia_smi_row(QStringLiteral("N/A, 57, N/A, 1845, 810"));
    const auto malformed = parse_nvidia_smi_row(QStringLiteral("25, 57, error, 1845, 810"));
    return parsed == QStringList{QStringLiteral("25"), QStringLiteral("57"),
                                 QStringLiteral("68.5"), QStringLiteral("1845"),
                                 QStringLiteral("810")} &&
        partial.size() == 5 && partial.at(0) == QStringLiteral("N/A") &&
        partial.at(2) == QStringLiteral("N/A") && malformed.isEmpty();
  }

  QByteArray diagnostic_spool_contents_for_test() {
    if (!diagnostic_spool_.isOpen()) return {};
    diagnostic_spool_.flush();
    const auto position = diagnostic_spool_.pos();
    diagnostic_spool_.seek(0);
    const auto data = diagnostic_spool_.readAll();
    diagnostic_spool_.seek(position);
    return data;
  }

  qint64 diagnostic_spool_size_for_test() const {
    return diagnostic_spool_.isOpen() ? diagnostic_spool_.size() : 0;
  }

 protected:
  void closeEvent(QCloseEvent* event) override {
    if (cli_backend_.is_running()) {
      close_after_cli_ = true;
      cli_backend_.request_stop();
      status_->setText(tr("Waiting for cooperative miner stop before closing."));
      event->ignore();
      return;
    }
    backend_.stop(QStringLiteral("window_closed"));
    if (persist_settings_) save_settings();
    QMainWindow::closeEvent(event);
  }

  void showEvent(QShowEvent* event) override {
    QMainWindow::showEvent(event);
    update_tray_visibility_actions();
  }

  void hideEvent(QHideEvent* event) override {
    QMainWindow::hideEvent(event);
    update_tray_visibility_actions();
  }

  void resizeEvent(QResizeEvent* event) override {
    QMainWindow::resizeEvent(event);
    update_responsive_layout();
  }

 private:
  void build_ui() {
    auto* root = new QWidget(this);
    auto* layout = new QVBoxLayout(root);
    layout->setContentsMargins(14, 12, 14, 12);
    layout->setSpacing(10);

    auto* header = new QHBoxLayout();
    auto* title_block = new QVBoxLayout();
    auto* title = new QLabel(tr("Desktop Alpha v0.1.3"), root);
    title->setStyleSheet(QStringLiteral("font-size: 20px; font-weight: 700;"));
    title_block->addWidget(title);
    auto* subtitle = new QLabel(tr("Local miner with clear start and stop controls."), root);
    subtitle->setStyleSheet(QStringLiteral("color: #667085;"));
    title_block->addWidget(subtitle);
    header->addLayout(title_block, 1);
    language_selector_ = new QComboBox(root);
    language_selector_->addItem(QStringLiteral("English"), QStringLiteral("en"));
    language_selector_->addItem(QStringLiteral("繁體中文"), QStringLiteral("zh-TW"));
    language_selector_->setObjectName(QStringLiteral("languageInput"));
    language_selector_->setMinimumWidth(140);
    header->addWidget(language_selector_);
    layout->addLayout(header);

    auto* settings_content = new QWidget(root);
    settings_panel_ = settings_content;
    auto* settings_layout = new QVBoxLayout(settings_content);
    settings_layout->setContentsMargins(0, 0, 4, 0);

    auto* banner = new QLabel(tr(live_cli_banner), root);
    banner->setObjectName(QStringLiteral("simulationBanner"));
    banner->setWordWrap(true);
    banner->setStyleSheet(QStringLiteral(
        "QLabel { background: #e8f3ff; color: #163e67; padding: 10px; font-weight: 600; border-radius: 4px; }"));
    layout->addWidget(banner);

    body_layout_ = new QBoxLayout(QBoxLayout::LeftToRight);
    body_layout_->setSpacing(12);
    auto* settings_box = new QGroupBox(tr("Mining setup"), settings_content);
    auto* form = new QFormLayout(settings_box);
    form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    mode_ = new QComboBox(settings_box);
    mode_->addItem(QStringLiteral("POOL"), QStringLiteral("POOL"));
    mode_->addItem(QStringLiteral("SOLO"), QStringLiteral("SOLO"));
    mode_->setObjectName(QStringLiteral("modeInput"));
    run_mode_ = new QComboBox(settings_box);
    run_mode_->addItem(tr("Continuous mining"), QStringLiteral("continuous"));
    run_mode_->addItem(tr("Bounded test"), QStringLiteral("bounded"));
    run_mode_->setObjectName(QStringLiteral("runModeInput"));
    endpoint_preset_ = new QComboBox(settings_box);
    endpoint_preset_->addItem(tr("PEPEPOW LAB"), QStringLiteral("lab"));
    endpoint_preset_->addItem(tr("Custom endpoint"), QStringLiteral("custom"));
    endpoint_preset_->setObjectName(QStringLiteral("endpointPresetInput"));
    endpoint_ = new QLineEdit(QStringLiteral("stratum+tcp://pool.pepepow.net:39333"), settings_box);
    endpoint_->setObjectName(QStringLiteral("endpointInput"));
    endpoint_->setPlaceholderText(QStringLiteral("stratum+tcp://host:port"));
    endpoint_->setReadOnly(true);
    payout_ = new QLineEdit(settings_box);
    payout_->setObjectName(QStringLiteral("payoutAddressInput"));
    payout_->setPlaceholderText(tr("Public payout address"));
    payout_->setEchoMode(QLineEdit::Normal);
    remember_payout_ = new QCheckBox(
        tr("Remember public payout address on this device"), settings_box);
    remember_payout_->setObjectName(QStringLiteral("rememberPayoutAddressInput"));
    remember_payout_->setToolTip(
        tr("Saved only in local user settings; excluded from logs and diagnostics."));
    extranonce2_ = new QLineEdit(QStringLiteral("00000000"), settings_box);
    extranonce2_->setObjectName(QStringLiteral("extranonce2Input"));
    extranonce2_->setPlaceholderText(QStringLiteral("00000000"));
    device_ = new QComboBox(settings_box);
    device_->addItem(QStringLiteral("CPU"), QStringLiteral("cpu"));
    device_->addItem(QStringLiteral("NVIDIA CUDA"), QStringLiteral("cuda"));
    device_->setObjectName(QStringLiteral("deviceInput"));
    threads_ = new QSpinBox(settings_box);
    threads_->setRange(1, 256);
    threads_->setValue(1);
    threads_->setObjectName(QStringLiteral("threadsInput"));
    threads_label_ = new QLabel(tr("CPU threads"), settings_box);
    threads_label_->setObjectName(QStringLiteral("threadsLabel"));
    submit_interval_ = new QSpinBox(settings_box);
    submit_interval_->setRange(1000, 10000);
    submit_interval_->setSingleStep(1000);
    submit_interval_->setValue(1000);
    submit_interval_->setSuffix(tr(" ms"));
    submit_interval_->setObjectName(QStringLiteral("submitIntervalInput"));
    response_goal_ = new QSpinBox(settings_box);
    response_goal_->setRange(1, 10000);
    response_goal_->setValue(10);
    response_goal_->setObjectName(QStringLiteral("responseGoalInput"));
    response_goal_label_ = new QLabel(tr("Answered response limit"), settings_box);
    response_goal_label_->setObjectName(QStringLiteral("responseGoalLabel"));
    max_runtime_ = new QSpinBox(settings_box);
    max_runtime_->setRange(10, 604800);
    max_runtime_->setValue(600);
    max_runtime_->setSuffix(tr(" s"));
    max_runtime_->setObjectName(QStringLiteral("maxRuntimeInput"));
    max_runtime_label_ = new QLabel(tr("Runtime limit"), settings_box);
    max_runtime_label_->setObjectName(QStringLiteral("maxRuntimeLabel"));
    retries_ = new QSpinBox(settings_box);
    retries_->setRange(0, 10);
    retries_->setValue(10);
    retries_->setObjectName(QStringLiteral("reconnectAttemptsInput"));
    cuda_batch_size_ = new QSpinBox(settings_box);
    cuda_batch_size_->setRange(1, 256);
    cuda_batch_size_->setValue(128);
    cuda_batch_size_->setObjectName(QStringLiteral("cudaBatchSizeInput"));
    cuda_engine_mode_ = new QComboBox(settings_box);
    cuda_engine_mode_->addItem(tr("One-shot (default)"), QStringLiteral("one-shot"));
    cuda_engine_mode_->addItem(tr("Persistent (experimental)"), QStringLiteral("persistent"));
    cuda_engine_mode_->setObjectName(QStringLiteral("cudaEngineModeInput"));
    cuda_engine_mode_->setToolTip(tr("Persistent mode keeps one CUDA child alive across search requests. It is experimental and does not fall back automatically."));
    form->addRow(tr("Mode"), mode_);
    form->addRow(tr("Mining run"), run_mode_);
    form->addRow(tr("Pool preset"), endpoint_preset_);
    form->addRow(tr("Endpoint"), endpoint_);
    form->addRow(tr("Payout address"), payout_);
    form->addRow(QString(), remember_payout_);
    form->addRow(tr("Device"), device_);
    form->addRow(threads_label_, threads_);
    settings_layout->addWidget(settings_box);

    auto* endpoint_note = new QLabel(
        tr("LAB endpoint follows POOL/SOLO mode; Custom keeps your endpoint."),
        settings_content);
    endpoint_note->setWordWrap(true);
    endpoint_note->setStyleSheet(QStringLiteral("color: #667085;"));
    settings_layout->addWidget(endpoint_note);

    advanced_settings_toggle_ = new QToolButton(settings_content);
    advanced_settings_toggle_->setObjectName(QStringLiteral("advancedSettingsToggle"));
    advanced_settings_toggle_->setText(tr("Advanced settings"));
    advanced_settings_toggle_->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    advanced_settings_toggle_->setArrowType(Qt::RightArrow);
    advanced_settings_toggle_->setCheckable(true);
    advanced_settings_toggle_->setChecked(false);
    settings_layout->addWidget(advanced_settings_toggle_);

    advanced_settings_box_ = new QGroupBox(tr("Advanced settings"), settings_content);
    advanced_settings_box_->setObjectName(QStringLiteral("advancedSettingsBox"));
    advanced_settings_box_->setVisible(false);
    auto* advanced_form = new QFormLayout(advanced_settings_box_);
    auto* extranonce_note = new QLabel(
        tr("Must match the byte width advertised by the pool."), advanced_settings_box_);
    extranonce_note->setWordWrap(true);
    advanced_form->addRow(tr("Initial extranonce2 (hex)"), extranonce2_);
    advanced_form->addRow(QString(), extranonce_note);
    advanced_form->addRow(tr("Minimum submit interval"), submit_interval_);
    advanced_form->addRow(response_goal_label_, response_goal_);
    advanced_form->addRow(max_runtime_label_, max_runtime_);
    advanced_form->addRow(tr("Reconnect attempts"), retries_);
    advanced_form->addRow(tr("CUDA batch size"), cuda_batch_size_);
    advanced_form->addRow(tr("CUDA engine mode"), cuda_engine_mode_);
    settings_layout->addWidget(advanced_settings_box_);

    developer_options_toggle_ = new QToolButton(settings_content);
    developer_options_toggle_->setObjectName(QStringLiteral("developerOptionsToggle"));
    developer_options_toggle_->setText(tr("Developer options"));
    developer_options_toggle_->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    developer_options_toggle_->setArrowType(Qt::RightArrow);
    developer_options_toggle_->setCheckable(true);
    developer_options_toggle_->setChecked(false);
    settings_layout->addWidget(developer_options_toggle_);

    developer_options_box_ = new QGroupBox(tr("Developer options"), settings_content);
    developer_options_box_->setObjectName(QStringLiteral("developerOptionsBox"));
    developer_options_box_->setVisible(false);
    auto* developer_layout = new QVBoxLayout(developer_options_box_);
    backend_selector_ = new QComboBox(developer_options_box_);
    backend_selector_->addItem(tr("Miner CLI"), QStringLiteral("cli"));
    backend_selector_->addItem(tr("Mock simulation"), QStringLiteral("mock"));
    backend_selector_->setObjectName(QStringLiteral("backendInput"));
    auto* developer_form = new QFormLayout();
    developer_form->addRow(tr("Backend"), backend_selector_);
    developer_layout->addLayout(developer_form);

    advanced_paths_toggle_ = new QToolButton(settings_content);
    advanced_paths_toggle_->setObjectName(QStringLiteral("advancedCliPathsToggle"));
    advanced_paths_toggle_->setText(tr("Advanced CLI paths"));
    advanced_paths_toggle_->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    advanced_paths_toggle_->setArrowType(Qt::RightArrow);
    advanced_paths_toggle_->setCheckable(true);
    advanced_paths_toggle_->setChecked(false);
    developer_layout->addWidget(advanced_paths_toggle_);

    cli_paths_box_ = new QGroupBox(tr("CLI process paths"), developer_options_box_);
    cli_paths_box_->setObjectName(QStringLiteral("cliPathsBox"));
    auto* paths_form = new QFormLayout(cli_paths_box_);
    paths_form->addRow(tr("CPU miner"), make_path_row(
        cpu_executable_, QStringLiteral("cpuExecutableInput"),
        tr("Select pepepow-live-cpu-miner"), tr("Select CPU miner")));
    paths_form->addRow(tr("CUDA miner"), make_path_row(
        cuda_executable_, QStringLiteral("cudaExecutableInput"),
        tr("Select pepepow-live-miner"), tr("Select CUDA miner")));
    paths_form->addRow(tr("CUDA engine"), make_path_row(
        cuda_engine_, QStringLiteral("cudaEngineInput"),
        tr("Select the CUDA search engine"), tr("Select CUDA engine")));
    paths_form->addRow(tr("CPU recheck"), make_path_row(
        cpu_oracle_, QStringLiteral("cpuOracleInput"),
        tr("Select the pinned-Core CPU oracle"), tr("Select CPU recheck executable")));
    auto* recheck_note = new QLabel(
        tr("CUDA candidates are rechecked by the CLI with the pinned-Core CPU path."),
        cli_paths_box_);
    recheck_note->setWordWrap(true);
    paths_form->addRow(recheck_note);
    developer_layout->addWidget(cli_paths_box_);
    settings_layout->addWidget(developer_options_box_);
    settings_layout->addStretch(1);
    settings_content->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::MinimumExpanding);
    settings_content->setLayout(settings_layout);
    settings_scroll_ = new QScrollArea(root);
    settings_scroll_->setWidgetResizable(true);
    settings_scroll_->setMinimumWidth(0);
    settings_scroll_->setFrameShape(QFrame::NoFrame);
    settings_scroll_->setWidget(settings_content);
    body_layout_->addWidget(settings_scroll_, 2);

    auto* dashboard = new QWidget(root);
    auto* dashboard_layout = new QVBoxLayout(dashboard);
    dashboard_layout->setContentsMargins(0, 0, 0, 0);
    status_box_ = new QGroupBox(tr("Live status"), dashboard);
    status_box_->setObjectName(QStringLiteral("statusBox"));
    auto* status_layout = new QGridLayout(status_box_);
    connection_status_ = new QLabel(tr("Not connected"), status_box_);
    connection_status_->setObjectName(QStringLiteral("connectionStatusValue"));
    job_status_ = new QLabel(QStringLiteral("—"), status_box_);
    job_status_->setObjectName(QStringLiteral("jobStatusValue"));
    device_status_ = new QLabel(tr("CPU"), status_box_);
    device_status_->setObjectName(QStringLiteral("selectedDeviceValue"));
    status_ = new QLabel(tr("No process has started."), status_box_);
    status_->setObjectName(QStringLiteral("statusValue"));
    status_->setWordWrap(true);
    status_layout->addWidget(new QLabel(tr("Connection"), status_box_), 0, 0);
    status_layout->addWidget(connection_status_, 0, 1);
    status_layout->addWidget(new QLabel(tr("Job"), status_box_), 1, 0);
    status_layout->addWidget(job_status_, 1, 1);
    status_layout->addWidget(new QLabel(tr("Device"), status_box_), 2, 0);
    status_layout->addWidget(device_status_, 2, 1);
    status_layout->addWidget(new QLabel(tr("Uptime"), status_box_), 3, 0);
    status_layout->addWidget(uptime_ = new QLabel(QStringLiteral("00:00:00"), status_box_), 3, 1);
    uptime_->setObjectName(QStringLiteral("uptimeValue"));
    status_layout->addWidget(status_, 4, 0, 1, 2);
    cuda_engine_diagnostics_ = new QLabel(
        tr("CUDA engine: %1 · matrix cache: %2")
            .arg(tr("One-shot (default)"), tr("not applicable")), status_box_);
    cuda_engine_diagnostics_->setObjectName(QStringLiteral("cudaEngineDiagnosticsValue"));
    cuda_engine_diagnostics_->setWordWrap(true);
    status_layout->addWidget(cuda_engine_diagnostics_, 5, 0, 1, 2);
    dashboard_layout->addWidget(status_box_);

    auto* metrics = new QGridLayout();
    const auto make_metric = [&](const QString& caption, const QString& object_name,
                                 const QString& initial_text) {
      auto* card = new QFrame(dashboard);
      card->setFrameShape(QFrame::StyledPanel);
      card->setStyleSheet(QStringLiteral("QFrame { background: #ffffff; border: 1px solid #e2e8f0; border-radius: 6px; }"));
      auto* card_layout = new QVBoxLayout(card);
      card_layout->setContentsMargins(10, 8, 10, 8);
      card_layout->setSpacing(4);
      auto* caption_label = new QLabel(caption, card);
      caption_label->setWordWrap(true);
      caption_label->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Minimum);
      caption_label->setStyleSheet(QStringLiteral("color: #667085; border: 0;"));
      auto* value = new QLabel(initial_text, card);
      value->setObjectName(object_name);
      QFont value_font = value->font();
      value_font.setPointSize(13);
      value_font.setBold(true);
      value->setFont(value_font);
      value->setMinimumHeight(QFontMetrics(value_font).height() + 8);
      value->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Minimum);
      value->setStyleSheet(QStringLiteral("border: 0;"));
      card_layout->addWidget(caption_label);
      card_layout->addWidget(value);
      const auto margins = card_layout->contentsMargins();
      card->setMinimumHeight(margins.top() + margins.bottom() +
          QFontMetrics(caption_label->font()).height() * 2 +
          QFontMetrics(value_font).height() + card_layout->spacing() + 8);
      card->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
      return std::pair<QFrame*, QLabel*>{card, value};
    };
    auto search_metric = make_metric(tr("Average active search rate"),
        QStringLiteral("hashrateValue"), tr("Not available"));
    hashrate_ = search_metric.second;
    auto session_rate_metric = make_metric(tr("Whole-session hash rate"),
        QStringLiteral("wholeSessionHashrateValue"), tr("Not available"));
    whole_session_hashrate_ = session_rate_metric.second;
    auto accepted_rate_metric = make_metric(tr("Accepted work rate (H/s)"),
        QStringLiteral("effectiveHashrateValue"), tr("No accepted shares yet"));
    effective_hashrate_ = accepted_rate_metric.second;
    auto accepted_metric = make_metric(tr("Accepted"), QStringLiteral("acceptedValue"),
                                       QStringLiteral("0"));
    accepted_ = accepted_metric.second;
    auto rejected_metric = make_metric(tr("Rejected / rate"), QStringLiteral("rejectedValue"),
                                       QStringLiteral("0 (0.00%)"));
    rejected_ = rejected_metric.second;
    auto stale_metric = make_metric(tr("Stale candidates"), QStringLiteral("staleCandidatesValue"),
                                    QStringLiteral("0"));
    stale_candidates_ = stale_metric.second;
    metrics->addWidget(search_metric.first, 0, 0);
    metrics->addWidget(session_rate_metric.first, 0, 1);
    metrics->addWidget(accepted_rate_metric.first, 0, 2);
    metrics->addWidget(accepted_metric.first, 1, 0);
    metrics->addWidget(rejected_metric.first, 1, 1);
    metrics->addWidget(stale_metric.first, 1, 2);
    dashboard_layout->addLayout(metrics);

    auto* telemetry_box = new QGroupBox(tr("NVIDIA GPU telemetry (read-only)"), dashboard);
    telemetry_box->setObjectName(QStringLiteral("gpuTelemetryBox"));
    auto* telemetry_layout = new QVBoxLayout(telemetry_box);
    gpu_telemetry_value_ = new QLabel(tr("Select NVIDIA CUDA to view read-only telemetry."),
                                      telemetry_box);
    gpu_telemetry_value_->setObjectName(QStringLiteral("gpuTelemetryValue"));
    gpu_telemetry_value_->setWordWrap(true);
    gpu_telemetry_value_->setMinimumHeight(QFontMetrics(gpu_telemetry_value_->font()).height() * 2 + 4);
    telemetry_layout->addWidget(gpu_telemetry_value_);
    dashboard_layout->addWidget(telemetry_box);

    auto* chart_box = new QGroupBox(tr("Hashrate history"), dashboard);
    chart_box->setObjectName(QStringLiteral("hashrateHistoryBox"));
    auto* chart_layout = new QVBoxLayout(chart_box);
    auto* chart_note = new QLabel(
        tr("Active search rate uses measured CPU search time or CUDA kernel time. Missing timing is shown as N/A. Whole-session rate includes connection and idle time; accepted work rate is difficulty-weighted pool work, not a local hash measurement."),
        chart_box);
    chart_note->setWordWrap(true);
    chart_layout->addWidget(chart_note);
    auto* chart_legend = new QHBoxLayout();
    auto* search_legend = new QLabel(tr("Search"), chart_box);
    search_legend->setStyleSheet(QStringLiteral("color: #2563eb; font-weight: 600;"));
    auto* accepted_legend = new QLabel(tr("Accepted work"), chart_box);
    accepted_legend->setStyleSheet(QStringLiteral("color: #d97706; font-weight: 600;"));
    chart_legend->addWidget(search_legend);
    chart_legend->addWidget(accepted_legend);
    chart_legend->addStretch(1);
    history_window_ = new QComboBox(chart_box);
    history_window_->setObjectName(QStringLiteral("hashrateHistoryWindowInput"));
    history_window_->addItem(tr("5 minutes"), 5);
    history_window_->addItem(tr("15 minutes"), 15);
    history_window_->addItem(tr("30 minutes"), 30);
    history_window_->addItem(tr("60 minutes"), 60);
    chart_legend->addWidget(history_window_);
    chart_layout->addLayout(chart_legend);
    history_state_ = new QLabel(tr("Stopped — final history is retained."), chart_box);
    history_state_->setObjectName(QStringLiteral("hashrateHistoryState"));
    history_state_->setStyleSheet(QStringLiteral("color: #667085;"));
    chart_layout->addWidget(history_state_);
    history_chart_ = new HashrateHistoryChart(chart_box);
    chart_layout->addWidget(history_chart_, 1);
    dashboard_layout->addWidget(chart_box, 1);

    diagnostics_toggle_ = new QToolButton(dashboard);
    diagnostics_toggle_->setObjectName(QStringLiteral("diagnosticsToggle"));
    diagnostics_toggle_->setText(tr("Diagnostics"));
    diagnostics_toggle_->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    diagnostics_toggle_->setArrowType(Qt::RightArrow);
    diagnostics_toggle_->setCheckable(true);
    diagnostics_toggle_->setChecked(false);
    dashboard_layout->addWidget(diagnostics_toggle_);
    diagnostics_export_ = new QPushButton(tr("Export cleaned diagnostics…"), dashboard);
    diagnostics_export_->setObjectName(QStringLiteral("diagnosticsExportButton"));
    diagnostics_export_->setVisible(false);
    dashboard_layout->addWidget(diagnostics_export_);
    log_ = new QPlainTextEdit(dashboard);
    log_->setObjectName(QStringLiteral("eventLog"));
    log_->setReadOnly(true);
    log_->setMaximumBlockCount(1000);
    log_->setPlaceholderText(tr("Sanitized CLI event JSONL appears here. Payout addresses and login values are excluded."));
    log_->setMinimumHeight(150);
    log_->setVisible(false);
    dashboard_layout->addWidget(log_, 1);
    dashboard_scroll_ = new QScrollArea(root);
    dashboard_scroll_->setWidgetResizable(true);
    dashboard_scroll_->setMinimumWidth(0);
    dashboard_scroll_->setFrameShape(QFrame::NoFrame);
    dashboard_scroll_->setWidget(dashboard);
    body_layout_->addWidget(dashboard_scroll_, 3);
    layout->addLayout(body_layout_, 1);

    auto* buttons = new QHBoxLayout();
    buttons->addStretch(1);
    start_ = new QPushButton(tr("Start mining"), root);
    start_->setObjectName(QStringLiteral("startButton"));
    start_->setMinimumHeight(42);
    stop_ = new QPushButton(tr("Stop"), root);
    stop_->setObjectName(QStringLiteral("stopButton"));
    stop_->setMinimumHeight(42);
    stop_->setEnabled(false);
    buttons->addWidget(start_);
    buttons->addWidget(stop_);
    layout->addLayout(buttons);

    setCentralWidget(root);
    setWindowTitle(tr("PEPEPOW Miner - Desktop Alpha"));
    resize(1360, 980);
    setMinimumSize(520, 360);
    connect(start_, &QPushButton::clicked, this, [this] { start_session(); });
    connect(stop_, &QPushButton::clicked, this, [this] { request_active_stop(); });
    connect(backend_selector_, &QComboBox::currentIndexChanged, this,
            [this](int) { update_backend_ui(); });
    connect(run_mode_, &QComboBox::currentIndexChanged, this,
            [this](int) { update_run_mode_ui(); });
    connect(history_window_, &QComboBox::currentIndexChanged, this, [this](int) {
      history_chart_->set_window_minutes(history_window_->currentData().toInt());
    });
    connect(mode_, &QComboBox::currentIndexChanged, this, [this](int) {
      update_lab_endpoint();
    });
    connect(endpoint_preset_, &QComboBox::currentIndexChanged, this, [this](int) {
      handle_endpoint_preset_changed();
    });
    connect(endpoint_, &QLineEdit::textEdited, this, [this](const QString& text) {
      if (endpoint_preset_->currentData().toString() == QStringLiteral("custom"))
        custom_endpoint_ = text;
    });
    connect(advanced_settings_toggle_, &QToolButton::toggled, this, [this](bool expanded) {
      advanced_settings_toggle_->setArrowType(expanded ? Qt::DownArrow : Qt::RightArrow);
      advanced_settings_box_->setVisible(expanded);
    });
    connect(developer_options_toggle_, &QToolButton::toggled, this, [this](bool expanded) {
      developer_options_toggle_->setArrowType(expanded ? Qt::DownArrow : Qt::RightArrow);
      developer_options_box_->setVisible(expanded);
    });
    connect(advanced_paths_toggle_, &QToolButton::toggled, this, [this](bool expanded) {
      advanced_paths_toggle_->setArrowType(expanded ? Qt::DownArrow : Qt::RightArrow);
      update_backend_ui();
    });
    connect(diagnostics_toggle_, &QToolButton::toggled, this, [this](bool expanded) {
      diagnostics_toggle_->setArrowType(expanded ? Qt::DownArrow : Qt::RightArrow);
      log_->setVisible(expanded);
      diagnostics_export_->setVisible(expanded);
      diagnostics_toggle_->setText(tr(expanded ? "Hide sanitized event stream" :
                                               "Show sanitized event stream"));
    });
    connect(diagnostics_export_, &QPushButton::clicked, this,
            [this] { export_diagnostics(); });
    connect(language_selector_, &QComboBox::currentIndexChanged, this,
            [this](int) { save_language_preference(); });
    connect(remember_payout_, &QCheckBox::toggled, this, [this](bool checked) {
      if (checked) return;
      QSettings settings(application_settings_format(), QSettings::UserScope,
                         QStringLiteral("PEPEPOW"), QStringLiteral("DesktopAlphaMock"));
      settings.remove(QStringLiteral("payoutAddress"));
      settings.sync();
    });
    connect(device_, &QComboBox::currentIndexChanged, this,
            [this](int) {
              update_selected_device_status();
              update_cuda_engine_selection_status();
              update_gpu_telemetry();
            });
    connect(cuda_engine_mode_, &QComboBox::currentIndexChanged, this,
            [this](int) {
              update_selected_device_status();
              update_cuda_engine_selection_status();
            });
    uptime_timer_.setInterval(1000);
    connect(&uptime_timer_, &QTimer::timeout, this, [this] { update_uptime_display(); });
    uptime_timer_.start();
    history_timer_.setInterval(1000);
    connect(&history_timer_, &QTimer::timeout, this, [this] { append_history_sample(); });
    history_timer_.start();
    gpu_telemetry_process_ = new QProcess(this);
    gpu_telemetry_timer_.setParent(this);
    gpu_telemetry_timer_.setInterval(5000);
    connect(&gpu_telemetry_timer_, &QTimer::timeout, this, [this] { poll_gpu_telemetry(); });
    connect(gpu_telemetry_process_, qOverload<int, QProcess::ExitStatus>(&QProcess::finished),
            this, [this](int exit_code, QProcess::ExitStatus) {
      if (device_->currentData().toString() != QStringLiteral("cuda")) return;
      if (exit_code != 0) {
        gpu_telemetry_value_->setText(tr("NVIDIA telemetry unavailable; install a compatible driver or check nvidia-smi."));
        return;
      }
      const auto values = parse_nvidia_smi_row(QString::fromLocal8Bit(
          gpu_telemetry_process_->readAllStandardOutput()));
      if (values.size() != 5) {
        gpu_telemetry_value_->setText(tr("NVIDIA telemetry unavailable; install a compatible driver or check nvidia-smi."));
        return;
      }
      gpu_telemetry_value_->setText(tr("Utilization %1% · Temperature %2 °C · Power %3 W\nCore clock %4 MHz · Memory clock %5 MHz")
          .arg(values[0], values[1], values[2], values[3], values[4]));
    });
    connect(gpu_telemetry_process_, &QProcess::errorOccurred, this,
            [this](QProcess::ProcessError) {
      if (device_->currentData().toString() == QStringLiteral("cuda"))
        gpu_telemetry_value_->setText(tr("NVIDIA telemetry unavailable; install a compatible driver or check nvidia-smi."));
    });
    current_endpoint_preset_ = QStringLiteral("lab");
    update_lab_endpoint();
    update_run_mode_ui();
    update_responsive_layout();
    update_selected_device_status();
    update_cuda_engine_selection_status();
    update_gpu_telemetry();
    update_backend_ui();
  }

  void build_tray() {
    tray_icon_ = new QSystemTrayIcon(style()->standardIcon(QStyle::SP_ComputerIcon), this);
    tray_icon_->setToolTip(tr("PEPEPOW Miner Desktop Alpha"));
    auto* menu = new QMenu(this);
    tray_show_action_ = menu->addAction(tr("Show window"));
    tray_show_action_->setObjectName(QStringLiteral("trayShowAction"));
    tray_hide_action_ = menu->addAction(tr("Hide window"));
    tray_hide_action_->setObjectName(QStringLiteral("trayHideAction"));
    menu->addSeparator();
    tray_stop_action_ = menu->addAction(tr("Stop mining"));
    tray_stop_action_->setObjectName(QStringLiteral("trayStopAction"));
    tray_stop_action_->setEnabled(false);
    menu->addSeparator();
    tray_exit_action_ = menu->addAction(tr("Exit"));
    tray_exit_action_->setObjectName(QStringLiteral("trayExitAction"));
    tray_icon_->setContextMenu(menu);

    connect(tray_show_action_, &QAction::triggered, this, [this] { show_from_tray(); });
    connect(tray_hide_action_, &QAction::triggered, this, [this] { hide(); });
    connect(tray_stop_action_, &QAction::triggered, this,
            [this] { request_active_stop(); });
    connect(tray_exit_action_, &QAction::triggered, this, [this] { close(); });
    connect(tray_icon_, &QSystemTrayIcon::activated, this,
            [this](QSystemTrayIcon::ActivationReason reason) {
      if (reason == QSystemTrayIcon::Trigger ||
          reason == QSystemTrayIcon::DoubleClick) {
        if (isVisible()) hide();
        else show_from_tray();
      }
    });
    update_tray_visibility_actions();
    if (QSystemTrayIcon::isSystemTrayAvailable()) tray_icon_->show();
  }

  void show_from_tray() {
    showNormal();
    raise();
    activateWindow();
  }

  void update_tray_visibility_actions() {
    if (!tray_show_action_ || !tray_hide_action_) return;
    tray_show_action_->setEnabled(!isVisible());
    tray_hide_action_->setEnabled(isVisible());
  }

  void set_session_active(bool active) {
    if (active && !session_active_) {
      session_clock_.start();
      last_session_elapsed_ms_ = 0;
    } else if (!active && session_active_) {
      last_session_elapsed_ms_ = session_clock_.elapsed();
      session_clock_.invalidate();
    }
    session_active_ = active;
    history_state_->setText(active
        ? backend_selector_->currentData().toString() == QStringLiteral("mock")
            ? tr("Mock simulation — no mining history.")
            : tr("Running — history updates once per second.")
        : tr("Stopped — final history is retained."));
    update_uptime_display();
    start_->setEnabled(!active);
    stop_->setEnabled(active);
    backend_selector_->setEnabled(!active);
    settings_panel_->setEnabled(!active);
    update_selected_device_status();
    if (tray_stop_action_) tray_stop_action_->setEnabled(active);
    if (tray_icon_)
      tray_icon_->setToolTip(!active ? tr("PEPEPOW Miner Desktop Alpha")
          : backend_selector_->currentData().toString() == QStringLiteral("mock")
              ? tr("Mock simulation continues while hidden.")
              : tr("Mining remains active while hidden. Use Stop mining to end it."));
  }

  void update_run_mode_ui() {
    if (!run_mode_ || !response_goal_ || !max_runtime_) return;
    const bool bounded = run_mode_->currentData().toString() == QStringLiteral("bounded");
    response_goal_label_->setVisible(bounded);
    response_goal_->setVisible(bounded);
    max_runtime_label_->setVisible(bounded);
    max_runtime_->setVisible(bounded);
    if (bounded && !advanced_settings_toggle_->isChecked())
      advanced_settings_toggle_->setChecked(true);
  }

  void update_responsive_layout() {
    if (!body_layout_) return;
    body_layout_->setDirection(width() < 980 ? QBoxLayout::TopToBottom
                                             : QBoxLayout::LeftToRight);
  }

  void update_selected_device_status() {
    if (!device_status_) return;
    const auto device = device_->currentData().toString() == QStringLiteral("cuda")
        ? tr("NVIDIA CUDA") : tr("CPU");
    const auto engine_mode = device_->currentData().toString() == QStringLiteral("cuda")
        ? QStringLiteral(" · %1").arg(cuda_engine_mode_->currentData().toString() ==
              QStringLiteral("persistent") ? tr("Persistent (experimental)")
                                             : tr("One-shot (default)"))
        : QString();
    device_status_->setText(QStringLiteral("%1%2 · %3").arg(device, engine_mode,
        session_active_ ? tr("Active") : tr("Idle")));
    if (threads_label_)
      threads_label_->setText(device_->currentData().toString() == QStringLiteral("cuda")
          ? tr("CPU recheck threads") : tr("CPU threads"));
  }

  void update_cuda_engine_selection_status() {
    if (!cuda_engine_diagnostics_) return;
    const bool persistent_selected =
        device_->currentData().toString() == QStringLiteral("cuda") &&
        cuda_engine_mode_->currentData().toString() == QStringLiteral("persistent");
    cuda_engine_diagnostics_->setText(
        tr("CUDA engine: %1 · matrix cache: %2")
            .arg(persistent_selected
                     ? tr("Persistent (experimental)") : tr("One-shot (default)"),
                 persistent_selected
                     ? tr("cache pending") : tr("not applicable")));
  }

  void update_gpu_telemetry() {
    if (!gpu_telemetry_value_) return;
    if (!enable_gpu_telemetry_) return;
    if (device_->currentData().toString() != QStringLiteral("cuda")) {
      gpu_telemetry_timer_.stop();
      gpu_telemetry_value_->setText(tr("Select NVIDIA CUDA to view read-only telemetry."));
      return;
    }
    poll_gpu_telemetry();
    gpu_telemetry_timer_.start();
  }

  void poll_gpu_telemetry() {
    if (!gpu_telemetry_process_ ||
        device_->currentData().toString() != QStringLiteral("cuda") ||
        gpu_telemetry_process_->state() != QProcess::NotRunning)
      return;
    const auto executable = find_nvidia_smi();
    if (executable.isEmpty()) {
      gpu_telemetry_value_->setText(tr("NVIDIA telemetry unavailable; install a compatible driver or check nvidia-smi."));
      return;
    }
    gpu_telemetry_process_->setProgram(executable);
    gpu_telemetry_process_->setArguments({
        QStringLiteral("--query-gpu=utilization.gpu,temperature.gpu,power.draw,clocks.current.graphics,clocks.current.memory"),
        QStringLiteral("--format=csv,noheader,nounits"), QStringLiteral("-i"), QStringLiteral("0")});
    gpu_telemetry_process_->start();
  }

  QString redact_diagnostic_text(QString value) const {
    for (const auto& secret : diagnostic_sensitive_values_) {
      if (!secret.isEmpty()) value.replace(secret, QStringLiteral("[redacted]"), Qt::CaseInsensitive);
    }
    const auto login_environment_value = qEnvironmentVariable("PEPEPOW_GUI_LOGIN");
    if (!login_environment_value.isEmpty())
      value.replace(login_environment_value, QStringLiteral("[redacted]"), Qt::CaseSensitive);
    static const QRegularExpression public_address_pattern(
        QStringLiteral("\\bP[1-9A-HJ-NP-Za-km-z]{25,40}(?:\\.[A-Za-z0-9_-]{1,32})?\\b"));
    value.replace(public_address_pattern, QStringLiteral("[redacted]"));
    return value;
  }

  QJsonObject redact_diagnostic_object(const QJsonObject& input) const {
    QJsonObject cleaned;
    for (auto it = input.constBegin(); it != input.constEnd(); ++it) {
      const auto value = it.value();
      cleaned.insert(it.key(), value.isString()
          ? QJsonValue(redact_diagnostic_text(value.toString())) : value);
    }
    return cleaned;
  }

  void begin_diagnostic_session() {
    if (diagnostic_spool_.isOpen()) {
      const auto previous_path = diagnostic_spool_.fileName();
      diagnostic_spool_.close();
      QFile::remove(previous_path);
    }
    diagnostic_dropped_records_ = 0;
    diagnostic_sensitive_values_.clear();
    for (const auto& value : {payout_->text().trimmed(), cpu_executable_->text().trimmed(),
                              cuda_executable_->text().trimmed(), cuda_engine_->text().trimmed(),
                              cpu_oracle_->text().trimmed(), endpoint_->text().trimmed()}) {
      if (!value.isEmpty()) diagnostic_sensitive_values_.append(value);
    }
    diagnostic_spool_.setFileTemplate(QDir(QDir::tempPath()).filePath(
        QStringLiteral("pepepow-owner-alpha-diagnostics-XXXXXX.jsonl")));
    if (!diagnostic_spool_.open()) return;
    diagnostic_spool_.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner);
    QJsonObject metadata{
        {QStringLiteral("event"), QStringLiteral("diagnostic_export_metadata")},
        {QStringLiteral("source"), QStringLiteral("Desktop Alpha sanitized GUI event stream")},
        {QStringLiteral("format"), QStringLiteral("JSONL; safe-field allowlist; not raw Miner output")},
        {QStringLiteral("privacy"), QStringLiteral("payout address, login and local executable paths redacted")}};
    append_diagnostic_record(metadata);
  }

  void append_diagnostic_record(const QJsonObject& event) {
    if (!diagnostic_spool_.isOpen()) return;
    QByteArray serialized = QJsonDocument(redact_diagnostic_object(event))
        .toJson(QJsonDocument::Compact);
    if (serialized.size() > maximum_diagnostic_record_bytes) {
      serialized = QJsonDocument(QJsonObject{
          {QStringLiteral("event"), QStringLiteral("diagnostic_record_suppressed")},
          {QStringLiteral("reason"), QStringLiteral("record_exceeded_64KiB")}})
          .toJson(QJsonDocument::Compact);
    }
    serialized.append('\n');
    if (diagnostic_spool_.size() + serialized.size() > maximum_diagnostic_spool_bytes)
      rotate_diagnostic_spool(serialized.size());
    if (diagnostic_spool_.size() + serialized.size() <= maximum_diagnostic_spool_bytes) {
      diagnostic_spool_.seek(diagnostic_spool_.size());
      diagnostic_spool_.write(serialized);
    }
    diagnostic_spool_.flush();
  }

  void rotate_diagnostic_spool(qint64 incoming_size) {
    if (!diagnostic_spool_.isOpen()) return;
    diagnostic_spool_.flush();
    if (diagnostic_spool_.size() > maximum_diagnostic_spool_bytes) {
      diagnostic_spool_.resize(maximum_diagnostic_spool_bytes);
    }
    diagnostic_spool_.seek(0);
    QByteArray contents = diagnostic_spool_.readAll();
    const auto metadata_end = contents.indexOf('\n');
    QByteArray metadata = metadata_end >= 0 ? contents.left(metadata_end) : contents;
    QByteArray tail = metadata_end >= 0 ? contents.mid(metadata_end + 1) : QByteArray{};
    if (tail.startsWith("{\"event\":\"diagnostic_history_rotated\"")) {
      const auto marker_end = tail.indexOf('\n');
      if (marker_end >= 0) tail.remove(0, marker_end + 1);
      else tail.clear();
    }

    const auto make_marker = [this] {
      return QJsonDocument(QJsonObject{
          {QStringLiteral("event"), QStringLiteral("diagnostic_history_rotated")},
          {QStringLiteral("dropped_records"), static_cast<qint64>(diagnostic_dropped_records_)},
          {QStringLiteral("retention_bytes"), diagnostic_rotation_target_bytes}})
          .toJson(QJsonDocument::Compact) + '\n';
    };
    QByteArray marker = make_marker();
    auto would_exceed_target = [&] {
      return metadata.size() + 1 + marker.size() + tail.size() + incoming_size + 1 >
          diagnostic_rotation_target_bytes;
    };
    while (would_exceed_target() && !tail.isEmpty()) {
      const auto line_end = tail.indexOf('\n');
      if (line_end < 0) {
        tail.clear();
        ++diagnostic_dropped_records_;
      } else {
        const QByteArray dropped = tail.left(line_end);
        tail.remove(0, line_end + 1);
        if (!dropped.contains("\"event\":\"diagnostic_history_rotated\""))
          ++diagnostic_dropped_records_;
      }
      marker = make_marker();
    }
    QByteArray rewritten = metadata + '\n' + marker + tail;
    diagnostic_spool_.resize(0);
    diagnostic_spool_.seek(0);
    diagnostic_spool_.write(rewritten);
    diagnostic_spool_.seek(diagnostic_spool_.size());
  }

  void export_diagnostics() {
    if (!diagnostic_spool_.isOpen()) {
      status_->setText(tr("No diagnostic session is available to export."));
      return;
    }
    diagnostic_spool_.flush();
    const auto suggested = QDir(QStandardPaths::writableLocation(
        QStandardPaths::DocumentsLocation)).filePath(
            QStringLiteral("pepepow-diagnostics-%1.jsonl")
                .arg(QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd-HHmmss"))));
    const auto destination = QFileDialog::getSaveFileName(
        this, tr("Save cleaned diagnostics"), suggested,
        tr("JSONL files (*.jsonl);;All files (*)"));
    if (destination.isEmpty()) return;
    const auto old_position = diagnostic_spool_.pos();
    diagnostic_spool_.seek(0);
    const auto contents = diagnostic_spool_.readAll();
    diagnostic_spool_.seek(old_position);
    QSaveFile output(destination);
    if (!output.open(QIODevice::WriteOnly) || output.write(contents) != contents.size() ||
        !output.commit()) {
      status_->setText(tr("Could not write the diagnostics file."));
      return;
    }
    status_->setText(tr("Cleaned diagnostics exported."));
  }

  void update_uptime_display() {
    const qint64 elapsed_ms = session_active_ && session_clock_.isValid()
        ? session_clock_.elapsed() : last_session_elapsed_ms_;
    const qint64 elapsed_seconds = qMax<qint64>(0, elapsed_ms / 1000);
    const auto hours = elapsed_seconds / 3600;
    const auto minutes = (elapsed_seconds / 60) % 60;
    const auto seconds = elapsed_seconds % 60;
    uptime_->setText(QStringLiteral("%1:%2:%3")
        .arg(hours, 2, 10, QLatin1Char('0'))
        .arg(minutes, 2, 10, QLatin1Char('0'))
        .arg(seconds, 2, 10, QLatin1Char('0')));
  }

  void update_rejected_rate_display() {
    const int rejected_count = rejected_share_count_;
    const int answered_shares = accepted_share_count_ + rejected_share_count_;
    const double rate = answered_shares > 0
        ? 100.0 * static_cast<double>(rejected_share_count_) / answered_shares : 0.0;
    rejected_->setText(QStringLiteral("%1 (%2%)")
        .arg(rejected_count).arg(rate, 0, 'f', 2));
  }

  void request_active_stop() {
    if (active_cli_session_ || cli_backend_.is_running())
      cli_backend_.request_stop();
    else
      backend_.stop(QStringLiteral("user_stop"));
  }

  QWidget* make_path_row(QLineEdit*& field, const QString& object_name,
                         const QString& placeholder, const QString& caption) {
    auto* row = new QWidget(this);
    auto* row_layout = new QHBoxLayout(row);
    row_layout->setContentsMargins(0, 0, 0, 0);
    field = new QLineEdit(row);
    field->setObjectName(object_name);
    field->setPlaceholderText(placeholder);
    auto* browse = new QPushButton(tr("Browse…"), row);
    connect(browse, &QPushButton::clicked, this, [this, field, caption] {
      auto initial_path = field->text().trimmed();
      if (initial_path.isEmpty())
        initial_path = QCoreApplication::applicationDirPath();
      const auto path = QFileDialog::getOpenFileName(this, caption, initial_path);
      if (!path.isEmpty()) field->setText(path);
    });
    row_layout->addWidget(field, 1);
    row_layout->addWidget(browse);
    return row;
  }

  void update_backend_ui() {
    const bool mock = backend_selector_->currentData().toString() == QStringLiteral("mock");
    auto* banner = findChild<QLabel*>(QStringLiteral("simulationBanner"));
    if (banner) banner->setText(tr(mock ? simulation_banner : live_cli_banner));
    advanced_paths_toggle_->setVisible(!mock);
    cli_paths_box_->setVisible(!mock && advanced_paths_toggle_->isChecked());
    status_box_->setTitle(mock ? tr("Session status (simulated)")
                               : tr("Miner CLI status"));
    start_->setText(mock ? tr("Start mock session") : tr("Start mining"));
    device_->setItemText(1, mock ? tr("NVIDIA CUDA (simulation)")
                                 : QStringLiteral("NVIDIA CUDA"));
    settings_panel_->setEnabled(!session_active_);
    if (mock) {
      connection_status_->setText(tr("Simulation"));
      job_status_->setText(tr("Simulation"));
    } else if (!session_active_) {
      connection_status_->setText(tr("Not connected"));
      job_status_->setText(QStringLiteral("—"));
    }
    if (mock) hashrate_->setText(tr("N/A (mock backend)"));
    else if (!session_active_) hashrate_->setText(tr("Not available"));
    update_selected_device_status();
  }

  void select_custom_endpoint_for_test() {
    endpoint_preset_->setCurrentIndex(
        endpoint_preset_->findData(QStringLiteral("custom")));
  }

  void update_lab_endpoint() {
    if (!endpoint_ || !mode_ || !endpoint_preset_ ||
        endpoint_preset_->currentData().toString() != QStringLiteral("lab")) return;
    endpoint_->setText(mode_->currentData().toString() == QStringLiteral("SOLO")
        ? QStringLiteral("stratum+tcp://pool.pepepow.net:39334")
        : QStringLiteral("stratum+tcp://pool.pepepow.net:39333"));
  }

  void handle_endpoint_preset_changed() {
    if (!endpoint_preset_) return;
    const auto preset = endpoint_preset_->currentData().toString();
    if (current_endpoint_preset_ == QStringLiteral("custom"))
      custom_endpoint_ = endpoint_->text();
    current_endpoint_preset_ = preset;
    const bool custom = preset == QStringLiteral("custom");
    endpoint_->setReadOnly(!custom);
    if (custom) {
      endpoint_->setText(custom_endpoint_);
      endpoint_->setFocus();
    } else {
      update_lab_endpoint();
    }
  }

  void start_session() {
    accepted_->setText(QStringLiteral("0"));
    accepted_share_count_ = 0;
    rejected_share_count_ = 0;
    stale_candidate_count_ = 0;
    total_hashes_ = 0;
    update_rejected_rate_display();
    stale_candidates_->setText(QStringLiteral("0"));
    accepted_wire_difficulty_sum_ = 0.0;
    latest_search_rate_ = 0.0;
    whole_session_hashrate_->setText(tr("Not available"));
    effective_hashrate_->setText(tr("No accepted shares yet"));
    hashrate_->setText(tr("Not available"));
    history_chart_->clear_samples();
    connection_status_->setText(tr("Starting"));
    job_status_->setText(QStringLiteral("—"));
    begin_diagnostic_session();
    if (backend_selector_->currentData().toString() == QStringLiteral("mock")) {
      if (endpoint_->text().trimmed().isEmpty()) {
        status_->setText(tr("Enter a mock endpoint."));
        return;
      }
      set_session_active(true);
      backend_.start(mode_->currentData().toString(), device_->currentData().toString(),
                     threads_->value(), submit_interval_->value());
      return;
    }

    cli_terminal_status_.clear();
    last_cli_failure_status_.clear();
    cli_retry_count_ = 0;
    LiveCliSettings settings;
    settings.endpoint = endpoint_->text().trimmed();
    settings.login = payout_->text().trimmed();
    settings.extranonce2 = extranonce2_->text().trimmed();
    settings.mode = mode_->currentData().toString();
    settings.device = device_->currentData().toString();
    settings.cpu_executable = cpu_executable_->text().trimmed();
    settings.cuda_executable = cuda_executable_->text().trimmed();
    settings.cuda_engine = cuda_engine_->text().trimmed();
    settings.cpu_oracle = cpu_oracle_->text().trimmed();
    settings.cuda_engine_mode = cuda_engine_mode_->currentData().toString();
    settings.threads = threads_->value();
    settings.continuous = run_mode_->currentData().toString() == QStringLiteral("continuous");
    settings.retries = retries_->value();
    settings.response_goal = response_goal_->value();
    settings.max_runtime_seconds = max_runtime_->value();
    settings.submit_interval_ms = submit_interval_->value();
    settings.cuda_batch_size = cuda_batch_size_->value();
    if (!settings.endpoint.startsWith(QStringLiteral("stratum+tcp://")) ||
        settings.endpoint.mid(QStringLiteral("stratum+tcp://").size()).trimmed().isEmpty()) {
      status_->setText(tr("Enter a valid stratum+tcp:// endpoint."));
      connection_status_->setText(tr("Connection failed"));
      return;
    }
    cli_process_started_ = false;
    cli_start_diagnostic_.clear();
    active_cli_session_ = true;
    set_session_active(true);
    status_->setText(tr("Starting configured miner process…"));
    if (!cli_backend_.start(settings)) {
      active_cli_session_ = false;
      set_session_active(false);
      connection_status_->setText(tr("Connection failed"));
      return;
    }
  }

  void handle_event(const QJsonObject& event) {
    const auto cleaned = redact_diagnostic_object(event);
    append_diagnostic_record(cleaned);
    log_->appendPlainText(QString::fromUtf8(
        QJsonDocument(cleaned).toJson(QJsonDocument::Compact)));
    const auto name = cleaned[QStringLiteral("event")].toString();
    const auto simulated = event[QStringLiteral("simulated")].toBool();
    const auto suffix = simulated ? tr(" (simulated)") : tr(" (CLI)");
    if (name == QStringLiteral("run_started")) {
      if (event.value(QStringLiteral("device")).toString() == QStringLiteral("cuda")) {
        const auto engine_mode = event.value(QStringLiteral("cuda_engine_mode")).toString();
        cuda_engine_diagnostics_->setText(
            tr("CUDA engine: %1 · matrix cache: %2")
                .arg(engine_mode == QStringLiteral("persistent")
                         ? tr("Persistent (experimental)") : tr("One-shot (default)"),
                     engine_mode == QStringLiteral("persistent")
                         ? tr("cache pending") : tr("not applicable")));
      }
      if (active_cli_session_ && event.value(QStringLiteral("continuous")).toBool())
        status_->setText(tr("Continuous mining is active; press Stop to finish.") + suffix);
      else
        status_->setText(tr("Bounded test is running.") + suffix);
      connection_status_->setText(tr("Connecting"));
    } else if (name == QStringLiteral("connected")) {
      cli_terminal_status_.clear();
      last_cli_failure_status_.clear();
      status_->setText(tr("Connected") + suffix);
      connection_status_->setText(tr("Connected"));
    } else if (name == QStringLiteral("authorized")) {
      status_->setText(tr("Authorized") + suffix);
      connection_status_->setText(tr("Authorized"));
    } else if (name == QStringLiteral("handshake_failed")) {
      const auto stage = event.value(QStringLiteral("stage")).toString();
      status_->setText(stage.isEmpty()
          ? tr("Stratum subscribe/authorize handshake failed%1").arg(suffix)
          : tr("Stratum handshake failed at %1%2").arg(stage, suffix));
      last_cli_failure_status_ = status_->text();
      connection_status_->setText(tr("Connection failed"));
    } else if (name == QStringLiteral("connect_failed")) {
      const auto stage = event.value(QStringLiteral("stage")).toString();
      const auto reason = event.value(QStringLiteral("reason")).toString();
      status_->setText(stage.isEmpty() || reason.isEmpty()
          ? tr("Could not connect to the configured Stratum endpoint; check the endpoint and network.%1")
                .arg(suffix)
          : tr("Connection failed (%1: %2)%3").arg(stage, reason, suffix));
      last_cli_failure_status_ = status_->text();
      connection_status_->setText(tr("Connection failed"));
    } else if (name == QStringLiteral("retry_wait")) {
      ++cli_retry_count_;
      status_->setText(tr("Reconnecting in %1 ms (retry %2)%3")
          .arg(event.value(QStringLiteral("backoff_ms")).toInt())
          .arg(cli_retry_count_).arg(suffix));
      connection_status_->setText(tr("Reconnecting"));
    } else if (name == QStringLiteral("search_started")) {
      const auto job_id = event.value(QStringLiteral("job_id")).toString();
      status_->setText(tr("Searching job %1%2").arg(job_id, suffix));
      job_status_->setText(job_id.isEmpty() ? QStringLiteral("—") : job_id);
    } else if (name == QStringLiteral("work_received")) {
      status_->setText(tr("New job received%1").arg(suffix));
      const auto job_id = event.value(QStringLiteral("job_id")).toString();
      if (!job_id.isEmpty()) job_status_->setText(job_id);
    } else if (name == QStringLiteral("search_metrics")) {
      const auto persistent_request =
          cleaned.value(QStringLiteral("persistent_cuda_request")).toObject();
      if (!persistent_request.isEmpty()) {
        const auto cache_hit = persistent_request.value(QStringLiteral("matrix_cache_hit"));
        const auto cache_status = !cache_hit.isBool() ? tr("cache pending")
            : cache_hit.toBool() ? tr("cache hit") : tr("cache miss");
        cuda_engine_diagnostics_->setText(
            tr("CUDA engine: %1 · matrix cache: %2")
                .arg(tr("Persistent (experimental)"), cache_status));
      }
      const auto average = cleaned.value(QStringLiteral("average_active_search_rate_hps"));
      const auto active_rate = cleaned.value(QStringLiteral("active_search_rate_hps"));
      if (average.isDouble() || active_rate.isDouble()) {
        latest_search_rate_ = average.isDouble() ? average.toDouble() : active_rate.toDouble();
        hashrate_->setText(format_hashrate(latest_search_rate_) + suffix);
      } else {
        latest_search_rate_ = std::numeric_limits<double>::quiet_NaN();
        hashrate_->setText(tr("N/A (timing unavailable)") + suffix);
      }
      const auto cumulative_hashes = cleaned.value(QStringLiteral("total_hashes"));
      if (cumulative_hashes.isDouble()) total_hashes_ = cumulative_hashes.toVariant().toLongLong();
      if (session_clock_.isValid() && session_clock_.elapsed() > 0 && total_hashes_ > 0) {
        const double rate = static_cast<double>(total_hashes_) /
            (static_cast<double>(session_clock_.elapsed()) / 1000.0);
        whole_session_hashrate_->setText(format_hashrate(rate));
      }
    } else if (name == QStringLiteral("share_accepted")) {
      const auto count = cleaned.value(QStringLiteral("count")).toInt(1);
      accepted_share_count_ += count;
      accepted_->setText(QString::number(accepted_share_count_));
      accepted_wire_difficulty_sum_ +=
          cleaned.value(QStringLiteral("wire_difficulty")).toDouble() * count;
      update_rejected_rate_display();
    } else if (name == QStringLiteral("share_rejected")) {
      rejected_share_count_ += cleaned.value(QStringLiteral("count")).toInt(1);
      update_rejected_rate_display();
    } else if (name == QStringLiteral("stale_candidate")) {
      const auto cumulative = cleaned.value(QStringLiteral("stale_candidates"));
      stale_candidate_count_ = cumulative.isDouble() ? cumulative.toInt()
                                                      : stale_candidate_count_ + 1;
      stale_candidates_->setText(QString::number(stale_candidate_count_));
    } else if (name == QStringLiteral("summary")) {
      const auto accepted_count = cleaned.value(QStringLiteral("accepted"));
      const auto rejected_count = cleaned.value(QStringLiteral("rejected"));
      if (accepted_count.isDouble()) accepted_share_count_ = accepted_count.toInt();
      if (rejected_count.isDouble()) rejected_share_count_ = rejected_count.toInt();
      accepted_->setText(QString::number(accepted_share_count_));
      update_rejected_rate_display();
      const auto stale_count = cleaned.value(QStringLiteral("stale_candidates"));
      if (stale_count.isDouble()) stale_candidate_count_ = stale_count.toInt();
      stale_candidates_->setText(QString::number(stale_candidate_count_));
      const auto accepted_sum = cleaned.value(QStringLiteral("accepted_wire_difficulty_sum"));
      if (accepted_sum.isDouble()) accepted_wire_difficulty_sum_ = accepted_sum.toDouble();
      const auto accepted_rate = cleaned.value(QStringLiteral("difficulty_weighted_accepted_hashrate_hps"));
      if (accepted_->text().toInt() > 0 && accepted_rate.isDouble() &&
          accepted_rate.toDouble() >= 0.0) {
        effective_hashrate_->setText(format_hashrate(accepted_rate.toDouble()));
      }
      const auto total_hashes = cleaned.value(QStringLiteral("hashes"));
      const auto elapsed_seconds = cleaned.value(QStringLiteral("elapsed_seconds"));
      if (total_hashes.isDouble()) total_hashes_ = total_hashes.toVariant().toLongLong();
      if (total_hashes.isDouble() && elapsed_seconds.isDouble() &&
          elapsed_seconds.toDouble() > 0.0)
        whole_session_hashrate_->setText(format_hashrate(
            total_hashes.toDouble() / elapsed_seconds.toDouble()));
      const auto search_rate = cleaned.value(QStringLiteral("average_active_search_rate_hps"));
      if (search_rate.isDouble()) {
        latest_search_rate_ = search_rate.toDouble();
        hashrate_->setText(format_hashrate(latest_search_rate_));
      } else if (active_cli_session_) {
        latest_search_rate_ = std::numeric_limits<double>::quiet_NaN();
        hashrate_->setText(tr("N/A (timing unavailable)"));
      }
      if (active_cli_session_) {
        const auto stop_reason = cleaned.value(QStringLiteral("stop_reason")).toString();
        if (stop_reason == QStringLiteral("stop_file")) {
          cli_terminal_status_ = tr("Mining stopped by the user.");
        } else if (stop_reason == QStringLiteral("signal")) {
          cli_terminal_status_ = tr("Mining stopped by an operating system interrupt.");
        } else if (stop_reason == QStringLiteral("response_goal")) {
          cli_terminal_status_ = tr("Bounded test finished after reaching its response goal.");
        } else if (stop_reason == QStringLiteral("runtime_limit")) {
          cli_terminal_status_ = tr("Bounded test reached its runtime limit.");
        } else if (stop_reason == QStringLiteral("stop_file_error")) {
          cli_terminal_status_ = tr("Mining stopped because the stop-file watcher failed.");
        } else if (stop_reason == QStringLiteral("nonce_space_exhausted")) {
          cli_terminal_status_ = tr("Mining stopped because the nonce space was exhausted.");
        } else if (stop_reason == QStringLiteral("nonce_cursor_error")) {
          cli_terminal_status_ = tr("Mining stopped because the nonce cursor failed.");
        } else if (stop_reason == QStringLiteral("engine_failure")) {
          cli_terminal_status_ = tr("Mining stopped because the CUDA search engine failed.");
        } else if (stop_reason == QStringLiteral("invalid_work")) {
          cli_terminal_status_ = tr("Mining stopped because the pool job was invalid.");
        } else if (stop_reason == QStringLiteral("ambiguous_submission_limit")) {
          cli_terminal_status_ = tr("Mining stopped to prevent replay after too many unresolved submissions.");
        } else if (stop_reason == QStringLiteral("connect_failed") ||
                   stop_reason == QStringLiteral("transport_or_protocol")) {
          connection_status_->setText(tr("Connection failed"));
          cli_terminal_status_ = last_cli_failure_status_.isEmpty()
              ? tr("Mining stopped after an unrecoverable connection or protocol error.")
              : tr("The miner exhausted its reconnect attempts.") + QStringLiteral(" ") +
                    last_cli_failure_status_;
        } else if (!stop_reason.isEmpty()) {
          cli_terminal_status_ = tr("Mining stopped: %1.").arg(stop_reason);
        }
      } else {
        status_->setText(tr("Stopped (mock simulation)"));
        connection_status_->setText(tr("Stopped"));
        set_session_active(false);
      }
    }
  }

  void append_history_sample() {
    if (!session_active_ || backend_selector_->currentData().toString() == QStringLiteral("mock"))
      return;
    const qint64 elapsed_seconds = qMax<qint64>(0, session_clock_.elapsed() / 1000);
    const double elapsed = qMax<qint64>(1, session_clock_.elapsed()) / 1000.0;
    if (total_hashes_ > 0)
      whole_session_hashrate_->setText(format_hashrate(static_cast<double>(total_hashes_) / elapsed));
    const bool has_accepted = accepted_wire_difficulty_sum_ > 0.0;
    const double accepted_rate = has_accepted
        ? accepted_wire_difficulty_sum_ / elapsed
        : std::numeric_limits<double>::quiet_NaN();
    history_chart_->append_sample(elapsed_seconds, latest_search_rate_, accepted_rate);
    if (has_accepted)
      effective_hashrate_->setText(QStringLiteral("%1 H/s").arg(accepted_rate, 0, 'f', 2));
  }

  void log_diagnostic(const QString& message) {
    QJsonObject event{{QStringLiteral("event"), QStringLiteral("diagnostic")},
                      {QStringLiteral("backend"), QStringLiteral("gui")},
                      {QStringLiteral("message"), message}};
    event = redact_diagnostic_object(event);
    if (active_cli_session_ && !cli_process_started_)
      cli_start_diagnostic_ = event.value(QStringLiteral("message")).toString();
    append_diagnostic_record(event);
    log_->appendPlainText(QString::fromUtf8(QJsonDocument(event).toJson(QJsonDocument::Compact)));
    status_->setText(event.value(QStringLiteral("message")).toString());
  }

  void on_cli_started() {
    cli_process_started_ = true;
    cli_start_diagnostic_.clear();
    status_->setText(tr("Miner CLI process running"));
  }

  void on_cli_finished(int exit_code, QProcess::ExitStatus exit_status) {
    const bool start_failed = !cli_process_started_ && !cli_start_diagnostic_.isEmpty();
    active_cli_session_ = false;
    set_session_active(false);
    if (start_failed) {
      status_->setText(cli_start_diagnostic_);
    } else if (!cli_terminal_status_.isEmpty()) {
      status_->setText(cli_terminal_status_);
    } else {
      status_->setText(exit_status == QProcess::NormalExit && exit_code == 0
                           ? tr("Miner process exited without a stop reason (exit %1).")
                                 .arg(exit_code)
                           : tr("Miner process stopped after an error (exit %1)")
                                 .arg(exit_code));
    }
    connection_status_->setText(start_failed ? tr("Connection failed") : tr("Stopped"));
    job_status_->setText(QStringLiteral("—"));
    cli_terminal_status_.clear();
    last_cli_failure_status_.clear();
    if (close_after_cli_) {
      close_after_cli_ = false;
      QTimer::singleShot(0, this, &QWidget::close);
    }
  }

  void restore_settings() {
    QSettings settings(application_settings_format(), QSettings::UserScope,
                       QStringLiteral("PEPEPOW"), QStringLiteral("DesktopAlphaMock"));
    {
      const QSignalBlocker blocker(language_selector_);
      const auto language = settings.value(QStringLiteral("language"), QStringLiteral("en")).toString();
      const auto index = language_selector_->findData(language);
      language_selector_->setCurrentIndex(index >= 0 ? index : 0);
    }
    const auto backend = settings.value(QStringLiteral("backendModeVersion"), 0).toInt() >= 2
        ? settings.value(QStringLiteral("backend"), QStringLiteral("cli")).toString()
        : QStringLiteral("cli");
    backend_selector_->setCurrentIndex(backend_selector_->findData(backend));
    const auto run_mode = settings.value(QStringLiteral("runModeVersion"), 0).toInt() >= 1
        ? settings.value(QStringLiteral("runMode"), QStringLiteral("continuous")).toString()
        : QStringLiteral("continuous");
    const auto run_mode_index = run_mode_->findData(run_mode);
    run_mode_->setCurrentIndex(run_mode_index >= 0 ? run_mode_index : 0);
    const auto mode = settings.value(QStringLiteral("mode"), QStringLiteral("POOL")).toString();
    mode_->setCurrentIndex(mode_->findData(mode));
    const auto saved_endpoint = settings.value(QStringLiteral("endpoint")).toString();
    auto preset = settings.value(QStringLiteral("endpointPreset")).toString();
    if (preset.isEmpty())
      preset = saved_endpoint.startsWith(QStringLiteral("stratum+tcp://"))
          ? QStringLiteral("custom") : QStringLiteral("lab");
    if (preset != QStringLiteral("custom")) preset = QStringLiteral("lab");
    custom_endpoint_ = settings.value(QStringLiteral("customEndpoint"),
                                      saved_endpoint.startsWith(QStringLiteral("stratum+tcp://"))
                                          ? saved_endpoint : QString()).toString();
    current_endpoint_preset_ = preset;
    {
      const QSignalBlocker blocker(endpoint_preset_);
      endpoint_preset_->setCurrentIndex(endpoint_preset_->findData(preset));
    }
    endpoint_->setReadOnly(preset != QStringLiteral("custom"));
    endpoint_->setText(preset == QStringLiteral("custom") ? custom_endpoint_
        : mode == QStringLiteral("SOLO")
            ? QStringLiteral("stratum+tcp://pool.pepepow.net:39334")
            : QStringLiteral("stratum+tcp://pool.pepepow.net:39333"));
    const bool remember_payout = settings.value(
        QStringLiteral("rememberPayoutAddress"), false).toBool();
    remember_payout_->setChecked(remember_payout);
    if (remember_payout) {
      payout_->setText(settings.value(QStringLiteral("payoutAddress")).toString());
    } else {
      payout_->clear();
      settings.remove(QStringLiteral("payoutAddress"));
      settings.sync();
    }
    extranonce2_->setText(settings.value(QStringLiteral("extranonce2"),
                                         QStringLiteral("00000000")).toString());
    const auto device = settings.value(QStringLiteral("device"), QStringLiteral("cpu")).toString();
    device_->setCurrentIndex(device_->findData(device));
    threads_->setValue(settings.value(QStringLiteral("threads"), 1).toInt());
    retries_->setValue(settings.value(QStringLiteral("reconnectAttempts"), 10).toInt());
    submit_interval_->setValue(settings.value(QStringLiteral("submitIntervalMs"), 1000).toInt());
    response_goal_->setValue(settings.value(QStringLiteral("responseGoal"), 10).toInt());
    max_runtime_->setValue(settings.value(QStringLiteral("maxRuntime"), 600).toInt());
    cuda_batch_size_->setValue(settings.value(QStringLiteral("cudaBatchSize"), 128).toInt());
    const auto cuda_engine_mode = settings.value(
        QStringLiteral("cudaEngineMode"), QStringLiteral("one-shot")).toString();
    const auto cuda_engine_mode_index = cuda_engine_mode_->findData(cuda_engine_mode);
    cuda_engine_mode_->setCurrentIndex(cuda_engine_mode_index >= 0
        ? cuda_engine_mode_index : 0);
    const auto current_bundle_directory = QCoreApplication::applicationDirPath();
    const auto last_bundle_directory = settings.value(QStringLiteral("bundleLocation")).toString();
    const bool prefer_bundled_components = last_bundle_directory.isEmpty() ||
        !same_directory_path(last_bundle_directory, current_bundle_directory);
    cpu_executable_->setText(restored_component_path(
        settings, QStringLiteral("cpuExecutable"),
        native_executable_name(QStringLiteral("pepepow-live-cpu-miner")),
        prefer_bundled_components));
    cuda_executable_->setText(restored_component_path(
        settings, QStringLiteral("cudaExecutable"),
        native_executable_name(QStringLiteral("pepepow-live-miner")),
        prefer_bundled_components));
    cuda_engine_->setText(restored_component_path(
        settings, QStringLiteral("cudaEngine"),
        native_executable_name(QStringLiteral("pepepow-cuda-hoohash-search")),
        prefer_bundled_components));
    cpu_oracle_->setText(restored_component_path(
        settings, QStringLiteral("cpuOracle"),
        native_executable_name(QStringLiteral("pepepow-hoohash-digest-core-oracle")),
        prefer_bundled_components));
    update_run_mode_ui();
    update_backend_ui();
  }

  void save_settings() {
    QSettings settings(application_settings_format(), QSettings::UserScope,
                       QStringLiteral("PEPEPOW"), QStringLiteral("DesktopAlphaMock"));
    settings.setValue(QStringLiteral("backend"), backend_selector_->currentData());
    settings.setValue(QStringLiteral("backendModeVersion"), 2);
    settings.setValue(QStringLiteral("runModeVersion"), 1);
    settings.setValue(QStringLiteral("runMode"), run_mode_->currentData());
    settings.setValue(QStringLiteral("language"), language_selector_->currentData());
    settings.setValue(QStringLiteral("mode"), mode_->currentData());
    settings.setValue(QStringLiteral("endpointPreset"), endpoint_preset_->currentData());
    settings.setValue(QStringLiteral("endpoint"), endpoint_->text());
    settings.setValue(QStringLiteral("customEndpoint"),
        endpoint_preset_->currentData().toString() == QStringLiteral("custom")
            ? endpoint_->text() : custom_endpoint_);
    settings.setValue(QStringLiteral("rememberPayoutAddress"), remember_payout_->isChecked());
    if (remember_payout_->isChecked())
      settings.setValue(QStringLiteral("payoutAddress"), payout_->text());
    else
      settings.remove(QStringLiteral("payoutAddress"));
    settings.setValue(QStringLiteral("extranonce2"), extranonce2_->text());
    settings.setValue(QStringLiteral("device"), device_->currentData());
    settings.setValue(QStringLiteral("threads"), threads_->value());
    settings.setValue(QStringLiteral("reconnectAttempts"), retries_->value());
    settings.setValue(QStringLiteral("submitIntervalMs"), submit_interval_->value());
    settings.setValue(QStringLiteral("responseGoal"), response_goal_->value());
    settings.setValue(QStringLiteral("maxRuntime"), max_runtime_->value());
    settings.setValue(QStringLiteral("cudaBatchSize"), cuda_batch_size_->value());
    settings.setValue(QStringLiteral("cudaEngineMode"), cuda_engine_mode_->currentData());
    settings.setValue(QStringLiteral("cpuExecutable"), cpu_executable_->text());
    settings.setValue(QStringLiteral("cudaExecutable"), cuda_executable_->text());
    settings.setValue(QStringLiteral("cudaEngine"), cuda_engine_->text());
    settings.setValue(QStringLiteral("cpuOracle"), cpu_oracle_->text());
    settings.setValue(QStringLiteral("bundleLocation"),
                      QCoreApplication::applicationDirPath());
  }

  void save_language_preference() {
    const auto language = language_selector_->currentData().toString();
    if (persist_settings_) {
      QSettings settings(application_settings_format(), QSettings::UserScope,
                         QStringLiteral("PEPEPOW"), QStringLiteral("DesktopAlphaMock"));
      settings.setValue(QStringLiteral("language"), language);
    }
    status_->setText(language == QStringLiteral("zh-TW")
        ? QStringLiteral("語言設定已儲存；請重新啟動 Desktop Alpha 套用。")
        : QStringLiteral("Language preference saved; restart Desktop Alpha to apply it."));
  }

  QWidget* settings_panel_ = nullptr;
  QBoxLayout* body_layout_ = nullptr;
  QScrollArea* settings_scroll_ = nullptr;
  QScrollArea* dashboard_scroll_ = nullptr;
  QComboBox* backend_selector_ = nullptr;
  QComboBox* language_selector_ = nullptr;
  QComboBox* mode_ = nullptr;
  QComboBox* run_mode_ = nullptr;
  QComboBox* endpoint_preset_ = nullptr;
  QLineEdit* endpoint_ = nullptr;
  QLineEdit* payout_ = nullptr;
  QLineEdit* extranonce2_ = nullptr;
  QComboBox* device_ = nullptr;
  QSpinBox* threads_ = nullptr;
  QLabel* threads_label_ = nullptr;
  QSpinBox* retries_ = nullptr;
  QSpinBox* submit_interval_ = nullptr;
  QSpinBox* response_goal_ = nullptr;
  QLabel* response_goal_label_ = nullptr;
  QSpinBox* max_runtime_ = nullptr;
  QLabel* max_runtime_label_ = nullptr;
  QSpinBox* cuda_batch_size_ = nullptr;
  QComboBox* cuda_engine_mode_ = nullptr;
  QLineEdit* cpu_executable_ = nullptr;
  QLineEdit* cuda_executable_ = nullptr;
  QLineEdit* cuda_engine_ = nullptr;
  QLineEdit* cpu_oracle_ = nullptr;
  QSystemTrayIcon* tray_icon_ = nullptr;
  QAction* tray_show_action_ = nullptr;
  QAction* tray_hide_action_ = nullptr;
  QAction* tray_stop_action_ = nullptr;
  QAction* tray_exit_action_ = nullptr;
  QToolButton* advanced_paths_toggle_ = nullptr;
  QGroupBox* cli_paths_box_ = nullptr;
  QGroupBox* status_box_ = nullptr;
  QPushButton* start_ = nullptr;
  QPushButton* stop_ = nullptr;
  QPushButton* diagnostics_export_ = nullptr;
  QLabel* status_ = nullptr;
  QLabel* hashrate_ = nullptr;
  QLabel* whole_session_hashrate_ = nullptr;
  QLabel* effective_hashrate_ = nullptr;
  QLabel* stale_candidates_ = nullptr;
  QLabel* gpu_telemetry_value_ = nullptr;
  QLabel* connection_status_ = nullptr;
  QLabel* job_status_ = nullptr;
  QLabel* device_status_ = nullptr;
  QLabel* cuda_engine_diagnostics_ = nullptr;
  QLabel* uptime_ = nullptr;
  QLabel* accepted_ = nullptr;
  QLabel* rejected_ = nullptr;
  QPlainTextEdit* log_ = nullptr;
  QCheckBox* remember_payout_ = nullptr;
  QToolButton* advanced_settings_toggle_ = nullptr;
  QGroupBox* advanced_settings_box_ = nullptr;
  QToolButton* developer_options_toggle_ = nullptr;
  QGroupBox* developer_options_box_ = nullptr;
  QToolButton* diagnostics_toggle_ = nullptr;
  HashrateHistoryChart* history_chart_ = nullptr;
  QComboBox* history_window_ = nullptr;
  QLabel* history_state_ = nullptr;
  QString custom_endpoint_;
  QString current_endpoint_preset_ = QStringLiteral("lab");
  QTimer uptime_timer_;
  QTimer history_timer_;
  QTimer gpu_telemetry_timer_;
  QProcess* gpu_telemetry_process_ = nullptr;
  QTemporaryFile diagnostic_spool_;
  QStringList diagnostic_sensitive_values_;
  std::uint64_t diagnostic_dropped_records_ = 0;
  QElapsedTimer session_clock_;
  qint64 last_session_elapsed_ms_ = 0;
  bool session_active_ = false;
  bool persist_settings_ = true;
  bool enable_gpu_telemetry_ = true;
  MockMinerBackend backend_;
  LiveCliBackend cli_backend_;
  bool active_cli_session_ = false;
  bool cli_process_started_ = false;
  QString cli_start_diagnostic_;
  bool close_after_cli_ = false;
  QString last_cli_failure_status_;
  QString cli_terminal_status_;
  int cli_retry_count_ = 0;
  double accepted_wire_difficulty_sum_ = 0.0;
  double latest_search_rate_ = 0.0;
  std::uint64_t total_hashes_ = 0;
  int accepted_share_count_ = 0;
  int rejected_share_count_ = 0;
  int stale_candidate_count_ = 0;
};

bool run_settings_persistence_self_test(MainWindow& first_window) {
  QTemporaryDir relocated_bundle;
  if (!relocated_bundle.isValid()) {
    std::fprintf(stderr, "settings self-test: cannot create a relocated bundle fixture\n");
    return false;
  }
  const QStringList relocated_components{
      QStringLiteral("bin/") + native_executable_name(QStringLiteral("pepepow-live-cpu-miner")),
      QStringLiteral("bin/") + native_executable_name(QStringLiteral("pepepow-live-miner")),
      QStringLiteral("cuda/") + native_executable_name(QStringLiteral("pepepow-cuda-hoohash-search")),
      QStringLiteral("cuda/") + native_executable_name(QStringLiteral("pepepow-hoohash-digest-core-oracle"))};
  bool relocated_components_created = true;
  for (const auto& relative_path : relocated_components) {
    const auto absolute_path = QDir(relocated_bundle.path()).filePath(relative_path);
    if (!QDir().mkpath(QFileInfo(absolute_path).absolutePath())) {
      relocated_components_created = false;
      break;
    }
    QFile component(absolute_path);
    if (!component.open(QIODevice::WriteOnly)) {
      relocated_components_created = false;
      break;
    }
    component.close();
  }
  bool relocated_components_resolve = relocated_components_created;
  for (const auto& relative_path : relocated_components) {
    const auto expected_path = QFileInfo(
        QDir(relocated_bundle.path()).filePath(relative_path)).absoluteFilePath();
    const auto component_name = QFileInfo(relative_path).fileName();
    relocated_components_resolve = relocated_components_resolve &&
        find_component_in_directory(relocated_bundle.path(), component_name) == expected_path;
  }

  auto* backend = first_window.findChild<QComboBox*>(QStringLiteral("backendInput"));
  auto* mode = first_window.findChild<QComboBox*>(QStringLiteral("modeInput"));
  auto* run_mode = first_window.findChild<QComboBox*>(QStringLiteral("runModeInput"));
  auto* history_window = first_window.findChild<QComboBox*>(QStringLiteral("hashrateHistoryWindowInput"));
  auto* endpoint_preset = first_window.findChild<QComboBox*>(QStringLiteral("endpointPresetInput"));
  auto* endpoint = first_window.findChild<QLineEdit*>(QStringLiteral("endpointInput"));
  auto* payout = first_window.findChild<QLineEdit*>(QStringLiteral("payoutAddressInput"));
  auto* remember_payout = first_window.findChild<QCheckBox*>(QStringLiteral("rememberPayoutAddressInput"));
  auto* extranonce2 = first_window.findChild<QLineEdit*>(QStringLiteral("extranonce2Input"));
  auto* device = first_window.findChild<QComboBox*>(QStringLiteral("deviceInput"));
  auto* threads = first_window.findChild<QSpinBox*>(QStringLiteral("threadsInput"));
  auto* retries = first_window.findChild<QSpinBox*>(QStringLiteral("reconnectAttemptsInput"));
  auto* submit_interval = first_window.findChild<QSpinBox*>(QStringLiteral("submitIntervalInput"));
  auto* response_goal = first_window.findChild<QSpinBox*>(QStringLiteral("responseGoalInput"));
  auto* max_runtime = first_window.findChild<QSpinBox*>(QStringLiteral("maxRuntimeInput"));
  auto* cuda_batch = first_window.findChild<QSpinBox*>(QStringLiteral("cudaBatchSizeInput"));
  auto* cuda_engine_mode = first_window.findChild<QComboBox*>(QStringLiteral("cudaEngineModeInput"));
  auto* cpu_executable = first_window.findChild<QLineEdit*>(QStringLiteral("cpuExecutableInput"));
  auto* cuda_executable = first_window.findChild<QLineEdit*>(QStringLiteral("cudaExecutableInput"));
  auto* cuda_engine = first_window.findChild<QLineEdit*>(QStringLiteral("cudaEngineInput"));
  auto* cpu_oracle = first_window.findChild<QLineEdit*>(QStringLiteral("cpuOracleInput"));
  const auto expected_cpu_executable = QFileInfo(
      QDir(relocated_bundle.path()).filePath(relocated_components[0])).absoluteFilePath();
  const auto expected_cuda_executable = QFileInfo(
      QDir(relocated_bundle.path()).filePath(relocated_components[1])).absoluteFilePath();
  const auto expected_cuda_engine = QFileInfo(
      QDir(relocated_bundle.path()).filePath(relocated_components[2])).absoluteFilePath();
  const auto expected_cpu_oracle = QFileInfo(
      QDir(relocated_bundle.path()).filePath(relocated_components[3])).absoluteFilePath();
  auto* start = first_window.findChild<QPushButton*>(QStringLiteral("startButton"));
  auto* stop = first_window.findChild<QPushButton*>(QStringLiteral("stopButton"));
  auto* diagnostics = first_window.findChild<QToolButton*>(QStringLiteral("diagnosticsToggle"));
  auto* event_log = first_window.findChild<QPlainTextEdit*>(QStringLiteral("eventLog"));
  auto* developer_options = first_window.findChild<QGroupBox*>(QStringLiteral("developerOptionsBox"));
  auto* history_chart_widget = first_window.findChild<QWidget*>(QStringLiteral("hashrateHistoryChart"));
  auto* history_chart = dynamic_cast<HashrateHistoryChart*>(history_chart_widget);
  auto* start_initial = first_window.findChild<QPushButton*>(QStringLiteral("startButton"));
  auto* stop_initial = first_window.findChild<QPushButton*>(QStringLiteral("stopButton"));
  if (!backend || !mode || !run_mode || !history_window || !endpoint_preset || !endpoint ||
      !payout || !extranonce2 || !device || !threads || !retries || !submit_interval ||
      !response_goal || !max_runtime ||
      !cuda_batch || !cuda_engine_mode || !cpu_executable || !cuda_executable || !cuda_engine ||
      !cpu_oracle || !start || !stop || !remember_payout || !event_log ||
      !payout->text().isEmpty() || remember_payout->isChecked()) {
    std::fprintf(stderr, "settings self-test: initial controls or legacy login cleanup failed\n");
    return false;
  }

  bool default_endpoint_profiles = backend->currentData().toString() == QStringLiteral("cli") &&
      run_mode->currentData().toString() == QStringLiteral("continuous") &&
      response_goal->value() == 10 && max_runtime->value() == 600 &&
      history_window->currentData().toInt() == 5 &&
      endpoint_preset->currentData().toString() == QStringLiteral("lab") &&
      endpoint->text() == QStringLiteral("stratum+tcp://pool.pepepow.net:39333") &&
      cuda_engine_mode->currentData().toString() == QStringLiteral("one-shot") &&
      endpoint->isReadOnly() &&
      start_initial && start_initial->isEnabled() && stop_initial && !stop_initial->isEnabled() &&
      diagnostics && !diagnostics->isChecked() &&
      event_log->isHidden() &&
      developer_options && !developer_options->isVisible() && history_chart;
  if (history_chart) {
    for (int index = 1; index <= HashrateHistoryChart::max_samples + 10; ++index)
      history_chart->append_sample(index, index * 1000.0, index * 0.25);
    default_endpoint_profiles = default_endpoint_profiles &&
        history_chart->sample_count() == HashrateHistoryChart::max_samples &&
        history_chart->layout_fits_for_test(QSize(640, 350));
    history_chart->clear_samples();
  }
  history_window->setCurrentIndex(history_window->findData(15));
  default_endpoint_profiles = default_endpoint_profiles && history_chart &&
      history_chart->window_minutes() == 15;
  history_window->setCurrentIndex(history_window->findData(5));
  mode->setCurrentIndex(mode->findData(QStringLiteral("SOLO")));
  default_endpoint_profiles = default_endpoint_profiles &&
      endpoint->text() == QStringLiteral("stratum+tcp://pool.pepepow.net:39334");
  mode->setCurrentIndex(mode->findData(QStringLiteral("POOL")));
  endpoint_preset->setCurrentIndex(endpoint_preset->findData(QStringLiteral("custom")));
  const bool custom_endpoint_editable = !endpoint->isReadOnly();
  endpoint->setText(QStringLiteral("stratum+tcp://127.0.0.1:39334"));

  backend->setCurrentIndex(backend->findData(QStringLiteral("cli")));
  run_mode->setCurrentIndex(run_mode->findData(QStringLiteral("bounded")));
  mode->setCurrentIndex(mode->findData(QStringLiteral("SOLO")));
  endpoint->setText(QStringLiteral("stratum+tcp://127.0.0.1:39334"));
  payout->setText(QStringLiteral("synthetic-login-must-not-persist"));
  extranonce2->setText(QStringLiteral("a1b2c3d4"));
  device->setCurrentIndex(device->findData(QStringLiteral("cuda")));
  threads->setValue(3);
  retries->setValue(7);
  submit_interval->setValue(2000);
  response_goal->setValue(4);
  max_runtime->setValue(75);
  cuda_batch->setValue(5);
  cuda_engine_mode->setCurrentIndex(
      cuda_engine_mode->findData(QStringLiteral("persistent")));
  cpu_executable->setText(expected_cpu_executable);
  cuda_executable->setText(expected_cuda_executable);
  cuda_engine->setText(expected_cuda_engine);
  cpu_oracle->setText(expected_cpu_oracle);
  first_window.show();
  first_window.close();

  QSettings stored(application_settings_format(), QSettings::UserScope,
                   QStringLiteral("PEPEPOW"), QStringLiteral("DesktopAlphaMock"));
  stored.sync();
  bool login_value_persisted = false;
  for (const auto& key : stored.allKeys()) {
    const auto value = stored.value(key).toString();
    login_value_persisted = login_value_persisted ||
        value.contains(QStringLiteral("synthetic-login-must-not-persist")) ||
        value.contains(QStringLiteral("legacy-login-must-be-removed"));
  }
  const bool sensitive_value_absent =
      stored.status() == QSettings::NoError && !login_value_persisted &&
      !stored.contains(QStringLiteral("payoutAddress"));

  MainWindow restored_window(true, false);
  auto* restored_backend = restored_window.findChild<QComboBox*>(QStringLiteral("backendInput"));
  auto* restored_mode = restored_window.findChild<QComboBox*>(QStringLiteral("modeInput"));
  auto* restored_run_mode = restored_window.findChild<QComboBox*>(QStringLiteral("runModeInput"));
  auto* restored_endpoint_preset = restored_window.findChild<QComboBox*>(QStringLiteral("endpointPresetInput"));
  auto* restored_endpoint = restored_window.findChild<QLineEdit*>(QStringLiteral("endpointInput"));
  auto* restored_payout = restored_window.findChild<QLineEdit*>(QStringLiteral("payoutAddressInput"));
  auto* restored_remember_payout = restored_window.findChild<QCheckBox*>(QStringLiteral("rememberPayoutAddressInput"));
  auto* restored_extranonce2 = restored_window.findChild<QLineEdit*>(QStringLiteral("extranonce2Input"));
  auto* restored_device = restored_window.findChild<QComboBox*>(QStringLiteral("deviceInput"));
  auto* restored_threads = restored_window.findChild<QSpinBox*>(QStringLiteral("threadsInput"));
  auto* restored_retries = restored_window.findChild<QSpinBox*>(QStringLiteral("reconnectAttemptsInput"));
  auto* restored_submit_interval = restored_window.findChild<QSpinBox*>(QStringLiteral("submitIntervalInput"));
  auto* restored_response_goal = restored_window.findChild<QSpinBox*>(QStringLiteral("responseGoalInput"));
  auto* restored_max_runtime = restored_window.findChild<QSpinBox*>(QStringLiteral("maxRuntimeInput"));
  auto* restored_cuda_batch = restored_window.findChild<QSpinBox*>(QStringLiteral("cudaBatchSizeInput"));
  auto* restored_cuda_engine_mode = restored_window.findChild<QComboBox*>(QStringLiteral("cudaEngineModeInput"));
  auto* restored_cpu_executable = restored_window.findChild<QLineEdit*>(QStringLiteral("cpuExecutableInput"));
  auto* restored_cuda_executable = restored_window.findChild<QLineEdit*>(QStringLiteral("cudaExecutableInput"));
  auto* restored_cuda_engine = restored_window.findChild<QLineEdit*>(QStringLiteral("cudaEngineInput"));
  auto* restored_cpu_oracle = restored_window.findChild<QLineEdit*>(QStringLiteral("cpuOracleInput"));
  auto* restored_start = restored_window.findChild<QPushButton*>(QStringLiteral("startButton"));
  auto* restored_stop = restored_window.findChild<QPushButton*>(QStringLiteral("stopButton"));
  const bool controls_restored =
      restored_backend && restored_backend->currentData().toString() == QStringLiteral("cli") &&
      restored_mode && restored_mode->currentData().toString() == QStringLiteral("SOLO") &&
      restored_run_mode && restored_run_mode->currentData().toString() == QStringLiteral("bounded") &&
      restored_endpoint_preset && restored_endpoint_preset->currentData().toString() == QStringLiteral("custom") &&
      restored_endpoint && restored_endpoint->text() == QStringLiteral("stratum+tcp://127.0.0.1:39334") &&
      restored_payout && restored_payout->text().isEmpty() &&
      restored_remember_payout && !restored_remember_payout->isChecked() &&
      restored_extranonce2 && restored_extranonce2->text() == QStringLiteral("a1b2c3d4") &&
      restored_device && restored_device->currentData().toString() == QStringLiteral("cuda") &&
      restored_cuda_engine_mode && restored_cuda_engine_mode->currentData().toString() == QStringLiteral("persistent") &&
      restored_threads && restored_threads->value() == 3 &&
      restored_retries && restored_retries->value() == 7 &&
      restored_submit_interval && restored_submit_interval->value() == 2000 &&
      restored_response_goal && restored_response_goal->value() == 4 &&
      restored_max_runtime && restored_max_runtime->value() == 75 &&
      restored_cuda_batch && restored_cuda_batch->value() == 5 &&
      restored_cpu_executable && restored_cpu_executable->text() == expected_cpu_executable &&
      restored_cuda_executable && restored_cuda_executable->text() == expected_cuda_executable &&
      restored_cuda_engine && restored_cuda_engine->text() == expected_cuda_engine &&
      restored_cpu_oracle && restored_cpu_oracle->text() == expected_cpu_oracle &&
      restored_start && restored_start->isEnabled() &&
      restored_stop && !restored_stop->isEnabled();
  if (restored_payout && restored_remember_payout) {
    restored_payout->setText(QStringLiteral("opt-in-public-address"));
    restored_remember_payout->setChecked(true);
  }
  restored_window.close();
  stored.sync();
  const bool opt_in_persisted =
      stored.value(QStringLiteral("rememberPayoutAddress")).toBool() &&
      stored.value(QStringLiteral("payoutAddress")).toString() ==
          QStringLiteral("opt-in-public-address");
  MainWindow opted_in_window(true, false);
  auto* opted_in_payout = opted_in_window.findChild<QLineEdit*>(QStringLiteral("payoutAddressInput"));
  auto* opted_in_remember = opted_in_window.findChild<QCheckBox*>(QStringLiteral("rememberPayoutAddressInput"));
  const bool opt_in_restored = opted_in_payout && opted_in_remember &&
      opted_in_payout->text() == QStringLiteral("opt-in-public-address") &&
      opted_in_remember->isChecked();
  if (opted_in_remember) opted_in_remember->setChecked(false);
  stored.sync();
  const bool opt_out_removed = !stored.contains(QStringLiteral("payoutAddress"));
  opted_in_window.close();
  if (!relocated_components_resolve || !sensitive_value_absent || !default_endpoint_profiles ||
      !custom_endpoint_editable ||
      !controls_restored || !opt_in_persisted ||
      !opt_in_restored || !opt_out_removed) {
    std::fprintf(stderr,
                 "settings self-test: relocation=%d qsettings_status=%d address_key=%d legacy_value=%d defaults=%d controls_restored=%d opt_in_persisted=%d opt_in_restored=%d opt_out_removed=%d\n",
                 relocated_components_resolve,
                 static_cast<int>(stored.status()),
                 stored.contains(QStringLiteral("payoutAddress")),
                 login_value_persisted,
                 default_endpoint_profiles, controls_restored, opt_in_persisted,
                 opt_in_restored, opt_out_removed);
  }
  return relocated_components_resolve && sensitive_value_absent && default_endpoint_profiles &&
         custom_endpoint_editable && controls_restored && opt_in_persisted &&
         opt_in_restored && opt_out_removed;
}
}  // namespace

int main(int argc, char** argv) {
  bool settings_self_test = false;
  for (int index = 1; index < argc; ++index) {
    settings_self_test = settings_self_test ||
        QString::fromLocal8Bit(argv[index]) == QStringLiteral("--self-test-settings");
  }
  QTemporaryDir settings_test_directory;
  if (settings_self_test) {
    if (!settings_test_directory.isValid()) {
      std::fprintf(stderr, "settings self-test: cannot create a temporary configuration directory\n");
      return 1;
    }
    isolated_settings_test = true;
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope,
                       settings_test_directory.path());
  }

  QApplication app(argc, argv);
  QCoreApplication::setOrganizationName(QStringLiteral("PEPEPOW"));
  QCoreApplication::setApplicationName(QStringLiteral("DesktopAlpha"));

  const auto arguments = app.arguments();
  if (settings_self_test) {
    QSettings isolated_settings(application_settings_format(), QSettings::UserScope,
                                QStringLiteral("PEPEPOW"), QStringLiteral("DesktopAlphaMock"));
    const auto temporary_root = QDir::fromNativeSeparators(
        QDir::cleanPath(settings_test_directory.path())) + QStringLiteral("/");
    const auto settings_path = QDir::fromNativeSeparators(QDir::cleanPath(
        QFileInfo(isolated_settings.fileName()).absoluteFilePath()));
    if (!settings_path.startsWith(temporary_root, Qt::CaseInsensitive)) {
      std::fprintf(stderr, "settings self-test: refusing unsafe path (format=%d, path=%s, root=%s)\n",
                   static_cast<int>(application_settings_format()),
                   isolated_settings.fileName().toUtf8().constData(),
                   settings_test_directory.path().toUtf8().constData());
      return 1;
    }
    QSettings legacy(application_settings_format(), QSettings::UserScope,
                     QStringLiteral("PEPEPOW"), QStringLiteral("DesktopAlphaMock"));
    legacy.setValue(QStringLiteral("payoutAddress"),
                    QStringLiteral("legacy-login-must-be-removed"));
    legacy.setValue(QStringLiteral("backend"), QStringLiteral("mock"));
    legacy.setValue(QStringLiteral("responseGoal"), 10);
    legacy.setValue(QStringLiteral("maxRuntime"), 600);
    legacy.remove(QStringLiteral("runModeVersion"));
    legacy.remove(QStringLiteral("runMode"));
    legacy.sync();
  }
    const bool force_traditional_chinese = arguments.contains(QStringLiteral("--self-test-zh"));
    const bool force_english = arguments.contains(QStringLiteral("--self-test-en"));
  QSettings preferences(application_settings_format(), QSettings::UserScope,
                        QStringLiteral("PEPEPOW"), QStringLiteral("DesktopAlphaMock"));
  DesktopTranslator translator;
  translator.set_traditional_chinese(force_traditional_chinese ||
      (!force_english && preferences.value(QStringLiteral("language"), QStringLiteral("en")).toString() ==
       QStringLiteral("zh-TW")));
  app.installTranslator(&translator);
  const InstalledTranslatorGuard translator_guard(app, translator);

  const bool mock_self_test = app.arguments().contains(QStringLiteral("--self-test-mock"));
  const bool tray_self_test = app.arguments().contains(QStringLiteral("--self-test-tray"));
  const bool cli_start_failure_self_test =
      arguments.contains(QStringLiteral("--self-test-cli-start-failure"));
  const bool layout_self_test = arguments.contains(QStringLiteral("--self-test-layout"));
  const bool telemetry_self_test = arguments.contains(QStringLiteral("--self-test-telemetry"));
  const auto cli_test_index = arguments.indexOf(QStringLiteral("--self-test-cli"));
  const bool cli_self_test = cli_test_index >= 0 && cli_test_index + 1 < arguments.size();
  const auto cli_cuda_mode_test_index =
      arguments.indexOf(QStringLiteral("--self-test-cli-cuda-persistent-mode"));
  const bool cli_cuda_mode_self_test = cli_cuda_mode_test_index >= 0 &&
      cli_cuda_mode_test_index + 1 < arguments.size();
  const auto cli_orphan_test_index =
      arguments.indexOf(QStringLiteral("--self-test-cli-orphan"));
  const bool cli_orphan_self_test = cli_orphan_test_index >= 0 &&
                                    cli_orphan_test_index + 2 < arguments.size();
  const auto cli_repeat_test_index =
      arguments.indexOf(QStringLiteral("--self-test-cli-repeat"));
  const bool cli_repeat_self_test = cli_repeat_test_index >= 0 &&
                                   cli_repeat_test_index + 1 < arguments.size();
  const auto cli_exit_test_index = arguments.indexOf(QStringLiteral("--self-test-cli-exit"));
  const bool cli_exit_self_test = cli_exit_test_index >= 0 &&
                                  cli_exit_test_index + 1 < arguments.size();
  const auto cli_reconnect_test_index =
      arguments.indexOf(QStringLiteral("--self-test-cli-reconnect"));
  const bool cli_reconnect_self_test = cli_reconnect_test_index >= 0 &&
                                       cli_reconnect_test_index + 1 < arguments.size();
  const bool cli_search_failure_self_test =
      arguments.contains(QStringLiteral("--self-test-search-failure"));
  const auto cpu_cli_loopback_test_index =
      arguments.indexOf(QStringLiteral("--self-test-cli-share-loopback"));
  const bool cpu_cli_loopback_self_test = cpu_cli_loopback_test_index >= 0 &&
                                          cpu_cli_loopback_test_index + 2 < arguments.size();
  const auto cuda_handshake_test_index =
      arguments.indexOf(QStringLiteral("--self-test-cuda-cli-handshake"));
  const bool cuda_handshake_self_test = cuda_handshake_test_index >= 0 &&
                                        cuda_handshake_test_index + 4 < arguments.size();
  const bool any_self_test = settings_self_test || mock_self_test || tray_self_test ||
      cli_start_failure_self_test ||
      layout_self_test || telemetry_self_test || cli_self_test || cli_cuda_mode_self_test ||
      cli_orphan_self_test ||
      cli_repeat_self_test || cli_exit_self_test ||
      cli_reconnect_self_test || cpu_cli_loopback_self_test || cuda_handshake_self_test;
  MainWindow window(settings_self_test || (!any_self_test), !any_self_test);
  if (cli_start_failure_self_test) {
    window.show();
    const bool passed = window.run_cli_start_failure_self_test();
    window.close();
    return passed ? 0 : 1;
  }
  if (settings_self_test) {
    const bool passed = run_settings_persistence_self_test(window);
    if (!passed) std::fprintf(stderr, "settings persistence self-test failed\n");
    return passed ? 0 : 1;
  }
  if (mock_self_test) {
    window.set_mock_tick_interval_for_test(80);
    window.show();
    const bool passed = window.run_mock_self_test(force_traditional_chinese);
    window.close();
    return passed ? 0 : 1;
  }
  if (tray_self_test) {
    window.show();
    const bool passed = window.run_tray_self_test(force_traditional_chinese);
    window.close();
    if (!passed) std::fprintf(stderr, "tray self-test failed\n");
    return passed ? 0 : 1;
  }
  if (layout_self_test) {
    window.show();
    const bool passed = window.run_layout_self_test(force_traditional_chinese);
    if (!passed) std::fprintf(stderr, "responsive layout self-test failed\n");
    window.close();
    return passed ? 0 : 1;
  }
  if (telemetry_self_test) {
    const bool passed = window.run_gpu_telemetry_self_test();
    if (!passed) std::fprintf(stderr, "NVIDIA telemetry parser self-test failed\n");
    return passed ? 0 : 1;
  }
  if (cli_exit_self_test) {
    window.show();
    const bool passed = window.run_cli_exit_self_test(arguments.at(cli_exit_test_index + 1));
    if (!passed) std::fprintf(stderr, "CLI exit self-test failed\n");
    return passed ? 0 : 1;
  }
  if (cli_orphan_self_test) {
    if (!window.start_cli_orphan_self_test(arguments.at(cli_orphan_test_index + 1),
                                           arguments.at(cli_orphan_test_index + 2))) {
      std::fprintf(stderr, "CLI orphan self-test failed to start\n");
      return 1;
    }
    return app.exec();
  }
  if (cli_repeat_self_test) {
    window.show();
    const bool passed = window.run_cli_repeated_session_self_test(
        arguments.at(cli_repeat_test_index + 1));
    if (!passed) std::fprintf(stderr, "CLI repeated-session self-test failed\n");
    window.close();
    return passed ? 0 : 1;
  }
  if (cli_reconnect_self_test) {
    window.show();
    const bool passed = window.run_cli_reconnect_self_test(
        arguments.at(cli_reconnect_test_index + 1), force_traditional_chinese,
        cli_search_failure_self_test);
    if (!passed) std::fprintf(stderr, "CLI reconnect self-test failed\n");
    return passed ? 0 : 1;
  }
  if (cli_self_test) {
    window.show();
    const bool passed = window.run_cli_self_test(arguments.at(cli_test_index + 1));
    window.close();
    return passed ? 0 : 1;
  }
  if (cli_cuda_mode_self_test) {
    window.show();
    const bool passed = window.run_cli_cuda_persistent_mode_self_test(
        arguments.at(cli_cuda_mode_test_index + 1));
    window.close();
    return passed ? 0 : 1;
  }
  if (cpu_cli_loopback_self_test) {
    window.show();
    const bool passed = window.run_cli_share_loopback_self_test(
        arguments.at(cpu_cli_loopback_test_index + 1),
        arguments.at(cpu_cli_loopback_test_index + 2));
    window.close();
    return passed ? 0 : 1;
  }
  if (cuda_handshake_self_test) {
    window.show();
    const bool passed = window.run_cli_cuda_handshake_self_test(
        arguments.at(cuda_handshake_test_index + 1),
        arguments.at(cuda_handshake_test_index + 2),
        arguments.at(cuda_handshake_test_index + 3),
        arguments.at(cuda_handshake_test_index + 4));
    window.close();
    return passed ? 0 : 1;
  }

  window.show();
  return app.exec();
}
