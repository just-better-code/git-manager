//
//          Copyright (c) 2016, Scientific Toolworks, Inc.
//
// This software is licensed under the MIT License. The LICENSE.md file
// describes the conditions under which this software may be distributed.
//
// Author: Jason Haslam
//

#include "LogEntry.h"
#include <QRegularExpression>

LogEntry::LogEntry(QObject *parent) : QObject(parent) {}

LogEntry::LogEntry(Kind kind, const QString &text, const QString &title,
                   LogEntry *parent)
    : QObject(parent), mKind(kind), mText(sanitizedText(text)),
      mTitle(sanitizedText(title)) {
  mTimestamp = QDateTime::currentDateTime();

  // Connect progress timer.
  connect(&mTimer, &QTimer::timeout, [this] {
    ++mProgress;
    if (LogEntry *root = rootEntry())
      emit root->dataChanged(this);
  });
}

void LogEntry::setText(const QString &text) {
  mText = sanitizedText(text);
  if (LogEntry *root = rootEntry())
    emit root->dataChanged(this);
}

QString LogEntry::sanitizedText(const QString &text) {
  QString result = text;
  // Redact the complete userinfo: a token can be the username with no password.
  static const QRegularExpression userInfo(
      R"(([a-z][a-z0-9+.-]*://)[^/\s<>"']*@)",
      QRegularExpression::CaseInsensitiveOption);
  static const QRegularExpression querySecret(
      R"(([?&](?:access_token|private_token|oauth_token|token|password|passwd|client_secret|api_key|apikey|signature|x-amz-signature)=)[^&#\s<>"']+)",
      QRegularExpression::CaseInsensitiveOption);
  static const QRegularExpression authorization(
      R"((\b(?:proxy-)?authorization\s*:\s*(?:basic|bearer)\s+)[^\s<>"']+)",
      QRegularExpression::CaseInsensitiveOption);
  result.replace(userInfo, "\\1[redacted]@");
  result.replace(querySecret, "\\1[redacted]");
  result.replace(authorization, "\\1[redacted]");
  return result;
}

LogEntry *LogEntry::rootEntry() const {
  LogEntry *parent = parentEntry();
  return parent ? parent->rootEntry() : const_cast<LogEntry *>(this);
}

LogEntry *LogEntry::parentEntry() const {
  return qobject_cast<LogEntry *>(parent());
}

void LogEntry::addEntries(const QList<LogEntry *> &entries) {
  insertEntries(mEntries.size(), entries);
}

LogEntry *LogEntry::addEntry(Kind kind, const QString &text) {
  return insertEntry(mEntries.size(), kind, text);
}

LogEntry *LogEntry::addEntry(const QString &text, const QString &title) {
  return insertEntry(mEntries.size(), Entry, text, title);
}

void LogEntry::insertEntries(int row, const QList<LogEntry *> &entries) {
  LogEntry *root = rootEntry();
  emit root->entriesAboutToBeInserted(this, row, entries.size());
  for (int i = 0; i < entries.size(); ++i) {
    LogEntry *entry = entries.at(i);
    entry->setParent(this);
    mEntries.insert(row + i, entry);
    const auto notifyErrors = [root](const auto &self, LogEntry *item) -> void {
      if (item->kind() == Error) {
        emit root->errorInserted();
        emit root->errorAdded(item);
      }
      for (auto child : item->entries()) self(self, child);
    };
    notifyErrors(notifyErrors, entry);
  }
  emit root->entriesInserted();
}

LogEntry *LogEntry::insertEntry(int row, Kind kind, const QString &text,
                                const QString &title) {
  LogEntry *entry = new LogEntry(kind, text, title, this);
  insertEntries(row, {entry});
  return entry;
}

LogEntry *LogEntry::lastEntry() const {
  if (mEntries.isEmpty())
    return nullptr;
  return mEntries.last();
}

bool LogEntry::errorDialogHandled() const {
  return mErrorDialogHandled ||
         (parentEntry() && parentEntry()->errorDialogHandled());
}

void LogEntry::setBusy(bool busy) {
  if (!busy) {
    mTimer.stop();
    mProgress = -1;
  } else {
    mProgress = 0;
    mTimer.start(50);
  }

  if (LogEntry *root = rootEntry())
    emit root->dataChanged(this);
}
