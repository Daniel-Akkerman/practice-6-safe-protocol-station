#pragma once
#include "myprotocolparser.h"
#include <QHash>
#include <QQueue>
#include <QTimer>
#include <QUdpSocket>

class UavSimulator : public QObject {
    Q_OBJECT
public:
    enum class AckPolicy { RandomHalf, Always, Never };
    bool start(quint16 sourcePort = 14651, quint16 stationPort = 14640);
    void stop();
    bool isRunning() const { return socket_.state() == QAbstractSocket::BoundState; }
    void pauseTelemetry(bool pause);
    void corruptNextPacket() { corrupt_ = true; }
    void invalidCoordinates(int count = 1) { invalid_ = count; }
    void jumpAltitude() { jump_ = true; }
    void skipPackets(int count) { skip_ = count; }
    void setSensorFault(bool fault) { sensorFault_ = fault; }
    void setAltitudeHold(bool hold) { hold_ = hold; }
    void setAckPolicy(AckPolicy policy) { ackPolicy_ = policy; }
    explicit UavSimulator(QObject *parent = nullptr);
signals:
    void logged(const QString &message);
    void commandReceived(const MyProtocol::Request &request);
private:
    void transmit();
    void readCommands();
    void send(MyProtocol::Type type, const QByteArray &payload);
    QUdpSocket socket_;
    QTimer timer_;
    quint16 stationPort_ = 14640, seq_ = 0;
    double altitude_ = 0, target_ = 0;
    int invalid_ = 0, skip_ = 0;
    bool corrupt_ = false, jump_ = false, sensorFault_ = false, hold_ = false, armed_ = false;
    AckPolicy ackPolicy_ = AckPolicy::RandomHalf;
    QHash<quint32, MyProtocol::Reply> history_;
    QQueue<quint32> historyOrder_;
};
