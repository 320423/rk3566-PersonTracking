#include "dashboard.h"

#include <QApplication>
#include <QCloseEvent>
#include <QDBusConnection>
#include <QDateTime>
#include <QFont>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPainter>
#include <QPushButton>
#include <QScrollArea>
#include <QShortcut>
#include <QStyle>
#include <QTimer>
#include <QVBoxLayout>

namespace {
QLabel* text(const QString& value, const char* name, QWidget* parent) {
  QLabel* label = new QLabel(value, parent);
  label->setObjectName(name);
  label->setTextFormat(Qt::PlainText);
  return label;
}

QFrame* panel(QWidget* parent) {
  QFrame* frame = new QFrame(parent);
  frame->setObjectName("panel");
  return frame;
}

QLabel* addRow(QVBoxLayout* column, const QString& title, const char* name) {
  QHBoxLayout* row = new QHBoxLayout;
  row->addWidget(text(title, "muted", column->parentWidget()));
  row->addStretch();
  QLabel* value = text("—", name, column->parentWidget());
  row->addWidget(value);
  column->addLayout(row);
  return value;
}
}  // namespace

// 叠层只在预览的实际图像范围内绘制，黑边不参与坐标换算。
class AlarmPreview : public QLabel {
 public:
  explicit AlarmPreview(QWidget* parent) : QLabel("正在初始化…", parent) {
    zone_feedback_.setSingleShot(true);
    connect(&zone_feedback_, &QTimer::timeout, this, [this] { update(); });
  }
  AlarmState alarm;
  std::function<void(AlarmZone)> selected;

  void edit(bool enabled) {
    editing_ = enabled;
    if (enabled) zone_feedback_.stop();
    dragging_ = false;
    too_small_ = false;
    setCursor(enabled ? Qt::CrossCursor : Qt::ArrowCursor);
    update();
  }

  void showZone(bool changed) {
    if (changed) zone_feedback_.start(2500);
    else zone_feedback_.stop();
    update();
  }

 protected:
  void paintEvent(QPaintEvent* event) override {
    QLabel::paintEvent(event);
    if (!editing_ && !alarm.config.enabled && !zone_feedback_.isActive()) return;
    const auto image = videoRect();
    if (image.isEmpty()) return;
    QPainter painter(this);
    painter.setClipRect(image);
    const QColor color(alarm.active ? "#ff5159" : "#45d7cd");
    const auto& z = alarm.config.zone;
    auto pixel = [&](int x, int y) {
      return image.topLeft() + QPoint(qRound(x * image.width() / 1000.0),
                                      qRound(y * image.height() / 1000.0));
    };
    if (!z.empty()) {
      painter.setPen(QPen(color, alarm.active ? 4 : 2, alarm.active ? Qt::SolidLine : Qt::DashLine));
      painter.drawRect(QRect(pixel(z.left, z.top), pixel(z.right, z.bottom) - QPoint(1, 1))
                       .adjusted(1, 1, -1, -1));
    }
    if (dragging_) {
      painter.setPen(QPen(Qt::white, 2, Qt::DashLine));
      painter.setBrush(QColor(69, 215, 205, 45));
      painter.drawRect(QRect(start_, end_).normalized());
    }
    if (alarm.active || editing_ || zone_feedback_.isActive()) {
      QString message = alarm.active ? "入侵警报" : "";
      if (editing_) {
        if (!message.isEmpty()) message += "  ·  ";
        message += too_small_ ? "区域过小，请重新拖动" : "拖动划定警戒区";
      } else if (z.empty()) {
        message = "警戒区已清除，警报已关";
      } else if (!alarm.active) {
        message = alarm.config.enabled ? "警戒区已更新" : "警戒区已更新，警报已关";
      }
      const QRect tag(image.topLeft() + QPoint(10, 10),
                      QSize(painter.fontMetrics().horizontalAdvance(message) + 24, 32));
      painter.fillRect(tag, alarm.active ? QColor("#bd2534") : QColor("#136961"));
      painter.setPen(Qt::white);
      painter.drawText(tag, Qt::AlignCenter, message);
    }
  }

