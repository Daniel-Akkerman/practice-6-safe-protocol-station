#include "uavsimulator.h"
#include "flightlogic.h"
#include <QDateTime>
#include <QNetworkDatagram>
#include <QRandomGenerator>
#include <algorithm>

using namespace MyProtocol;

UavSimulator::UavSimulator(QObject *parent) : QObject(parent)
{
    timer_.setTimerType(Qt::PreciseTimer);
    timer_.setInterval(100);
    connect(&timer_, &QTimer::timeout, this, &UavSimulator::transmit);
    connect(&socket_, &QUdpSocket::readyRead, this, &UavSimulator::readCommands);
}

bool UavSimulator::start(quint16 sourcePort, quint16 stationPort)
{
    if (isRunning())
        return true;
    if (!socket_.bind(QHostAddress::LocalHost, sourcePort, QUdpSocket::DontShareAddress)) {
        emit logged("Не удалось открыть UDP: " + socket_.errorString());
        return false;
    }
    stationPort_ = stationPort;
    timer_.start();
    transmit();
    emit logged(QString("Телеметрия запущена на UDP %1").arg(stationPort_));
    return true;
}

void UavSimulator::stop()
{
    timer_.stop();
    socket_.close();
    emit logged("Эмулятор отключён");
}

void UavSimulator::pauseTelemetry(bool pause)
{
    if (!isRunning())
        return;
    if (pause)
        timer_.stop();
    else
        timer_.start();
    emit logged(pause ? "Пауза телеметрии · сокет отвечает на команды" : "Передача телеметрии возобновлена");
}

void UavSimulator::transmit()
{
    if (!hold_)
        altitude_ += std::clamp(target_ - altitude_, -0.8, 0.8);
    Sample v{QDateTime::currentMSecsSinceEpoch(), 55.752220, 37.615560, altitude_, sensorFault_};
    if (invalid_ > 0) {
        v.latitude = 999.0;
        --invalid_;
    }
    if (jump_) {
        v.altitude = 800;
        jump_ = false;
    }
    if (skip_ > 0) {
        ++seq_;
        --skip_;
        return;
    }
    send(Telemetry, serialize(v));
}

void UavSimulator::send(Type type, const QByteArray &payload)
{
    auto bytes = encode({seq_++, Vehicle, type, payload});
    if (type == Telemetry && corrupt_) {
        bytes[9] = bytes.at(9) ^ 1;
        corrupt_ = false;
    }
    socket_.writeDatagram(bytes, QHostAddress::LocalHost, stationPort_);
}

void UavSimulator::readCommands()
{
    while (socket_.hasPendingDatagrams()) {
        const auto packet = socket_.receiveDatagram();
        if (packet.senderAddress() != QHostAddress::LocalHost || packet.senderPort() != stationPort_)
            continue;
        QString error;
        const auto frame = decode(packet.data(), error);
        if (!frame || frame->system != Station || frame->type != Command)
            continue;
        const auto req = request(frame->payload);
        emit commandReceived(req);
        if (!history_.contains(req.id)) {
            bool accepted = false;
            switch (req.action) {
            case Action::Arm:
                armed_ = accepted = !sensorFault_;
                break;
            case Action::Takeoff:
                accepted = armed_ && !sensorFault_ && req.altitude >= 10 && req.altitude <= 500;
                if (accepted)
                    target_ = req.altitude;
                break;
            case Action::Return: accepted = !sensorFault_ && armed_; break;
            case Action::Land: case Action::Stop:
                target_ = 0;
                armed_ = false;
                accepted = true;
                break;
            case Action::Parameters: accepted = true; break;
            }
            const int value = req.action == Action::Parameters ? TelemetryValidator::maxClimbRate : 0;
            history_.insert(req.id, {req.id, req.action, accepted, value});
            historyOrder_.enqueue(req.id);
            if (historyOrder_.size() > 64)
                history_.remove(historyOrder_.dequeue());
        }
        const bool loss = LinkMonitor::isCritical(req.action) &&
            (ackPolicy_ == AckPolicy::Never ||
            (ackPolicy_ == AckPolicy::RandomHalf && QRandomGenerator::global()->bounded(2) == 0));
        const auto result = history_.value(req.id);
        if (!loss)
            send(Ack, serialize(result));
        emit logged(actionName(req.action) + (loss ? " · ACK пропущен" :
            result.accepted ? " · ACK принятия отправлен" : " · ACK отказа отправлен"));
    }
}
