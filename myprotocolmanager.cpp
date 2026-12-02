#include "myprotocolmanager.h"
#include <QDateTime>
#include <QNetworkDatagram>
#include <cmath>

using namespace MyProtocol;

MyProtocolManager::MyProtocolManager(int takeoffTimeout, int quarantineTimeout)
    : flight_(takeoffTimeout), quarantineTimeout_(quarantineTimeout)
{
    connect(&socket_, &QUdpSocket::readyRead, this, &MyProtocolManager::readDatagrams);
    connect(&watchdog_, &QTimer::timeout, this, &MyProtocolManager::check);
    connect(&tracker_, &CommandTracker::send, this, &MyProtocolManager::onSend);
    connect(&tracker_, &CommandTracker::finished, this, &MyProtocolManager::onFinished);
    connect(&flight_, &FlightStateMachine::transitionRejected, this, &MyProtocolManager::reject);
    connect(&flight_, &FlightStateMachine::modeChanged, this, [this](FlightMode mode, const QString &reason) {
        const auto text = FlightStateMachine::name(mode) + (reason.isEmpty() ? QString() : " · " + reason);
        emit logged(mode == FlightMode::Fault ? "critical" : "info", Vehicle, text);
        if (mode == FlightMode::Fault)
            emit commandStatus(text, -1);
        emit updated();
    });
    connect(&link_, &LinkMonitor::changed, this, [this](LinkState state) {
        const QString text = state == LinkState::Normal ? "Normal · связь восстановлена" : LinkMonitor::name(state);
        emit logged(state == LinkState::Lost ? "critical" : state == LinkState::Degraded ? "warning" : "info", Vehicle, text);
        if (state == LinkState::Lost) {
            lastSequence_ = -1;
            tracker_.cancel("Связь потеряна");
        }
        emit updated();
    });
}

bool MyProtocolManager::isOpen() const { return socket_.state() == QAbstractSocket::BoundState; }
quint16 MyProtocolManager::localPort() const { return socket_.localPort(); }

bool MyProtocolManager::start(quint16 port, quint16 peer)
{
    if (isOpen())
        return true;
    if (!socket_.bind(QHostAddress::LocalHost, port, QUdpSocket::DontShareAddress)) {
        reject("Не удалось открыть UDP: " + socket_.errorString());
        return false;
    }
    peerPort_ = peer;
    clock_.start();
    watchdog_.start(100);
    emit logged("info", Station, QString("Открыт UDP %1").arg(localPort()));
    emit updated();
    return true;
}

void MyProtocolManager::stop()
{
    socket_.close();
    watchdog_.stop();
    tracker_.cancel("Канал закрыт");
    link_.reset();
    validator_.reset();
    badStreak_ = 0;
    lastSequence_ = -1;
    quarantineUntil_ = -1;
    telemetry_.reset();
    emit logged("info", Station, "Канал закрыт");
    emit updated();
}

bool MyProtocolManager::quarantined() const
{
    return quarantineUntil_ >= 0 && clock_.elapsed() < quarantineUntil_;
}

std::optional<FlightMode> MyProtocolManager::destination(Action action)
{
    switch (action) {
    case Action::Arm: return FlightMode::Armed;
    case Action::Takeoff: return FlightMode::Takeoff;
    case Action::Return: return FlightMode::Return;
    case Action::Stop: case Action::Land: return FlightMode::Land;
    case Action::Parameters: return {};
    }
    return {};
}

bool MyProtocolManager::commandEnabled(Action action) const
{
    if (!isOpen() || quarantined() || tracker_.waiting() || !link_.permits(action))
        return false;
    if (flight_.mode() == FlightMode::Fault && action != Action::Land)
        return false;
    const auto next = destination(action);
    return !next || flight_.canTransition(*next);
}

void MyProtocolManager::execute(Action action, double altitude)
{
    const auto next = destination(action);
    if (!next && action != Action::Parameters) {
        reject("Неизвестная команда");
        return;
    }
    if (!isOpen() || quarantined() || !link_.permits(action) || tracker_.waiting()) {
        reject("Команда недоступна при текущем состоянии канала или ожидается ACK");
        return;
    }
    if (flight_.mode() == FlightMode::Fault && action != Action::Land) {
        reject("В режиме Fault доступна только посадка");
        return;
    }
    if (next && !flight_.canTransition(*next)) {
        flight_.requestTransition(*next);
        return;
    }
    if (action == Action::Takeoff) {
        if (!std::isfinite(altitude) || altitude < 10 || altitude > 500) {
            reject("Допустимая высота взлёта: 10–500 м");
            return;
        }
        targetAltitude_ = altitude;
        takeoffAcknowledged_ = false;
        flight_.requestTransition(FlightMode::Takeoff, "Отправка команды");
    } else {
        altitude = 0;
    }
    tracker_.start(action, altitude);
    emit updated();
}

