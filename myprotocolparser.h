#pragma once
#include <QByteArray>
#include <QString>
#include <optional>

namespace MyProtocol {
constexpr quint8 Magic = 0xa6, Version = 1, Station = 255, Vehicle = 1;
enum Type : quint8 { Telemetry = 1, Command = 2, Ack = 3 };
enum class Action : quint8 { Arm = 1, Takeoff, Land, Return, Stop, Parameters };
struct Frame { quint16 seq; quint8 system; Type type; QByteArray payload; };
struct Sample { qint64 timestamp; double latitude, longitude, altitude; bool fault; };
struct Request { quint32 id; Action action; double altitude; };
struct Reply { quint32 id; Action action; bool accepted; qint32 value = 0; };
quint16 crc16(const QByteArray &data);
QByteArray encode(const Frame &frame);
std::optional<Frame> decode(const QByteArray &data, QString &error);
QByteArray serialize(const Sample &sample);
QByteArray serialize(const Request &request);
QByteArray serialize(const Reply &reply);
Sample sample(const QByteArray &payload);
Request request(const QByteArray &payload);
Reply reply(const QByteArray &payload);
QString actionName(Action action);
}
