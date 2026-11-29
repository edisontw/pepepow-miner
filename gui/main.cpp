#include <QApplication>
#include <QAction>
#include <QCheckBox>
#include <QComboBox>
#include <QCloseEvent>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QEventLoop>
#include <QFormLayout>
#include <QFileDialog>
#include <QFileInfo>
#include <QHash>
#include <QGroupBox>
#include <QHideEvent>
#include <QHBoxLayout>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMainWindow>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScrollArea>
#include <QSettings>
#include <QSpinBox>
#include <QShowEvent>
#include <QStyle>
#include <QSystemTrayIcon>
#include <QTimer>
#include <QTemporaryDir>
#include <QToolButton>
#include <QTranslator>
#include <QVBoxLayout>
#include <QWidget>
#include <QSignalBlocker>

#include "live_cli_backend.h"

#include <functional>
#include <cstdio>
#include <utility>

namespace {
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
        {QStringLiteral("MOCK BACKEND - simulation only; no mining and no network connection."), QStringLiteral("模擬後端：僅供模擬，不挖礦、不連線。")},
        {QStringLiteral("CLI BACKEND - Start launches the selected miner process; no mining starts automatically."), QStringLiteral("CLI 後端：按下開始才會執行所選礦工；不會自動挖礦。")},
        {QStringLiteral("Mining settings"), QStringLiteral("挖礦設定")},
        {QStringLiteral("Backend"), QStringLiteral("後端")},
        {QStringLiteral("Mock simulation"), QStringLiteral("模擬後端")},
        {QStringLiteral("Mode"), QStringLiteral("模式")},
        {QStringLiteral("Endpoint"), QStringLiteral("礦池端點")},
        {QStringLiteral("Payout address"), QStringLiteral("收款地址")},
        {QStringLiteral("Remember public payout address on this device"), QStringLiteral("在此裝置記住公開收款地址")},
        {QStringLiteral("Saved only in local user settings; excluded from logs and diagnostics."), QStringLiteral("僅儲存於本機使用者設定，不會寫入記錄或診斷資訊。")},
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
        {QStringLiteral(" ms"), QStringLiteral(" 毫秒")},
        {QStringLiteral(" s"), QStringLiteral(" 秒")},
        {QStringLiteral("Answered response limit"), QStringLiteral("已回應份額數上限")},
        {QStringLiteral("Runtime limit"), QStringLiteral("執行時間上限")},
        {QStringLiteral("CUDA batch size"), QStringLiteral("CUDA 批次大小")},
        {QStringLiteral("Language"), QStringLiteral("語言")},
        {QStringLiteral("Advanced CLI paths"), QStringLiteral("進階 CLI 路徑")},
        {QStringLiteral("CLI process paths"), QStringLiteral("CLI 程式路徑")},
        {QStringLiteral("CPU miner"), QStringLiteral("CPU 礦工")},
        {QStringLiteral("CUDA miner"), QStringLiteral("CUDA 礦工")},
        {QStringLiteral("CUDA engine"), QStringLiteral("CUDA 搜尋引擎")},
        {QStringLiteral("CPU recheck"), QStringLiteral("CPU 複核程式")},
        {QStringLiteral("Uptime"), QStringLiteral("執行時間")},
        {QStringLiteral("Selected device"), QStringLiteral("所選裝置")},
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
        {QStringLiteral("Enter a mock endpoint."), QStringLiteral("請輸入模擬端點。")},
        {QStringLiteral("Starting"), QStringLiteral("啟動中")},
        {QStringLiteral(" (simulated)"), QStringLiteral("（模擬）")},
        {QStringLiteral(" (CLI)"), QStringLiteral("（CLI）")},
        {QStringLiteral("Connected"), QStringLiteral("已連線")},
        {QStringLiteral("Authorized"), QStringLiteral("已授權")},
        {QStringLiteral("Stratum subscribe/authorize handshake failed%1"), QStringLiteral("Stratum 訂閱 / 授權交握失敗%1")},
        {QStringLiteral("Stratum handshake failed at %1%2"), QStringLiteral("Stratum 交握於 %1 階段失敗%2")},
        {QStringLiteral("Could not connect to the configured Stratum endpoint; check the endpoint and network.%1"), QStringLiteral("無法連線至設定的 Stratum 端點；請檢查端點及網路。%1")},
        {QStringLiteral("Connection failed (%1: %2)%3"), QStringLiteral("連線失敗（%1：%2）%3")},
        {QStringLiteral("Reconnecting in %1 ms (retry %2)%3"), QStringLiteral("將於 %1 毫秒後重試連線（第 %2 次）%3")},
        {QStringLiteral("Connection retry limit reached. %1"), QStringLiteral("已達連線重試上限。%1")},
        {QStringLiteral("Mining stopped after a protocol or search failure; review the event log.%1"),
         QStringLiteral("挖礦因通訊協定或搜尋錯誤停止；請查看事件記錄。%1")},
        {QStringLiteral("Searching job %1%2"), QStringLiteral("正在搜尋工作 %1%2")},
        {QStringLiteral("New job received%1"), QStringLiteral("已收到新工作%1")},
        {QStringLiteral("%1 H/s%2"), QStringLiteral("%1 H/s%2")},
        {QStringLiteral("Stopped (mock simulation)"), QStringLiteral("已停止（模擬）")},
        {QStringLiteral("A miner process is already running."), QStringLiteral("礦工程序已在執行。")},
        {QStringLiteral("Waiting for cooperative miner stop before closing."), QStringLiteral("等待礦工合作式停止後再關閉。")},
        {QStringLiteral("Starting configured miner process…"), QStringLiteral("正在啟動設定的礦工程序…")},
        {QStringLiteral("Miner CLI process running"), QStringLiteral("礦工 CLI 程序執行中")},
        {QStringLiteral("Stopped (exit %1)"), QStringLiteral("已停止（結束碼 %1）")},
        {QStringLiteral("Miner process stopped after an error (exit %1)"), QStringLiteral("礦工程序發生錯誤後停止（結束碼 %1）")},
        {QStringLiteral("Miner process failed to start: %1"), QStringLiteral("礦工程序無法啟動：%1")},
        {QStringLiteral("Miner process failed to start: %1. Check that bundled runtime DLLs are present and the Microsoft Visual C++ runtime is installed."), QStringLiteral("礦工程序無法啟動：%1。請確認封裝的執行階段 DLL 存在，且已安裝 Microsoft Visual C++ Runtime。")},
        {QStringLiteral("Cannot create a private stop-file directory."), QStringLiteral("無法建立私有停止檔目錄。")},
        {QStringLiteral("Select an existing miner executable for this device."), QStringLiteral("請為此裝置選擇現有的礦工執行檔。")},
        {QStringLiteral("Select an existing miner executable for this device or keep it in the Alpha bundle's bin folder."), QStringLiteral("請為此裝置選擇現有的礦工執行檔，或將它放在 Alpha 封裝的 bin 資料夾。")},
        {QStringLiteral("CUDA engine executable was not found. Keep it beside the Desktop Alpha app or choose it with Browse."), QStringLiteral("找不到 CUDA 搜尋引擎。請將它放在 Desktop Alpha 程式旁，或使用「瀏覽」選取。")},
        {QStringLiteral("CPU recheck executable was not found. Keep it beside the Desktop Alpha app or choose it with Browse."), QStringLiteral("找不到 CPU 複核程式。請將它放在 Desktop Alpha 程式旁，或使用「瀏覽」選取。")},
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

class MainWindow final : public QMainWindow {
 public:
  explicit MainWindow(bool persist_settings = true, QWidget* parent = nullptr)
      : QMainWindow(parent), persist_settings_(persist_settings),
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
    resize(820, 720);
    build_ui();
    build_tray();
    if (persist_settings_) restore_settings();
  }

