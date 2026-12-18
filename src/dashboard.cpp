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
#include <QPushButton>
#include <QScrollArea>
#include <QShortcut>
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
  preview_ = text("正在初始化…", "videoPreview", this);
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

  QFrame* targets = panel(controls);
  QVBoxLayout* targets_layout = new QVBoxLayout(targets);
  targets_layout->setContentsMargins(16, 14, 16, 14);
  targets_layout->setSpacing(10);
  QHBoxLayout* result_header = new QHBoxLayout;
  result_header->addWidget(text("检测目标", "heading", targets));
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

void Dashboard::updateFrame(const QImage& frame, const QStringList& detections,
                            double fps, double npu_ms, bool connected) {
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
