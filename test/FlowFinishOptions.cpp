// Copyright (c) 2026 Git Manager contributors. MIT License.
#include "Test.h"
#include "git/GitFlow.h"
#include "ui/GitFlowDialog.h"
#include "ui/MainWindow.h"
#include "ui/RepoView.h"
#include <QCheckBox>
#include <QComboBox>
#include <QFile>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QProcess>
#include <QPushButton>
#include <QPlainTextEdit>
#include <QRadioButton>
#include <QSignalSpy>
#include <QToolButton>

class TestFlowFinishOptions : public QObject {
  Q_OBJECT
  using Options = git::GitFlow::Options;
  static QByteArray git(const QString &path, const QStringList &args) {
    QProcess process;
    process.start("git", QStringList{"-C", path} + args);
    if (!process.waitForFinished(30000) || process.exitCode())
      qFatal("Fixture Git failed: %s", process.readAllStandardError().constData());
    return process.readAllStandardOutput().trimmed();
  }
  static void write(const QString &path, const QString &name, const QByteArray &bytes) {
    QFile file(QDir(path).filePath(name));
    if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size()) qFatal("Fixture write failed");
  }
  static void commit(const QString &path, const QString &message) {
    git(path, {"add", "."}); git(path, {"commit", "-m", message});
  }
  static void init(const QString &path) {
    git(path, {"init", "-b", "main"});
    git(path, {"config", "user.name", "Finish Options Test"});
    git(path, {"config", "user.email", "finish@example.invalid"});
    git(path, {"config", "commit.gpgsign", "false"});
    git(path, {"config", "core.hooksPath", QDir(path).filePath("no-hooks")});
    write(path, "file.txt", "base\n"); commit(path, "Base");
  }
  static bool run(git::GitFlow &flow, const QStringList &args) {
    QSignalSpy finished(&flow, &git::GitFlow::finished);
    QString output;
    const auto connection = connect(&flow, &git::GitFlow::output, &flow,
                                    [&output](const QString &text) { output += text; });
    const bool success = flow.run(args) && finished.wait(30000) && finished.first().first().toBool();
    disconnect(connection);
    if (!success) qInfo().noquote() << output;
    return success;
  }
  static void screenshot(QWidget *widget, const QString &name) {
    const auto path = qEnvironmentVariable("GIT_MANAGER_SCREENSHOT_DIR");
    if (!path.isEmpty()) { QDir().mkpath(path); widget->grab().save(QDir(path).filePath(name)); }
  }