void MyProtocolManager::onSend(const Request &request, int attempt)
{
    if (!link_.permits(request.action) || quarantined()) {
        tracker_.cancel("Отправка заблокирована политикой канала");
        return;
    }
    const auto bytes = encode({sequence_++, Station, Command, serialize(request)});
    if (socket_.writeDatagram(bytes, QHostAddress::LocalHost, peerPort_) != bytes.size()) {
        tracker_.cancel("Ошибка отправки UDP");
        return;
    }
    const QString text = QString("%1 · попытка %2/3 · ожидание ACK").arg(actionName(request.action)).arg(attempt);
    emit logged("info", Vehicle, text);
    emit commandStatus(text, 0);
}

void MyProtocolManager::onFinished(Action action, bool accepted, const QString &message)
{
    if (action == Action::Takeoff) {
        takeoffAcknowledged_ = accepted && flight_.mode() == FlightMode::Takeoff;
        if (!accepted)
            flight_.rollbackTakeoff();
    } else if (accepted) {
        if (const auto next = destination(action))
            flight_.requestTransition(*next, "Получен ACK");
    }
    const QString status = actionName(action) + " · " + message;
    emit logged(accepted ? "info" : "warning", Vehicle, status);
    emit commandStatus(status, accepted ? 1 : -1);
    emit updated();
}

void MyProtocolManager::reject(const QString &reason)
{
    emit logged("warning", Vehicle, reason);
    emit commandStatus(reason, -1);
}

void MyProtocolManager::check()
{
    link_.check(clock_.elapsed());
    if (quarantineUntil_ >= 0 && !quarantined()) {
        quarantineUntil_ = -1;
        emit logged("info", Vehicle, "Карантин завершён · ожидаются корректные данные");
        emit updated();
    }
}

void MyProtocolManager::readDatagrams()
{
    while (socket_.hasPendingDatagrams()) {
        const auto datagram = socket_.receiveDatagram();
        if (datagram.senderAddress() != QHostAddress::LocalHost || datagram.senderPort() != peerPort_)
            continue;
        ++quality_.received;
        QString error;
        const auto frame = decode(datagram.data(), error);
        if (!frame || frame->system != Vehicle || frame->type == Command) {
            ++quality_.damaged;
            emit logged("warning", Vehicle, error.isEmpty() ? "Неожиданный отправитель или тип пакета" : error);
            continue;
        }
        if (lastSequence_ >= 0) {
            const int advance = (frame->seq - lastSequence_ + 65536) % 65536;
            if (advance == 0 || advance >= 32768)
                continue;
            if (advance > 1) {
                quality_.lost += advance - 1;
                emit logged("warning", Vehicle, QString("Пропущено по seq: %1").arg(advance - 1));
            }
        }
        lastSequence_ = frame->seq;
        if (frame->type == Ack) {
            ++quality_.accepted;
            tracker_.acknowledge(reply(frame->payload));
        } else {
            applyTelemetry(sample(frame->payload));
        }
    }
    emit updated();
}

void MyProtocolManager::applyTelemetry(const Sample &v)
{
    if (quarantined()) {
        ++quality_.rejected;
        return;
    }
    const auto reason = validator_.validate(v, QDateTime::currentMSecsSinceEpoch());
    if (!reason.isEmpty()) {
        ++quality_.rejected;
        emit logged("warning", Vehicle, reason);
        if (++badStreak_ == 3) {
            quarantineUntil_ = clock_.elapsed() + quarantineTimeout_;
            badStreak_ = 0;
            tracker_.cancel("Данные недоверенные");
            emit logged("critical", Vehicle, "Данные недоверенные · источник в карантине");
        }
        return;
    }
    ++quality_.accepted;
    badStreak_ = 0;
    telemetry_ = v;
    link_.onValidPacket(clock_.elapsed());
    if (v.fault && !faultSeen_ && flight_.mode() != FlightMode::Fault) {
        tracker_.cancel("Отказ сенсора");
        flight_.requestTransition(FlightMode::Fault, "Отказ сенсора");
    } else if (flight_.mode() == FlightMode::Takeoff && takeoffAcknowledged_ &&
               std::abs(v.altitude - targetAltitude_) <= 0.5) {
        flight_.requestTransition(FlightMode::Cruise, "Целевая высота достигнута");
    } else if (flight_.mode() == FlightMode::Land && v.altitude <= 0.05) {
        flight_.requestTransition(FlightMode::Idle, "Посадка завершена");
    }
    faultSeen_ = v.fault;
}
