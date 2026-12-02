#include "myprotocolparser.h"
#include <QDataStream>
#include <cmath>

namespace MyProtocol {
namespace {
constexpr int HeaderSize = 9;
int sizeOf(Type type)
{
    switch (type) {
    case Telemetry: return 21;
    case Command: return 9;
    case Ack: return 10;
    }
    return -1;
}

template<class... Values> QByteArray pack(Values... values)
{
    QByteArray result;
    QDataStream out(&result, QIODeviceBase::WriteOnly);
    out.setByteOrder(QDataStream::LittleEndian);
    (out << ... << values);
    return result;
}

template<class... Values> void unpack(const QByteArray &bytes, Values &...values)
{
    QDataStream in(bytes);
    in.setByteOrder(QDataStream::LittleEndian);
    (in >> ... >> values);
}
}

quint16 crc16(const QByteArray &data)
{
    quint16 crc = 0xffff;
    for (const unsigned char byte : data) {
        crc ^= quint16(byte) << 8;
        for (int bit = 0; bit < 8; ++bit)
            crc = quint16((crc << 1) ^ ((crc & 0x8000) ? 0x1021 : 0));
    }
    return crc;
}

QByteArray encode(const Frame &frame)
{
    const int size = sizeOf(frame.type);
    if (size != frame.payload.size())
        return {};
    const auto header = pack(Magic, Version, quint8(size), frame.seq, frame.system, quint8(frame.type));
    return header + pack(crc16(header + frame.payload)) + frame.payload;
}

std::optional<Frame> decode(const QByteArray &bytes, QString &error)
{
    if (bytes.size() < HeaderSize || quint8(bytes[0]) != Magic || quint8(bytes[1]) != Version) {
        error = "Неверный маркер, версия или неполный заголовок";
        return {};
    }
    quint8 marker, version, length, system, type;
    quint16 sequence, crc;
    unpack(bytes, marker, version, length, sequence, system, type, crc);
    const auto kind = Type(type);
    if (length != sizeOf(kind) || bytes.size() != HeaderSize + length) {
        error = "Неверная длина или тип пакета";
        return {};
    }
    const auto payload = bytes.mid(HeaderSize);
    if (crc16(bytes.first(7) + payload) != crc) {
        error = "Неверная CRC-16";
        return {};
    }
    error.clear();
    return Frame{sequence, system, kind, payload};
}

QByteArray serialize(const Sample &v)
{
    // E6 leaves room in int32 for the deliberately invalid latitude 999°.
    return pack(v.timestamp, qint32(std::llround(v.latitude * 1e6)),
                qint32(std::llround(v.longitude * 1e6)),
                qint32(std::llround(v.altitude * 1000)), quint8(v.fault));
}

QByteArray serialize(const Request &v)
{
    return pack(v.id, quint8(v.action), qint32(std::llround(v.altitude * 1000)));
}

QByteArray serialize(const Reply &v)
{
    return pack(v.id, quint8(v.action), quint8(v.accepted), v.value);
}

Sample sample(const QByteArray &bytes)
{
    qint64 time;
    qint32 lat, lon, alt;
    quint8 fault;
    unpack(bytes, time, lat, lon, alt, fault);
    return {time, lat / 1e6, lon / 1e6, alt / 1000.0, fault != 0};
}

Request request(const QByteArray &bytes)
{
    quint32 id;
    quint8 action;
    qint32 alt;
    unpack(bytes, id, action, alt);
    return {id, Action(action), alt / 1000.0};
}

Reply reply(const QByteArray &bytes)
{
    quint32 id;
    quint8 action, accepted;
    qint32 value;
    unpack(bytes, id, action, accepted, value);
    return {id, Action(action), accepted == 1, value};
}

QString actionName(Action action)
{
    switch (action) {
    case Action::Arm: return "Вооружить";
    case Action::Takeoff: return "Взлёт";
    case Action::Land: return "Посадка";
    case Action::Return: return "Возврат";
    case Action::Stop: return "Стоп";
    case Action::Parameters: return "Запрос параметров";
    }
    return "Неизвестная команда";
}
}
