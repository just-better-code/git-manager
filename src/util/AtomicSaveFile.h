// Copyright (c) 2026 Git Manager contributors. MIT License.
#pragma once
#include <QSaveFile>

class AtomicSaveFile final : public QSaveFile {
public:
  using QSaveFile::QSaveFile;

  bool commit() {
    // Check buffered writes before the original can be replaced. Qt 6.4's
    // close-time flush does not reliably propagate errors to QSaveFile.
    if (!flush()) {
      auto reason = errorString();
      cancelWriting();
      setErrorString(reason.isEmpty() ? QObject::tr("Unable to write the file. The previous version was kept.") : reason);
      return false;
    }
    if (QSaveFile::commit()) return true;
    if (errorString().isEmpty()) setErrorString(QObject::tr("Unable to replace the file. The previous version was kept."));
    return false;
  }
};
