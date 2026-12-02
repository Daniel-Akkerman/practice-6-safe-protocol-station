QT += network
CONFIG += c++17
SOURCES += flightlogic.cpp myprotocolmanager.cpp myprotocolparser.cpp uavsimulator.cpp
HEADERS += flightlogic.h myprotocolmanager.h myprotocolparser.h uavsimulator.h
OBJECTS_DIR = .qmake/$$TARGET/obj
MOC_DIR = .qmake/$$TARGET/moc
UI_DIR = .qmake/$$TARGET/ui
RCC_DIR = .qmake/$$TARGET/rcc
