#include "mainwindow.h"
#include "ui_mainwindow.h"
#include <QDoubleSpinBox>
#include <QGridLayout>
#include <QGroupBox>
#include <QLabel>
#include <QListWidget>
#include <QPushButton>
#include <QTime>

using MyProtocol::Action;

MainWindow::MainWindow()
{
    Ui::StationWindow ui;
    ui.setupUi(this);
    setWindowTitle("Практика №6 · Надёжность наземной станции");
    auto *layout = ui.stationLayout;
    auto *title = new QLabel("Наземная станция · MyProtocol");
    title->setStyleSheet("font-size: 24px; font-weight: bold;");
    layout->addWidget(title);
    auto *top = new QHBoxLayout;
    open_ = new QPushButton("Открыть UDP · 14640");
    close_ = new QPushButton("Закрыть канал");
    link_ = new QLabel;
    top->addWidget(open_);
    top->addWidget(close_);
    top->addWidget(link_, 1);
    layout->addLayout(top);
    mode_ = new QLabel;
    mode_->setStyleSheet("font-size: 21px; font-weight: bold;");
    telemetry_ = new QLabel;
    quality_ = new QLabel;
    for (auto *label : {mode_, telemetry_, quality_})
        layout->addWidget(label);

    auto *actions = new QGroupBox("Команды борта 1");
    auto *grid = new QGridLayout(actions);
    target_ = new QDoubleSpinBox;
    target_->setRange(10, 500);
    target_->setSingleStep(10);
    target_->setDecimals(0);
    target_->setValue(50);
    target_->setSuffix(" м");
    grid->addWidget(new QLabel("Цель взлёта"), 0, 0);
    grid->addWidget(target_, 0, 1);
    const QList<Action> commands{Action::Arm, Action::Takeoff, Action::Return,
        Action::Land, Action::Stop, Action::Parameters};
    for (int i = 0; i < commands.size(); ++i) {
        const auto action = commands.at(i);
        auto *button = new QPushButton(MyProtocol::actionName(action));
        grid->addWidget(button, 1 + i / 3, i % 3);
        buttons_.insert(action, button);
        connect(button, &QPushButton::clicked, this, [this, action] { manager_.execute(action, target_->value()); });
    }
    result_ = new QLabel("Команды ещё не отправлялись");
    grid->addWidget(result_, 3, 0, 1, 3);
    layout->addWidget(actions);
    layout->addWidget(new QLabel("Журнал событий"));
    log_ = new QListWidget;
    layout->addWidget(log_, 1);
    connect(open_, &QPushButton::clicked, this, [this] { manager_.start(); });
    connect(close_, &QPushButton::clicked, &manager_, &MyProtocolManager::stop);
    connect(&manager_, &MyProtocolManager::updated, this, &MainWindow::refresh);
    connect(&manager_, &MyProtocolManager::commandStatus, this, [this](const QString &status, int tone) {
        result_->setText(status);
        result_->setStyleSheet(tone < 0 ? "color: #a82d36" : tone > 0 ? "color: #147052" : "color: #81530b");
    });
    connect(&manager_, &MyProtocolManager::logged, this, [this](const QString &severity, int id, const QString &message) {
        auto *item = new QListWidgetItem(QString("%1 · %2 · sysid %3 · %4")
            .arg(QTime::currentTime().toString("HH:mm:ss.zzz"), severity).arg(id).arg(message));
        if (severity == "critical")
            item->setForeground(QColor("#a82d36"));
        log_->insertItem(0, item);
        if (log_->count() > 200)
            delete log_->takeItem(200);
    });
    resize(960, 580);
    refresh();
}

void MainWindow::refresh()
{
    const auto state = manager_.linkState();
    const QMap<LinkState, QString> colors{{LinkState::Normal,"#147052"}, {LinkState::Degraded,"#81530b"},
        {LinkState::Lost,"#a82d36"}, {LinkState::Recovering,"#245d9d"}};
    link_->setText(LinkMonitor::name(state) + (manager_.quarantined() ? " · Данные недоверенные" : ""));
    link_->setStyleSheet(QString("font-weight: bold; color: %1").arg(colors.value(state)));
    const auto mode = manager_.mode();
    mode_->setText("Режим · " + FlightStateMachine::name(mode));
    mode_->setStyleSheet(QString("font-size: 21px; font-weight: bold; color: %1").arg(
        mode == FlightMode::Fault ? "#a82d36" : mode == FlightMode::Idle ? "#526577" :
        mode == FlightMode::Armed ? "#81530b" : "#147052"));
    const auto &v = manager_.telemetry();
    telemetry_->setText(v ? QString("Широта %1° · Долгота %2° · Высота %3 м")
        .arg(v->latitude, 0, 'f', 6).arg(v->longitude, 0, 'f', 6).arg(v->altitude, 0, 'f', 1)
        : QString("Телеметрия ожидается"));
    const auto &q = manager_.quality();
    quality_->setText(QString("Получено %1 · Принято %2 · Ошибок пакета %3 · Отклонено %4 (%5 %) · Потеряно %6")
        .arg(q.received).arg(q.accepted).arg(q.damaged).arg(q.rejected)
        .arg(q.received ? q.rejected * 100.0 / q.received : 0.0, 0, 'f', 1).arg(q.lost));
    open_->setEnabled(!manager_.isOpen());
    close_->setEnabled(manager_.isOpen());
    for (auto it = buttons_.cbegin(); it != buttons_.cend(); ++it)
        it.value()->setEnabled(manager_.commandEnabled(it.key()));
}
