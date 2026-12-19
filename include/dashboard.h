#ifndef WEVST_DASHBOARD_H
#define WEVST_DASHBOARD_H

#include <functional>

#include <QImage>
#include <QStringList>
#include <QWidget>

#include "intrusion_alarm.h"

class QLabel;
class QPushButton;
class AlarmPreview;

// Qt 主线程只显示已完成的检测快照，不访问摄像头或 RKNN。
class Dashboard : public QWidget {
 public:
  explicit Dashboard(const QString& model = QString(),
                     const QString& receiver = QString(), QWidget* parent = nullptr);
  void updateFrame(const QImage& frame, const QStringList& detections,
                   double fps, double npu_ms, bool connected, const AlarmState& alarm = {});
  std::function<void(const AlarmConfig&)> alarmRequested;
  void showError(const QString& message);

 protected:
  void closeEvent(QCloseEvent* event) override;

 private:
  void requestAlarm(const AlarmConfig& config);
  AlarmPreview* preview_;
  QPushButton* toggle_;
  QPushButton* edit_;
  QPushButton* clear_zone_;
  bool pending_ = false;
  QLabel* fps_;
  QLabel* npu_;
  QLabel* count_;
  QLabel* camera_status_;
  QLabel* receiver_status_;
  QLabel* detections_;
  QLabel* updated_;
};

#endif