private slots:
  void initTestCase() {
    if (qEnvironmentVariableIsEmpty("GIT_MANAGER_GIT_FLOW")) {
      const auto engine = QDir(QCoreApplication::applicationDirPath()).absoluteFilePath("../../tools/git-flow");
      if (QFileInfo(engine).isExecutable()) qputenv("GIT_MANAGER_GIT_FLOW", engine.toUtf8());
    }
    if (git::GitFlow::version().isEmpty()) QSKIP("Pinned git-flow-next is required.");
  }
  void configuredDefaultsAndConflictingOptions() {
    auto args = git::GitFlow::operationArguments("feature", "finish", "example", {});
    for (auto flag : {"--ff", "--no-ff", "--ff-only", "--tag", "--notag", "--sign", "--no-sign",
                      "--no-rebase", "--no-squash", "--preserve-merges", "--no-preserve-merges", "--no-verify"})
      QVERIFY(!args.contains(flag));
    for (auto flag : {"--no-push", "--no-pushtag", "--keepremote", "--no-fetch"}) QVERIFY(args.contains(flag));
    Options options;
    options.strategy = Options::SquashStrategy;
    options.fastForward = Options::FastForwardOnly;
    QVERIFY(!git::GitFlow::finishOptionsError(options).isEmpty());
    QVERIFY(git::GitFlow::operationArguments("feature", "finish", "example", options).isEmpty());
    options = {};
    options.tag = Options::Disabled; options.tagName = "invalid-combination";
    QVERIFY(!git::GitFlow::finishOptionsError(options).isEmpty());
    options = {};
    options.sign = Options::Disabled; options.signingKey = "some-key";
    QVERIFY(!git::GitFlow::finishOptionsError(options).isEmpty());
    options = {};
    options.tag = Options::Enabled; options.sign = Options::Enabled; options.signingKey = "test-key";
    args = git::GitFlow::operationArguments("release", "finish", "1.0", options);
    QVERIFY(args.contains("--tag") && args.contains("--sign") && args.contains("--signingkey"));
  }
  void fastForwardChoices_data() {
    QTest::addColumn<int>("mode");
    QTest::newRow("allow") << int(Options::AllowFastForward);
    QTest::newRow("merge-commit") << int(Options::MergeCommit);
    QTest::newRow("ff-only") << int(Options::FastForwardOnly);
  }
  void fastForwardChoices() {
    QFETCH(int, mode);
    QTemporaryDir dir;
    init(dir.path());
    git::GitFlow flow(dir.path());
    QVERIFY(run(flow, git::GitFlow::initializeArguments(true, "main", {}, {})));
    QVERIFY(run(flow, git::GitFlow::operationArguments("feature", "start", "example", {})));
    write(dir.path(), "feature.txt", "feature\n"); commit(dir.path(), "Feature");
    const auto tip = git(dir.path(), {"rev-parse", "HEAD"});
    git(dir.path(), {"config", "gitflow.branch.feature.upstreamstrategy", "squash"});
    Options options;
    options.strategy = Options::MergeStrategy;
    options.fastForward = static_cast<Options::FastForward>(mode);
    options.mergeMessage = "merge: chosen message";
    QVERIFY(run(flow, git::GitFlow::operationArguments("feature", "finish", "example", options)));
    const auto parents = git(dir.path(), {"rev-list", "--parents", "-n", "1", "HEAD"}).split(' ');
    if (mode == Options::MergeCommit) {
      QCOMPARE(parents.size(), 3);
      QCOMPARE(git(dir.path(), {"show", "-s", "--format=%s", "HEAD"}), QByteArray("merge: chosen message"));
    } else QCOMPARE(git(dir.path(), {"rev-parse", "HEAD"}), tip);
    QCOMPARE(git(dir.path(), {"show", "HEAD:feature.txt"}), QByteArray("feature"));
  }
  void customTagMessagesAndExplicitNoSign() {
    QTemporaryDir dir;
    init(dir.path());
    git::GitFlow flow(dir.path());
    git::GitFlow::Configuration naming;
    naming.tagPrefix = "v";
    QVERIFY(run(flow, git::GitFlow::initializeArguments(false, "main", "develop", naming)));
    QVERIFY(run(flow, git::GitFlow::operationArguments("release", "start", "1.2", {})));
    write(dir.path(), "release.txt", "release\n"); commit(dir.path(), "Release");
    git(dir.path(), {"checkout", "main"});
    write(dir.path(), "main.txt", "main\n"); commit(dir.path(), "Main advanced");
    git(dir.path(), {"checkout", "develop"});
    write(dir.path(), "develop.txt", "develop\n"); commit(dir.path(), "Develop advanced");
    git(dir.path(), {"checkout", "release/1.2"});
    git(dir.path(), {"config", "gitflow.release.finish.sign", "true"});
    Options options;
    options.strategy = Options::MergeStrategy;
    options.fastForward = Options::MergeCommit;
    options.tag = Options::Enabled;
    options.sign = Options::Disabled;
    options.tagName = "candidate-1.2";
    options.tagMessage = "Independent release tag message";
    options.mergeMessage = "release: %b into %p";
    options.updateMessage = "sync: %b from %p";
    QVERIFY(run(flow, git::GitFlow::operationArguments("release", "finish", "1.2", options)));
    QCOMPARE(git(dir.path(), {"tag", "--list"}), QByteArray("candidate-1.2"));
    QCOMPARE(git(dir.path(), {"for-each-ref", "--format=%(contents:subject)", "refs/tags/candidate-1.2"}),
             QByteArray("Independent release tag message"));
    QVERIFY(!git(dir.path(), {"cat-file", "-p", "refs/tags/candidate-1.2"}).contains("BEGIN PGP"));
    QCOMPARE(git(dir.path(), {"show", "-s", "--format=%s", "main"}), QByteArray("release: release/1.2 into main"));
    QCOMPARE(git(dir.path(), {"show", "-s", "--format=%s", "develop"}), QByteArray("sync: develop from main"));
  }
  void recoveryRetainsOverridesAndInheritance_data() {
    QTest::addColumn<bool>("explicitOverrides");
    QTest::newRow("configuration-defaults") << false;
    QTest::newRow("explicit-negative-overrides") << true;
  }
  void recoveryRetainsOverridesAndInheritance() {
    QFETCH(bool, explicitOverrides);
    QTemporaryDir dir;
    init(dir.path());
    git::GitFlow flow(dir.path());
    QVERIFY(run(flow, git::GitFlow::initializeArguments(true, "main", {}, {})));
    QVERIFY(run(flow, git::GitFlow::operationArguments("feature", "start", "conflict", {})));
    write(dir.path(), "file.txt", "feature\n"); commit(dir.path(), "Feature");
    git(dir.path(), {"checkout", "main"});
    write(dir.path(), "file.txt", "parent\n"); commit(dir.path(), "Parent");
    git(dir.path(), {"checkout", "feature/conflict"});
    Options options;
    options.mergeMessage = "merge: recovery message";
    options.keepWorktree = true;
    if (explicitOverrides) {
      git(dir.path(), {"config", "gitflow.branch.feature.tag", "true"});
      git(dir.path(), {"config", "gitflow.feature.finish.sign", "true"});
      options.strategy = Options::MergeStrategy;
      options.fastForward = Options::MergeCommit;
      options.tag = Options::Disabled;
      options.sign = Options::Disabled;
      options.preserveMerges = Options::Disabled;
      options.skipHooks = true;
    }
    const auto initial = git::GitFlow::operationArguments("feature", "finish", "conflict", options);
    QVERIFY(!run(flow, initial));
    git::GitFlow reopened(dir.path());
    const auto pending = reopened.recovery();
    QVERIFY(pending.active && pending.savedOptions);
    QCOMPARE(pending.options.strategy, options.strategy);
    QCOMPARE(pending.options.tag, options.tag);
    QCOMPARE(pending.options.sign, options.sign);
    QCOMPARE(pending.options.fastForward, options.fastForward);
    QCOMPARE(pending.options.preserveMerges, options.preserveMerges);
    QCOMPARE(pending.options.skipHooks, options.skipHooks);
    QCOMPARE(reopened.recoveryArguments().mid(4), initial.mid(3));
    write(dir.path(), "file.txt", "resolved\n"); git(dir.path(), {"add", "file.txt"});
    QVERIFY(run(reopened, reopened.recoveryArguments()));
    QCOMPARE(git(dir.path(), {"show", "HEAD:file.txt"}), QByteArray("resolved"));
    QVERIFY(git(dir.path(), {"tag", "--list"}).isEmpty());
  }
  void finishUiValidatesAndUsesReviewedMessage_data() {
    QTest::addColumn<bool>("squash");
    QTest::addColumn<bool>("overrideMessage");
    QTest::newRow("merge-main-message") << false << false;
    QTest::newRow("merge-advanced-message") << false << true;
    QTest::newRow("squash-main-message") << true << false;
    QTest::newRow("squash-advanced-message") << true << true;
  }
  void finishUiValidatesAndUsesReviewedMessage() {
    QFETCH(bool, squash);
    QFETCH(bool, overrideMessage);
    QTemporaryDir dir;
    init(dir.path());
    git::GitFlow flow(dir.path());
    QVERIFY(run(flow, git::GitFlow::initializeArguments(true, "main", {}, {})));
    QVERIFY(run(flow, git::GitFlow::operationArguments("feature", "start", "ui", {})));
    write(dir.path(), "feature.txt", "feature\n"); commit(dir.path(), "Feature");
    QPointer<MainWindow> window = new MainWindow(git::Repository::open(dir.path()));
    window->show();
    auto view = window->currentView();
    QPointer<GitFlowDialog> dialog = new GitFlowDialog(view);
    dialog->selectOperation("feature", "finish", "ui");
    dialog->show();
    auto advanced = dialog->findChild<QToolButton *>("AdvancedFlowFinish");
    auto strategy = dialog->findChild<QComboBox *>("FlowFinishStrategy");
    auto ff = dialog->findChild<QComboBox *>("FlowFastForward");
    auto tag = dialog->findChild<QComboBox *>("FlowCreateTag");
    QVERIFY(advanced && strategy && ff && tag);
    QVERIFY(!advanced->isChecked());
    QCOMPARE(strategy->currentData().toInt(), int(Options::MergeStrategy));
    QCOMPARE(tag->currentData().toInt(), int(Options::Configured));
    QTest::qWait(40);
    screenshot(dialog, "flow-finish-compact.png");
    advanced->click();
    QTest::qWait(40);
    screenshot(dialog, "flow-finish-advanced.png");
    auto squashRadio = dialog->findChild<QRadioButton *>("FlowFinishSquash");
    auto mergeRadio = dialog->findChild<QRadioButton *>("FlowFinishMerge");
    QVERIFY(squashRadio && mergeRadio);
    QTest::mouseClick(squashRadio, Qt::LeftButton, Qt::NoModifier, QPoint(8, squashRadio->height() / 2));
    QCOMPARE(strategy->currentData().toInt(), int(Options::SquashStrategy));
    ff->setCurrentIndex(ff->findData(Options::FastForwardOnly));
    auto engine = dialog->findChild<git::GitFlow *>();
    auto runButton = dialog->findChild<QPushButton *>("RunGitFlow");
    QVERIFY(engine && runButton);
    runButton->click();
    QVERIFY(!engine->isRunning());
    QVERIFY(dialog->findChild<QLabel *>("FlowStatus")->text().contains("Fast-forward only"));
    ff->setCurrentIndex(ff->findData(Options::ConfiguredFastForward));
    tag->setCurrentIndex(tag->findData(Options::Disabled));
    if (!squash) QTest::mouseClick(mergeRadio, Qt::LeftButton, Qt::NoModifier, QPoint(8, mergeRadio->height() / 2));
    QCOMPARE(strategy->currentData().toInt(), int(squash ? Options::SquashStrategy : Options::MergeStrategy));
    dialog->findChild<QPlainTextEdit *>("FlowCommitMessage")->setPlainText("Reviewed main message");
    if (overrideMessage)
      dialog->findChild<QLineEdit *>(squash ? "FlowSquashMessage" : "FlowMergeMessage")->setText("Reviewed advanced message");
    QSignalSpy finished(engine, &git::GitFlow::finished);
    QTimer answer;
    connect(&answer, &QTimer::timeout, this, [] {
      for (auto widget : QApplication::topLevelWidgets())
        if (auto box = qobject_cast<QMessageBox *>(widget))
          if (auto yes = box->button(QMessageBox::Yes)) yes->click();
    });
    answer.start(5);
    runButton->click();
    answer.stop();
    QVERIFY(finished.wait(30000));
    QVERIFY(finished.first().first().toBool());
    QCOMPARE(git(dir.path(), {"show", "-s", "--format=%s", "main"}),
             QByteArray(overrideMessage ? "Reviewed advanced message" : "Reviewed main message"));
    QCOMPARE(git(dir.path(), {"show", "main:feature.txt"}), QByteArray("feature"));
    QCOMPARE(git(dir.path(), {"rev-list", "--parents", "-n", "1", "main"}).split(' ').size(), squash ? 2 : 3);
    QVERIFY(git(dir.path(), {"tag", "--list"}).isEmpty());
    QTRY_VERIFY(dialog.isNull());
    window->close();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
  }
};

TEST_MAIN(TestFlowFinishOptions)
#include "FlowFinishOptions.moc"
