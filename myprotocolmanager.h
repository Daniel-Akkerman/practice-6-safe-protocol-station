#pragma once
#include "flightlogic.h"
#include <QElapsedTimer>
#include <QUdpSocket>

struct ChannelQuality {
    quint64 received = 0, accepted = 0, damaged = 0, rejected = 0, lost = 0;
};

class MyProtocolManager : public QObject {
    Q_OBJECT
public:
    explicit MyProtocolManager(int takeoffTimeout = 30000, int quarantineTimeout = 10000);
    bool start(quint16 port = 14640, quint16 peer = 14651);
    void stop();
    bool isOpen() const;
    quint16 localPort() const;
    bool commandEnabled(MyProtocol::Action action) const;
    void execute(MyProtocol::Action action, double altitude = 0);
    FlightMode mode() const { return flight_.mode(); }
    LinkState linkState() const { return link_.state(); }
    const ChannelQuality &quality() const { return quality_; }
    const std::optional<MyProtocol::Sample> &telemetry() const { return telemetry_; }
    bool quarantined() const;
signals:
    void updated();
    void logged(const QString &severity, int system, const QString &message);
    void commandStatus(const QString &message, int tone);
private:
    void readDatagrams();
    void check();
    void applyTelemetry(const MyProtocol::Sample &sample);
    void onSend(const MyProtocol::Request &request, int attempt);
    void onFinished(MyProtocol::Action action, bool accepted, const QString &message);
    void reject(const QString &reason);
    static std::optional<FlightMode> destination(MyProtocol::Action action);
    QUdpSocket socket_;
    QTimer watchdog_;
    QElapsedTimer clock_;
    FlightStateMachine flight_;
    TelemetryValidator validator_;
    LinkMonitor link_;
    CommandTracker tracker_;
    ChannelQuality quality_;
    std::optional<MyProtocol::Sample> telemetry_;
    qint64 quarantineUntil_ = -1;
    int quarantineTimeout_, badStreak_ = 0, lastSequence_ = -1;
    quint16 peerPort_ = 14651, sequence_ = 0;
    double targetAltitude_ = 0;
    bool takeoffAcknowledged_ = false, faultSeen_ = false;
};
