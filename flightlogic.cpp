#include "flightlogic.h"
#include <QRandomGenerator>
#include <cmath>

FlightStateMachine::FlightStateMachine(int takeoffTimeout)
{
    watchdog_.setInterval(takeoffTimeout);
    watchdog_.setSingleShot(true);
    watchdog_.setTimerType(Qt::PreciseTimer);
    connect(&watchdog_, &QTimer::timeout, this, [this] {
        requestTransition(FlightMode::Fault, "Взлёт не завершён");
    });
}

bool FlightStateMachine::canTransition(FlightMode next) const
{
    using F = FlightMode;
    if (next == F::Fault)
        return mode_ != F::Fault;
    switch (mode_) {
    case F::Idle: return next == F::Armed;
    case F::Armed: return next == F::Takeoff || next == F::Land;
    case F::Takeoff: return next == F::Cruise || next == F::Land;
    case F::Cruise: return next == F::Return || next == F::Land;
    case F::Return: case F::Fault: return next == F::Land;
    case F::Land: return next == F::Idle;
    }
    return false;
}

bool FlightStateMachine::requestTransition(FlightMode next, const QString &reason)
{
    if (!canTransition(next)) {
        emit transitionRejected(QString("Переход %1 → %2 запрещён").arg(name(mode_), name(next)));
        return false;
    }
    change(next, reason);
    return true;
}

void FlightStateMachine::rollbackTakeoff()
{
    if (mode_ == FlightMode::Takeoff)
        change(FlightMode::Armed, "Взлёт не подтверждён");
}

void FlightStateMachine::change(FlightMode next, const QString &reason)
{
    watchdog_.stop();
    mode_ = next;
    if (next == FlightMode::Takeoff)
        watchdog_.start();
    emit modeChanged(next, reason);
}

QString FlightStateMachine::name(FlightMode mode)
{
    switch (mode) {
    case FlightMode::Idle: return "Idle";
    case FlightMode::Armed: return "Armed";
    case FlightMode::Takeoff: return "Takeoff";
    case FlightMode::Cruise: return "Cruise";
    case FlightMode::Return: return "Return";
    case FlightMode::Land: return "Land";
    case FlightMode::Fault: return "Fault";
    }
    return {};
}

QString TelemetryValidator::validate(const MyProtocol::Sample &v, qint64 now)
{
    if (!std::isfinite(v.latitude) || !std::isfinite(v.longitude) || !std::isfinite(v.altitude) ||
        std::abs(v.latitude) > 90 || std::abs(v.longitude) > 180 || v.altitude < 0 || v.altitude > 5000)
        return "Телеметрия вне диапазона";
    if (v.timestamp < now - 2000 || v.timestamp > now + 100)
        return "Устаревшая телеметрия или время из будущего";
    if (last_) {
        const double seconds = (v.timestamp - last_->timestamp) / 1000.0;
        if (seconds <= 0)
            return "Порядок временных меток нарушен";
        if (std::abs(v.altitude - last_->altitude) > maxClimbRate * seconds + 0.02)
            return "Физически невозможный скачок высоты";
    }
    last_ = v;
    return {};
}

void LinkMonitor::onValidPacket(qint64 now)
{
    last_ = now;
    if (state_ == LinkState::Lost || state_ == LinkState::Degraded)
        setState(LinkState::Recovering);
    else if (state_ == LinkState::Recovering)
        setState(LinkState::Normal);
}

void LinkMonitor::check(qint64 now)
{
    if (last_ < 0)
        return;
    if (now - last_ > 3000)
        setState(LinkState::Lost);
    else if (now - last_ > 1000)
        setState(LinkState::Degraded);
}

void LinkMonitor::reset()
{
    last_ = -1;
    setState(LinkState::Lost);
}

void LinkMonitor::setState(LinkState state)
{
    if (state_ != state) {
        state_ = state;
        emit changed(state_);
    }
}

bool LinkMonitor::isCritical(MyProtocol::Action action)
{
    return action != MyProtocol::Action::Parameters;
}

bool LinkMonitor::permits(MyProtocol::Action action) const
{
    return state_ == LinkState::Normal || (state_ == LinkState::Degraded && !isCritical(action));
}

QString LinkMonitor::name(LinkState state)
{
    switch (state) {
    case LinkState::Normal: return "Normal · связь установлена";
    case LinkState::Degraded: return "Degraded · канал деградирует";
    case LinkState::Lost: return "Lost · связь потеряна";
    case LinkState::Recovering: return "Recovering · проверка данных";
    }
    return {};
}

CommandTracker::CommandTracker(int interval) : nextId_(QRandomGenerator::global()->generate())
{
    timer_.setInterval(interval);
    timer_.setSingleShot(true);
    timer_.setTimerType(Qt::PreciseTimer);
    connect(&timer_, &QTimer::timeout, this, &CommandTracker::advance);
}

void CommandTracker::start(MyProtocol::Action action, double altitude)
{
    if (pending_)
        return;
    pending_ = MyProtocol::Request{++nextId_, action, altitude};
    attempts_ = 0;
    advance();
}

void CommandTracker::advance()
{
    if (attempts_ == 3) {
        complete(false, "Подтверждение не получено");
        return;
    }
    timer_.start();
    emit send(*pending_, ++attempts_);
}

void CommandTracker::acknowledge(const MyProtocol::Reply &reply)
{
    if (!pending_ || pending_->id != reply.id || pending_->action != reply.action)
        return;
    QString message = reply.accepted ? "Команда принята" : "Команда отклонена бортом";
    if (reply.accepted && reply.action == MyProtocol::Action::Parameters)
        message += QString(" · предельная вертикальная скорость %1 м/с").arg(reply.value);
    complete(reply.accepted, message);
}

void CommandTracker::cancel(const QString &reason)
{
    if (pending_)
        complete(false, reason);
}

void CommandTracker::complete(bool accepted, const QString &reason)
{
    timer_.stop();
    const auto action = pending_->action;
    pending_.reset();
    emit finished(action, accepted, reason);
}
