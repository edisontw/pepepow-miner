#include <QApplication>
#include <QComboBox>
#include <QCloseEvent>
#include <QEventLoop>
#include <QFormLayout>
#include <QFileDialog>
#include <QFileInfo>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QMainWindow>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScrollArea>
#include <QSettings>
#include <QSpinBox>
#include <QTimer>
#include <QVBoxLayout>
#include <QWidget>

#include "live_cli_backend.h"

#include <functional>
#include <cstdio>
#include <utility>

namespace {
constexpr char simulation_banner[] =
    "MOCK BACKEND - simulation only; no mining and no network connection.";
constexpr char live_cli_banner[] =
    "CLI BACKEND - Start launches the selected miner process; no mining starts automatically.";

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
    setWindowTitle(QStringLiteral("PEPEPOW Miner - Desktop Alpha"));
    resize(820, 720);
    build_ui();
    if (persist_settings_) restore_settings();
  }

  void set_mock_tick_interval_for_test(int milliseconds) {
    backend_.set_tick_interval_for_test(milliseconds);
  }

  bool run_mock_self_test() {
    auto* start = findChild<QPushButton*>(QStringLiteral("startButton"));
    auto* stop = findChild<QPushButton*>(QStringLiteral("stopButton"));
    auto* log = findChild<QPlainTextEdit*>(QStringLiteral("eventLog"));
    auto* payout = findChild<QLineEdit*>(QStringLiteral("payoutAddressInput"));
    if (!start || !stop || !log || !payout) {
      std::fprintf(stderr, "mock self-test: required UI object missing\n");
      return false;
    }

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
    const bool passed = events.count(QStringLiteral("\"event\":\"run_started\"")) == 2 &&
           events.contains(QStringLiteral("\"event\":\"connected\"")) &&
           events.contains(QStringLiteral("\"event\":\"authorized\"")) &&
           events.contains(QStringLiteral("\"event\":\"search_started\"")) &&
           events.contains(QStringLiteral("\"event\":\"share_accepted\"")) &&
           events.contains(QStringLiteral("\"event\":\"share_rejected\"")) &&
           events.count(QStringLiteral("\"event\":\"summary\"")) == 2 &&
           events.contains(QStringLiteral("\"stop_reason\":\"user_stop\"")) &&
           !events.contains(QStringLiteral("synthetic-public-address"));
    if (!passed) std::fprintf(stderr, "mock self-test event log: %s\n", events.toUtf8().constData());
    return passed;
  }

  bool run_cli_self_test(const QString& fake_executable) {
    auto* start = findChild<QPushButton*>(QStringLiteral("startButton"));
    auto* stop = findChild<QPushButton*>(QStringLiteral("stopButton"));
    auto* log = findChild<QPlainTextEdit*>(QStringLiteral("eventLog"));
    auto* payout = findChild<QLineEdit*>(QStringLiteral("payoutAddressInput"));
    if (!start || !stop || !log || !payout || !QFileInfo(fake_executable).isFile()) {
      std::fprintf(stderr, "CLI self-test: required UI object or fixture missing\n");
      return false;
    }
    backend_selector_->setCurrentIndex(backend_selector_->findData(QStringLiteral("cli")));
    endpoint_->setText(QStringLiteral("stratum+tcp://127.0.0.1:39333"));
    payout->setText(QStringLiteral("synthetic-public-address"));
    cpu_executable_->setText(fake_executable);
    device_->setCurrentIndex(device_->findData(QStringLiteral("cpu")));
    threads_->setValue(2);

    QEventLoop loop;
    bool stop_scheduled = false;
    QTimer poll;
    poll.setInterval(5);
    QObject::connect(&poll, &QTimer::timeout, &loop, [&] {
      const auto events = log->toPlainText();
      if (!stop_scheduled && events.contains(QStringLiteral("\"event\":\"share_rejected\""))) {
        stop_scheduled = true;
        QTimer::singleShot(0, stop, &QPushButton::click);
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
    const bool passed = stop_scheduled && start->isEnabled() &&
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
           hashrate && hashrate->text().contains(QStringLiteral("12.50"));
    if (!passed)
      std::fprintf(stderr, "CLI self-test status: %s\nCLI self-test events: %s\n",
                   status ? status->text().toUtf8().constData() : "missing",
                   events.toUtf8().constData());
    return passed;
  }

  bool run_cli_handshake_self_test(const QString& miner_executable,
                                   const QString& endpoint) {
    auto* start = findChild<QPushButton*>(QStringLiteral("startButton"));
    auto* stop = findChild<QPushButton*>(QStringLiteral("stopButton"));
    auto* log = findChild<QPlainTextEdit*>(QStringLiteral("eventLog"));
    auto* payout = findChild<QLineEdit*>(QStringLiteral("payoutAddressInput"));
    if (!start || !stop || !log || !payout ||
        !QFileInfo(miner_executable).isFile() || endpoint.isEmpty()) {
      std::fprintf(stderr, "CLI handshake self-test: required input missing\n");
      return false;
    }
    backend_selector_->setCurrentIndex(backend_selector_->findData(QStringLiteral("cli")));
    endpoint_->setText(endpoint);
    payout->setText(QStringLiteral("synthetic-public-address"));
    cpu_executable_->setText(miner_executable);
    device_->setCurrentIndex(device_->findData(QStringLiteral("cpu")));

    QEventLoop loop;
    bool stop_scheduled = false;
    QTimer poll;
    poll.setInterval(5);
    QObject::connect(&poll, &QTimer::timeout, &loop, [&] {
      const auto events = log->toPlainText();
      if (!stop_scheduled && events.contains(QStringLiteral("\"event\":\"authorized\""))) {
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
           events.contains(QStringLiteral("\"event\":\"summary\"")) &&
           events.contains(QStringLiteral("\"stop_reason\":\"stop_file\"")) &&
           !events.contains(QStringLiteral("synthetic-public-address")) &&
           status && status->text().contains(QStringLiteral("130"));
    if (!passed)
      std::fprintf(stderr, "CLI handshake self-test status: %s\nCLI handshake events: %s\n",
                   status ? status->text().toUtf8().constData() : "missing",
                   events.toUtf8().constData());
    return passed;
  }

 protected:
  void closeEvent(QCloseEvent* event) override {
    if (cli_backend_.is_running()) {
      close_after_cli_ = true;
      cli_backend_.request_stop();
      status_->setText(QStringLiteral("Waiting for cooperative miner stop before closing."));
      event->ignore();
      return;
    }
    backend_.stop(QStringLiteral("window_closed"));
    if (persist_settings_) save_settings();
    QMainWindow::closeEvent(event);
  }

 private:
  void build_ui() {
    auto* root = new QWidget(this);
    auto* layout = new QVBoxLayout(root);
    auto* settings_content = new QWidget(root);
    auto* settings_layout = new QVBoxLayout(settings_content);

    auto* banner = new QLabel(QString::fromLatin1(simulation_banner), root);
    banner->setObjectName(QStringLiteral("simulationBanner"));
    banner->setWordWrap(true);
    banner->setStyleSheet(QStringLiteral(
        "QLabel { background: #fff4cc; color: #5b4300; padding: 10px; font-weight: bold; }"));
    layout->addWidget(banner);

    auto* settings_box = new QGroupBox(QStringLiteral("Mining settings"), settings_content);
    auto* form = new QFormLayout(settings_box);
    backend_selector_ = new QComboBox(settings_box);
    backend_selector_->addItem(QStringLiteral("Mock simulation"), QStringLiteral("mock"));
    backend_selector_->addItem(QStringLiteral("Miner CLI"), QStringLiteral("cli"));
    backend_selector_->setObjectName(QStringLiteral("backendInput"));
    mode_ = new QComboBox(settings_box);
    mode_->addItem(QStringLiteral("POOL"), QStringLiteral("POOL"));
    mode_->addItem(QStringLiteral("SOLO"), QStringLiteral("SOLO"));
    mode_->setObjectName(QStringLiteral("modeInput"));
    endpoint_ = new QLineEdit(QStringLiteral("mock://pool"), settings_box);
    endpoint_->setObjectName(QStringLiteral("endpointInput"));
    payout_ = new QLineEdit(settings_box);
    payout_->setObjectName(QStringLiteral("payoutAddressInput"));
    payout_->setPlaceholderText(QStringLiteral("Public payout address"));
    payout_->setEchoMode(QLineEdit::Normal);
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
    submit_interval_->setSuffix(QStringLiteral(" ms"));
    submit_interval_->setObjectName(QStringLiteral("submitIntervalInput"));
    response_goal_ = new QSpinBox(settings_box);
    response_goal_->setRange(1, 10000);
    response_goal_->setValue(10);
    response_goal_->setObjectName(QStringLiteral("responseGoalInput"));
    max_runtime_ = new QSpinBox(settings_box);
    max_runtime_->setRange(10, 1800);
    max_runtime_->setValue(600);
    max_runtime_->setSuffix(QStringLiteral(" s"));
    max_runtime_->setObjectName(QStringLiteral("maxRuntimeInput"));
    cuda_batch_size_ = new QSpinBox(settings_box);
    cuda_batch_size_->setRange(1, 256);
    cuda_batch_size_->setValue(128);
    cuda_batch_size_->setObjectName(QStringLiteral("cudaBatchSizeInput"));
    form->addRow(QStringLiteral("Backend"), backend_selector_);
    form->addRow(QStringLiteral("Mode"), mode_);
    form->addRow(QStringLiteral("Endpoint"), endpoint_);
    form->addRow(QStringLiteral("Payout address"), payout_);
    form->addRow(QStringLiteral("Device"), device_);
    form->addRow(QStringLiteral("CPU threads"), threads_);
    form->addRow(QStringLiteral("Minimum submit interval"), submit_interval_);
    form->addRow(QStringLiteral("Answered response limit"), response_goal_);
    form->addRow(QStringLiteral("Runtime limit"), max_runtime_);
    form->addRow(QStringLiteral("CUDA batch size"), cuda_batch_size_);
    settings_layout->addWidget(settings_box);

    cli_paths_box_ = new QGroupBox(QStringLiteral("CLI process paths"), settings_content);
    auto* paths_form = new QFormLayout(cli_paths_box_);
    paths_form->addRow(QStringLiteral("CPU miner"), make_path_row(
        cpu_executable_, QStringLiteral("cpuExecutableInput"),
        QStringLiteral("Select pepepow-live-cpu-miner"), QStringLiteral("Select CPU miner")));
    paths_form->addRow(QStringLiteral("CUDA miner"), make_path_row(
        cuda_executable_, QStringLiteral("cudaExecutableInput"),
        QStringLiteral("Select pepepow-live-miner"), QStringLiteral("Select CUDA miner")));
    paths_form->addRow(QStringLiteral("CUDA engine"), make_path_row(
        cuda_engine_, QStringLiteral("cudaEngineInput"),
        QStringLiteral("Select the CUDA search engine"), QStringLiteral("Select CUDA engine")));
    paths_form->addRow(QStringLiteral("CPU recheck"), make_path_row(
        cpu_oracle_, QStringLiteral("cpuOracleInput"),
        QStringLiteral("Select the pinned-Core CPU oracle"), QStringLiteral("Select CPU recheck executable")));
    auto* recheck_note = new QLabel(
        QStringLiteral("CUDA candidates are rechecked by the CLI with the pinned-Core CPU path."),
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
    start_ = new QPushButton(QStringLiteral("Start mock session"), root);
    start_->setObjectName(QStringLiteral("startButton"));
    stop_ = new QPushButton(QStringLiteral("Stop"), root);
    stop_->setObjectName(QStringLiteral("stopButton"));
    stop_->setEnabled(false);
    buttons->addWidget(start_);
    buttons->addWidget(stop_);
    layout->addLayout(buttons);

    status_box_ = new QGroupBox(QStringLiteral("Session status (simulated)"), root);
    auto* status_form = new QFormLayout(status_box_);
    status_ = new QLabel(QStringLiteral("Ready — no process started"), status_box_);
    status_->setObjectName(QStringLiteral("statusValue"));
    hashrate_ = new QLabel(QStringLiteral("N/A (mock backend)"), status_box_);
    hashrate_->setObjectName(QStringLiteral("hashrateValue"));
    accepted_ = new QLabel(QStringLiteral("0"), status_box_);
    accepted_->setObjectName(QStringLiteral("acceptedValue"));
    rejected_ = new QLabel(QStringLiteral("0"), status_box_);
    rejected_->setObjectName(QStringLiteral("rejectedValue"));
    status_form->addRow(QStringLiteral("Connection / job"), status_);
    status_form->addRow(QStringLiteral("Hashrate"), hashrate_);
    status_form->addRow(QStringLiteral("Accepted"), accepted_);
    status_form->addRow(QStringLiteral("Rejected"), rejected_);
    layout->addWidget(status_box_);

    log_ = new QPlainTextEdit(root);
    log_->setObjectName(QStringLiteral("eventLog"));
    log_->setReadOnly(true);
    log_->setMaximumBlockCount(1000);
    log_->setPlaceholderText(QStringLiteral("Sanitized JSONL events appear here."));
    layout->addWidget(log_, 1);

    setCentralWidget(root);
    connect(start_, &QPushButton::clicked, this, [this] { start_session(); });
    connect(stop_, &QPushButton::clicked, this, [this] {
      if (backend_selector_->currentData().toString() == QStringLiteral("mock"))
        backend_.stop(QStringLiteral("user_stop"));
      else
        cli_backend_.request_stop();
    });
    connect(backend_selector_, &QComboBox::currentIndexChanged, this,
            [this](int) { update_backend_ui(); });
    update_backend_ui();
  }

  QWidget* make_path_row(QLineEdit*& field, const QString& object_name,
                         const QString& placeholder, const QString& caption) {
    auto* row = new QWidget(this);
    auto* row_layout = new QHBoxLayout(row);
    row_layout->setContentsMargins(0, 0, 0, 0);
    field = new QLineEdit(row);
    field->setObjectName(object_name);
    field->setPlaceholderText(placeholder);
    auto* browse = new QPushButton(QStringLiteral("Browse…"), row);
    connect(browse, &QPushButton::clicked, this, [this, field, caption] {
      const auto path = QFileDialog::getOpenFileName(this, caption, field->text());
      if (!path.isEmpty()) field->setText(path);
    });
    row_layout->addWidget(field, 1);
    row_layout->addWidget(browse);
    return row;
  }

  void update_backend_ui() {
    const bool mock = backend_selector_->currentData().toString() == QStringLiteral("mock");
    auto* banner = findChild<QLabel*>(QStringLiteral("simulationBanner"));
    if (banner) banner->setText(QString::fromLatin1(mock ? simulation_banner : live_cli_banner));
    cli_paths_box_->setVisible(!mock);
    status_box_->setTitle(mock ? QStringLiteral("Session status (simulated)")
                               : QStringLiteral("Miner CLI status"));
    start_->setText(mock ? QStringLiteral("Start mock session") : QStringLiteral("Start mining"));
    device_->setItemText(1, mock ? QStringLiteral("NVIDIA CUDA (simulation)")
                                 : QStringLiteral("NVIDIA CUDA"));
    if (mock && endpoint_->text().trimmed().isEmpty())
      endpoint_->setText(QStringLiteral("mock://pool"));
    if (!mock && endpoint_->text().startsWith(QStringLiteral("mock://")))
      endpoint_->clear();
    if (mock) hashrate_->setText(QStringLiteral("N/A (mock backend)"));
  }

  void start_session() {
    accepted_->setText(QStringLiteral("0"));
    rejected_->setText(QStringLiteral("0"));
    if (backend_selector_->currentData().toString() == QStringLiteral("mock")) {
      if (endpoint_->text().trimmed().isEmpty()) {
        status_->setText(QStringLiteral("Enter a mock endpoint."));
        return;
      }
      start_->setEnabled(false);
      stop_->setEnabled(true);
      backend_.start(mode_->currentData().toString(), device_->currentData().toString(),
                     threads_->value(), submit_interval_->value());
      return;
    }

    LiveCliSettings settings;
    settings.endpoint = endpoint_->text().trimmed();
    settings.login = payout_->text().trimmed();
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
    start_->setEnabled(false);
    stop_->setEnabled(true);
    status_->setText(QStringLiteral("Starting configured miner process…"));
  }

  void handle_event(const QJsonObject& event) {
    log_->appendPlainText(QString::fromUtf8(
        QJsonDocument(event).toJson(QJsonDocument::Compact)));
    const auto name = event[QStringLiteral("event")].toString();
    const auto simulated = event[QStringLiteral("simulated")].toBool();
    const auto suffix = simulated ? QStringLiteral(" (simulated)") : QStringLiteral(" (CLI)");
    if (name == QStringLiteral("run_started")) {
      status_->setText(QStringLiteral("Starting") + suffix);
    } else if (name == QStringLiteral("connected")) {
      status_->setText(QStringLiteral("Connected") + suffix);
    } else if (name == QStringLiteral("authorized")) {
      status_->setText(QStringLiteral("Authorized") + suffix);
    } else if (name == QStringLiteral("handshake_failed")) {
      const auto stage = event.value(QStringLiteral("stage")).toString();
      status_->setText(stage.isEmpty()
          ? QStringLiteral("Stratum subscribe/authorize handshake failed%1").arg(suffix)
          : QStringLiteral("Stratum handshake failed at %1%2").arg(stage, suffix));
    } else if (name == QStringLiteral("connect_failed")) {
      const auto stage = event.value(QStringLiteral("stage")).toString();
      const auto reason = event.value(QStringLiteral("reason")).toString();
      status_->setText(stage.isEmpty() || reason.isEmpty()
          ? QStringLiteral("Could not connect to the configured Stratum endpoint; check the endpoint and network.%1")
                .arg(suffix)
          : QStringLiteral("Connection failed (%1: %2)%3").arg(stage, reason, suffix));
    } else if (name == QStringLiteral("search_started")) {
      status_->setText(QStringLiteral("Searching job %1%2")
                           .arg(event.value(QStringLiteral("job_id")).toString(), suffix));
    } else if (name == QStringLiteral("work_received")) {
      status_->setText(QStringLiteral("New job received%1").arg(suffix));
    } else if (name == QStringLiteral("search_metrics")) {
      const auto rate = event.value(QStringLiteral("local_hashrate")).toDouble();
      hashrate_->setText(QStringLiteral("%1 H/s%2").arg(rate, 0, 'f', 2).arg(suffix));
    } else if (name == QStringLiteral("share_accepted")) {
      accepted_->setText(QString::number(
          accepted_->text().toInt() + event.value(QStringLiteral("count")).toInt(1)));
    } else if (name == QStringLiteral("share_rejected")) {
      rejected_->setText(QString::number(
          rejected_->text().toInt() + event.value(QStringLiteral("count")).toInt(1)));
    } else if (name == QStringLiteral("summary")) {
      if (backend_selector_->currentData().toString() == QStringLiteral("mock")) {
        status_->setText(QStringLiteral("Stopped (mock simulation)"));
        start_->setEnabled(true);
        stop_->setEnabled(false);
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
    status_->setText(QStringLiteral("Miner CLI process running"));
  }

  void on_cli_finished(int exit_code, QProcess::ExitStatus exit_status) {
    start_->setEnabled(true);
    stop_->setEnabled(false);
    status_->setText(exit_status == QProcess::NormalExit
                         ? QStringLiteral("Stopped (exit %1)").arg(exit_code)
                         : QStringLiteral("Miner process stopped after an error (exit %1)")
                               .arg(exit_code));
    if (close_after_cli_) {
      close_after_cli_ = false;
      QTimer::singleShot(0, this, &QWidget::close);
    }
  }

  void restore_settings() {
    QSettings settings(QStringLiteral("PEPEPOW"), QStringLiteral("DesktopAlphaMock"));
    const auto backend = settings.value(QStringLiteral("backend"), QStringLiteral("mock")).toString();
    backend_selector_->setCurrentIndex(backend_selector_->findData(backend));
    const auto mode = settings.value(QStringLiteral("mode"), QStringLiteral("POOL")).toString();
    mode_->setCurrentIndex(mode_->findData(mode));
    endpoint_->setText(settings.value(QStringLiteral("endpoint"),
                                      QStringLiteral("mock://pool")).toString());
    payout_->setText(settings.value(QStringLiteral("payoutAddress")).toString());
    const auto device = settings.value(QStringLiteral("device"), QStringLiteral("cpu")).toString();
    device_->setCurrentIndex(device_->findData(device));
    threads_->setValue(settings.value(QStringLiteral("threads"), 1).toInt());
    submit_interval_->setValue(settings.value(QStringLiteral("submitIntervalMs"), 1000).toInt());
    response_goal_->setValue(settings.value(QStringLiteral("responseGoal"), 10).toInt());
    max_runtime_->setValue(settings.value(QStringLiteral("maxRuntime"), 600).toInt());
    cuda_batch_size_->setValue(settings.value(QStringLiteral("cudaBatchSize"), 128).toInt());
    cpu_executable_->setText(settings.value(QStringLiteral("cpuExecutable")).toString());
    cuda_executable_->setText(settings.value(QStringLiteral("cudaExecutable")).toString());
    cuda_engine_->setText(settings.value(QStringLiteral("cudaEngine")).toString());
    cpu_oracle_->setText(settings.value(QStringLiteral("cpuOracle")).toString());
    update_backend_ui();
  }

  void save_settings() {
    QSettings settings(QStringLiteral("PEPEPOW"), QStringLiteral("DesktopAlphaMock"));
    settings.setValue(QStringLiteral("backend"), backend_selector_->currentData());
    settings.setValue(QStringLiteral("mode"), mode_->currentData());
    settings.setValue(QStringLiteral("endpoint"), endpoint_->text());
    settings.setValue(QStringLiteral("payoutAddress"), payout_->text());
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
  }

  QComboBox* backend_selector_ = nullptr;
  QComboBox* mode_ = nullptr;
  QLineEdit* endpoint_ = nullptr;
  QLineEdit* payout_ = nullptr;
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
  QGroupBox* cli_paths_box_ = nullptr;
  QGroupBox* status_box_ = nullptr;
  QPushButton* start_ = nullptr;
  QPushButton* stop_ = nullptr;
  QLabel* status_ = nullptr;
  QLabel* hashrate_ = nullptr;
  QLabel* accepted_ = nullptr;
  QLabel* rejected_ = nullptr;
  QPlainTextEdit* log_ = nullptr;
  bool persist_settings_ = true;
  MockMinerBackend backend_;
  LiveCliBackend cli_backend_;
  bool close_after_cli_ = false;
};
}  // namespace

int main(int argc, char** argv) {
  QApplication app(argc, argv);
  QCoreApplication::setOrganizationName(QStringLiteral("PEPEPOW"));
  QCoreApplication::setApplicationName(QStringLiteral("DesktopAlpha"));

  const bool mock_self_test = app.arguments().contains(QStringLiteral("--self-test-mock"));
  const auto arguments = app.arguments();
  const auto cli_test_index = arguments.indexOf(QStringLiteral("--self-test-cli"));
  const bool cli_self_test = cli_test_index >= 0 && cli_test_index + 1 < arguments.size();
  const auto handshake_test_index = arguments.indexOf(QStringLiteral("--self-test-cli-handshake"));
  const bool handshake_self_test = handshake_test_index >= 0 &&
                                   handshake_test_index + 2 < arguments.size();
  MainWindow window(!mock_self_test && !cli_self_test && !handshake_self_test);
  if (mock_self_test) {
    window.set_mock_tick_interval_for_test(80);
    window.show();
    const bool passed = window.run_mock_self_test();
    window.close();
    return passed ? 0 : 1;
  }
  if (cli_self_test) {
    window.show();
    const bool passed = window.run_cli_self_test(arguments.at(cli_test_index + 1));
    window.close();
    return passed ? 0 : 1;
  }
  if (handshake_self_test) {
    window.show();
    const bool passed = window.run_cli_handshake_self_test(
        arguments.at(handshake_test_index + 1), arguments.at(handshake_test_index + 2));
    window.close();
    return passed ? 0 : 1;
  }

  window.show();
  return app.exec();
}
