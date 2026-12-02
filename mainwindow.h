#pragma once
#include "myprotocolmanager.h"
#include <QMainWindow>
#include <QMap>

class QLabel;
class QListWidget;
class QPushButton;
class QDoubleSpinBox;

class MainWindow : public QMainWindow {
    Q_OBJECT
public:
    MainWindow();
private:
    void refresh();
    MyProtocolManager manager_;
    QLabel *link_, *mode_, *telemetry_, *quality_, *result_;
    QListWidget *log_;
    QDoubleSpinBox *target_;
    QPushButton *open_, *close_;
    QMap<MyProtocol::Action, QPushButton *> buttons_;
};
