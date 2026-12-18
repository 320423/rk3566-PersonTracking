#include <cassert>
#include <cmath>

#include <QApplication>
#include <QElapsedTimer>
#include <QLabel>
#include <QMessageBox>
#include <QPixmap>
#include <QPainter>
#include <QProcess>
#include <QPushButton>
#include <QStringList>
#include <QTimer>
#include <QVariant>

#include "dashboard.h"

void savePreview(Dashboard& dashboard, const QString& path) {
  QApplication::processEvents();
  QImage screenshot(dashboard.size(), QImage::Format_ARGB32);
  screenshot.fill(Qt::transparent);
  QPainter painter(&screenshot);
  dashboard.render(&painter);
  painter.end();
  assert(screenshot.save(path));
}

void restoreFromDesktop(Dashboard& dashboard) {
  // 与桌面脚本复用同样的 XFCE 会话消息，测试时由 dbus-run-session 隔离。
  assert(dashboard.isMinimized());
  const int status = QProcess::execute("gdbus", {"emit", "--session", "--object-path",
      "/org/wevst/Monitor", "--signal", "org.wevst.Monitor.Show"});
  assert(status == 0);
  QElapsedTimer timer;
  timer.start();
  while (dashboard.isMinimized() && timer.elapsed() < 2000) {
    QApplication::processEvents(QEventLoop::WaitForMoreEvents, 50);
  }
  assert(dashboard.isVisible() && dashboard.isFullScreen() && !dashboard.isMinimized());
}

int main(int argc, char** argv) {
  QApplication app(argc, argv);
  Dashboard dashboard("yolov5s-official-int8-rknn15.rknn", "10.234.44.38:5001");
  dashboard.resize(1024, 600);
  dashboard.show();
  app.processEvents();
  QImage frame(640, 480, QImage::Format_RGB888);
  frame.fill(QColor(24, 35, 46));
  if (argc > 1) {
    frame = QImage(QString::fromLocal8Bit(argv[1])).convertToFormat(QImage::Format_RGB888);
    assert(!frame.isNull());
  }
  dashboard.updateFrame(frame, QStringList() << "person   82.0%", 5.5, 132.4, true);
  QLabel* preview = dashboard.findChild<QLabel*>("videoPreview");
  assert(preview);
  const QPixmap displayed = preview->property("pixmap").value<QPixmap>();
  assert(!displayed.isNull());
  assert(dashboard.findChild<QLabel*>("inferenceFpsValue")->text() == "5.5");
  assert(dashboard.findChild<QLabel*>("inferenceTimeValue")->text() == "132 ms");
  assert(dashboard.findChild<QLabel*>("receiverStatus")->text() == "已连接");
  assert(dashboard.findChild<QLabel*>("detectionList")->text().contains("person   82.0%"));
  const double source_aspect = static_cast<double>(frame.width()) / frame.height();
  const double shown_aspect = static_cast<double>(displayed.width()) / displayed.height();
  assert(std::abs(source_aspect - shown_aspect) < 0.02);
  assert(preview->rect().contains(QRect(QPoint(0, 0), displayed.size())));
  // 板卡的 4:3 画面应占实际 HDMI 屏幕面积的三分之二以上。
  assert(dashboard.size() == QSize(1024, 600));
  if (frame.width() * 3 == frame.height() * 4) {
    assert(displayed.width() * displayed.height() * 3 >= dashboard.width() * dashboard.height() * 2);
  }
  savePreview(dashboard, "/tmp/wevst-dashboard.png");

  dashboard.updateFrame(frame, QStringList(), 4.0, 140.0, false);
  assert(dashboard.findChild<QLabel*>("receiverStatus")->text() == "本地运行");
  assert(dashboard.findChild<QLabel*>("detectionList")->text() == "暂无检测目标");

  assert(dashboard.findChild<QLabel*>("detectionCountValue")->text() == "0");
  dashboard.resize(800, 600);
  app.processEvents();
  dashboard.updateFrame(frame, QStringList(), 4.0, 140.0, false);
  assert(dashboard.width() == 800 && dashboard.height() == 600);
  savePreview(dashboard, "/tmp/wevst-dashboard-small.png");

  dashboard.showFullScreen();
  dashboard.findChild<QPushButton*>("returnToDesktop")->click();
  restoreFromDesktop(dashboard);
  assert(dashboard.findChild<QLabel*>("inferenceFpsValue")->text() == "4.0");
  dashboard.close();
  restoreFromDesktop(dashboard);

  dashboard.showError("测试错误：摄像头已停止");
  assert(dashboard.findChild<QLabel*>("cameraStatus")->text() == "采集停止");
  assert(dashboard.findChild<QLabel*>("inferenceFpsValue")->text() == "—");
  assert(dashboard.findChild<QLabel*>("videoPreview")->text().contains("测试错误"));
  // 取消后仍能操作窗口，确认后正常结束主事件循环。
  auto* stop = dashboard.findChild<QPushButton*>("stopMonitor");
  QTimer::singleShot(0, [] {
    auto* dialog = qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
    assert(dialog && dialog->defaultButton()->text() == "取消");
    dialog->defaultButton()->click();
  });
  stop->click();
  assert(dashboard.isVisible() && !dashboard.isMinimized());
  QTimer::singleShot(0, [stop] {
    QTimer::singleShot(0, [] {
      auto* dialog = qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
      assert(dialog);
      for (auto* button : dialog->buttons()) {
        if (dialog->buttonRole(button) == QMessageBox::DestructiveRole) {
          button->click();
          return;
        }
      }
      assert(false);
    });
    stop->click();
  });
  QTimer::singleShot(3000, [] { QApplication::exit(2); });
  return app.exec();
}