  void mousePressEvent(QMouseEvent* event) override {
    if (!editing_ || event->button() != Qt::LeftButton || !videoRect().contains(event->pos())) return;
    start_ = end_ = event->pos();
    dragging_ = true;
    too_small_ = false;
    update();
  }
  void mouseMoveEvent(QMouseEvent* event) override {
    if (!dragging_) return;
    const auto image = videoRect();
    end_ = QPoint(qBound(image.left(), event->x(), image.right()),
                  qBound(image.top(), event->y(), image.bottom()));
    update();
  }
  void mouseReleaseEvent(QMouseEvent* event) override {
    if (!dragging_ || event->button() != Qt::LeftButton) return;
    mouseMoveEvent(event);
    dragging_ = false;
    const auto image = videoRect();
    if (image.isEmpty()) return;
    const auto rect = QRect(start_, end_).normalized().translated(-image.topLeft());
    const AlarmZone zone{qRound(1000.0 * rect.left() / image.width()),
                         qRound(1000.0 * rect.top() / image.height()),
                         qRound(1000.0 * (rect.right() + 1) / image.width()),
                         qRound(1000.0 * (rect.bottom() + 1) / image.height())};
    too_small_ = !zone.valid();
    if (!too_small_) selected(zone);
    update();
  }

 private:
  QRect videoRect() const {
    const auto size = property("pixmap").value<QPixmap>().size();
    return QStyle::alignedRect(layoutDirection(), Qt::AlignCenter, size, contentsRect());
  }
  bool editing_ = false, dragging_ = false, too_small_ = false;
  QTimer zone_feedback_;
  QPoint start_, end_;
};

