#include "myprotocolmanager.h"
#include "uavsimulator.h"
#include "mainwindow.h"
#include <QDateTime>
#include <QDir>
#include <QPushButton>
#include <QSignalSpy>
#include <QtTest>
#include <algorithm>

using namespace MyProtocol;

class StationTests : public QObject {
    Q_OBJECT
private slots:
    void framing();
    void flightTransitions();
    void validation();
    void retryCorrelation();
    void udpScenarios();
};

void StationTests::framing()
{
    QCOMPARE(crc16("123456789"), quint16(0x29b1));
    const Sample original{123456789, 55.752220, 37.615560, 80.125, true};
    auto data = encode({65535, Vehicle, Telemetry, serialize(original)});
    QString error;
    auto decoded = decode(data, error);
    QVERIFY(decoded.has_value());
    QCOMPARE(decoded->seq, quint16(65535));
    const auto restored = sample(decoded->payload);
    QCOMPARE(restored.timestamp, original.timestamp);
    QCOMPARE(restored.latitude, original.latitude);
    QCOMPARE(restored.altitude, original.altitude);
    QVERIFY(restored.fault);
    auto corrupted = data;
    corrupted[9] = data.at(9) ^ 1;
    QVERIFY(!decode(corrupted, error));
    QVERIFY(error.contains("CRC"));
    QVERIFY(!decode(data.chopped(1), error));
    data[1] = 2;
    QVERIFY(!decode(data, error));
}

void StationTests::flightTransitions()
{
    FlightStateMachine machine(100);
    QCOMPARE(machine.mode(), FlightMode::Idle);
    QVERIFY(!machine.requestTransition(FlightMode::Takeoff));
    QVERIFY(machine.requestTransition(FlightMode::Armed));
    QVERIFY(machine.requestTransition(FlightMode::Takeoff));
    QTRY_COMPARE_WITH_TIMEOUT(machine.mode(), FlightMode::Fault, 500);
    QVERIFY(!machine.requestTransition(FlightMode::Takeoff));
    QVERIFY(machine.requestTransition(FlightMode::Land));
    QVERIFY(machine.requestTransition(FlightMode::Idle));
}

void StationTests::validation()
{
    TelemetryValidator validator;
    QVERIFY(validator.validate({10000, 55, 37, 0, false}, 10000).isEmpty());
    QVERIFY(validator.validate({10100, 999, 37, 0, false}, 10100).contains("диапазона"));
    QVERIFY(validator.validate({10100, 55, 37, 800, false}, 10100).contains("скачок"));
    QVERIFY(validator.validate({10100, 55, 37, 1, false}, 13000).contains("Устаревшая"));
    QVERIFY(validator.validate({10100, 55, 37, 1, false}, 10100).isEmpty());
}

void StationTests::retryCorrelation()
{
    CommandTracker tracker(25);
    QVector<Request> requests;
    connect(&tracker, &CommandTracker::send, this, [&requests](const Request &req, int) { requests.append(req); });
    QSignalSpy results(&tracker, &CommandTracker::finished);
    tracker.start(Action::Takeoff, 80);
    tracker.acknowledge({requests.first().id + 1, Action::Takeoff, true});
    QVERIFY(tracker.waiting());
    QTRY_COMPARE(results.size(), 1);
    QCOMPARE(requests.size(), 3);
    QCOMPARE(requests.first().id, requests.last().id);
    QVERIFY(!results.first().at(1).toBool());
    QVERIFY(results.first().last().toString().contains("Подтверждение не получено"));
}

