#include "uavsimulator.h"
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QGridLayout>
#include <QLabel>
#include <QListWidget>
#include <QPushButton>
#include <QVBoxLayout>

int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    QWidget window;
    window.setWindowTitle("Практика №6 · Эмулятор MyProtocol");
    auto *layout = new QVBoxLayout(&window);
    layout->addWidget(new QLabel("Борт 1 · UDP 14651 → 127.0.0.1:14640"));
    auto *grid = new QGridLayout;
    layout->addLayout(grid);
    UavSimulator simulator;
    auto edge = [&](const QString &text, int row, int col, auto slot) {
        auto *button = new QPushButton(text);
        grid->addWidget(button, row, col);
        QObject::connect(button, &QPushButton::clicked, &simulator, slot);
    };
    auto *pause = new QCheckBox("Пауза телеметрии");
    edge("Запустить", 0, 0, [&] {
        if (simulator.start())
            simulator.pauseTelemetry(pause->isChecked());
    });
    edge("Отключить", 0, 1, &UavSimulator::stop);
    edge("Испортить координаты", 1, 0, [&simulator] { simulator.invalidCoordinates(); });
    edge("Три ошибочных пакета", 1, 1, [&simulator] { simulator.invalidCoordinates(3); });
    edge("Прыжок высоты", 2, 0, &UavSimulator::jumpAltitude);
    edge("Повредить пакет", 2, 1, &UavSimulator::corruptNextPacket);
    edge("Пропустить два пакета", 3, 0, [&simulator] { simulator.skipPackets(2); });
    auto *fault = new QCheckBox("Отказ сенсора");
    auto *hold = new QCheckBox("Не набирать высоту");
    grid->addWidget(pause, 3, 1);
    grid->addWidget(fault, 4, 0);
    grid->addWidget(hold, 4, 1);
    auto *ack = new QComboBox;
    ack->addItems({"ACK: вероятность ответа 50 %", "ACK: всегда отвечать", "ACK: не отвечать на критичные команды"});
    layout->addWidget(ack);
    QObject::connect(ack, &QComboBox::currentIndexChanged, &simulator, [&simulator](int index) {
        simulator.setAckPolicy(UavSimulator::AckPolicy(index));
    });
    QObject::connect(pause, &QCheckBox::toggled, &simulator, &UavSimulator::pauseTelemetry);
    QObject::connect(fault, &QCheckBox::toggled, &simulator, &UavSimulator::setSensorFault);
    QObject::connect(hold, &QCheckBox::toggled, &simulator, &UavSimulator::setAltitudeHold);
    auto *log = new QListWidget;
    layout->addWidget(log);
    QObject::connect(&simulator, &UavSimulator::logged, log, [log](const QString &message) {
        log->insertItem(0, message);
        if (log->count() > 100)
            delete log->takeItem(100);
    });
    window.resize(590, 450);
    window.show();
    return app.exec();
}
