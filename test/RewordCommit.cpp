// Copyright (c) 2026 Git Manager contributors. MIT License.
#include "Test.h"
#include "git/RewordCommit.h"
#include "ui/InteractiveRebaseDialog.h"
#include <QCheckBox>
#include <QFile>
#include <QJsonDocument>
#include <QPlainTextEdit>
#include <QPointer>
#include <QProcess>
#include <QPushButton>
#include <QUrl>

class TestRewordCommit : public QObject {
  Q_OBJECT
  static QByteArray git(const QString &root, const QStringList &args, const QByteArray &input = {}) {
    QProcess p; p.start("git", QStringList{"-C", root} + args);
    if (!input.isEmpty()) p.write(input); p.closeWriteChannel();
    if (!p.waitForFinished(30000) || p.exitCode()) qFatal("Fixture Git failed: %s", p.readAllStandardError().constData());
    return p.readAllStandardOutput().trimmed();
  }
  static void write(const QString &root, const QString &path, const QByteArray &bytes) {
    QFile f(QDir(root).filePath(path)); if (!f.open(QIODevice::WriteOnly) || f.write(bytes) != bytes.size()) qFatal("Fixture write failed");
  }
  static QByteArray read(const QString &root, const QString &path) {
    QFile f(QDir(root).filePath(path)); if (!f.open(QIODevice::ReadOnly)) qFatal("Fixture read failed"); return f.readAll();
  }
  static QByteArray commit(const QString &root, const QString &path, const QByteArray &bytes, const QString &message) {
    write(root, path, bytes); git(root, {"add", path}); git(root, {"commit", "-m", message}); return git(root, {"rev-parse", "HEAD"});
  }
  static QString mergeFixture(const QString &root) {
    git(root, {"init", "-b", "main"}); git(root, {"config", "user.name", "Reword Fixture"});
    git(root, {"config", "user.email", "reword@example.invalid"}); git(root, {"config", "commit.gpgsign", "false"});
    git(root, {"config", "core.autocrlf", "false"}); git(root, {"config", "core.hooksPath", ".git/hooks"});
    const auto base = commit(root, "base", "base\n", "Root");
    git(root, {"switch", "-c", "topic"}); commit(root, "topic", "topic\n", "Topic");
    git(root, {"switch", "main"}); commit(root, "main", "main\n", "Main");
    git(root, {"merge", "--no-ff", "topic", "-m", "Merge topic"});
    const auto selected = QString::fromLatin1(git(root, {"rev-parse", "HEAD"}));
    git(root, {"switch", "-c", "later-side", QString::fromLatin1(base)}); commit(root, "side", "side\n", "Side");
    git(root, {"switch", "main"}); commit(root, "tail", "tail\n", "Tail");
    git(root, {"merge", "--no-ff", "later-side", "-m", "Later merge"});
    return selected;
  }
  static void hook(const QString &root, const QString &name, const QByteArray &script) {
    write(root, ".git/hooks/" + name, "#!/bin/sh\nset -eu\n" + script);
    QVERIFY(QFile::setPermissions(QDir(root).filePath(".git/hooks/" + name), QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner));
  }
private slots:
  void messageHooksSeeSelectedTreeInsteadOfDirtyStaging() {
    QTemporaryDir dir; const auto selected = mergeFixture(dir.path());
    const auto selectedTree = git(dir.path(), {"rev-parse", selected + "^{tree}"});
    QByteArray expectedAuthor, expectedCommitter;
    for (const auto &line : git(dir.path(), {"cat-file", "commit", selected}).split('\n')) {
      if (line.isEmpty()) break;
      if (line.startsWith("author ")) expectedAuthor = line.mid(7);
      if (line.startsWith("committer ")) expectedCommitter = line.mid(10);
    }
    git(dir.path(), {"config", "user.name", "Different Current User"}); git(dir.path(), {"config", "user.email", "different@example.invalid"});
    write(dir.path(), "base", "unrelated staged draft\n"); git(dir.path(), {"add", "base"});
    write(dir.path(), "base", "unrelated working draft\n");
    QVERIFY(git(dir.path(), {"write-tree"}) != selectedTree);
    const auto index = read(dir.path(), ".git/index"), working = read(dir.path(), "base");
    hook(dir.path(), "prepare-commit-msg", "git write-tree > .git/reword-prepare-tree\ngit var GIT_AUTHOR_IDENT > .git/reword-hook-author\n");
    hook(dir.path(), "commit-msg", "git write-tree > .git/reword-message-tree\ngit var GIT_COMMITTER_IDENT > .git/reword-hook-committer\n");
    const auto review = git::RewordCommit::inspect(dir.path(), selected); QVERIFY(review.ok());
    const auto result = git::RewordCommit::apply(review.snapshot, "Message with isolated selected tree");
    QVERIFY2(result.ok(), qPrintable(result.error));
    QCOMPARE(read(dir.path(), ".git/reword-prepare-tree").trimmed(), selectedTree);
    QCOMPARE(read(dir.path(), ".git/reword-message-tree").trimmed(), selectedTree);
    QCOMPARE(read(dir.path(), ".git/reword-hook-author").trimmed(), expectedAuthor);
    QCOMPARE(read(dir.path(), ".git/reword-hook-committer").trimmed(), expectedCommitter);
    QCOMPARE(read(dir.path(), ".git/index"), index); QCOMPARE(read(dir.path(), "base"), working);
    QCOMPARE(git(dir.path(), {"show", ":base"}), QByteArray("unrelated staged draft"));
  }
  void nativeNotesRewriteFollowsAmendConfiguration_data() {
    QTest::addColumn<bool>("enabled");
    QTest::newRow("copy selected and descendant notes") << true;
    QTest::newRow("disabled keeps notes only on original history") << false;
  }
  void nativeNotesRewriteFollowsAmendConfiguration() {
    QFETCH(bool, enabled); QTemporaryDir dir; const auto selected = mergeFixture(dir.path());
    git(dir.path(), {"config", "core.notesRef", "refs/notes/reword-fixture"});
    git(dir.path(), {"config", "notes.rewriteRef", "refs/notes/reword-fixture"});
    git(dir.path(), {"config", "notes.rewrite.amend", enabled ? "true" : "false"});
    const auto reviewBeforeNotes = git::RewordCommit::inspect(dir.path(), selected); QVERIFY(reviewBeforeNotes.ok());
    for (const auto &id : reviewBeforeNotes.snapshot.commits)
      git(dir.path(), {"notes", "add", "-m", "note for " + QString::fromLatin1(id), QString::fromLatin1(id)});
    hook(dir.path(), "post-rewrite", "cat > .git/reword-map\n");
    const auto review = git::RewordCommit::inspect(dir.path(), selected); QVERIFY(review.ok());
    const auto result = git::RewordCommit::apply(review.snapshot, "Renamed merge with configured notes");
    QVERIFY2(result.ok(), qPrintable(result.error)); QVERIFY(result.changed);
    const auto listed = git(dir.path(), {"notes", "list"});
    const auto mappings = read(dir.path(), ".git/reword-map").trimmed().split('\n'); QCOMPARE(mappings.size(), 3);
    for (const auto &line : mappings) {
      const auto ids = line.split(' '); QCOMPARE(ids.size(), 2);
      const auto note = QByteArray("note for ") + ids[0];
      QCOMPARE(git(dir.path(), {"notes", "show", QString::fromLatin1(ids[0])}), note);
      if (enabled) QCOMPARE(git(dir.path(), {"notes", "show", QString::fromLatin1(ids[1])}), note);
      else QVERIFY(!listed.contains(ids[1]));
    }
  }
  void notesFailureReportsCommittedRewriteWithoutRepeatingIt() {
    QTemporaryDir dir; const auto selected = mergeFixture(dir.path());
    git(dir.path(), {"config", "core.notesRef", "refs/notes/reword-fixture"});
    git(dir.path(), {"config", "notes.rewriteRef", "refs/notes/reword-fixture"});
    git(dir.path(), {"notes", "add", "-m", "keep original annotation", selected});
    const auto oldHead = git(dir.path(), {"rev-parse", "HEAD"});
    const auto review = git::RewordCommit::inspect(dir.path(), selected); QVERIFY(review.ok());
    write(dir.path(), ".git/refs/notes/reword-fixture.lock", "operator notes lock");
    const auto result = git::RewordCommit::apply(review.snapshot, "Saved despite notes copy failure");
    QVERIFY(!result.ok()); QVERIFY(result.changed); QVERIFY(result.error.contains("notes"));
    QCOMPARE(git(dir.path(), {"show", "-s", "--format=%s", "HEAD~2"}), QByteArray("Saved despite notes copy failure"));
    QCOMPARE(git(dir.path(), {"rev-parse", result.backupRef}), oldHead);
    const auto head = git(dir.path(), {"rev-parse", "HEAD"});
    const auto retry = git::RewordCommit::apply(review.snapshot, "Do not repeat");
    QVERIFY(!retry.ok()); QVERIFY(!retry.changed); QCOMPARE(git(dir.path(), {"rev-parse", "HEAD"}), head);
    QCOMPARE(git(dir.path(), {"notes", "show", selected}), QByteArray("keep original annotation"));
  }
  void mergeRewordPreservesRawTopologyTreesAndDirtyBytes() {
    QTemporaryDir dir; const auto selected = mergeFixture(dir.path());
    const auto oldHead = git(dir.path(), {"rev-parse", "HEAD"});
    const auto parents = git(dir.path(), {"show", "-s", "--format=%P", selected});
    const auto side = git(dir.path(), {"rev-parse", "later-side"});
    write(dir.path(), "base", "staged\r\n"); git(dir.path(), {"add", "base"}); write(dir.path(), "base", "working\r\nno newline");
    write(dir.path(), "private", QByteArray("private\0bytes", 13));
    const auto index = read(dir.path(), ".git/index"), working = read(dir.path(), "base"), untracked = read(dir.path(), "private");
    const auto before = git::RewordCommit::inspect(dir.path(), selected); QVERIFY2(before.ok(), qPrintable(before.error));
    hook(dir.path(), "post-rewrite", "cat > .git/reword-map\nprintf '%s' \"$1\" > .git/reword-kind\n");
    // Hook files live in Git metadata; the tracked/index/working snapshot remains valid.
    const auto result = git::RewordCommit::apply(before.snapshot, "Renamed merge\n\nBody retained.", false, false);
    QVERIFY2(result.ok(), qPrintable(result.error)); QVERIFY(result.changed);
    QCOMPARE(read(dir.path(), ".git/index"), index); QCOMPARE(read(dir.path(), "base"), working); QCOMPARE(read(dir.path(), "private"), untracked);
    QCOMPARE(git(dir.path(), {"rev-parse", result.backupRef}), oldHead);
    const auto newMerge = git(dir.path(), {"rev-parse", "HEAD~2"});
    QCOMPARE(git(dir.path(), {"show", "-s", "--format=%P", QString::fromLatin1(newMerge)}), parents);
    QCOMPARE(git(dir.path(), {"show", "-s", "--format=%B", QString::fromLatin1(newMerge)}), QByteArray("Renamed merge\n\nBody retained."));
    QCOMPARE(git(dir.path(), {"rev-parse", "HEAD^2"}), side);
    QCOMPARE(git(dir.path(), {"rev-parse", "HEAD^{tree}"}), git(dir.path(), {"rev-parse", QString::fromLatin1(oldHead) + "^{tree}"}));
    QCOMPARE(read(dir.path(), ".git/reword-kind"), QByteArray("amend"));
    const auto mappings = read(dir.path(), ".git/reword-map").trimmed().split('\n'); QCOMPARE(mappings.size(), 3);
    for (const auto &mapping : mappings) {
      const auto ids = mapping.split(' '); QCOMPARE(ids.size(), 2);
      for (const auto &format : {"%T", "%an%x00%ae%x00%aI%x00%cn%x00%ce%x00%cI"})
        QCOMPARE(git(dir.path(), {"show", "-s", QString("--format=") + format, QString::fromLatin1(ids[1])}),
                 git(dir.path(), {"show", "-s", QString("--format=") + format, QString::fromLatin1(ids[0])}));
      if (ids[0] != selected.toLatin1())
        QCOMPARE(git(dir.path(), {"show", "-s", "--format=%B", QString::fromLatin1(ids[1])}), git(dir.path(), {"show", "-s", "--format=%B", QString::fromLatin1(ids[0])}));
    }
    QVERIFY(!QFileInfo::exists(dir.filePath(".git/rebase-merge")));
  }
  void mergeMessageDialogSavesWithDirtyIndexWithoutRebase() {
    QTemporaryDir dir; const auto selected = mergeFixture(dir.path());
    write(dir.path(), "base", "staged draft\n"); git(dir.path(), {"add", "base"}); write(dir.path(), "base", "working draft\n");
    const auto index = read(dir.path(), ".git/index");
    QPointer<InteractiveRebaseDialog> dialog = new InteractiveRebaseDialog(git::Repository::open(dir.path()), selected, nullptr, true); dialog->show();
    auto save = dialog->findChild<QPushButton *>("StartInteractiveRebase");
    auto message = dialog->findChild<QPlainTextEdit *>("InteractiveRebaseMessage");
    QTRY_VERIFY_WITH_TIMEOUT(save->isEnabled(), 15000); QCOMPARE(save->text(), QString("Save Message"));
    message->setPlainText("Message from actual merge dialog"); QTest::mouseClick(save, Qt::LeftButton);
    QTRY_VERIFY_WITH_TIMEOUT(dialog.isNull(), 30000);
    QCOMPARE(git(dir.path(), {"show", "-s", "--format=%s", "HEAD~2"}), QByteArray("Message from actual merge dialog"));
    QCOMPARE(read(dir.path(), ".git/index"), index); QCOMPARE(read(dir.path(), "base"), QByteArray("working draft\n"));
    QVERIFY(!QFileInfo::exists(dir.filePath(".git/rebase-merge")));
  }
  void hookChangesAreGuardedAndMessageEditsAreUsed_data() {
    QTest::addColumn<QString>("kind");
    QTest::newRow("message edited") << QString("message");
    QTest::newRow("working bytes changed") << QString("working");
    QTest::newRow("hook rejects") << QString("reject");
  }
  void hookChangesAreGuardedAndMessageEditsAreUsed() {
    QFETCH(QString, kind); QTemporaryDir dir; const auto selected = mergeFixture(dir.path());
    const auto head = git(dir.path(), {"rev-parse", "HEAD"});
    if (kind == "message") hook(dir.path(), "commit-msg", "printf 'Hook edited message\\n' > \"$1\"\n");
    else if (kind == "working") hook(dir.path(), "commit-msg", "printf 'hook working edit\\n' > base\n");
    else hook(dir.path(), "commit-msg", "printf 'rejected by fixture\\n' >&2\nexit 1\n");
    const auto review = git::RewordCommit::inspect(dir.path(), selected); QVERIFY(review.ok());
    const auto result = git::RewordCommit::apply(review.snapshot, "Reviewed message");
    if (kind == "message") {
      QVERIFY2(result.ok(), qPrintable(result.error)); QCOMPARE(git(dir.path(), {"show", "-s", "--format=%s", "HEAD~2"}), QByteArray("Hook edited message"));
    } else {
      QVERIFY(!result.ok()); QVERIFY(!result.changed); QCOMPARE(git(dir.path(), {"rev-parse", "HEAD"}), head);
      if (kind == "working") QCOMPARE(read(dir.path(), "base"), QByteArray("hook working edit\n"));
    }
  }
  void publishedStaleLockedAndPendingStatesAreRefused_data() {
    QTest::addColumn<QString>("kind");
    for (const auto kind : {"published", "stale-working", "stale-index", "index-lock", "ref-lock", "pending"}) QTest::newRow(kind) << QString(kind);
  }
  void publishedStaleLockedAndPendingStatesAreRefused() {
    QFETCH(QString, kind); QTemporaryDir dir; const auto selected = mergeFixture(dir.path());
    if (kind == "published") git(dir.path(), {"update-ref", "refs/remotes/origin/main", "HEAD"});
    const auto review = git::RewordCommit::inspect(dir.path(), selected); QVERIFY(review.ok());
    const auto head = git(dir.path(), {"rev-parse", "HEAD"});
    if (kind == "stale-working") write(dir.path(), "base", "new working bytes\n");
    if (kind == "stale-index") { write(dir.path(), "base", "new index bytes\n"); git(dir.path(), {"add", "base"}); }
    if (kind == "index-lock") write(dir.path(), ".git/index.lock", "operator lock");
    if (kind == "ref-lock") write(dir.path(), ".git/refs/heads/main.lock", "operator lock");
    if (kind == "pending") write(dir.path(), ".git/BISECT_START", "main\n");
    const auto index = read(dir.path(), ".git/index"), working = read(dir.path(), "base");
    const auto result = git::RewordCommit::apply(review.snapshot, "Refused message");
    QVERIFY(!result.ok()); QVERIFY(!result.changed); QCOMPARE(git(dir.path(), {"rev-parse", "HEAD"}), head);
    QCOMPARE(read(dir.path(), ".git/index"), index); QCOMPARE(read(dir.path(), "base"), working);
    QVERIFY(git(dir.path(), {"for-each-ref", "--format=%(refname)", "refs/git-manager/reword-backup/"}).isEmpty());
  }
  void signaturesAndRawMetadataRequireConsent_data() {
    QTest::addColumn<bool>("selectedIsSigned");
    QTest::newRow("signed descendant") << false;
    QTest::newRow("signed selected merge") << true;
  }
  void signaturesAndRawMetadataRequireConsent() {
    QFETCH(bool, selectedIsSigned); QTemporaryDir dir; auto selected = mergeFixture(dir.path());
    const auto oldHead = git(dir.path(), {"rev-parse", "HEAD"});
    auto raw = git(dir.path(), {"cat-file", "commit", "HEAD"});
    const auto boundary = raw.indexOf("\n\n"); QVERIFY(boundary > 0);
    const QByteArray extra = "\ngpgsig -----BEGIN PGP SIGNATURE-----\n fixture-signature\n -----END PGP SIGNATURE-----\nencoding ISO-8859-1\nx-review preserved\n continued-extra-header";
    raw.insert(boundary, extra);
    const auto signedHead = git(dir.path(), {"hash-object", "-t", "commit", "-w", "--stdin"}, raw + '\n');
    git(dir.path(), {"update-ref", "refs/heads/main", QString::fromLatin1(signedHead), QString::fromLatin1(oldHead)});
    if (selectedIsSigned) selected = QString::fromLatin1(signedHead);
    const auto review = git::RewordCommit::inspect(dir.path(), selected); QVERIFY2(review.ok(), qPrintable(review.error)); QVERIFY(review.snapshot.signatures);
    const auto denied = git::RewordCommit::apply(review.snapshot, QString::fromUtf8("Нова назва"));
    QVERIFY(!denied.ok()); QCOMPARE(git(dir.path(), {"rev-parse", "HEAD"}), signedHead);
    const auto result = git::RewordCommit::apply(review.snapshot, QString::fromUtf8("Нова назва"), false, true);
    QVERIFY2(result.ok(), qPrintable(result.error));
    const auto rewritten = git(dir.path(), {"cat-file", "commit", "HEAD"});
    QVERIFY(!rewritten.contains("\ngpgsig ")); QVERIFY(rewritten.contains("\nx-review preserved\n continued-extra-header\n"));
    QCOMPARE(rewritten.contains("\nencoding ISO-8859-1\n"), !selectedIsSigned);
    if (selectedIsSigned) QCOMPARE(git(dir.path(), {"show", "-s", "--format=%B", "--encoding=UTF-8", "HEAD"}), QString::fromUtf8("Нова назва").toUtf8());
    QCOMPARE(git(dir.path(), {"rev-parse", result.backupRef}), signedHead);
  }
  void shallowRawParentsAreRefusedAndLinkedWorktreeKeepsItsOwnIndex() {
    QTemporaryDir source, shallow, linked; mergeFixture(source.path());
    git(shallow.path(), {"clone", "--depth=1", QUrl::fromLocalFile(source.path()).toString(), "."});
    const auto shallowHead = QString::fromLatin1(git(shallow.path(), {"rev-parse", "HEAD"}));
    const auto refused = git::RewordCommit::inspect(shallow.path(), shallowHead);
    QVERIFY(!refused.ok()); QVERIFY(refused.error.contains("parent"));
    const auto mainHead = git(source.path(), {"rev-parse", "HEAD"});
    git(source.path(), {"worktree", "add", "-b", "linked", linked.path()});
    git(linked.path(), {"config", "core.hooksPath", "missing-hooks"});
    write(linked.path(), "base", "linked staging\n"); git(linked.path(), {"add", "base"});
    write(linked.path(), "base", "linked working\n");
    const auto review = git::RewordCommit::inspect(linked.path(), QString::fromLatin1(mainHead)); QVERIFY2(review.ok(), qPrintable(review.error));
    const auto index = read(linked.path(), QString::fromUtf8(git(linked.path(), {"rev-parse", "--path-format=absolute", "--git-path", "index"})));
    const auto result = git::RewordCommit::apply(review.snapshot, "Linked merge renamed"); QVERIFY2(result.ok(), qPrintable(result.error));
    QCOMPARE(git(source.path(), {"rev-parse", "main"}), mainHead);
    QCOMPARE(read(linked.path(), review.snapshot.indexPath), index); QCOMPARE(read(linked.path(), "base"), QByteArray("linked working\n"));
  }
};
TEST_MAIN(TestRewordCommit)
#include "RewordCommit.moc"
