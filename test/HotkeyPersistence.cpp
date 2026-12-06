// Copyright (c) 2026 Git Manager contributors. MIT License.
#include "Test.h"
#include "conf/Settings.h"
#include "ui/HotkeyManager.h"
#include <QSettings>

static auto fixtureHotkey = HotkeyManager::registerHotkey(
    "Ctrl+Alt+F11", "test/persistentDisabled", "Test/Persistent Disabled");

class TestHotkeyPersistence : public QObject {
  Q_OBJECT
private slots:
  void absentDefaultAndExplicitDisabledSurviveManagerRecreation() {
    auto settings = Settings::instance();
    QVERIFY(!settings->hasHotkey("test/persistentDisabled"));
    HotkeyManager first(settings);
    QCOMPARE(fixtureHotkey.currentKeys(&first), QKeySequence("Ctrl+Alt+F11"));
    fixtureHotkey.setKeys(QKeySequence(), &first);
    QVERIFY(settings->hasHotkey("test/persistentDisabled"));
    QSettings().sync();
    QCOMPARE(QSettings().value("hotkeys/test/persistentDisabled").toString(), QString());
    HotkeyManager reopened(settings);
    QVERIFY(fixtureHotkey.currentKeys(&reopened).isEmpty());
    fixtureHotkey.setKeys(QKeySequence("Ctrl+Alt+F12"), &reopened);
    HotkeyManager customized(settings);
    QCOMPARE(fixtureHotkey.currentKeys(&customized), QKeySequence("Ctrl+Alt+F12"));
  }
};

TEST_MAIN(TestHotkeyPersistence)
#include "HotkeyPersistence.moc"