void StationTests::udpScenarios()
{
    MainWindow window;
    window.show();
    const auto screenshots = qEnvironmentVariable("STATION_SCREENSHOT_DIR");
    if (!screenshots.isEmpty()) {
        QVERIFY(QDir().mkpath(screenshots));
        QVERIFY(window.grab().save(screenshots + "/06-initial.png"));
        auto button = [&window](const QString &text) -> QPushButton * {
            for (auto *candidate : window.findChildren<QPushButton *>())
                if (candidate->text().startsWith(text))
                    return candidate;
            return nullptr;
        };
        auto *open = button("Открыть UDP");
        auto *arm = button("Вооружить");
        auto *takeoff = button("Взлёт");
        QVERIFY(open && arm && takeoff);
        open->click();
        UavSimulator demo;
        demo.setAckPolicy(UavSimulator::AckPolicy::Always);
        QVERIFY(demo.start());
        QTRY_VERIFY(arm->isEnabled());
        arm->click();
        QTRY_VERIFY(takeoff->isEnabled());
        takeoff->click();
        QTest::qWait(350);
        demo.setSensorFault(true);
        QTRY_VERIFY(button("Посадка")->isEnabled());
        QVERIFY(window.grab().save(screenshots + "/06-fault.png"));
        button("Закрыть канал")->click();
    }

    QUdpSocket reservation;
    QVERIFY(reservation.bind(QHostAddress::LocalHost, 0));
    const auto peer = reservation.localPort();
    reservation.close();
    MyProtocolManager manager;
    UavSimulator simulator;
    QCOMPARE(manager.linkState(), LinkState::Lost);
    QVERIFY(!manager.commandEnabled(Action::Arm));
    QVERIFY(manager.start(0, peer));
    simulator.setAckPolicy(UavSimulator::AckPolicy::Always);
    QVERIFY(simulator.start(peer, manager.localPort()));
    QSignalSpy transitions(&manager, &MyProtocolManager::logged);
    QSignalSpy statuses(&manager, &MyProtocolManager::commandStatus);
    QTRY_COMPARE(manager.linkState(), LinkState::Normal);
    manager.execute(Action::Takeoff, 80);
    QCOMPARE(manager.mode(), FlightMode::Idle);
    QVERIFY(statuses.last().first().toString().contains("запрещён"));
    manager.execute(Action::Arm);
    QTRY_COMPARE(manager.mode(), FlightMode::Armed);
    simulator.setAckPolicy(UavSimulator::AckPolicy::Never);
    int attempts = 0;
    connect(&simulator, &UavSimulator::commandReceived, this, [&attempts](const Request &r) {
        if (r.action == Action::Takeoff)
            ++attempts;
    });
    simulator.setAltitudeHold(true);
    manager.execute(Action::Takeoff, 80);
    QTRY_COMPARE_WITH_TIMEOUT(manager.mode(), FlightMode::Armed, 4000);
    QCOMPARE(attempts, 3);

    simulator.invalidCoordinates();
    QTRY_COMPARE(manager.quality().rejected, quint64(1));
    QCOMPARE(manager.telemetry()->latitude, 55.752220);
    simulator.jumpAltitude();
    QTRY_COMPARE(manager.quality().rejected, quint64(2));
    QCOMPARE(manager.telemetry()->altitude, 0.0);
    simulator.corruptNextPacket();
    QTRY_COMPARE(manager.quality().damaged, quint64(1));
    QTRY_COMPARE(manager.quality().lost, quint64(1));
    simulator.skipPackets(2);
    QTRY_COMPARE(manager.quality().lost, quint64(3));
    simulator.invalidCoordinates(3);
    QTRY_VERIFY(manager.quarantined());
    QVERIFY(!manager.commandEnabled(Action::Parameters));
    QTRY_COMPARE_WITH_TIMEOUT(manager.linkState(), LinkState::Lost, 3800);
    QTRY_VERIFY_WITH_TIMEOUT(!manager.quarantined() && manager.linkState() == LinkState::Normal, 8500);

    simulator.pauseTelemetry(true);
    QTRY_COMPARE_WITH_TIMEOUT(manager.linkState(), LinkState::Degraded, 1600);
    QVERIFY(!manager.commandEnabled(Action::Takeoff));
    QVERIFY(manager.commandEnabled(Action::Parameters));
    manager.execute(Action::Parameters);
    QTRY_VERIFY(statuses.last().first().toString().contains("Команда принята"));
    QVERIFY(statuses.last().first().toString().contains("15 м/с"));
    QTRY_COMPARE_WITH_TIMEOUT(manager.linkState(), LinkState::Lost, 2500);
    QVERIFY(!manager.commandEnabled(Action::Parameters));
    simulator.pauseTelemetry(false);
    QTRY_COMPARE(manager.linkState(), LinkState::Normal);
    QVERIFY(std::any_of(transitions.cbegin(), transitions.cend(), [](const auto &event) {
        return event.last().toString().contains("Recovering");
    }));

    simulator.setSensorFault(true);
    QTRY_COMPARE(manager.mode(), FlightMode::Fault);
    QVERIFY(manager.commandEnabled(Action::Land));
    QVERIFY(!manager.commandEnabled(Action::Takeoff));
    QVERIFY(!manager.commandEnabled(Action::Parameters));
    simulator.setAckPolicy(UavSimulator::AckPolicy::Always);
    manager.execute(Action::Land);
    QTRY_COMPARE(manager.mode(), FlightMode::Idle);
}

QTEST_MAIN(StationTests)
#include "tests.moc"
