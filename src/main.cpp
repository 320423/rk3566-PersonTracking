#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <exception>
#include <mutex>
#include <thread>
#include <vector>

#include <QApplication>
#include <QImage>
#include <QFont>
#include <QPainter>
#include <QPen>
#include <QSettings>
#include <QStringList>
#include <QTimer>
#include <QWindow>

#include <opencv2/imgproc.hpp>

#include "dashboard.h"
#include "intrusion_alarm.h"
#include "latest_frame_camera.h"
#include "person_tracker.h"
#include "receiver_client.h"
#include "rknn_detector.h"

int main(int argc, char** argv) {
  if (argc != 3 && argc != 5) {
    std::fprintf(stderr, "Usage: %s model.rknn labels.txt [receiver_host receiver_port]\n", argv[0]);
    return 1;
  }
  QApplication app(argc, argv);
  std::atomic<bool> preview_enabled{true};
  Dashboard dashboard(QString::fromLocal8Bit(argv[1]).section('/', -1),
      argc == 5 ? QString("%1:%2").arg(argv[3], argv[4]) : QString());
  dashboard.showFullScreen();
  // 只有 Qt 主线程读取窗口状态，工作线程只读是否需要准备预览。
  QObject::connect(dashboard.windowHandle(), &QWindow::visibilityChanged, &dashboard,
                   [&](QWindow::Visibility visibility) {
    preview_enabled = visibility != QWindow::Minimized && visibility != QWindow::Hidden;
  });

  // 工作线程覆盖最新快照；Qt 主线程不等待采集、NPU 或网络发送。
  struct Snapshot {
    QImage frame;
    QStringList rows;
    double fps = 0;
    double npu_ms = 0;
    bool connected = false;
    AlarmState alarm;
    bool ready = false;
    QString error;
  } latest;
  std::mutex mutex;
  AlarmConfig local_request;
  bool local_pending = false;
  dashboard.alarmRequested = [&](const AlarmConfig& request) {
    std::lock_guard<std::mutex> lock(mutex);
    local_request = request;
    local_pending = true;
  };
  LatestFrameCamera camera;
  std::mutex camera_lifecycle;
  std::atomic<bool> running{true};
  std::thread processor([&] {
    auto fail = [&](const QString& message) {
      std::fprintf(stderr, "%s\n", message.toUtf8().constData());
      std::lock_guard<std::mutex> lock(mutex);
      latest.error = message;
    };
    try {
      ReceiverClient receiver;
      if (argc == 5 && !receiver.connect_to(argv[3], argv[4]))
        std::fprintf(stderr, "Receiver %s:%s unavailable; running locally\n", argv[3], argv[4]);
      RknnDetector detector;
      if (!detector.load(argv[1], argv[2])) {
        fail("检测模型加载失败，请检查模型路径与终端日志");
        return;
      }
      {
        std::lock_guard<std::mutex> lock(camera_lifecycle);
        if (!running) return;
        if (!camera.open("/dev/video9")) {
          fail("无法打开摄像头 /dev/video9");
          return;
        }
      }
      cv::Mat frame;
      std::vector<uchar> jpeg;
      std::vector<Detection> detections;
      PersonTracker tracker;
      // 持久化警戒区，程序每次启动均先关闭警报。
      QSettings settings(QSettings::IniFormat, QSettings::UserScope, "WEVST", "monitor");
      const auto saved = settings.value("alarm/zone").toList();
      AlarmZone zone = AlarmConfig().zone;
      if (saved.size() == 4)
        zone = {saved[0].toInt(), saved[1].toInt(), saved[2].toInt(), saved[3].toInt()};
      IntrusionAlarm alarm(zone);
      QImage output;
      QFont font("Noto Sans CJK SC", 10);
      font.setBold(true);
      auto last_report = std::chrono::steady_clock::now();
      int frames = 0;
      double fps = 0;
      uint64_t frame_id = 0;
      while (running && camera.next(frame, jpeg)) {
        if (frame.empty()) continue;
        const auto frame_time = PersonTracker::Clock::now();
        DetectTimings timings;
        if (!detector.detect(frame, detections, timings)) {
          fail("模型推理失败，请检查终端日志");
          break;
        }
        // 窗口最小化后仍跟踪人员，HDMI 和网页共用同一组编号和预测。
        const auto predictions = tracker.update(detections, frame.size(), frame_time);
        const auto old_zone = alarm.state().config.zone;
        {
          std::lock_guard<std::mutex> lock(mutex);
          if (local_pending) {
            alarm.configure(local_request);
            local_pending = false;
          }
        }
        AlarmConfig remote_request;
        if (receiver.poll_alarm(remote_request)) alarm.configure(remote_request);
        const auto& state = alarm.state();
        const auto& z = state.config.zone;
        if (!(z == old_zone)) {
          settings.setValue("alarm/zone", QVariantList{z.left, z.top, z.right, z.bottom});
          settings.sync();
          if (settings.status() != QSettings::NoError)
            std::fprintf(stderr, "Failed to persist alarm zone\n");
        }
        alarm.update(detections, frame.size(), frame_time);
        receiver.send_frame(frame_id++, jpeg, detections, predictions, state);
        ++frames;
        const auto now = std::chrono::steady_clock::now();
        const double elapsed = std::chrono::duration<double>(now - last_report).count();
        if (elapsed >= 1.0) {
          fps = frames / elapsed;
          std::fprintf(stderr,
              "[perf] pre=%.1fms npu=%.1fms decode=%.1fms nms=%.1fms post=%.1fms candidates=%zu kept=%zu fps=%.2f\n",
              timings.preprocess_ms, timings.npu_ms, timings.decode_ms,
              timings.nms_ms, timings.postprocess_ms, timings.candidates, timings.kept, fps);
          frames = 0;
          last_report = now;
        }
        if (!preview_enabled) continue;

        // 直接写入 QImage 自有的内存。若界面仍持有旧图，则另分配一帧。
        if (output.size() != QSize(frame.cols, frame.rows) || !output.isDetached()) {
          output = QImage(frame.cols, frame.rows, QImage::Format_RGB888);
        }
        cv::Mat rgb(frame.rows, frame.cols, CV_8UC3, output.bits(), output.bytesPerLine());
        cv::cvtColor(frame, rgb, cv::COLOR_BGR2RGB);
        QPainter painter(&output);
        painter.setFont(font);
        QStringList rows;
        auto draw = [&](const cv::Rect& box, const QString& title, bool predicted) {
          const QColor color(predicted ? "#ffb454" : "#b2e875");
          painter.setPen(QPen(color, 2, predicted ? Qt::DashLine : Qt::SolidLine));
          painter.drawRect(box.x, box.y, box.width, box.height);
          const int width = painter.fontMetrics().horizontalAdvance(title) + 18;
          const QRect badge(std::max(0, std::min(box.x, frame.cols - width)),
                            std::max(0, std::min(box.y - 25, frame.rows - 23)), width, 23);
          painter.fillRect(badge, color);
          painter.setPen(QColor("#142013"));
          painter.drawText(badge.adjusted(9, 0, -5, 0), Qt::AlignVCenter, title);
          rows << title;
        };
        for (const auto& item : detections) {
          QString name = QString::fromStdString(detector.label(item.class_id));
          if (item.track_id) name += QString(" #%1").arg(item.track_id);
          draw(item.box, QString("%1  %2%").arg(name).arg(item.score * 100.0, 0, 'f', 1), false);
          if (state.config.enabled && item.class_id == 0 && item.track_id) {
            const auto foot = IntrusionAlarm::foot(item.box, frame.size());
            painter.setPen(QPen(QColor("#45d7cd"), 7, Qt::SolidLine, Qt::RoundCap));
            painter.drawPoint(foot.x, foot.y);
          }
        }
        for (const auto& item : predictions) {
          draw(item.box, QString("person #%1  预测").arg(item.track_id), true);
        }
        painter.end();
        std::lock_guard<std::mutex> lock(mutex);
        latest.frame.swap(output);
        latest.rows.swap(rows);
        latest.fps = fps;
        latest.npu_ms = timings.npu_ms;
        latest.connected = receiver.is_connected();
        latest.alarm = state;
        latest.ready = true;
      }
      if (running) {
        std::lock_guard<std::mutex> lock(mutex);
        if (latest.error.isEmpty()) latest.error = "摄像头画面已停止";
      }
    } catch (const std::exception& error) {
      fail(QString("检测停止：%1").arg(QString::fromLocal8Bit(error.what())));
    }
    std::lock_guard<std::mutex> lock(camera_lifecycle);
    camera.stop();
  });

  QTimer refresh;
  int failure = 0;
  QObject::connect(&refresh, &QTimer::timeout, [&] {
    if (!preview_enabled) return;
    Snapshot snapshot;
    {
      std::lock_guard<std::mutex> lock(mutex);
      if (!latest.ready && latest.error.isEmpty()) return;
      snapshot = latest;
      latest.ready = false;
    }
    if (!snapshot.error.isEmpty()) {
      failure = 1;
      dashboard.showError(snapshot.error);
      refresh.stop();
    } else {
      dashboard.updateFrame(snapshot.frame, snapshot.rows, snapshot.fps,
                            snapshot.npu_ms, snapshot.connected, snapshot.alarm);
    }
  });
  refresh.start(33);
  const int result = app.exec();
  running = false;
  {
    std::lock_guard<std::mutex> lock(camera_lifecycle);
    camera.stop();
  }
  processor.join();
  std::fprintf(stderr, "结束运行\n");
  return failure ? failure : result;
}
