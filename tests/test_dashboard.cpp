#include <cassert>
#include <cmath>

#include <QApplication>
#include <QElapsedTimer>
#include <QLabel>
#include <QMessageBox>
#include <QMouseEvent>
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
  AlarmState alarm;
  int requests = 0;
  dashboard.alarmRequested = [&](const AlarmConfig& request) {
    ++requests;
    alarm.config = request;
    ++alarm.config.revision;
    alarm.active = false;
  };
  auto* toggle = dashboard.findChild<QPushButton*>("alarmToggle");
  auto* edit = dashboard.findChild<QPushButton*>("alarmEdit");
  auto* clear = dashboard.findChild<QPushButton*>("alarmClear");
  auto present = [&] {
    dashboard.updateFrame(frame, {"person #1  38.0%"}, 9, 85, false, alarm);
    app.processEvents();
  };
  assert(toggle && edit && clear && clear->isEnabled() && !toggle->isChecked());
  toggle->click();
  assert(requests == 1 && alarm.config.enabled && !toggle->isEnabled());
  present();
  assert(toggle->isChecked() && toggle->isEnabled());
  edit->click();
  auto drag = [&](QPoint from, QPoint to) {
    QMouseEvent press(QEvent::MouseButtonPress, from, Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(preview, &press);
    QMouseEvent release(QEvent::MouseButtonRelease, to, Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
    QApplication::sendEvent(preview, &release);
  };
  drag({100, 100}, {101, 103});
  assert(edit->isChecked() && !clear->isEnabled() && requests == 1);
  const auto origin = preview->rect().center() - displayed.rect().center();
  drag(origin + QPoint(displayed.width() * 3 / 4 - 1, displayed.height() * 3 / 4 - 1),
       origin + QPoint(displayed.width() / 4, displayed.height() / 4));
  assert(!edit->isChecked() && requests == 2);
  const auto& zone = alarm.config.zone;
  assert(std::abs(zone.left - 250) <= 3 && std::abs(zone.top - 250) <= 3);
  assert(std::abs(zone.right - 750) <= 3 && std::abs(zone.bottom - 750) <= 3);
  alarm.active = true;
  present();
  assert(toggle->text() == "关闭警报");
  savePreview(dashboard, "/tmp/wevst-dashboard-alarm.png");
  toggle->click();
  present();
  assert(!alarm.config.enabled && !toggle->isChecked() && requests == 3);
  edit->click();
  edit->click();
  assert(clear->isEnabled() && requests == 3 && !zone.empty());
  clear->click();
  assert(!clear->isEnabled() && requests == 4 && zone.empty());
  present();
  assert(!toggle->isEnabled() && !clear->isEnabled() && edit->isEnabled());
  edit->click();
  drag({100, 100}, {250, 250});
  present();
  assert(zone.valid() && !alarm.config.enabled && toggle->isEnabled() && clear->isEnabled());
  toggle->click();
  alarm.active = true;
  present();
  clear->click();
  present();
  assert(!alarm.active && !alarm.config.enabled && zone.empty() && !toggle->isEnabled());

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
  assert(!toggle->isEnabled() && !edit->isEnabled() && !clear->isEnabled());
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
