#include <QApplication>
#include <QComboBox>
#include <QCloseEvent>
#include <QEventLoop>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QMainWindow>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSettings>
#include <QSpinBox>
#include <QTimer>
#include <QVBoxLayout>
#include <QWidget>

#include <functional>
#include <cstdio>
#include <utility>

namespace {
constexpr char simulation_banner[] =
    "MOCK BACKEND - simulation only; no mining and no network connection.";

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
        }) {
    setWindowTitle(QStringLiteral("PEPEPOW Miner - Desktop Alpha (Mock)"));
    resize(720, 580);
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

 protected:
  void closeEvent(QCloseEvent* event) override {
    backend_.stop(QStringLiteral("window_closed"));
    if (persist_settings_) save_settings();
    QMainWindow::closeEvent(event);
  }

 private:
  void build_ui() {
    auto* root = new QWidget(this);
    auto* layout = new QVBoxLayout(root);

    auto* banner = new QLabel(QString::fromLatin1(simulation_banner), root);
    banner->setObjectName(QStringLiteral("simulationBanner"));
    banner->setWordWrap(true);
    banner->setStyleSheet(QStringLiteral(
        "QLabel { background: #fff4cc; color: #5b4300; padding: 10px; font-weight: bold; }"));
    layout->addWidget(banner);

    auto* settings_box = new QGroupBox(QStringLiteral("Mining settings"), root);
    auto* form = new QFormLayout(settings_box);
    mode_ = new QComboBox(settings_box);
    mode_->addItem(QStringLiteral("POOL"), QStringLiteral("POOL"));
    mode_->addItem(QStringLiteral("SOLO"), QStringLiteral("SOLO"));
    mode_->setObjectName(QStringLiteral("modeInput"));
    endpoint_ = new QLineEdit(QStringLiteral("mock://pool"), settings_box);
    endpoint_->setObjectName(QStringLiteral("endpointInput"));
    payout_ = new QLineEdit(settings_box);
    payout_->setObjectName(QStringLiteral("payoutAddressInput"));
    payout_->setPlaceholderText(QStringLiteral("Public payout address (not used by mock)"));
    payout_->setEchoMode(QLineEdit::Normal);
    device_ = new QComboBox(settings_box);
    device_->addItem(QStringLiteral("CPU"), QStringLiteral("cpu"));
    device_->addItem(QStringLiteral("NVIDIA CUDA (mock)"), QStringLiteral("cuda"));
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
    form->addRow(QStringLiteral("Mode"), mode_);
    form->addRow(QStringLiteral("Endpoint"), endpoint_);
    form->addRow(QStringLiteral("Payout address"), payout_);
    form->addRow(QStringLiteral("Device"), device_);
    form->addRow(QStringLiteral("CPU threads"), threads_);
    form->addRow(QStringLiteral("Minimum submit interval"), submit_interval_);
    layout->addWidget(settings_box);

    auto* buttons = new QHBoxLayout();
    start_ = new QPushButton(QStringLiteral("Start mock session"), root);
    start_->setObjectName(QStringLiteral("startButton"));
    stop_ = new QPushButton(QStringLiteral("Stop"), root);
    stop_->setObjectName(QStringLiteral("stopButton"));
    stop_->setEnabled(false);
    buttons->addWidget(start_);
    buttons->addWidget(stop_);
    layout->addLayout(buttons);

    auto* status_box = new QGroupBox(QStringLiteral("Session status (simulated)"), root);
    auto* status_form = new QFormLayout(status_box);
    status_ = new QLabel(QStringLiteral("Ready — no process started"), status_box);
    status_->setObjectName(QStringLiteral("statusValue"));
    hashrate_ = new QLabel(QStringLiteral("N/A (mock backend)"), status_box);
    accepted_ = new QLabel(QStringLiteral("0"), status_box);
    rejected_ = new QLabel(QStringLiteral("0"), status_box);
    status_form->addRow(QStringLiteral("Connection / job"), status_);
    status_form->addRow(QStringLiteral("Hashrate"), hashrate_);
    status_form->addRow(QStringLiteral("Mock accepted"), accepted_);
    status_form->addRow(QStringLiteral("Mock rejected"), rejected_);
    layout->addWidget(status_box);

    auto* log = new QPlainTextEdit(root);
    log->setObjectName(QStringLiteral("eventLog"));
    log->setReadOnly(true);
    log->setMaximumBlockCount(1000);
    log->setPlaceholderText(QStringLiteral("Sanitized JSONL events appear here."));
    layout->addWidget(log, 1);

    setCentralWidget(root);
    connect(start_, &QPushButton::clicked, this, [this] { start_session(); });
    connect(stop_, &QPushButton::clicked, this, [this] {
      backend_.stop(QStringLiteral("user_stop"));
    });
  }

  void start_session() {
    if (endpoint_->text().trimmed().isEmpty()) {
      status_->setText(QStringLiteral("Enter a mock endpoint."));
      return;
    }
    accepted_->setText(QStringLiteral("0"));
    rejected_->setText(QStringLiteral("0"));
    start_->setEnabled(false);
    stop_->setEnabled(true);
    backend_.start(mode_->currentData().toString(), device_->currentData().toString(),
                   threads_->value(), submit_interval_->value());
  }

  void handle_event(const QJsonObject& event) {
    if (event[QStringLiteral("simulated")].toBool()) {
      auto* log = findChild<QPlainTextEdit*>(QStringLiteral("eventLog"));
      if (log) log->appendPlainText(QString::fromUtf8(
          QJsonDocument(event).toJson(QJsonDocument::Compact)));
    }
    const auto name = event[QStringLiteral("event")].toString();
    if (name == QStringLiteral("run_started")) {
      status_->setText(QStringLiteral("Starting (mock)"));
    } else if (name == QStringLiteral("connected")) {
      status_->setText(QStringLiteral("Connected (mock)"));
    } else if (name == QStringLiteral("authorized")) {
      status_->setText(QStringLiteral("Authorized (mock)"));
    } else if (name == QStringLiteral("search_started")) {
      status_->setText(QStringLiteral("Job active (mock)"));
    } else if (name == QStringLiteral("share_accepted")) {
      accepted_->setText(QString::number(
          accepted_->text().toInt() + event[QStringLiteral("count")].toInt()));
    } else if (name == QStringLiteral("share_rejected")) {
      rejected_->setText(QString::number(
          rejected_->text().toInt() + event[QStringLiteral("count")].toInt()));
    } else if (name == QStringLiteral("summary")) {
      status_->setText(QStringLiteral("Stopped (mock)"));
      start_->setEnabled(true);
      stop_->setEnabled(false);
    }
  }

  void restore_settings() {
    QSettings settings(QStringLiteral("PEPEPOW"), QStringLiteral("DesktopAlphaMock"));
    const auto mode = settings.value(QStringLiteral("mode"), QStringLiteral("POOL")).toString();
    mode_->setCurrentIndex(mode_->findData(mode));
    endpoint_->setText(settings.value(QStringLiteral("endpoint"),
                                      QStringLiteral("mock://pool")).toString());
    payout_->setText(settings.value(QStringLiteral("payoutAddress")).toString());
    const auto device = settings.value(QStringLiteral("device"), QStringLiteral("cpu")).toString();
    device_->setCurrentIndex(device_->findData(device));
    threads_->setValue(settings.value(QStringLiteral("threads"), 1).toInt());
    submit_interval_->setValue(settings.value(QStringLiteral("submitIntervalMs"), 1000).toInt());
  }

  void save_settings() {
    QSettings settings(QStringLiteral("PEPEPOW"), QStringLiteral("DesktopAlphaMock"));
    settings.setValue(QStringLiteral("mode"), mode_->currentData());
    settings.setValue(QStringLiteral("endpoint"), endpoint_->text());
    settings.setValue(QStringLiteral("payoutAddress"), payout_->text());
    settings.setValue(QStringLiteral("device"), device_->currentData());
    settings.setValue(QStringLiteral("threads"), threads_->value());
    settings.setValue(QStringLiteral("submitIntervalMs"), submit_interval_->value());
  }

  QComboBox* mode_ = nullptr;
  QLineEdit* endpoint_ = nullptr;
  QLineEdit* payout_ = nullptr;
  QComboBox* device_ = nullptr;
  QSpinBox* threads_ = nullptr;
  QSpinBox* submit_interval_ = nullptr;
  QPushButton* start_ = nullptr;
  QPushButton* stop_ = nullptr;
  QLabel* status_ = nullptr;
  QLabel* hashrate_ = nullptr;
  QLabel* accepted_ = nullptr;
  QLabel* rejected_ = nullptr;
  bool persist_settings_ = true;
  MockMinerBackend backend_;
};
}  // namespace

int main(int argc, char** argv) {
  QApplication app(argc, argv);
  QCoreApplication::setOrganizationName(QStringLiteral("PEPEPOW"));
  QCoreApplication::setApplicationName(QStringLiteral("DesktopAlphaMock"));

  const bool self_test = app.arguments().contains(QStringLiteral("--self-test-mock"));
  MainWindow window(!self_test);
  if (self_test) {
    window.set_mock_tick_interval_for_test(80);
    window.show();
    const bool passed = window.run_mock_self_test();
    window.close();
    return passed ? 0 : 1;
  }

  window.show();
  return app.exec();
}
