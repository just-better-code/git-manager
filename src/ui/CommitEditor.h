#ifndef COMMITEDITOR_H
#define COMMITEDITOR_H

#include "git/Repository.h"
#include "git/Diff.h"
#include "git/Reference.h"
#include "git/CommitScope.h"

#include <QFrame>
#include <QTextCharFormat>

class QPushButton;
class QLabel;
class TemplateButton;
class TextEdit;
class QTextEdit;
class QCheckBox;

/*!
 * \brief The CommitEditor class
 * This widget contains the textedit element for entering the commit message,
 * the buttons for commiting, staging all and unstage all
 * If a rebase is ongoing, the rebase continue and rebase abort button is shown
 */
class CommitEditor : public QFrame {
  Q_OBJECT

public:
  CommitEditor(const git::Repository &repo, QWidget *parent = nullptr);
  ~CommitEditor() override;
  void commit(bool force = false);
  void abortRebase();
  void continueRebase();
  bool isRebaseAbortVisible() const;
  bool isRebaseContinueVisible() const;
  bool isCommitEnabled() const;
  void stage();
  bool isStageEnabled() const;
  void unstage();
  bool isUnstageEnabled() const;
  static QString createFileList(const QStringList &list, int maxFiles);
  void setMessage(const QStringList &files);
  void setMessage(const QString &message);
  QString message() const;
  void offerUndoneMessage(const QString &message);
  void setDiff(const git::Diff &diff);
  void setIndexLoading(bool loading);
  git::Reference amendedHead() const;
  void beginAmend();
  void resetAfterCommit();
  bool beginSelectedCommit(const QStringList &paths);
  QStringList commitPaths() const { return mCommitPaths; }
  void refreshCommitReview();

signals:
  void amendChanged();

public slots:
  void applyTemplate(const QString &t, const QStringList &files);
  void applyTemplate(const QString &t);

private:
  void updateButtons(bool yieldFocus = true);
  void submit(bool pushAfter, bool force = false);
  void generateMessage();
  QTextEdit *textEdit() const;

  git::Repository mRepo;
  git::Diff mDiff;
  QStringList mCommitPaths;
  git::CommitScopeReview mScopeReview;

  QLabel *mStatus;
  TextEdit *mMessage;
  QPushButton *mUseUndoneMessage;
  QString mUndoneMessage;
  QPushButton *mStage;
  QPushButton *mUnstage;
  QPushButton *mCommit;
  QPushButton *mCommitPush;
  QCheckBox *mAmend;
  QLabel *mAmendNotice;
  git::Reference mAmendHead;
  QString mNormalMessage;
  QPushButton *mRebaseAbort;
  QPushButton *mRebaseContinue;
  QPushButton *mMergeAbort;
  TemplateButton *mTemplate;

  bool mHasMessage = false;
  bool mPopulate = true;
  bool mIndexLoading = false;

  QString mDictName;
  QString mDictPath;
  QString mUserDict;

  QTextCharFormat mSpellError;
  QTextCharFormat mSpellIgnore;

  friend class TestCommitEditor;
};

#endif // COMMITEDITOR_H
