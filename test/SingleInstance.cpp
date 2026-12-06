// Copyright (c) 2026 Git Manager contributors. MIT License.
#include "app/Application.h"
#include "conf/Settings.h"
#include "ui/MainWindow.h"
#include "ui/RepoView.h"
#include "ui/TabWidget.h"
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMessageBox>
#include <QProcess>
#include <QSaveFile>
#include <QScopeGuard>
#include <QSettings>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTimer>
#include <QtTest>

namespace {
QJsonObject state(const QString &path) {
  QFile file(path);
  if (!file.open(QIODevice::ReadOnly)) return {};
  return QJsonDocument::fromJson(file.readAll()).object();
}

// The child runs the production Application and MainWindow in an independent
// process. Only observation and minimize/quit controls belong to this fixture.
int child(int argc, char **argv) {
  Application app(argc, argv, true);
  if (app.runSingleInstance()) return 0;
  const QString report = qEnvironmentVariable("SINGLE_INSTANCE_REPORT");
  QStringList startupErrors;
  QTimer timer;
  QObject::connect(&timer, &QTimer::timeout, &app, [&] {
    if (QFile::exists(report + ".quit")) { app.quit(); return; }
    if (qEnvironmentVariableIsSet("SINGLE_INSTANCE_DISMISS_ERRORS"))
      for (auto widget : QApplication::topLevelWidgets())
        if (auto message = qobject_cast<QMessageBox *>(widget)) {
          startupErrors << message->text();
          message->accept();
        }
    auto windows = MainWindow::windows();
    if (QFile::remove(report + ".minimize"))
      for (auto *window : windows) window->showMinimized();
    QJsonArray paths;
    bool minimized = false;
    bool active = false;
    for (auto *window : windows) {
      minimized |= window->isMinimized();
      active |= window->isActiveWindow();
      for (int i = 0; i < window->tabWidget()->count(); ++i) {
        auto *view = qobject_cast<RepoView *>(window->tabWidget()->widget(i));
        if (view && view->repo().isValid())
          paths.append(QDir::cleanPath(view->repo().workdir().path()));
      }
    }
    QJsonObject object{{"pid", double(QCoreApplication::applicationPid())},
                       {"windows", windows.size()}, {"paths", paths},
                       {"minimized", minimized}, {"active", active},
                       {"preferences", QSettings().fileName()},
                       {"policy", QSettings().value("singleInstancePolicyVersion").toInt()},
                       {"startupErrors", QJsonArray::fromStringList(startupErrors)},
                       {"singleInstance", Settings::instance()->value(
                            Setting::Id::AllowSingleInstanceOnly).toBool()}};
    QSaveFile file(report);
    if (file.open(QIODevice::WriteOnly)) {
      file.write(QJsonDocument(object).toJson());
      file.commit();
    }
  });
  timer.start(20);
  if (!app.restoreWindows()) MainWindow::open();
  return app.exec();
}
}

