#include <QCoreApplication>
#include <QByteArray>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QProcessEnvironment>
#include <QThread>

#include <cstdio>

namespace {
bool option_value(const QStringList& arguments, const QString& name,
                  const QString& expected) {
  const auto index = arguments.indexOf(name);
  return index >= 0 && index + 1 < arguments.size() &&
         arguments.at(index + 1) == expected;
}

void event(const char* name, QJsonObject fields = {}) {
  fields.insert(QStringLiteral("event"), QString::fromLatin1(name));
  fields.insert(QStringLiteral("simulated"), true);
  const auto json = QJsonDocument(fields).toJson(QJsonDocument::Compact);
  std::fwrite(json.constData(), 1, static_cast<std::size_t>(json.size()), stdout);
  std::fwrite("\n", 1, 1, stdout);
  std::fflush(stdout);
}
}  // namespace

int main(int argc, char** argv) {
  QCoreApplication app(argc, argv);
  const auto arguments = app.arguments();
  const auto grandchild_mode = arguments.indexOf(QStringLiteral("--fake-grandchild"));
  if (grandchild_mode >= 0 && grandchild_mode + 1 < arguments.size()) {
    QFile pid_file(arguments.at(grandchild_mode + 1));
    if (!pid_file.open(QIODevice::WriteOnly | QIODevice::Truncate) ||
        pid_file.write(QByteArray::number(QCoreApplication::applicationPid())) <= 0 ||
        !pid_file.flush()) {
      std::fputs("could not record grandchild fixture PID\n", stderr);
      return 5;
    }
    for (;;) QThread::msleep(100);
  }
  const auto stop_index = arguments.indexOf(QStringLiteral("--stop-file"));
  const auto stop_path = stop_index >= 0 && stop_index + 1 < arguments.size()
                             ? arguments.at(stop_index + 1) : QString();
  const auto environment = QProcessEnvironment::systemEnvironment();
  const auto expected_cuda_engine_mode = environment.value(
      QStringLiteral("PEPEPOW_FAKE_EXPECT_CUDA_ENGINE_MODE"));
  const auto cuda_engine_mode_index = arguments.indexOf(QStringLiteral("--cuda-engine-mode"));
  const bool cuda_engine_mode_valid = expected_cuda_engine_mode.isEmpty()
      ? cuda_engine_mode_index < 0
      : cuda_engine_mode_index >= 0 && cuda_engine_mode_index + 1 < arguments.size() &&
            arguments.at(cuda_engine_mode_index + 1) == expected_cuda_engine_mode &&
            option_value(arguments, QStringLiteral("--device"), QStringLiteral("cuda"));
  const auto expected_cuda_process_guard = environment.value(
      QStringLiteral("PEPEPOW_FAKE_EXPECT_CUDA_PROCESS_GUARD"));
  const auto cuda_process_guard_index = arguments.indexOf(
      QStringLiteral("--cuda-process-guard"));
  const bool cuda_process_guard_valid = expected_cuda_process_guard.isEmpty()
      ? cuda_process_guard_index < 0
      : cuda_process_guard_index >= 0 &&
            cuda_process_guard_index + 1 < arguments.size() &&
            arguments.at(cuda_process_guard_index + 1) == expected_cuda_process_guard &&
            QFileInfo(expected_cuda_process_guard).isFile() &&
            QFileInfo(expected_cuda_process_guard).isExecutable();
  const bool retry_failure_fixture = option_value(
      arguments, QStringLiteral("--endpoint"),
      QStringLiteral("stratum+tcp://127.0.0.1:39334"));
  const bool search_failure_fixture = option_value(
      arguments, QStringLiteral("--endpoint"),
      QStringLiteral("stratum+tcp://127.0.0.1:39335"));
  const bool invocation_valid =
      arguments.size() >= 2 && arguments.at(1) == QStringLiteral("--mine") &&
      (retry_failure_fixture || search_failure_fixture || option_value(arguments, QStringLiteral("--endpoint"),
                   QStringLiteral("stratum+tcp://127.0.0.1:39333"))) &&
      option_value(arguments, QStringLiteral("--login-env"),
                   QStringLiteral("PEPEPOW_GUI_LOGIN")) &&
      option_value(arguments, QStringLiteral("--extranonce2"),
                   QStringLiteral("a1b2c3d4")) &&
      option_value(arguments, QStringLiteral("--mode"), QStringLiteral("POOL")) &&
      option_value(arguments, QStringLiteral("--threads"), QStringLiteral("2")) &&
      arguments.contains(QStringLiteral("--continuous")) &&
      option_value(arguments, QStringLiteral("--retries"), QStringLiteral("10")) &&
      !arguments.contains(QStringLiteral("--responses")) &&
      !arguments.contains(QStringLiteral("--max-runtime-seconds")) &&
      option_value(arguments, QStringLiteral("--submit-interval-ms"), QStringLiteral("1000")) &&
      cuda_engine_mode_valid &&
      cuda_process_guard_valid &&
      stop_index >= 0 && !stop_path.isEmpty() &&
      environment.value(QStringLiteral("PEPEPOW_GUI_LOGIN")) ==
          QStringLiteral("synthetic-public-address");
  if (!invocation_valid) {
    std::fprintf(stderr,
        "fixture invocation invalid: endpoint=%d login_env=%d extranonce=%d mode=%d threads=%d continuous=%d retries=%d submit_interval=%d cuda_mode=%d cuda_process_guard=%d stop_file=%d login_value=%d\n",
        option_value(arguments, QStringLiteral("--endpoint"),
                     QStringLiteral("stratum+tcp://127.0.0.1:39333")) || retry_failure_fixture || search_failure_fixture,
        option_value(arguments, QStringLiteral("--login-env"), QStringLiteral("PEPEPOW_GUI_LOGIN")),
        option_value(arguments, QStringLiteral("--extranonce2"), QStringLiteral("a1b2c3d4")),
        option_value(arguments, QStringLiteral("--mode"), QStringLiteral("POOL")),
        option_value(arguments, QStringLiteral("--threads"), QStringLiteral("2")),
        arguments.contains(QStringLiteral("--continuous")),
        option_value(arguments, QStringLiteral("--retries"), QStringLiteral("10")),
        option_value(arguments, QStringLiteral("--submit-interval-ms"), QStringLiteral("1000")),
        cuda_engine_mode_valid,
        cuda_process_guard_valid,
        stop_index >= 0 && !stop_path.isEmpty(),
        environment.value(QStringLiteral("PEPEPOW_GUI_LOGIN")) == QStringLiteral("synthetic-public-address"));
    return 2;
  }

  const auto orphan_pid_path = environment.value(
      QStringLiteral("PEPEPOW_FAKE_CHILD_PID_FILE"));
  if (!orphan_pid_path.isEmpty()) {
    const auto grandchild_pid_path = environment.value(
        QStringLiteral("PEPEPOW_FAKE_GRANDCHILD_PID_FILE"));
    QProcess grandchild;
    grandchild.start(QCoreApplication::applicationFilePath(),
                     {QStringLiteral("--fake-grandchild"), grandchild_pid_path});
    if (!grandchild.waitForStarted(5000)) {
      std::fputs("could not start grandchild fixture\n", stderr);
      return 6;
    }
    for (int attempt = 0; attempt < 100 && !QFileInfo::exists(grandchild_pid_path);
         ++attempt)
      QThread::msleep(10);
    if (!QFileInfo::exists(grandchild_pid_path)) {
      std::fputs("grandchild fixture did not record its PID\n", stderr);
      return 7;
    }
    QFile pid_file(orphan_pid_path);
    if (!pid_file.open(QIODevice::WriteOnly | QIODevice::Truncate) ||
        pid_file.write(QByteArray::number(QCoreApplication::applicationPid())) <= 0 ||
        !pid_file.flush()) {
      std::fputs("could not record orphan fixture PID\n", stderr);
      return 4;
    }
    for (;;) QThread::msleep(100);
  }

  if (retry_failure_fixture) {
    event("run_started", {{QStringLiteral("mode"), QStringLiteral("POOL")}});
    event("connected", {{QStringLiteral("transport"), QStringLiteral("tcp")}});
    event("authorized");
    event("work_received");
    event("connect_failed", {{QStringLiteral("stage"), QStringLiteral("connect")},
                               {QStringLiteral("reason"), QStringLiteral("reset")},
                               {QStringLiteral("attempt"), 2}});
    event("retry_wait", {{QStringLiteral("backoff_ms"), 100}});
    QThread::msleep(50);
    event("connected", {{QStringLiteral("transport"), QStringLiteral("tcp")}});
    event("authorized");
    event("connect_failed", {{QStringLiteral("stage"), QStringLiteral("connect")},
                               {QStringLiteral("reason"), QStringLiteral("refused")},
                               {QStringLiteral("attempt"), 3}});
    event("retry_wait", {{QStringLiteral("backoff_ms"), 200}});
    QThread::msleep(50);
    event("connect_failed", {{QStringLiteral("stage"), QStringLiteral("connect")},
                               {QStringLiteral("reason"), QStringLiteral("refused")},
                               {QStringLiteral("attempt"), 4}});
    event("summary", {{QStringLiteral("stop_reason"), QStringLiteral("transport_or_protocol")}});
    return 1;
  }

  if (search_failure_fixture) {
    event("run_started", {{QStringLiteral("mode"), QStringLiteral("POOL")}});
    event("connected", {{QStringLiteral("transport"), QStringLiteral("tcp")}});
    event("authorized");
    event("work_received");
    event("diagnostic", {{QStringLiteral("message"),
                          QStringLiteral("invalid job header in test fixture")}});
    event("summary", {{QStringLiteral("stop_reason"), QStringLiteral("transport_or_protocol")}});
    return 1;
  }

  QJsonObject started_fields{{QStringLiteral("mode"), QStringLiteral("POOL")},
                             {QStringLiteral("continuous"), true}};
  if (!expected_cuda_engine_mode.isEmpty()) {
    started_fields.insert(QStringLiteral("device"), QStringLiteral("cuda"));
    started_fields.insert(QStringLiteral("cuda_engine_mode"), expected_cuda_engine_mode);
  }
  event("run_started", started_fields);
  event("connected", {{QStringLiteral("transport"), QStringLiteral("tcp")}});
  event("authorized");
  if (environment.value(QStringLiteral("PEPEPOW_FAKE_DIAGNOSTIC_STRESS")) ==
      QStringLiteral("1")) {
    const QByteArray oversized_jsonl(100 * 1024, 'x');
    std::fwrite(oversized_jsonl.constData(), 1,
                static_cast<std::size_t>(oversized_jsonl.size()), stdout);
    std::fwrite("\n", 1, 1, stdout);
    std::fflush(stdout);
    event("post_oversized_line");
    const QByteArray oversized_stderr(20 * 1024, 'x');
    std::fwrite(oversized_stderr.constData(), 1,
                static_cast<std::size_t>(oversized_stderr.size()), stderr);
    std::fwrite("\n", 1, 1, stderr);
    std::fflush(stderr);
    std::fputs("post oversized stderr line\n", stderr);
    std::fflush(stderr);
  }
  event("search_started", {{QStringLiteral("job_id"), QStringLiteral("fixture-job")}});
  QJsonObject metrics{{QStringLiteral("active_search_rate_hps"), 12.5},
                      {QStringLiteral("average_active_search_rate_hps"), 15.0},
                      {QStringLiteral("active_search_timing_status"), QStringLiteral("measured")},
                      {QStringLiteral("hashes"), 25},
                      {QStringLiteral("total_hashes"), 25}};
  if (expected_cuda_engine_mode == QStringLiteral("persistent")) {
    metrics.insert(QStringLiteral("persistent_cuda_request"),
                   QJsonObject{{QStringLiteral("matrix_cache_hit"), true}});
  }
  event("search_metrics", metrics);
  // Give the GUI's periodic history sampler time to observe a real metric
  // before the test triggers cooperative stop on the following rejection.
  QThread::msleep(60);
  event("share_accepted", {{QStringLiteral("count"), 2},
                             {QStringLiteral("wire_difficulty"), 20.0}});
  event("share_rejected");
  event("stale_candidate", {{QStringLiteral("stale_candidates"), 1}});
  std::fputs("fixture diagnostic contains synthetic-public-address\n", stderr);
  std::fputs("fixture diagnostic contains P11111111111111111111111111\n", stderr);
  std::fflush(stderr);

  for (int attempt = 0; attempt < 400 && !QFileInfo::exists(stop_path); ++attempt)
    QThread::msleep(5);
  if (!QFileInfo::exists(stop_path)) {
    event("summary", {{QStringLiteral("stop_reason"), QStringLiteral("fixture_timeout")}});
    return 3;
  }
  event("summary", {{QStringLiteral("accepted"), 2},
                     {QStringLiteral("rejected"), 1},
                     {QStringLiteral("stale_candidates"), 1},
                     {QStringLiteral("hashes"), 25},
                     {QStringLiteral("average_active_search_rate_hps"), 15.0},
                     {QStringLiteral("active_search_timing_status"), QStringLiteral("measured")},
                     {QStringLiteral("elapsed_seconds"), 10.0},
                     {QStringLiteral("accepted_wire_difficulty_sum"), 40.0},
                     {QStringLiteral("difficulty_weighted_accepted_hashrate_hps"), 4.0},
                     {QStringLiteral("stop_reason"), QStringLiteral("stop_file")} });
  return 130;
}
