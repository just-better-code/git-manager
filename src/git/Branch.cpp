//
//          Copyright (c) 2016, Scientific Toolworks, Inc.
//
// This software is licensed under the MIT License. The LICENSE.md file
// describes the conditions under which this software may be distributed.
//
// Author: Jason Haslam
//

#include "AnnotatedCommit.h"
#include "Branch.h"
#include "Commit.h"
#include "Config.h"
#include "Diff.h"
#include "Remote.h"
#include "Repository.h"
#include "RevWalk.h"
#include "git2/buffer.h"
#include "git2/branch.h"
#include "git2/merge.h"
#include "git2/refs.h"
#include "git2/remote.h"
#include "git2/signature.h"
#include "git2/transaction.h"
#include <QScopeGuard>
#include <QObject>

namespace git {

namespace {

const QString kRebaseFmt = "branch.%1.rebase";

QStringList configValues(git_config *config, const QString &key, bool &ok) {
  QStringList values;
  const int error = git_config_get_multivar_foreach(config, key.toUtf8(), nullptr,
      [](const git_config_entry *entry, void *payload) {
        static_cast<QStringList *>(payload)->append(QString::fromUtf8(entry->value));
        return 0;
      }, &values);
  if (error && error != GIT_ENOTFOUND) ok = false;
  return values;
}

Branch::TrackingCandidate inspectTracking(git_repository *repo, git_config *config,
    const QString &localRef, const QString &remoteName) {
  Branch::TrackingCandidate result;
  if (!localRef.startsWith("refs/heads/") || remoteName.isEmpty() || remoteName == "." ||
      !Reference::isNameValid(localRef)) return result;
  const auto branchName = localRef.mid(11);
  const auto remoteRef = "refs/remotes/" + remoteName + '/' + branchName;
  if (!Reference::isNameValid(remoteRef)) return result;
  bool ok = true;
  if (!configValues(config, "branch." + branchName + ".remote", ok).isEmpty() ||
      !configValues(config, "branch." + branchName + ".merge", ok).isEmpty()) return result;
  const auto urls = configValues(config, "remote." + remoteName + ".url", ok);
  const auto mappings = configValues(config, "remote." + remoteName + ".fetch", ok);
  if (!ok || urls.size() != 1 || urls.first().isEmpty()) return result;
  bool mapped = false;
  for (auto mapping : mappings) {
    if (mapping.startsWith('+')) mapping.remove(0, 1);
    const auto parts = mapping.split(':');
    if (parts.size() != 2 || !parts[0].startsWith("refs/heads/") ||
        parts[1] != "refs/remotes/" + remoteName + '/' + parts[0].mid(11)) return result;
    if (parts[0] == "refs/heads/*" || parts[0] == localRef) mapped = true;
  }
  if (!mapped) return result;
  git_reference *local = nullptr, *remote = nullptr;
  const auto release = qScopeGuard([&] { git_reference_free(local); git_reference_free(remote); });
  if (git_reference_lookup(&local, repo, localRef.toUtf8()) ||
      git_reference_lookup(&remote, repo, remoteRef.toUtf8()) ||
      git_reference_type(local) != GIT_REFERENCE_DIRECT ||
      git_reference_type(remote) != GIT_REFERENCE_DIRECT) return result;
  char localOid[GIT_OID_MAX_HEXSIZE + 1]{}, remoteOid[GIT_OID_MAX_HEXSIZE + 1]{};
  git_oid_tostr(localOid, sizeof localOid, git_reference_target(local));
  git_oid_tostr(remoteOid, sizeof remoteOid, git_reference_target(remote));
  result.localRef = localRef; result.localOid = QString::fromLatin1(localOid);
  result.remoteName = remoteName; result.remoteRef = remoteRef;
  result.remoteOid = QString::fromLatin1(remoteOid);
  result.fetchMappings = mappings; result.remoteUrl = urls.first();
  return result;
}

} // namespace

Branch::Branch() : Reference() {}

Branch::Branch(git_reference *ref) : Reference(ref) {
  if (isValid() && !isBranch())
    d.clear();
}

Branch::Branch(const Reference &rhs) : Reference(rhs) {
  if (isValid() && !isBranch())
    d.clear();
}

Branch Branch::upstream() const {
  Q_ASSERT(isLocalBranch());

  git_reference *ref = nullptr;
  git_branch_upstream(&ref, d.data());
  return Branch(ref);
}

bool Branch::setUpstream(const Branch &upstream) {
  Q_ASSERT(isLocalBranch());

  git_config *config = nullptr;
  git_transaction *settings = nullptr;
  const auto release = qScopeGuard([&] { git_transaction_free(settings); git_config_free(config); });
  if (git_repository_config(&config, git_reference_owner(d.data()))) return false;
  const auto remoteKey = "branch." + this->name() + ".remote";
  const auto mergeKey = "branch." + this->name() + ".merge";
  bool readable = true;
  if (!upstream.isValid() && configValues(config, remoteKey, readable).isEmpty() &&
      configValues(config, mergeKey, readable).isEmpty() && readable) return true;
  if (git_config_lock(&settings, config)) return false;
  QByteArray buffer;
  if (upstream.isValid())
    buffer = upstream.name().toUtf8();

  const char *name = !buffer.isEmpty() ? buffer.constData() : nullptr;
  if (name) {
    if (git_branch_set_upstream(d.data(), name)) return false;
  } else {
    for (const auto &key : {remoteKey, mergeKey}) {
      const auto values = configValues(config, key, readable);
      if (!readable || (!values.isEmpty() && git_config_delete_entry(config, key.toUtf8()))) return false;
    }
  }
  if (git_transaction_commit(settings)) return false;

  emit repo().notifier()->referenceUpdated(*this);
  return true;
}

Branch::TrackingCandidate Branch::trackingCandidate(const Repository &repository,
    const QString &localRef, const QString &remoteName) {
  git_repository *native = nullptr;
  git_config *config = nullptr;
  const auto release = qScopeGuard([&] { git_config_free(config); git_repository_free(native); });
  if (!repository.isValid() ||
      git_repository_open(&native, repository.dir().absolutePath().toUtf8()) ||
      git_repository_config(&config, native)) return {};
  return inspectTracking(native, config, localRef, remoteName);
}

QString Branch::trackExisting(const Repository &repository, const TrackingCandidate &candidate) {
  if (!candidate.isValid()) return QObject::tr("No reviewed upstream candidate is available.");
  git_repository *native = nullptr;
  git_config *config = nullptr;
  git_transaction *refs = nullptr, *settings = nullptr;
  const auto release = qScopeGuard([&] {
    git_transaction_free(settings); git_transaction_free(refs);
    git_config_free(config); git_repository_free(native);
  });
  if (!repository.isValid() ||
      git_repository_open(&native, repository.dir().absolutePath().toUtf8()) ||
      git_transaction_new(&refs, native))
    return QObject::tr("Could not open the repository for upstream configuration.");
  // Hold both reviewed refs stable without creating, moving or deleting them.
  QStringList names{candidate.localRef, candidate.remoteRef}; names.sort();
  for (const auto &name : names)
    if (git_transaction_lock_ref(refs, name.toUtf8()))
      return QObject::tr("Could not lock the reviewed branches: %1").arg(Repository::lastError());
  if (git_repository_config(&config, native) || git_config_lock(&settings, config))
    return QObject::tr("Could not lock upstream configuration: %1").arg(Repository::lastError());
  const auto current = inspectTracking(native, config, candidate.localRef, candidate.remoteName);
  if (!current.isValid() || current.localOid != candidate.localOid ||
      current.remoteRef != candidate.remoteRef || current.remoteOid != candidate.remoteOid ||
      current.remoteUrl != candidate.remoteUrl || current.fetchMappings != candidate.fetchMappings)
    return QObject::tr("The branch, remote or upstream settings changed. Review them again before tracking.");
  const auto branchName = candidate.localRef.mid(11);
  // The same two configuration entries written by branch --set-upstream-to;
  // commit together so a failed second write never leaves partial tracking.
  if (git_config_set_string(config, ("branch." + branchName + ".remote").toUtf8(), candidate.remoteName.toUtf8()) ||
      git_config_set_string(config, ("branch." + branchName + ".merge").toUtf8(), candidate.localRef.toUtf8()) ||
      git_transaction_commit(settings))
    return QObject::tr("Could not configure upstream: %1").arg(Repository::lastError());
  emit repository.notifier()->referenceUpdated(repository.lookupRef(candidate.localRef));
  return {};
}

bool Branch::isMerged() const {
  if (!isLocalBranch())
    return false;

  Branch branch = upstream();
  if (!branch.isValid())
    branch = repo().head();

  if (!branch.isValid())
    return false;

  return !difference(branch);
}

Remote Branch::remote() const {
  if (isLocalBranch()) {
    Branch up = upstream();
    return up.isValid() ? up.remote() : Remote();
  }

  git_buf buf = GIT_BUF_INIT;
  git_repository *repo = git_reference_owner(d.data());
  if (git_branch_remote_name(&buf, repo, qualifiedName().toUtf8()))
    return Remote();

  git_remote *remote = nullptr;
  if (git_remote_lookup(&remote, repo, buf.ptr)) {
    git_buf_dispose(&buf);
    return Remote();
  }

  git_buf_dispose(&buf);
  return Remote(remote);
}

Branch Branch::rename(const QString &name) {
  Q_ASSERT(isLocalBranch());

  git_reference *ref = nullptr;
  if (git_branch_move(&ref, d.data(), name.toUtf8(), false))
    return Branch();

  // Invalidate this branch.
  d.clear();

  Branch branch(ref);
  emit branch.repo().notifier()->referenceUpdated(branch);
  return branch;
}

QString Branch::remove(bool force) {
  // Remember name.
  QString name = this->name();

  Repository repo = this->repo();
  emit repo.notifier()->referenceAboutToBeRemoved(*this);

  QString error;
  if (force ? git_reference_delete(d.data()) : git_branch_delete(d.data())) {
    // Notifier callbacks can execute Git and replace its thread-local error.
    error = Repository::lastError();
    d.clear(); // Invalidate this branch.
  }

  // We have to notify even if removal failed and the branch is still valid.
  // Clients can check this branch to see if the branch was really removed.
  emit repo.notifier()->referenceRemoved(name);
  return error;
}

bool Branch::isRebase() const {
  return repo().gitConfig().value<bool>(kRebaseFmt.arg(name()));
}

void Branch::setRebase(bool checked) {
  repo().gitConfig().setValue(kRebaseFmt.arg(name()), checked);
}

AnnotatedCommit Branch::annotatedCommitFromFetchHead() const {
  Branch up = upstream();
  if (!up.isValid())
    return AnnotatedCommit();

  Remote remote = up.remote();
  if (!remote.isValid())
    return AnnotatedCommit();

  Commit commit = up.target();
  if (!commit.isValid())
    return AnnotatedCommit();

  git_annotated_commit *head = nullptr;
  QByteArray url = remote.url().toUtf8();
  QByteArray name = qualifiedName().toUtf8();
  git_repository *repo = git_reference_owner(d.data());
  if (git_annotated_commit_from_fetchhead(&head, repo, name, url, commit))
    return AnnotatedCommit();

  return AnnotatedCommit(head, repo);
}

bool Branch::isNameValid(const QString &name) {
  return Reference::isNameValid(QString("refs/heads/%1").arg(name));
}

} // namespace git