class TestSingleInstance : public QObject {
  Q_OBJECT
private slots:
  void firstLaunchResolvesCallerRelativePath_data() {
    QTest::addColumn<bool>("missing");
    QTest::newRow("relative-repository") << false;
    QTest::newRow("missing-relative-path-does-not-restore-other-repository") << true;
  }
  void firstLaunchResolvesCallerRelativePath() {
#ifndef Q_OS_LINUX
    QSKIP("The subprocess regression uses the Linux session bus.");
#else
    QFETCH(bool, missing);
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    auto env = QProcessEnvironment::systemEnvironment();
    env.insert("HOME", dir.path());
    env.insert("XDG_CONFIG_HOME", dir.filePath("config"));
    env.insert("XDG_DATA_HOME", dir.filePath("data"));
    env.insert("XDG_CACHE_HOME", dir.filePath("cache"));
    env.insert("SINGLE_INSTANCE_CHILD", "1");
    env.insert("SINGLE_INSTANCE_DISMISS_ERRORS", "1");
    const QString report = dir.filePath("startup.json");
    env.insert("SINGLE_INSTANCE_REPORT", report);
    env.insert("QT_QPA_PLATFORM", "offscreen");
    env.insert("GIT_CONFIG_NOSYSTEM", "1");
    env.insert("GIT_CONFIG_GLOBAL", dir.filePath("gitconfig"));
    QProcess git;
    git.setProcessEnvironment(env);
    git.start("git", {"init", dir.filePath("repository")});
    QVERIFY(git.waitForFinished(10000)); QCOMPARE(git.exitCode(), 0);
    QSettings settings(dir.filePath("config/" GITTYUP_ORGANIZATION_DOMAIN
                                   "/" GITTYUP_NAME ".conf"), QSettings::IniFormat);
    settings.setValue("window/theme", "System");
    settings.setValue("windows/saved/path", QStringList{dir.filePath("repository")});
    settings.sync();
    QProcess primary;
    primary.setProcessEnvironment(env);
    primary.setWorkingDirectory(dir.path());
    primary.start(QCoreApplication::applicationFilePath(),
                  {missing ? "missing-repository" : "repository"});
    QVERIFY(primary.waitForStarted());
    const auto stop = qScopeGuard([&] { primary.kill(); primary.waitForFinished(5000); });
    QTRY_COMPARE_WITH_TIMEOUT(state(report).value("windows").toInt(), 1, 15000);
    if (missing) {
      QTRY_VERIFY(!state(report).value("startupErrors").toArray().isEmpty());
      QVERIFY(state(report).value("paths").toArray().isEmpty());
    } else {
      QCOMPARE(state(report).value("paths").toArray(), QJsonArray{dir.filePath("repository")});
      QVERIFY(state(report).value("startupErrors").toArray().isEmpty());
    }
#endif
  }
  void activationAndRepositoryRouting() {
#ifndef Q_OS_LINUX
    QSKIP("The subprocess regression uses the Linux session bus.");
#else
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString report = dir.filePath("primary.json");
    auto env = QProcessEnvironment::systemEnvironment();
    env.insert("HOME", dir.path());
    env.insert("XDG_CONFIG_HOME", dir.filePath("config"));
    env.insert("XDG_DATA_HOME", dir.filePath("data"));
    env.insert("XDG_CACHE_HOME", dir.filePath("cache"));
    env.insert("SINGLE_INSTANCE_CHILD", "1");
    env.insert("SINGLE_INSTANCE_REPORT", report);
    env.insert("QT_QPA_PLATFORM", "offscreen");
    env.insert("GIT_CONFIG_NOSYSTEM", "1");
    env.insert("GIT_CONFIG_GLOBAL", dir.filePath("gitconfig"));
    // Reproduce an old profile whose Options dialog persisted false.
    QSettings settings(dir.filePath("config/" GITTYUP_ORGANIZATION_DOMAIN
                                   "/" GITTYUP_NAME ".conf"),
                       QSettings::IniFormat);
    settings.setValue("singleInstance", false);
    settings.setValue("window/tabs/repository", true);
    // A fresh profile otherwise opens the first-run modal ThemeDialog inside
    // Application's constructor, before IPC registration or any MainWindow.
    settings.setValue("window/theme", "System");
    settings.sync();

    QProcess primary;
    primary.setProcessEnvironment(env);
    primary.start(QCoreApplication::applicationFilePath(), {});
    QVERIFY(primary.waitForStarted());
    const auto stop = qScopeGuard([&] {
      if (primary.state() != QProcess::NotRunning) {
        primary.kill(); primary.waitForFinished(5000);
      }
    });
    QTRY_COMPARE_WITH_TIMEOUT(state(report).value("windows").toInt(), 1, 15000);
    QCOMPARE(state(report).value("preferences").toString(), settings.fileName());
    QCOMPARE(state(report).value("policy").toInt(), 1);
    QVERIFY(state(report).value("singleInstance").toBool());
    const auto pid = state(report).value("pid");

    auto invoke = [&](const QStringList &args) {
      QProcess secondary;
      secondary.setProcessEnvironment(env);
      secondary.start(QCoreApplication::applicationFilePath(), args);
      if (!secondary.waitForStarted(5000)) return false;
      if (!secondary.waitForFinished(15000)) {
        secondary.kill(); secondary.waitForFinished(5000); return false;
      }
      return secondary.exitStatus() == QProcess::NormalExit &&
             secondary.exitCode() == 0;
    };
    QVERIFY(invoke({}));
    QCOMPARE(state(report).value("pid"), pid);
    QCOMPARE(state(report).value("windows").toInt(), 1);

    QFile minimize(report + ".minimize");
    QVERIFY(minimize.open(QIODevice::WriteOnly)); minimize.close();
    QTRY_VERIFY(state(report).value("minimized").toBool());
    QVERIFY(invoke({}));
    QTRY_VERIFY(!state(report).value("minimized").toBool());
    QTRY_VERIFY(state(report).value("active").toBool());

    const QString repo = dir.filePath("repository");
    QProcess git;
    git.setProcessEnvironment(env);
    git.start("git", {"init", repo});
    QVERIFY(git.waitForFinished(10000)); QCOMPARE(git.exitCode(), 0);
    QVERIFY(invoke({repo}));
    QTRY_VERIFY(state(report).value("paths").toArray().contains(repo));
    QCOMPARE(state(report).value("pid"), pid);
    QVERIFY(invoke({repo}));
    QCOMPARE(state(report).value("windows").toInt(), 1);
    QCOMPARE(state(report).value("paths").toArray().size(), 1);
    QVERIFY(invoke({"--help"}));
    QVERIFY(invoke({"--version"}));
    QCOMPARE(state(report).value("pid"), pid);
#endif
  }
};

int main(int argc, char **argv) {
  if (qEnvironmentVariableIsSet("SINGLE_INSTANCE_CHILD"))
    return child(argc, argv);
#ifdef Q_OS_LINUX
  if (!qEnvironmentVariableIsSet("SINGLE_INSTANCE_ISOLATED_BUS")) {
    const QString runner = QStandardPaths::findExecutable("dbus-run-session");
    if (runner.isEmpty()) {
      qWarning("dbus-run-session is required for SingleInstance");
      return 1;
    }
    QProcess process;
    auto env = QProcessEnvironment::systemEnvironment();
    env.insert("SINGLE_INSTANCE_ISOLATED_BUS", "1");
    process.setProcessEnvironment(env);
    process.setProcessChannelMode(QProcess::ForwardedChannels);
    QStringList args{"--", QString::fromLocal8Bit(argv[0])};
    for (int i = 1; i < argc; ++i) args.append(QString::fromLocal8Bit(argv[i]));
    process.start(runner, args);
    if (!process.waitForStarted() || !process.waitForFinished(120000)) return 1;
    return process.exitStatus() == QProcess::NormalExit ? process.exitCode() : 1;
  }
#endif
  QCoreApplication app(argc, argv);
  TestSingleInstance test;
  return QTest::qExec(&test, argc, argv);
}

#include "SingleInstance.moc"
