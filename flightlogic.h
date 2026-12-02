#pragma once
#include "myprotocolparser.h"
#include <QObject>
#include <QTimer>
#include <optional>

enum class FlightMode { Idle, Armed, Takeoff, Cruise, Return, Land, Fault };
enum class LinkState { Normal, Degraded, Lost, Recovering };

class FlightStateMachine : public QObject {
    Q_OBJECT
public:
    explicit FlightStateMachine(int takeoffTimeout = 30000);
    FlightMode mode() const { return mode_; }
    bool canTransition(FlightMode next) const;
    bool requestTransition(FlightMode next, const QString &reason = {});
    void rollbackTakeoff();
    static QString name(FlightMode mode);
signals:
    void modeChanged(FlightMode mode, const QString &reason);
    void transitionRejected(const QString &reason);
private:
    void change(FlightMode mode, const QString &reason);
    FlightMode mode_ = FlightMode::Idle;
    QTimer watchdog_;
};

class TelemetryValidator {
public:
    static constexpr int maxClimbRate = 15;
    QString validate(const MyProtocol::Sample &sample, qint64 now);
    void reset() { last_.reset(); }
private:
    std::optional<MyProtocol::Sample> last_;
};

class LinkMonitor : public QObject {
    Q_OBJECT
public:
    void onValidPacket(qint64 now);
    void check(qint64 now);
    void reset();
    LinkState state() const { return state_; }
    static bool isCritical(MyProtocol::Action action);
    bool permits(MyProtocol::Action action) const;
    static QString name(LinkState state);
signals:
    void changed(LinkState state);
private:
    void setState(LinkState state);
    LinkState state_ = LinkState::Lost;
    qint64 last_ = -1;
};

class CommandTracker : public QObject {
    Q_OBJECT
public:
    explicit CommandTracker(int interval = 1000);
    bool waiting() const { return pending_.has_value(); }
    void start(MyProtocol::Action action, double altitude);
    void acknowledge(const MyProtocol::Reply &reply);
    void cancel(const QString &reason);
signals:
    void send(const MyProtocol::Request &request, int attempt);
    void finished(MyProtocol::Action action, bool accepted, const QString &reason);
private:
    void advance();
    void complete(bool accepted, const QString &reason);
    QTimer timer_;
    quint32 nextId_;
    int attempts_ = 0;
    std::optional<MyProtocol::Request> pending_;
};