  void set_mock_tick_interval_for_test(int milliseconds) {
    backend_.set_tick_interval_for_test(milliseconds);
  }

  bool run_mock_self_test(bool expect_traditional_chinese = false) {
    auto* start = findChild<QPushButton*>(QStringLiteral("startButton"));
    auto* stop = findChild<QPushButton*>(QStringLiteral("stopButton"));
    auto* log = findChild<QPlainTextEdit*>(QStringLiteral("eventLog"));
    auto* payout = findChild<QLineEdit*>(QStringLiteral("payoutAddressInput"));
    auto* status_box = findChild<QGroupBox*>(QStringLiteral("statusBox"));
    auto* paths_toggle = findChild<QToolButton*>(QStringLiteral("advancedCliPathsToggle"));
    auto* paths_box = findChild<QGroupBox*>(QStringLiteral("cliPathsBox"));
    if (!start || !stop || !log || !payout || !status_box || !paths_toggle || !paths_box) {
      std::fprintf(stderr, "mock self-test: required UI object missing\n");
      return false;
    }
    const bool cli_paths_hidden_in_mock = paths_toggle->isHidden() && paths_box->isHidden();

    payout->setText(QStringLiteral("synthetic-public-address"));
    QEventLoop loop;
    bool second_start_scheduled = false;
    bool user_stop_scheduled = false;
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
        QTimer::singleShot(50, stop, &QPushButton::click);
      }
    });
    QTimer::singleShot(0, start, &QPushButton::click);
    QTimer::singleShot(4000, &loop, &QEventLoop::quit);
    poll.start();
    loop.exec();
    poll.stop();

    const QString events = log->toPlainText();
    const bool passed = cli_paths_hidden_in_mock &&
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
    if (!passed) std::fprintf(stderr, "mock self-test event log: %s\n", events.toUtf8().constData());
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
    if (!start || !stop || !log || !payout || !extranonce2 || !paths_toggle ||
        !paths_box || !tray_stop ||
        !QFileInfo(fake_executable).isFile()) {
      std::fprintf(stderr, "CLI self-test: required UI object or fixture missing\n");
      return false;
    }
    backend_selector_->setCurrentIndex(backend_selector_->findData(QStringLiteral("cli")));
    const bool paths_start_collapsed = !paths_toggle->isChecked() && paths_box->isHidden();
    paths_toggle->click();
    const bool paths_expand_on_demand = paths_toggle->isChecked() && !paths_box->isHidden();
    paths_toggle->click();
    const bool paths_collapse_on_demand = !paths_toggle->isChecked() && paths_box->isHidden();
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
      if (current_hashrate && current_hashrate->text().contains(QStringLiteral("12.50")))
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
    QTimer::singleShot(0, start, &QPushButton::click);
    QTimer::singleShot(5000, &loop, &QEventLoop::quit);
    poll.start();
    loop.exec();
    poll.stop();

    const QString events = log->toPlainText();
    const auto* status = findChild<QLabel*>(QStringLiteral("statusValue"));
    const auto* accepted = findChild<QLabel*>(QStringLiteral("acceptedValue"));
    const auto* rejected = findChild<QLabel*>(QStringLiteral("rejectedValue"));
    const auto* hashrate = findChild<QLabel*>(QStringLiteral("hashrateValue"));
    const bool passed = paths_start_collapsed && paths_expand_on_demand &&
           paths_collapse_on_demand && invalid_extranonce_rejected && stop_scheduled &&
           start->isEnabled() &&
           backend_selector_->isEnabled() &&
           events.contains(QStringLiteral("\"event\":\"connected\"")) &&
           events.contains(QStringLiteral("\"event\":\"authorized\"")) &&
           events.contains(QStringLiteral("\"event\":\"search_started\"")) &&
           events.contains(QStringLiteral("\"event\":\"share_accepted\"")) &&
           events.contains(QStringLiteral("\"event\":\"share_rejected\"")) &&
           events.contains(QStringLiteral("\"event\":\"summary\"")) &&
           events.contains(QStringLiteral("\"stop_reason\":\"stop_file\"")) &&
           events.contains(QStringLiteral("[redacted]")) &&
           !events.contains(QStringLiteral("synthetic-public-address")) &&
           status && status->text().contains(QStringLiteral("130")) &&
           accepted && accepted->text() == QStringLiteral("2") &&
           rejected && rejected->text() == QStringLiteral("1") &&
           saw_hashrate;
    if (!passed)
      std::fprintf(stderr, "CLI self-test state: stop=%d start=%d selector=%d accepted=%s rejected=%s hashrate=%s\nCLI self-test status: %s\nCLI self-test events: %s\n",
                   stop_scheduled, start->isEnabled(), backend_selector_->isEnabled(),
                   accepted ? accepted->text().toUtf8().constData() : "missing",
                   rejected ? rejected->text().toUtf8().constData() : "missing",
                   hashrate ? hashrate->text().toUtf8().constData() : "missing",
                   status ? status->text().toUtf8().constData() : "missing",
                   events.toUtf8().constData());
    return passed;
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
        ? QStringLiteral("已達連線重試上限。")
        : QStringLiteral("Connection retry limit reached.");
    const auto expected_search_failure_status = expect_traditional_chinese
        ? QStringLiteral("挖礦因通訊協定或搜尋錯誤停止；請查看事件記錄。")
        : QStringLiteral("Mining stopped after a protocol or search failure; review the event log.");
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
    endpoint_->setText(endpoint);
    payout->setText(QStringLiteral("synthetic-public-address"));
    cpu_executable_->setText(miner_executable);
    mode_->setCurrentIndex(mode_->findData(QStringLiteral("POOL")));
    device_->setCurrentIndex(device_->findData(QStringLiteral("cpu")));
    threads_->setValue(1);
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
           !events.contains(QStringLiteral("synthetic-public-address")) &&
           accepted->text() == QStringLiteral("1") &&
           status && status->text().contains(QStringLiteral("130"));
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
    mode_->setCurrentIndex(mode_->findData(QStringLiteral("POOL")));
    endpoint_->setText(endpoint);
    payout->setText(QStringLiteral("synthetic-public-address"));
    cuda_executable_->setText(miner_executable);
    cuda_engine_->setText(cuda_engine);
    cpu_oracle_->setText(cpu_oracle);
    device_->setCurrentIndex(device_->findData(QStringLiteral("cuda")));
    threads_->setValue(1);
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
        status && status->text().contains(QStringLiteral("0")) &&
        accepted && accepted->text() == QStringLiteral("1");
    if (!passed)
      std::fprintf(stderr, "CUDA CLI handshake self-test status: %s\nCUDA CLI events: %s\n",
                   status ? status->text().toUtf8().constData() : "missing",
                   events.toUtf8().constData());
    return passed;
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

 private:
  void build_ui() {
    auto* root = new QWidget(this);
    auto* layout = new QVBoxLayout(root);
    auto* settings_content = new QWidget(root);
    auto* settings_layout = new QVBoxLayout(settings_content);

    auto* banner = new QLabel(tr(simulation_banner), root);
    banner->setObjectName(QStringLiteral("simulationBanner"));
    banner->setWordWrap(true);
    banner->setStyleSheet(QStringLiteral(
        "QLabel { background: #fff4cc; color: #5b4300; padding: 10px; font-weight: bold; }"));
    layout->addWidget(banner);

    auto* settings_box = new QGroupBox(tr("Mining settings"), settings_content);
    auto* form = new QFormLayout(settings_box);
    backend_selector_ = new QComboBox(settings_box);
    backend_selector_->addItem(tr("Mock simulation"), QStringLiteral("mock"));
    backend_selector_->addItem(tr("Miner CLI"), QStringLiteral("cli"));
    backend_selector_->setObjectName(QStringLiteral("backendInput"));
    language_selector_ = new QComboBox(settings_box);
    language_selector_->addItem(QStringLiteral("English"), QStringLiteral("en"));
    language_selector_->addItem(QStringLiteral("繁體中文"), QStringLiteral("zh-TW"));
    language_selector_->setObjectName(QStringLiteral("languageInput"));
    mode_ = new QComboBox(settings_box);
    mode_->addItem(QStringLiteral("POOL"), QStringLiteral("POOL"));
    mode_->addItem(QStringLiteral("SOLO"), QStringLiteral("SOLO"));
    mode_->setObjectName(QStringLiteral("modeInput"));
    endpoint_ = new QLineEdit(QStringLiteral("mock://pool"), settings_box);
    endpoint_->setObjectName(QStringLiteral("endpointInput"));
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
    max_runtime_ = new QSpinBox(settings_box);
    max_runtime_->setRange(10, 1800);
    max_runtime_->setValue(600);
    max_runtime_->setSuffix(tr(" s"));
    max_runtime_->setObjectName(QStringLiteral("maxRuntimeInput"));
    cuda_batch_size_ = new QSpinBox(settings_box);
    cuda_batch_size_->setRange(1, 256);
    cuda_batch_size_->setValue(128);
    cuda_batch_size_->setObjectName(QStringLiteral("cudaBatchSizeInput"));
    form->addRow(tr("Backend"), backend_selector_);
    form->addRow(tr("Language"), language_selector_);
    form->addRow(tr("Mode"), mode_);
    form->addRow(tr("Endpoint"), endpoint_);
    form->addRow(tr("Payout address"), payout_);
    form->addRow(QString(), remember_payout_);
    auto* extranonce_note = new QLabel(
        tr("Must match the byte width advertised by the pool."), settings_box);
    form->addRow(tr("Initial extranonce2 (hex)"), extranonce2_);
    form->addRow(QString(), extranonce_note);
    form->addRow(tr("Device"), device_);
    form->addRow(tr("CPU threads"), threads_);
    form->addRow(tr("Minimum submit interval"), submit_interval_);
    form->addRow(tr("Answered response limit"), response_goal_);
    form->addRow(tr("Runtime limit"), max_runtime_);
    form->addRow(tr("CUDA batch size"), cuda_batch_size_);
    settings_layout->addWidget(settings_box);

    advanced_paths_toggle_ = new QToolButton(settings_content);
    advanced_paths_toggle_->setObjectName(QStringLiteral("advancedCliPathsToggle"));
    advanced_paths_toggle_->setText(tr("Advanced CLI paths"));
    advanced_paths_toggle_->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    advanced_paths_toggle_->setArrowType(Qt::RightArrow);
    advanced_paths_toggle_->setCheckable(true);
    advanced_paths_toggle_->setChecked(false);
    settings_layout->addWidget(advanced_paths_toggle_);

    cli_paths_box_ = new QGroupBox(tr("CLI process paths"), settings_content);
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
    settings_layout->addWidget(cli_paths_box_);
    settings_content->setLayout(settings_layout);
    auto* settings_scroll = new QScrollArea(root);
    settings_scroll->setWidgetResizable(true);
    settings_scroll->setMaximumHeight(400);
    settings_scroll->setWidget(settings_content);
    layout->addWidget(settings_scroll);

    auto* buttons = new QHBoxLayout();
    start_ = new QPushButton(tr("Start mock session"), root);
    start_->setObjectName(QStringLiteral("startButton"));
    stop_ = new QPushButton(tr("Stop"), root);
    stop_->setObjectName(QStringLiteral("stopButton"));
    stop_->setEnabled(false);
    buttons->addWidget(start_);
    buttons->addWidget(stop_);
    layout->addLayout(buttons);

    status_box_ = new QGroupBox(tr("Session status (simulated)"), root);
    status_box_->setObjectName(QStringLiteral("statusBox"));
    auto* status_form = new QFormLayout(status_box_);
    status_ = new QLabel(tr("Ready — no process started"), status_box_);
    status_->setObjectName(QStringLiteral("statusValue"));
    hashrate_ = new QLabel(tr("N/A (mock backend)"), status_box_);
    hashrate_->setObjectName(QStringLiteral("hashrateValue"));
    device_status_ = new QLabel(QStringLiteral("CPU"), status_box_);
    device_status_->setObjectName(QStringLiteral("selectedDeviceValue"));
    uptime_ = new QLabel(QStringLiteral("00:00:00"), status_box_);
    uptime_->setObjectName(QStringLiteral("uptimeValue"));
    accepted_ = new QLabel(QStringLiteral("0"), status_box_);
    accepted_->setObjectName(QStringLiteral("acceptedValue"));
    rejected_ = new QLabel(QStringLiteral("0"), status_box_);
    rejected_->setObjectName(QStringLiteral("rejectedValue"));
    status_form->addRow(tr("Connection / job"), status_);
    status_form->addRow(tr("Selected device"), device_status_);
    status_form->addRow(tr("Hashrate"), hashrate_);
    status_form->addRow(tr("Uptime"), uptime_);
    status_form->addRow(tr("Accepted"), accepted_);
    status_form->addRow(tr("Rejected"), rejected_);
    layout->addWidget(status_box_);

    log_ = new QPlainTextEdit(root);
    log_->setObjectName(QStringLiteral("eventLog"));
    log_->setReadOnly(true);
    log_->setMaximumBlockCount(1000);
    log_->setPlaceholderText(tr("Sanitized JSONL events appear here."));
    layout->addWidget(log_, 1);

    setCentralWidget(root);
    connect(start_, &QPushButton::clicked, this, [this] { start_session(); });
    connect(stop_, &QPushButton::clicked, this, [this] { request_active_stop(); });
    connect(backend_selector_, &QComboBox::currentIndexChanged, this,
            [this](int) { update_backend_ui(); });
    connect(advanced_paths_toggle_, &QToolButton::toggled, this, [this](bool expanded) {
      advanced_paths_toggle_->setArrowType(expanded ? Qt::DownArrow : Qt::RightArrow);
      update_backend_ui();
    });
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
            [this](int) { update_selected_device_status(); });
    uptime_timer_.setInterval(1000);
    connect(&uptime_timer_, &QTimer::timeout, this, [this] { update_uptime_display(); });
    uptime_timer_.start();
    update_selected_device_status();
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
    update_uptime_display();
    start_->setEnabled(!active);
    stop_->setEnabled(active);
    backend_selector_->setEnabled(!active);
    if (tray_stop_action_) tray_stop_action_->setEnabled(active);
    if (tray_icon_)
      tray_icon_->setToolTip(!active ? tr("PEPEPOW Miner Desktop Alpha")
          : backend_selector_->currentData().toString() == QStringLiteral("mock")
              ? tr("Mock simulation continues while hidden.")
              : tr("Mining remains active while hidden. Use Stop mining to end it."));
  }

  void update_selected_device_status() {
    if (!device_status_) return;
    device_status_->setText(device_->currentData().toString() == QStringLiteral("cuda")
        ? tr("NVIDIA CUDA") : tr("CPU"));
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
    if (mock && endpoint_->text().trimmed().isEmpty())
      endpoint_->setText(QStringLiteral("mock://pool"));
    if (!mock && endpoint_->text().startsWith(QStringLiteral("mock://")))
      endpoint_->clear();
    if (mock) hashrate_->setText(tr("N/A (mock backend)"));
    update_selected_device_status();
  }

  void start_session() {
    accepted_->setText(QStringLiteral("0"));
    rejected_->setText(QStringLiteral("0"));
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
    settings.threads = threads_->value();
    settings.response_goal = response_goal_->value();
    settings.max_runtime_seconds = max_runtime_->value();
    settings.submit_interval_ms = submit_interval_->value();
    settings.cuda_batch_size = cuda_batch_size_->value();
    if (!cli_backend_.start(settings)) return;
    active_cli_session_ = true;
    set_session_active(true);
    status_->setText(tr("Starting configured miner process…"));
  }

  void handle_event(const QJsonObject& event) {
    log_->appendPlainText(QString::fromUtf8(
        QJsonDocument(event).toJson(QJsonDocument::Compact)));
    const auto name = event[QStringLiteral("event")].toString();
    const auto simulated = event[QStringLiteral("simulated")].toBool();
    const auto suffix = simulated ? tr(" (simulated)") : tr(" (CLI)");
    if (name == QStringLiteral("run_started")) {
      status_->setText(tr("Starting") + suffix);
    } else if (name == QStringLiteral("connected")) {
      cli_terminal_status_.clear();
      last_cli_failure_status_.clear();
      status_->setText(tr("Connected") + suffix);
    } else if (name == QStringLiteral("authorized")) {
      status_->setText(tr("Authorized") + suffix);
    } else if (name == QStringLiteral("handshake_failed")) {
      const auto stage = event.value(QStringLiteral("stage")).toString();
      status_->setText(stage.isEmpty()
          ? tr("Stratum subscribe/authorize handshake failed%1").arg(suffix)
          : tr("Stratum handshake failed at %1%2").arg(stage, suffix));
      last_cli_failure_status_ = status_->text();
    } else if (name == QStringLiteral("connect_failed")) {
      const auto stage = event.value(QStringLiteral("stage")).toString();
      const auto reason = event.value(QStringLiteral("reason")).toString();
      status_->setText(stage.isEmpty() || reason.isEmpty()
          ? tr("Could not connect to the configured Stratum endpoint; check the endpoint and network.%1")
                .arg(suffix)
          : tr("Connection failed (%1: %2)%3").arg(stage, reason, suffix));
      last_cli_failure_status_ = status_->text();
    } else if (name == QStringLiteral("retry_wait")) {
      ++cli_retry_count_;
      status_->setText(tr("Reconnecting in %1 ms (retry %2)%3")
          .arg(event.value(QStringLiteral("backoff_ms")).toInt())
          .arg(cli_retry_count_).arg(suffix));
    } else if (name == QStringLiteral("search_started")) {
      status_->setText(tr("Searching job %1%2")
                           .arg(event.value(QStringLiteral("job_id")).toString(), suffix));
    } else if (name == QStringLiteral("work_received")) {
      status_->setText(tr("New job received%1").arg(suffix));
    } else if (name == QStringLiteral("search_metrics")) {
      const auto rate = event.value(QStringLiteral("local_hashrate")).toDouble();
      hashrate_->setText(tr("%1 H/s%2").arg(rate, 0, 'f', 2).arg(suffix));
    } else if (name == QStringLiteral("share_accepted")) {
      accepted_->setText(QString::number(
          accepted_->text().toInt() + event.value(QStringLiteral("count")).toInt(1)));
    } else if (name == QStringLiteral("share_rejected")) {
      rejected_->setText(QString::number(
          rejected_->text().toInt() + event.value(QStringLiteral("count")).toInt(1)));
    } else if (name == QStringLiteral("summary")) {
      if (active_cli_session_) {
        const auto stop_reason = event.value(QStringLiteral("stop_reason")).toString();
        if (stop_reason == QStringLiteral("connect_failed") ||
            stop_reason == QStringLiteral("transport_or_protocol")) {
          cli_terminal_status_ = last_cli_failure_status_.isEmpty()
              ? tr("Mining stopped after a protocol or search failure; review the event log.%1")
                    .arg(suffix)
              : tr("Connection retry limit reached. %1")
                    .arg(last_cli_failure_status_);
        }
      } else {
        status_->setText(tr("Stopped (mock simulation)"));
        set_session_active(false);
      }
    }
  }

  void log_diagnostic(const QString& message) {
    QJsonObject event{{QStringLiteral("event"), QStringLiteral("diagnostic")},
                      {QStringLiteral("backend"), QStringLiteral("gui")},
                      {QStringLiteral("message"), message}};
    log_->appendPlainText(QString::fromUtf8(
        QJsonDocument(event).toJson(QJsonDocument::Compact)));
    status_->setText(message);
  }

  void on_cli_started() {
    status_->setText(tr("Miner CLI process running"));
  }

  void on_cli_finished(int exit_code, QProcess::ExitStatus exit_status) {
    active_cli_session_ = false;
    set_session_active(false);
    if (!cli_terminal_status_.isEmpty()) {
      status_->setText(cli_terminal_status_);
    } else {
      status_->setText(exit_status == QProcess::NormalExit
                           ? tr("Stopped (exit %1)").arg(exit_code)
                           : tr("Miner process stopped after an error (exit %1)")
                                 .arg(exit_code));
    }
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
    const auto backend = settings.value(QStringLiteral("backend"), QStringLiteral("mock")).toString();
    backend_selector_->setCurrentIndex(backend_selector_->findData(backend));
    const auto mode = settings.value(QStringLiteral("mode"), QStringLiteral("POOL")).toString();
    mode_->setCurrentIndex(mode_->findData(mode));
    endpoint_->setText(settings.value(QStringLiteral("endpoint"),
                                      QStringLiteral("mock://pool")).toString());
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
    submit_interval_->setValue(settings.value(QStringLiteral("submitIntervalMs"), 1000).toInt());
    response_goal_->setValue(settings.value(QStringLiteral("responseGoal"), 10).toInt());
    max_runtime_->setValue(settings.value(QStringLiteral("maxRuntime"), 600).toInt());
    cuda_batch_size_->setValue(settings.value(QStringLiteral("cudaBatchSize"), 128).toInt());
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
    update_backend_ui();
  }

  void save_settings() {
    QSettings settings(application_settings_format(), QSettings::UserScope,
                       QStringLiteral("PEPEPOW"), QStringLiteral("DesktopAlphaMock"));
    settings.setValue(QStringLiteral("backend"), backend_selector_->currentData());
    settings.setValue(QStringLiteral("language"), language_selector_->currentData());
    settings.setValue(QStringLiteral("mode"), mode_->currentData());
    settings.setValue(QStringLiteral("endpoint"), endpoint_->text());
    settings.setValue(QStringLiteral("rememberPayoutAddress"), remember_payout_->isChecked());
    if (remember_payout_->isChecked())
      settings.setValue(QStringLiteral("payoutAddress"), payout_->text());
    else
      settings.remove(QStringLiteral("payoutAddress"));
    settings.setValue(QStringLiteral("extranonce2"), extranonce2_->text());
    settings.setValue(QStringLiteral("device"), device_->currentData());
    settings.setValue(QStringLiteral("threads"), threads_->value());
    settings.setValue(QStringLiteral("submitIntervalMs"), submit_interval_->value());
    settings.setValue(QStringLiteral("responseGoal"), response_goal_->value());
    settings.setValue(QStringLiteral("maxRuntime"), max_runtime_->value());
    settings.setValue(QStringLiteral("cudaBatchSize"), cuda_batch_size_->value());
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

  QComboBox* backend_selector_ = nullptr;
  QComboBox* language_selector_ = nullptr;
  QComboBox* mode_ = nullptr;
  QLineEdit* endpoint_ = nullptr;
  QLineEdit* payout_ = nullptr;
  QLineEdit* extranonce2_ = nullptr;
  QComboBox* device_ = nullptr;
  QSpinBox* threads_ = nullptr;
  QSpinBox* submit_interval_ = nullptr;
  QSpinBox* response_goal_ = nullptr;
  QSpinBox* max_runtime_ = nullptr;
  QSpinBox* cuda_batch_size_ = nullptr;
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
  QLabel* status_ = nullptr;
  QLabel* hashrate_ = nullptr;
  QLabel* device_status_ = nullptr;
  QLabel* uptime_ = nullptr;
  QLabel* accepted_ = nullptr;
  QLabel* rejected_ = nullptr;
  QPlainTextEdit* log_ = nullptr;
  QCheckBox* remember_payout_ = nullptr;
  QTimer uptime_timer_;
  QElapsedTimer session_clock_;
  qint64 last_session_elapsed_ms_ = 0;
  bool session_active_ = false;
  bool persist_settings_ = true;
  MockMinerBackend backend_;
  LiveCliBackend cli_backend_;
  bool active_cli_session_ = false;
  bool close_after_cli_ = false;
  QString last_cli_failure_status_;
  QString cli_terminal_status_;
  int cli_retry_count_ = 0;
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
  auto* endpoint = first_window.findChild<QLineEdit*>(QStringLiteral("endpointInput"));
  auto* payout = first_window.findChild<QLineEdit*>(QStringLiteral("payoutAddressInput"));
  auto* remember_payout = first_window.findChild<QCheckBox*>(QStringLiteral("rememberPayoutAddressInput"));
  auto* extranonce2 = first_window.findChild<QLineEdit*>(QStringLiteral("extranonce2Input"));
  auto* device = first_window.findChild<QComboBox*>(QStringLiteral("deviceInput"));
  auto* threads = first_window.findChild<QSpinBox*>(QStringLiteral("threadsInput"));
  auto* submit_interval = first_window.findChild<QSpinBox*>(QStringLiteral("submitIntervalInput"));
  auto* response_goal = first_window.findChild<QSpinBox*>(QStringLiteral("responseGoalInput"));
  auto* max_runtime = first_window.findChild<QSpinBox*>(QStringLiteral("maxRuntimeInput"));
  auto* cuda_batch = first_window.findChild<QSpinBox*>(QStringLiteral("cudaBatchSizeInput"));
  auto* cpu_executable = first_window.findChild<QLineEdit*>(QStringLiteral("cpuExecutableInput"));
  auto* cuda_executable = first_window.findChild<QLineEdit*>(QStringLiteral("cudaExecutableInput"));
  auto* cuda_engine = first_window.findChild<QLineEdit*>(QStringLiteral("cudaEngineInput"));
  auto* cpu_oracle = first_window.findChild<QLineEdit*>(QStringLiteral("cpuOracleInput"));
  auto* start = first_window.findChild<QPushButton*>(QStringLiteral("startButton"));
  auto* stop = first_window.findChild<QPushButton*>(QStringLiteral("stopButton"));
  if (!backend || !mode || !endpoint || !payout || !extranonce2 || !device ||
      !threads || !submit_interval || !response_goal || !max_runtime ||
      !cuda_batch || !cpu_executable || !cuda_executable || !cuda_engine ||
      !cpu_oracle || !start || !stop || !remember_payout ||
      !payout->text().isEmpty() || remember_payout->isChecked()) {
    std::fprintf(stderr, "settings self-test: initial controls or legacy login cleanup failed\n");
    return false;
  }

  backend->setCurrentIndex(backend->findData(QStringLiteral("cli")));
  mode->setCurrentIndex(mode->findData(QStringLiteral("SOLO")));
  endpoint->setText(QStringLiteral("stratum+tcp://127.0.0.1:39334"));
  payout->setText(QStringLiteral("synthetic-login-must-not-persist"));
  extranonce2->setText(QStringLiteral("a1b2c3d4"));
  device->setCurrentIndex(device->findData(QStringLiteral("cuda")));
  threads->setValue(3);
  submit_interval->setValue(2000);
  response_goal->setValue(4);
  max_runtime->setValue(75);
  cuda_batch->setValue(5);
  cpu_executable->setText(QStringLiteral("cpu-miner-test-path"));
  cuda_executable->setText(QStringLiteral("cuda-miner-test-path"));
  cuda_engine->setText(QStringLiteral("cuda-engine-test-path"));
  cpu_oracle->setText(QStringLiteral("cpu-oracle-test-path"));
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

  MainWindow restored_window(true);
  auto* restored_backend = restored_window.findChild<QComboBox*>(QStringLiteral("backendInput"));
  auto* restored_mode = restored_window.findChild<QComboBox*>(QStringLiteral("modeInput"));
  auto* restored_endpoint = restored_window.findChild<QLineEdit*>(QStringLiteral("endpointInput"));
  auto* restored_payout = restored_window.findChild<QLineEdit*>(QStringLiteral("payoutAddressInput"));
  auto* restored_remember_payout = restored_window.findChild<QCheckBox*>(QStringLiteral("rememberPayoutAddressInput"));
  auto* restored_extranonce2 = restored_window.findChild<QLineEdit*>(QStringLiteral("extranonce2Input"));
  auto* restored_device = restored_window.findChild<QComboBox*>(QStringLiteral("deviceInput"));
  auto* restored_threads = restored_window.findChild<QSpinBox*>(QStringLiteral("threadsInput"));
  auto* restored_submit_interval = restored_window.findChild<QSpinBox*>(QStringLiteral("submitIntervalInput"));
  auto* restored_response_goal = restored_window.findChild<QSpinBox*>(QStringLiteral("responseGoalInput"));
  auto* restored_max_runtime = restored_window.findChild<QSpinBox*>(QStringLiteral("maxRuntimeInput"));
  auto* restored_cuda_batch = restored_window.findChild<QSpinBox*>(QStringLiteral("cudaBatchSizeInput"));
  auto* restored_cpu_executable = restored_window.findChild<QLineEdit*>(QStringLiteral("cpuExecutableInput"));
  auto* restored_cuda_executable = restored_window.findChild<QLineEdit*>(QStringLiteral("cudaExecutableInput"));
  auto* restored_cuda_engine = restored_window.findChild<QLineEdit*>(QStringLiteral("cudaEngineInput"));
  auto* restored_cpu_oracle = restored_window.findChild<QLineEdit*>(QStringLiteral("cpuOracleInput"));
  auto* restored_start = restored_window.findChild<QPushButton*>(QStringLiteral("startButton"));
  auto* restored_stop = restored_window.findChild<QPushButton*>(QStringLiteral("stopButton"));
  const bool controls_restored =
      restored_backend && restored_backend->currentData().toString() == QStringLiteral("cli") &&
      restored_mode && restored_mode->currentData().toString() == QStringLiteral("SOLO") &&
      restored_endpoint && restored_endpoint->text() == QStringLiteral("stratum+tcp://127.0.0.1:39334") &&
      restored_payout && restored_payout->text().isEmpty() &&
      restored_remember_payout && !restored_remember_payout->isChecked() &&
      restored_extranonce2 && restored_extranonce2->text() == QStringLiteral("a1b2c3d4") &&
      restored_device && restored_device->currentData().toString() == QStringLiteral("cuda") &&
      restored_threads && restored_threads->value() == 3 &&
      restored_submit_interval && restored_submit_interval->value() == 2000 &&
      restored_response_goal && restored_response_goal->value() == 4 &&
      restored_max_runtime && restored_max_runtime->value() == 75 &&
      restored_cuda_batch && restored_cuda_batch->value() == 5 &&
      restored_cpu_executable && restored_cpu_executable->text() == QStringLiteral("cpu-miner-test-path") &&
      restored_cuda_executable && restored_cuda_executable->text() == QStringLiteral("cuda-miner-test-path") &&
      restored_cuda_engine && restored_cuda_engine->text() == QStringLiteral("cuda-engine-test-path") &&
      restored_cpu_oracle && restored_cpu_oracle->text() == QStringLiteral("cpu-oracle-test-path") &&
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
  MainWindow opted_in_window(true);
  auto* opted_in_payout = opted_in_window.findChild<QLineEdit*>(QStringLiteral("payoutAddressInput"));
  auto* opted_in_remember = opted_in_window.findChild<QCheckBox*>(QStringLiteral("rememberPayoutAddressInput"));
  const bool opt_in_restored = opted_in_payout && opted_in_remember &&
      opted_in_payout->text() == QStringLiteral("opt-in-public-address") &&
      opted_in_remember->isChecked();
  if (opted_in_remember) opted_in_remember->setChecked(false);
  stored.sync();
  const bool opt_out_removed = !stored.contains(QStringLiteral("payoutAddress"));
  opted_in_window.close();
  if (!relocated_components_resolve || !sensitive_value_absent || !controls_restored || !opt_in_persisted ||
      !opt_in_restored || !opt_out_removed) {
    std::fprintf(stderr,
                 "settings self-test: relocation=%d qsettings_status=%d address_key=%d legacy_value=%d controls_restored=%d opt_in_persisted=%d opt_in_restored=%d opt_out_removed=%d\n",
                 relocated_components_resolve,
                 static_cast<int>(stored.status()),
                 stored.contains(QStringLiteral("payoutAddress")),
                 login_value_persisted,
                 controls_restored, opt_in_persisted, opt_in_restored, opt_out_removed);
  }
  return relocated_components_resolve && sensitive_value_absent && controls_restored && opt_in_persisted &&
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
    legacy.sync();
  }
  const bool force_traditional_chinese = arguments.contains(QStringLiteral("--self-test-zh"));
  QSettings preferences(application_settings_format(), QSettings::UserScope,
                        QStringLiteral("PEPEPOW"), QStringLiteral("DesktopAlphaMock"));
  DesktopTranslator translator;
  translator.set_traditional_chinese(force_traditional_chinese ||
      preferences.value(QStringLiteral("language"), QStringLiteral("en")).toString() ==
      QStringLiteral("zh-TW"));
  app.installTranslator(&translator);
  const InstalledTranslatorGuard translator_guard(app, translator);

  const bool mock_self_test = app.arguments().contains(QStringLiteral("--self-test-mock"));
  const bool tray_self_test = app.arguments().contains(QStringLiteral("--self-test-tray"));
  const auto cli_test_index = arguments.indexOf(QStringLiteral("--self-test-cli"));
  const bool cli_self_test = cli_test_index >= 0 && cli_test_index + 1 < arguments.size();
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
  MainWindow window(settings_self_test || (!mock_self_test && !tray_self_test && !cli_self_test &&
                    !cli_exit_self_test && !cli_reconnect_self_test &&
                    !cpu_cli_loopback_self_test &&
                    !cuda_handshake_self_test));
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
  if (cli_exit_self_test) {
    window.show();
    const bool passed = window.run_cli_exit_self_test(arguments.at(cli_exit_test_index + 1));
    if (!passed) std::fprintf(stderr, "CLI exit self-test failed\n");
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