Dashboard::Dashboard(const QString& model, const QString& receiver, QWidget* parent)
    : QWidget(parent) {
  setWindowTitle("WEVST · 边缘视觉控制台");
  resize(1024, 600);
  setMinimumSize(800, 600);
  setFont(QFont("Noto Sans CJK SC", 10));
  setStyleSheet(R"(
    QWidget { background: #0c1118; color: #e5edf5; }
    QFrame#panel { background: #131c27; border: 1px solid #263241; border-radius: 10px; }
    QFrame#panel QLabel, QScrollArea, QScrollArea QWidget { background: transparent; }
    QLabel { font-size: 15px; }
    QLabel#muted, QLabel#clock { color: #a4b5c9; font-size: 14px; }
    QLabel#heading { font-size: 16px; font-weight: 600; }
    QLabel#brand { color: #b2e875; font-size: 20px; font-weight: 700; }
    QLabel#inferenceFpsValue, QLabel#inferenceTimeValue { font-size: 18px; font-weight: 600; }
    QLabel#detectionCountValue { color: #b2e875; font-size: 18px; font-weight: 600; }
    QLabel#videoPreview { background: #070b10; color: #c2cedb; font-size: 18px; }
    QFrame#divider { background: #2b3849; }
    QPushButton { background: #1a2634; border: 1px solid #334457; border-radius: 7px;
                  padding: 8px 16px; color: #c2cedb; }
    QPushButton:hover { background: #26384c; color: white; }
    QPushButton#alarmToggle, QPushButton#alarmEdit, QPushButton#alarmClear {
        font-size: 14px; padding: 7px 3px; }
    QPushButton:disabled { color: #778798; }
    QPushButton#alarmToggle:checked, QPushButton#alarmEdit:checked {
        background: #153d3c; border-color: #328e88; color: #77e5d9; }
    QPushButton#returnToDesktop { background: #b2e875; color: #142013; border: none;
                                  font-weight: 600; padding: 9px 10px; }
    QPushButton#returnToDesktop:hover { background: #c6f39a; }
    QPushButton#stopMonitor { padding: 8px 10px; }
    QScrollArea { border: none; }
    QScrollBar:vertical { background: transparent; width: 6px; }
    QScrollBar::handle:vertical { background: #3b4c5e; border-radius: 3px; min-height: 20px; }
    QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical { height: 0; }
  )");

  // 1024×600 屏幕留出 768×576 给 4:3 视频，状态和操作集中在右侧。
  QHBoxLayout* root = new QHBoxLayout(this);
  root->setContentsMargins(12, 12, 12, 12);
  root->setSpacing(12);
  preview_ = new AlarmPreview(this);
  preview_->setObjectName("videoPreview");
  preview_->setTextFormat(Qt::PlainText);
  preview_->setAlignment(Qt::AlignCenter);
  preview_->setWordWrap(true);
  preview_->setMinimumSize(1, 1);
  preview_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Ignored);
  root->addWidget(preview_, 1);

  QWidget* controls = new QWidget(this);
  controls->setFixedWidth(220);
  root->addWidget(controls);
  QVBoxLayout* sidebar = new QVBoxLayout(controls);
  sidebar->setContentsMargins(0, 0, 0, 0);
  sidebar->setSpacing(12);
  QHBoxLayout* header = new QHBoxLayout;
  header->addWidget(text("WEVST", "brand", controls));
  header->addStretch();
  updated_ = text("--:--:--", "clock", controls);
  header->addWidget(updated_);
  sidebar->addLayout(header);

  QFrame* status = panel(controls);
  QVBoxLayout* status_layout = new QVBoxLayout(status);
  status_layout->setContentsMargins(16, 14, 16, 14);
  status_layout->setSpacing(10);
  camera_status_ = addRow(status_layout, "摄像头", "cameraStatus");
  receiver_status_ = addRow(status_layout, "接收端", "receiverStatus");
  receiver_status_->setToolTip(receiver);
  QFrame* divider = new QFrame(status);
  divider->setObjectName("divider");
  divider->setFixedHeight(1);
  status_layout->addWidget(divider);
  fps_ = addRow(status_layout, "检测 FPS", "inferenceFpsValue");
  npu_ = addRow(status_layout, "NPU 耗时", "inferenceTimeValue");
  npu_->setToolTip(model);
  sidebar->addWidget(status);

  auto* alarm_controls = new QHBoxLayout;
  alarm_controls->setSpacing(5);
  toggle_ = new QPushButton("警报已关", controls);
  toggle_->setObjectName("alarmToggle");
  toggle_->setCheckable(true);
  toggle_->setEnabled(false);
  toggle_->setToolTip("开启或关闭警戒区内的人员入侵警报");
  edit_ = new QPushButton("划定区域", controls);
  edit_->setObjectName("alarmEdit");
  edit_->setCheckable(true);
  edit_->setEnabled(false);
  clear_zone_ = new QPushButton("清除区域", controls);
  clear_zone_->setObjectName("alarmClear");
  clear_zone_->setToolTip("清除已保存的警戒区并关闭入侵警报");
  clear_zone_->setEnabled(false);
  connect(clear_zone_, &QPushButton::clicked, this, [this] {
    auto request = preview_->alarm.config;
    request.enabled = false;
    request.zone = {};
    requestAlarm(request);
  });
  connect(toggle_, &QPushButton::clicked, this, [this](bool checked) {
    AlarmConfig request = preview_->alarm.config;
    request.enabled = checked;
    requestAlarm(request);
  });
  connect(edit_, &QPushButton::toggled, this, [this](bool editing) {
    edit_->setText(editing ? "取消划区" : "划定区域");
    clear_zone_->setEnabled(!editing && !pending_ && !preview_->alarm.config.zone.empty());
    preview_->edit(editing);
  });
  preview_->selected = [this](AlarmZone zone) {
    auto request = preview_->alarm.config;
    request.zone = zone;
    requestAlarm(request);
  };
  alarm_controls->addWidget(toggle_, 1);
  alarm_controls->addWidget(edit_, 1);
  alarm_controls->addWidget(clear_zone_, 1);
  sidebar->addLayout(alarm_controls);

  QFrame* targets = panel(controls);
  QVBoxLayout* targets_layout = new QVBoxLayout(targets);
  targets_layout->setContentsMargins(16, 14, 16, 14);
  targets_layout->setSpacing(10);
  QHBoxLayout* result_header = new QHBoxLayout;
  result_header->addWidget(text("监控目标", "heading", targets));
  result_header->addStretch();
  count_ = text("—", "detectionCountValue", targets);
  result_header->addWidget(count_);
  targets_layout->addLayout(result_header);
  QScrollArea* scroll = new QScrollArea(targets);
  scroll->setWidgetResizable(true);
  scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
  detections_ = text("暂无检测目标", "detectionList", targets);
  detections_->setWordWrap(true);
  detections_->setAlignment(Qt::AlignLeft | Qt::AlignTop);
  scroll->setWidget(detections_);
  targets_layout->addWidget(scroll, 1);
  sidebar->addWidget(targets, 1);
  QHBoxLayout* actions = new QHBoxLayout;
  actions->setSpacing(8);
  QPushButton* back = new QPushButton("返回桌面", controls);
  back->setObjectName("returnToDesktop");
  connect(back, &QPushButton::clicked, this, &QWidget::showMinimized);
  actions->addWidget(back, 1);
  QPushButton* stop = new QPushButton("停止监控", controls);
  stop->setObjectName("stopMonitor");
  connect(stop, &QPushButton::clicked, this, [this] {
    QMessageBox dialog(QMessageBox::Question, "停止监控", "停止采集、检测和视频传输？",
                       QMessageBox::NoButton, this);
    QPushButton* cancel = dialog.addButton("取消", QMessageBox::RejectRole);
    QPushButton* confirm = dialog.addButton("停止监控", QMessageBox::DestructiveRole);
    dialog.setDefaultButton(cancel);
    dialog.setEscapeButton(cancel);
    dialog.exec();
    if (dialog.clickedButton() == confirm) QApplication::quit();
  });
  actions->addWidget(stop);
  sidebar->addLayout(actions);
  connect(new QShortcut(QKeySequence(Qt::Key_Escape), this), &QShortcut::activated,
          this, &QWidget::showMinimized);
  connect(new QShortcut(QKeySequence(Qt::Key_Q), this), &QShortcut::activated,
          this, &QWidget::showMinimized);

  // 桌面入口再次打开时唤回原窗口，工作线程始终持有同一个摄像头。
  QDBusConnection::sessionBus().connect(QString(), "/org/wevst/Monitor",
      "org.wevst.Monitor", "Show", this, SLOT(showFullScreen()));
}

void Dashboard::closeEvent(QCloseEvent* event) {
  event->ignore();
  showMinimized();
}

void Dashboard::requestAlarm(const AlarmConfig& config) {
  edit_->setChecked(false);
  if (!alarmRequested || (config.zone == preview_->alarm.config.zone &&
                          config.enabled == preview_->alarm.config.enabled)) return;
  pending_ = true;
  toggle_->setText("设置中…");
  toggle_->setEnabled(false);
  edit_->setEnabled(false);
  clear_zone_->setEnabled(false);
  alarmRequested(config);
}

void Dashboard::updateFrame(const QImage& frame, const QStringList& detections,
                            double fps, double npu_ms, bool connected, const AlarmState& alarm) {
  if (alarm.config.revision != preview_->alarm.config.revision) {
    pending_ = false;
    edit_->setChecked(false);
    preview_->showZone(!(alarm.config.zone == preview_->alarm.config.zone));
  }
  if (alarm.active != preview_->alarm.active) {
    toggle_->setStyleSheet(alarm.active ?
        "QPushButton#alarmToggle:checked { background: #bd2534; border-color: #ff6970; color: white; }" : "");
  }
  preview_->alarm = alarm;
  if (!pending_) {
    const bool has_zone = !alarm.config.zone.empty();
    toggle_->setEnabled(has_zone);
    edit_->setEnabled(true);
    clear_zone_->setEnabled(has_zone && !edit_->isChecked());
    toggle_->setChecked(alarm.config.enabled);
    toggle_->setText(!has_zone ? "未划区" : alarm.active ? "关闭警报" :
                     alarm.config.enabled ? "警报已开" : "警报已关");
  }
  preview_->setPixmap(QPixmap::fromImage(frame).scaled(
      preview_->size(), Qt::KeepAspectRatio, Qt::SmoothTransformation));
  camera_status_->setText("采集中");
  camera_status_->setStyleSheet("color: #b2e875;");
  fps_->setText(fps > 0 ? QString::number(fps, 'f', 1) : "—");
  npu_->setText(QString::number(npu_ms, 'f', 0) + " ms");
  count_->setText(QString::number(detections.size()));
  receiver_status_->setText(connected ? "已连接" : "本地运行");
  receiver_status_->setStyleSheet(connected ? "color: #b2e875;" : "color: #f1bf77;");
  detections_->setText(detections.isEmpty() ? "暂无检测目标" : detections.join("\n\n"));
  updated_->setText(QDateTime::currentDateTime().toString("HH:mm:ss"));
}

void Dashboard::showError(const QString& message) {
  edit_->setChecked(false);
  edit_->setEnabled(false);
  clear_zone_->setEnabled(false);
  toggle_->setChecked(false);
  toggle_->setEnabled(false);
  toggle_->setText("警报停用");
  preview_->alarm = {};
  preview_->clear();
  preview_->setText(message);
  camera_status_->setText("采集停止");
  camera_status_->setStyleSheet("color: #f1bf77;");
  fps_->setText("—");
  npu_->setText("—");
  count_->setText("—");
  detections_->setText("暂无检测目标");
  receiver_status_->setText("已停止");
  receiver_status_->setStyleSheet("color: #f1bf77;");
  updated_->setText("--:--:--");
}
