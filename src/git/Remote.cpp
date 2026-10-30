//
//          Copyright (c) 2016, Scientific Toolworks, Inc.
//
// This software is licensed under the MIT License. The LICENSE.md file
// describes the conditions under which this software may be distributed.
//
// Author: Jason Haslam
//

#include "Remote.h"
#include "Branch.h"
#include "Config.h"
#include "Id.h"
#include "qtsupport.h"
#include "TagRef.h"
#include "git2/buffer.h"
#include "git2/clone.h"
#include "git2/remote.h"
#include "git2/refs.h"
#include "git2/refspec.h"
#include "git2/repository.h"
#include "git2/version.h"
#include "git2/signature.h"
#include "git2/transaction.h"
#include "git2/sys/errors.h"
#include <libssh2.h>
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QNetworkProxyFactory>
#include <QRegularExpression>
#include <QSettings>
#include <QTextStream>
#include <QTime>
#include <QUrl>
#include <QVector>
#include <functional>
#include <QScopeGuard>
#include <cstdint>
#include <algorithm>

namespace git {

namespace {

const QString kLogKey = "remote/log";
const QStringList kKeyKinds = {"ed25519", "rsa", "dsa"};

QString keyFile(const QString &path = QString()) {
  QDir dir = QDir::home();
  if (!path.isEmpty()) {
    QFileInfo file(path);

    if (!file.isAbsolute())
      file.setFile(dir.absolutePath() + '/' + file.filePath());

    if (file.exists())
      return file.absoluteFilePath();
  }

  if (!dir.cd(".ssh"))
    return QString();

  for (const QString &kind : kKeyKinds) {
    QString name = QString("id_%1").arg(kind);
    if (dir.exists(name))
      return dir.absoluteFilePath(name);
  }

  return QString();
}

static QRegularExpression urlRegex{"^[0-9a-zA-Z+-]+://"};
static QRegularExpression sshRegex{
    "^(([^:@/\\\\]+)@)?([0-9a-zA-Z+.-]{2,}):(.*)$"};
QUrl parseUrl(const QString &url) {
  QUrl res;

  if (urlRegex.match(url).hasMatch()) {
    res = QUrl(url);
  } else {
    QRegularExpressionMatch matches = sshRegex.match(url);
    if (matches.hasMatch()) {
      res.setScheme("ssh");

      res.setUserName(matches.captured(2));
      res.setHost(matches.captured(3));

      QString path = matches.captured(4);
      if (!path.startsWith('/')) {
        path.push_front('/');
      }

      res.setPath(path);
    } else {
      res = QUrl::fromLocalFile(url);
    }
  }

  return res;
}

int pack_progress(int stage, unsigned int current, unsigned int total,
                  void *payload) {
  Remote::Callbacks *cbs = reinterpret_cast<Remote::Callbacks *>(payload);
  if (stage == GIT_PACKBUILDER_ADDING_OBJECTS) {
    cbs->add(total, current);
  } else if (stage == GIT_PACKBUILDER_DELTAFICATION) {
    cbs->delta(total, current);
  }

  return 0;
}

int push_transfer_progress(unsigned int current, unsigned int total,
                           size_t bytes, void *payload) {
  Remote::Callbacks *cbs = reinterpret_cast<Remote::Callbacks *>(payload);
  if (cbs->state() == Remote::Callbacks::Transfer) {
    if (!cbs->transfer(total, current, bytes))
      return -1;
  }

  return 0;
}

int push_update_reference(const char *name, const char *status, void *payload) {
  if (status)
    reinterpret_cast<Remote::Callbacks *>(payload)->rejected(name, status);
  return 0;
}

int push_negotiation(const git_push_update **updates, size_t len,
                     void *payload) {
  QList<Remote::PushUpdate> list;
  for (size_t i = 0; i < len; ++i) {
    const git_push_update *update = updates[i];
    list.append(
        {update->src_refname, update->dst_refname, update->src, update->dst});
  }

  Remote::Callbacks *cbs = reinterpret_cast<Remote::Callbacks *>(payload);
  return cbs->negotiation(list) ? 0 : -1;
}

class ConfigFile {
public:
  struct Host {
    QString file;
    QString hostName;
    QString user;
    QStringList patterns;
    uint16_t port = 0;
  };

  ConfigFile(const QString &path) {
    QFileInfo file(path);
    QDir dir = QDir::home();
    if (path.isEmpty()) {
      if (!dir.cd(".ssh"))
        return;

      file.setFile(dir.absoluteFilePath("config"));
    }

    if (!file.isAbsolute())
      file.setFile(dir.absolutePath() + '/' + file.filePath());

    mFile.reset(new QFile(file.absoluteFilePath()));
    if (!mFile->open(QFile::ReadOnly))
      return;

    mValid = true;
  }

  bool isValid() const { return mValid; }

  void apply(const QString &hostname,
             std::function<void(const Host &)> handler) const {
    for (Host host : parse()) {
      if (host.patterns.empty()) {
        handler(host);
      } else {
        bool matched = false;

        for (const QString &pattern : host.patterns) {
          QRegularExpression re{
              QRegularExpression::wildcardToRegularExpression(pattern)};
          if (re.match(hostname).hasMatch()) {
            handler(host);
            matched = true;
            break;
          }
        }

        if (matched) {
          break;
        }
      }
    }
  }

private:
  bool mValid = false;
  QScopedPointer<QFile> mFile;

  QList<Host> parse() const {
    Q_ASSERT(isValid());

    QList<Host> hosts;
    QTextStream in(mFile.data());
    hosts.append(Host{});
    while (!in.atEnd()) {
      // Skip comments and empty lines.
      QString line = in.readLine().trimmed();
      if (line.isEmpty() || line.startsWith('#'))
        continue;

      // Split into keyword and arguments.
      // FIXME: Doesn't handle quoted arguments.
      QRegularExpression re("(\\s+|\\s*=\\s*)");
      QStringList words = line.split(re);
      QString keyword = words.takeFirst().toLower();
      if (keyword == "host") {
        Host host;
        host.patterns = words;
        hosts.append(host);
      } else if (keyword == "hostname") {
        if (!hosts.isEmpty() && !words.isEmpty())
          hosts.last().hostName = words.first();
      } else if (keyword == "user") {
        if (!hosts.isEmpty() && !words.isEmpty())
          hosts.last().user = words.first();
      } else if (keyword == "identityfile") {
        if (!hosts.isEmpty() && !words.isEmpty()) {
          QString file = words.first();
          hosts.last().file = file.replace('~', QDir::homePath());
        }
      } else if (keyword == "port") {
        if (!hosts.isEmpty() && !words.isEmpty() && hosts.last().port == 0) {
          bool ok;
          uint16_t port = words.first().toUShort(&ok);
          if (ok) {
            hosts.last().port = port;
          }
        }
      }
    }

    return hosts;
  }
};

} // namespace

#ifndef USE_SYSTEM_LIBGIT2
void Remote::Callbacks::connected(git_remote *remote, void *payload) {
  Remote::Callbacks *cbs = reinterpret_cast<Remote::Callbacks *>(payload);
  cbs->mRemote = remote;
}

void Remote::Callbacks::about_to_disconnect(git_remote *remote, void *payload) {
  Q_UNUSED(remote)

  Remote::Callbacks *cbs = reinterpret_cast<Remote::Callbacks *>(payload);
  cbs->mRemote = nullptr;
}
#endif

int Remote::Callbacks::sideband(const char *str, int len, void *payload) {
  Remote::Callbacks *cbs = reinterpret_cast<Remote::Callbacks *>(payload);
  cbs->sideband(QString::fromUtf8(str, len));
  return 0;
}

static void interactiveCallback(const char *name, int name_len,
                                const char *instruction, int instruction_len,
                                int num_prompts,
                                const LIBSSH2_USERAUTH_KBDINT_PROMPT *prompts,
                                LIBSSH2_USERAUTH_KBDINT_RESPONSE *responses,
                                void **abstract) {
  if (num_prompts == 0)
    return;

  Remote::Callbacks *cbs = (Remote::Callbacks *)*abstract;

  QVector<Remote::SshInteractivePrompt> promptsVector(num_prompts);
  QVector<QString> responsesVector(num_prompts);

  for (int i = 0; i < num_prompts; ++i) {
    promptsVector[i] = {
        QString::fromUtf8((const char *)prompts[i].text, prompts[i].length),
        (bool)prompts[i].echo};
  }

  cbs->interactiveAuth(QString::fromUtf8(name, name_len),
                       QString::fromUtf8(instruction, instruction_len),
                       promptsVector, responsesVector);

  if (responsesVector.length() < num_prompts)
    responsesVector.resize(num_prompts);

  for (int i = 0; i < num_prompts; ++i) {
    if (responsesVector[i].isEmpty()) {
      responses[i].text = nullptr;
      responses[i].length = 0;

    } else {
      // The newline is also sent by OpenSSH and needed for some
      // keyboard-interactive prompts
      QByteArray bytes = (responsesVector[i] + "\n").toUtf8();

      // Use malloc and copy the response data to it
      // libssh2 free()s this memory by itself
      responses[i].length = bytes.size() - 1;
      responses[i].text = (char *)malloc(responses[i].length);

      memcpy(responses[i].text, bytes.data(), responses[i].length);
    }
  }
}

int Remote::Callbacks::credentials(git_credential **out, const char *url,
                                   const char *name, unsigned int types,
                                   void *payload) {
  Remote::Callbacks *cbs = reinterpret_cast<Remote::Callbacks *>(payload);
  if (types & GIT_CREDENTIAL_SSH_KEY) {
    const git_error *error = git_error_last();

    // First try to get key from agent.
    if (!cbs->mAgentNames.contains(name)) {
      log(QString("agent: %1").arg(name));
      cbs->mAgentNames.insert(name);
      if (cbs->connectToAgent())
        return git_credential_ssh_key_from_agent(out, name);

    } else if (error) {
      log(error->message);
    }

    // Read SSH config file.
    QString key;
    ConfigFile configFile(cbs->configFilePath());
    if (configFile.isValid()) {
      // Extract hostname from the unresolved URL.
      configFile.apply(parseUrl(cbs->url()).host(),
                       [&key, cbs](const ConfigFile::Host &host) {
                         if (!host.file.isEmpty() &&
                             !cbs->mKeyFiles.contains(host.file)) {
                           key = host.file;
                         }
                       });
    }

    if (key.isEmpty()) {
      key = keyFile(cbs->keyFilePath());
      if (cbs->mKeyFiles.contains(key))
        key = "";
    }

    // Search for default keys.
    if (!key.isEmpty()) {
      cbs->mKeyFiles.insert(key);

      if (!QFile::exists(key)) {
        QString err = QString("identity file not found: %1").arg(key);
        git_error_set_str(GIT_ERROR_NET, err.toUtf8());
        return -GIT_ERROR_NET;
      }

      QString pub = QString("%1.pub").arg(key);
      if (!QFile::exists(pub))
        pub = "";

      // Check if the private key is encrypted.
      QFile file(key);
      if (!file.open(QFile::ReadOnly)) {
        git_error_set_str(GIT_ERROR_NET, "failed to open SSH identity file");
        return -GIT_ERROR_NET;
      }

      QTextStream in(&file);
      in.readLine(); // -----BEGIN PRIVATE KEY-----
      QString line = in.readLine();
      if (!line.startsWith("Proc-Type:") || !line.endsWith("ENCRYPTED")) {
        QByteArray base64 = QByteArray::fromBase64(line.toLocal8Bit());
        if (!base64.contains("aes256-ctr") || !base64.contains("bcrypt"))
          return git_credential_ssh_key_new(
              out, name,
              !pub.isEmpty() ? pub.toLocal8Bit().constData() : nullptr,
              key.toLocal8Bit(), nullptr);
      }

      // Prompt for passphrase to decrypt key.
      QString passphrase;
      QString username = name;
      if (!cbs->credentials(url, username, passphrase))
        return -1;

      return git_credential_ssh_key_new(
          out, username.toUtf8(),
          !pub.isEmpty() ? pub.toLocal8Bit().constData() : nullptr,
          key.toLocal8Bit(), passphrase.toUtf8());
    }
  }

  if (types & GIT_CREDENTIAL_USERPASS_PLAINTEXT) {
    QString password;
    QString username = QUrl::fromPercentEncoding(name);
    if (cbs->credentials(url, username, password)) {
      return git_credential_userpass_plaintext_new(out, username.toUtf8(),
                                                   password.toUtf8());
    }
  }

  if (types & GIT_CREDENTIAL_SSH_INTERACTIVE) {
    return git_credential_ssh_interactive_new(out, name, interactiveCallback,
                                              cbs);
  }

  return -1;
}

int Remote::Callbacks::certificate(git_cert *cert, int valid, const char *host,
                                   void *payload) {
  Q_UNUSED(host)

  if (valid || cert->cert_type == GIT_CERT_HOSTKEY_LIBSSH2)
    return 0;

  int noVerify = 0;
  QByteArray env = qgetenv("GIT_SSL_NO_VERIFY");
  if (!env.isNull() && !git_config_parse_bool(&noVerify, env) && noVerify)
    return 0;

  Repository repo = reinterpret_cast<Remote::Callbacks *>(payload)->repo();
  Config config = repo.isValid() ? repo.gitConfig() : Config::global();
  if (!config.value<bool>("http.sslVerify", true))
    return 0;

  git_error_set_str(GIT_ERROR_SSL, "invalid certificate");
  return -GIT_ERROR_SSL;
}

int Remote::Callbacks::transfer(const git_indexer_progress *stats,
                                void *payload) {
  Remote::Callbacks *cbs = reinterpret_cast<Remote::Callbacks *>(payload);
  switch (cbs->state()) {
    case Transfer:
      return cbs->transfer(stats->total_objects, stats->received_objects,
                           stats->received_bytes)
                 ? 0
                 : -1;

    case Resolve:
      return cbs->resolve(stats->total_deltas, stats->indexed_deltas) ? 0 : -1;

    case Update:
      return 0;
  }
  return 0;
}

int Remote::Callbacks::update(const char *name, const git_oid *a,
                              const git_oid *b, void *payload) {
  reinterpret_cast<Remote::Callbacks *>(payload)->update(name, a, b);
  return 0;
}

int Remote::Callbacks::remoteReady(git_remote *remote, int direction,
                                   void *payload) {
  Q_UNUSED(direction)

  Remote::Callbacks *cbs = reinterpret_cast<Remote::Callbacks *>(payload);
  QString resolved(git_remote_url(remote));
  if (!cbs->url(resolved))
    return -1;

  QUrl resolvedUrl = parseUrl(resolved);

  // Find matching config entry.
  if (resolvedUrl.scheme().compare("ssh", Qt::CaseInsensitive) == 0) {
    ConfigFile configFile(cbs->configFilePath());
    if (configFile.isValid()) {
      bool explicitPort = resolvedUrl.port() >= 0;
      bool explicitUser = !resolvedUrl.userName().isEmpty();

      configFile.apply(resolvedUrl.host(),
                       [&resolvedUrl, explicitPort,
                        explicitUser](const ConfigFile::Host &host) {
                         if (!host.hostName.isEmpty()) {
                           resolvedUrl.setHost(host.hostName);
                         }

                         if (host.port != 0 && !explicitPort) {
                           resolvedUrl.setPort(host.port);
                         }

                         if (!host.user.isEmpty() && !explicitUser) {
                           resolvedUrl.setUserName(host.user);
                         }
                       });
    }
  }

  resolved = resolvedUrl.toString();
  git_remote_set_instance_url(remote, resolved.toUtf8());
  return 0;
}

void Remote::Callbacks::stop() {
#ifndef USE_SYSTEM_LIBGIT2
  if (mRemote)
    git_remote_stop(mRemote);
#endif
}

Remote::Remote() {}

Remote::Remote(git_remote *remote) : d(remote, git_remote_free) {}

QString Remote::name() const {
  QString name = git_remote_name(d.data());
  return !name.isEmpty() ? name : url();
}

void Remote::setName(const QString &name) {
  git_strarray problems;
  const char *current = git_remote_name(d.data());
  git_repository *repo = git_remote_owner(d.data());
  if (git_remote_rename(&problems, repo, current, name.toUtf8()))
    return;

  // FIXME: Report problems?
  git_strarray_dispose(&problems);
}

QString Remote::url() const { return git_remote_url(d.data()); }

QString Remote::pushUrl() const {
  const char *configured = git_remote_pushurl(d.data());
  return configured ? QString::fromUtf8(configured) : url();
}

void Remote::setUrl(const QString &url) {
  git_repository *repo = git_remote_owner(d.data());
  git_remote_set_url(repo, git_remote_name(d.data()), url.toUtf8());
}

bool Remote::supportsFetchDepth() {
#if LIBGIT2_VERSION_MAJOR > 1 || (LIBGIT2_VERSION_MAJOR == 1 && LIBGIT2_VERSION_MINOR >= 9)
  return true;
#else
  return false;
#endif
}

bool Remote::isShallow() const {
  return isValid() && git_repository_is_shallow(git_remote_owner(d.data())) == 1;
}

bool Remote::lastAdvertisedHeads(QStringList &qualifiedNames) const {
  qualifiedNames.clear();
  if (!isValid()) return false;
  const git_remote_head **advertised = nullptr; size_t count = 0;
  if (git_remote_ls(&advertised, &count, d.data())) return false;
  for (size_t i = 0; i < count; ++i)
    if (advertised[i]->name && QByteArray(advertised[i]->name).startsWith("refs/heads/"))
      qualifiedNames << QString::fromUtf8(advertised[i]->name);
  return true;
}

Result Remote::heads(Callbacks *callbacks, QList<Head> &heads) {
  heads.clear();
  git_remote *remote = nullptr;
  if (const int error = git_remote_dup(&remote, d.data())) return error;
  git_remote_callbacks cbs = GIT_REMOTE_CALLBACKS_INIT;
  const auto release = qScopeGuard([&] {
#ifndef USE_SYSTEM_LIBGIT2
    git_remote_disconnect(remote, &cbs);
#else
    git_remote_disconnect(remote);
#endif
    git_remote_free(remote);
  });
#ifndef USE_SYSTEM_LIBGIT2
  cbs.connected = &Remote::Callbacks::connected;
  cbs.about_to_disconnect = &Remote::Callbacks::about_to_disconnect;
#endif
  cbs.credentials = &Remote::Callbacks::credentials;
  cbs.certificate_check = &Remote::Callbacks::certificate;
  cbs.remote_ready = &Remote::Callbacks::remoteReady;
  cbs.payload = callbacks;
  git_proxy_options proxyOpts = GIT_PROXY_OPTIONS_INIT;
  const auto proxy = proxyUrl(url(), proxyOpts.type);
  proxyOpts.url = proxy.constData();
  if (const int error = git_remote_connect(remote, GIT_DIRECTION_FETCH, &cbs, &proxyOpts, nullptr)) return error;
  const git_remote_head **advertised = nullptr;
  size_t count = 0;
  if (const int error = git_remote_ls(&advertised, &count, remote)) return error;
  for (size_t i = 0; i < count; ++i) {
    const auto name = QString::fromUtf8(advertised[i]->name);
    if (name.startsWith("refs/heads/") && Reference::isNameValid(name))
      heads << Head{name.mid(11), Id(advertised[i]->oid)};
  }
  std::sort(heads.begin(), heads.end(), [](const Head &a, const Head &b) { return a.name < b.name; });
  return 0;
}

QStringList Remote::fetchRefspecs() const {
  git_strarray values{};
  QStringList result;
  if (!git_remote_get_fetch_refspecs(&values, d.data()))
    for (size_t i = 0; i < values.count; ++i) result << QString::fromUtf8(values.strings[i]);
  git_strarray_dispose(&values);
  return result;
}

QStringList Remote::historyRefspecs() const {
  QStringList result, exclusions;
  for (const auto &value : fetchRefspecs()) {
    if (value.startsWith('^')) { exclusions << value; continue; }
    git_refspec *parsed = nullptr;
    if (git_refspec_parse(&parsed, value.toUtf8().constData(), true)) continue;
    const auto source = QString::fromUtf8(git_refspec_src(parsed));
    git_refspec_free(parsed);
    if (!source.startsWith("refs/heads/")) continue;
    const auto canonical = '+' + source + ":refs/remotes/" + name() + '/' + source.mid(11);
    if (!result.contains(canonical)) result << canonical;
  }
  return result.isEmpty() ? result : result + exclusions;
}

Result Remote::rememberFetchRefspecs(const QString &expectedConfigUrl, const QStringList &expected, const QStringList &additions) {
  git_config *config = nullptr;
  git_transaction *transaction = nullptr;
  const auto release = qScopeGuard([&] { git_transaction_free(transaction); git_config_free(config); });
  if (const int error = git_repository_config(&config, git_remote_owner(d.data()))) return error;
  if (const int error = git_config_lock(&transaction, config)) return error;
  git_buf configuredUrl = GIT_BUF_INIT;
  const auto urlKey = QString("remote.%1.url").arg(QString::fromUtf8(git_remote_name(d.data()))).toUtf8();
  const int urlError = git_config_get_string_buf(&configuredUrl, config, urlKey.constData());
  const auto actualUrl = QString::fromUtf8(configuredUrl.ptr, configuredUrl.size);
  git_buf_dispose(&configuredUrl);
  if (urlError || actualUrl != expectedConfigUrl) {
    git_error_set_str(GIT_ERROR_CONFIG, "Fetch completed, but the remote URL changed. Fetch configuration was kept unchanged.");
    return GIT_EMODIFIED;
  }
  const auto key = QString("remote.%1.fetch").arg(QString::fromUtf8(git_remote_name(d.data()))).toUtf8();
  QStringList current;
  const int error = git_config_get_multivar_foreach(config, key.constData(), nullptr,
      [](const git_config_entry *entry, void *payload) {
        static_cast<QStringList *>(payload)->append(QString::fromUtf8(entry->value)); return 0;
      }, &current);
  if (error && error != GIT_ENOTFOUND) return error;
  if (current != expected) {
    git_error_set_str(GIT_ERROR_CONFIG, "Fetch completed, but remote fetch configuration changed. It was kept unchanged.");
    return GIT_EMODIFIED;
  }
  for (const auto &value : additions) {
    if (current.contains(value)) continue;
    const auto exact = ("^" + QRegularExpression::escape(value) + "$").toUtf8();
    if (const int error = git_config_set_multivar(config, key.constData(), exact.constData(), value.toUtf8().constData())) return error;
    current << value;
  }
  return git_transaction_commit(transaction);
}

Result Remote::fetch(Callbacks *callbacks, bool tags, bool prune, int depth, const QStringList &refspecs) {
  git_remote *explicitRemote = nullptr;
  const auto releaseRemote = qScopeGuard([&] { git_remote_free(explicitRemote); });
  git_remote *target = d.data();
  if (!refspecs.isEmpty()) {
    // Named remotes also update configured passive refspecs, even when the
    // caller supplies explicit mappings. Keep these fetches isolated.
    git_remote_create_options options = GIT_REMOTE_CREATE_OPTIONS_INIT;
    options.repository = git_remote_owner(d.data());
    options.flags = GIT_REMOTE_CREATE_SKIP_INSTEADOF | GIT_REMOTE_CREATE_SKIP_DEFAULT_FETCHSPEC;
    if (const int error = git_remote_create_with_opts(&explicitRemote, git_remote_url(d.data()), &options)) return error;
    target = explicitRemote;
  }
  for (const auto &value : refspecs) {
    git_refspec *parsed = nullptr;
    if (const int error = git_refspec_parse(&parsed, value.toUtf8().constData(), true)) return error;
    const auto release = qScopeGuard([&] { git_refspec_free(parsed); });
    const auto destination = git_refspec_dst(parsed);
    if (!destination || QByteArray(destination).contains('*')) continue;
    git_reference *ref = nullptr;
    if (!git_reference_lookup(&ref, git_remote_owner(d.data()), destination)) {
      const bool symbolic = git_reference_type(ref) == GIT_REFERENCE_SYMBOLIC;
      git_reference_free(ref);
      if (symbolic) {
        git_error_set_str(GIT_ERROR_REFERENCE, "The fetch destination is symbolic. It was not updated.");
        return GIT_EINVALIDSPEC;
      }
    }
  }
  git_fetch_options opts = GIT_FETCH_OPTIONS_INIT;
#if LIBGIT2_VERSION_MAJOR > 1 || (LIBGIT2_VERSION_MAJOR == 1 && LIBGIT2_VERSION_MINOR >= 9)
  opts.depth = depth;
#else
  if (depth) {
    git_error_set_str(GIT_ERROR_NET, "This libgit2 version does not support shallow fetch.");
    return GIT_ENOTSUPPORTED;
  }
#endif
#ifndef USE_SYSTEM_LIBGIT2
  opts.callbacks.connected = &Remote::Callbacks::connected;
  opts.callbacks.about_to_disconnect = &Remote::Callbacks::about_to_disconnect;
#endif
  opts.callbacks.sideband_progress = &Remote::Callbacks::sideband;
  opts.callbacks.credentials = &Remote::Callbacks::credentials;
  opts.callbacks.certificate_check = &Remote::Callbacks::certificate;
  opts.callbacks.transfer_progress = &Remote::Callbacks::transfer;
  opts.callbacks.update_tips = &Remote::Callbacks::update;
  opts.callbacks.remote_ready = &Remote::Callbacks::remoteReady;
  opts.callbacks.payload = callbacks;

  QByteArray proxy = proxyUrl(url(), opts.proxy_opts.type);
  opts.proxy_opts.url = proxy;

  if (tags)
    opts.download_tags = GIT_REMOTE_DOWNLOAD_TAGS_ALL;

  if (prune)
    opts.prune = GIT_FETCH_PRUNE;

  // Write reflog message.
  QString msg = QString("fetch: %1").arg(name());

  QVector<QByteArray> storage;
  for (const auto &refspec : refspecs) storage << refspec.toUtf8();
  QVector<char *> raw;
  for (auto &refspec : storage) raw << refspec.data();
  git_strarray array{raw.data(), size_t(raw.size())};
  return git_remote_fetch(target, refspecs.isEmpty() ? nullptr : &array, &opts, msg.toUtf8());
}

Result Remote::push(Callbacks *callbacks, const QStringList &refspecs) {
  git_push_options opts = GIT_PUSH_OPTIONS_INIT;
#ifndef USE_SYSTEM_LIBGIT2
  opts.callbacks.connected = &Remote::Callbacks::connected;
  opts.callbacks.about_to_disconnect = &Remote::Callbacks::about_to_disconnect;
#endif
  opts.callbacks.sideband_progress = &Remote::Callbacks::sideband;
  opts.callbacks.credentials = &Remote::Callbacks::credentials;
  opts.callbacks.certificate_check = &Remote::Callbacks::certificate;
  opts.callbacks.transfer_progress = &Remote::Callbacks::transfer;
  opts.callbacks.update_tips = &Remote::Callbacks::update;
  opts.callbacks.remote_ready = &Remote::Callbacks::remoteReady;
  opts.callbacks.pack_progress = &pack_progress;
  opts.callbacks.push_transfer_progress = &push_transfer_progress;
  opts.callbacks.push_update_reference = &push_update_reference;
  opts.callbacks.push_negotiation = &push_negotiation;
  opts.callbacks.payload = callbacks;

  QByteArray proxy = proxyUrl(url(), opts.proxy_opts.type);
  opts.proxy_opts.url = proxy;

  QVector<char *> raw;
  QVector<QByteArray> storage;
  for (const QString &refspec : refspecs) {
    storage.append(refspec.toUtf8());
    raw.append(storage.last().data());
  }

  git_strarray array;
  array.strings = raw.data();
  array.count = raw.size();
  return git_remote_push(d.data(), &array, &opts);
}

Result Remote::push(Callbacks *callbacks, const Reference &src,
                    const QString &dst, bool force, bool tags) {
  Repository repo(git_remote_owner(d.data()));
  QString prefix = force ? "+" : QString();
  QString refspec = prefix + src.qualifiedName();
  if (!dst.isEmpty()) {
    refspec += ":" + dst;
  } else {
    QString key = QString("branch.%1.merge").arg(src.name());
    QString upstream = repo.gitConfig().value<QString>(key);
    if (!upstream.isEmpty())
      refspec += ":" + upstream;
  }

  QStringList refspecs(refspec);
  if (tags) {
    // Add tags individually. Wildcard push refspecs aren't supported yet.
    for (const TagRef &tag : repo.tags())
      refspecs.append(prefix + tag.qualifiedName());
  }

  return push(callbacks, refspecs);
}

Result Remote::clone(Callbacks *callbacks, const QString &url,
                     const QString &path, bool bare, int depth) {
  if (depth < 0) {
    git_error_set_str(GIT_ERROR_INVALID, "Clone history depth must not be negative.");
    return GIT_EINVALID;
  }
  git_repository *repo = nullptr;
  git_clone_options opts = GIT_CLONE_OPTIONS_INIT;
#if LIBGIT2_VERSION_MAJOR > 1 || (LIBGIT2_VERSION_MAJOR == 1 && LIBGIT2_VERSION_MINOR >= 9)
  opts.fetch_opts.depth = depth;
  if (depth) opts.local = GIT_CLONE_NO_LOCAL;
#else
  if (depth) {
    git_error_set_str(GIT_ERROR_NET, "This libgit2 version does not support shallow clone.");
    return GIT_ENOTSUPPORTED;
  }
#endif
#ifndef USE_SYSTEM_LIBGIT2
  opts.fetch_opts.callbacks.connected = &Remote::Callbacks::connected;
  opts.fetch_opts.callbacks.about_to_disconnect =
      &Remote::Callbacks::about_to_disconnect;
#endif
  opts.fetch_opts.callbacks.sideband_progress = &Remote::Callbacks::sideband;
  opts.fetch_opts.callbacks.credentials = &Remote::Callbacks::credentials;
  opts.fetch_opts.callbacks.certificate_check = &Remote::Callbacks::certificate;
  opts.fetch_opts.callbacks.transfer_progress = &Remote::Callbacks::transfer;
  opts.fetch_opts.callbacks.update_tips = &Remote::Callbacks::update;
  opts.fetch_opts.callbacks.remote_ready = &Remote::Callbacks::remoteReady;
  opts.fetch_opts.callbacks.payload = callbacks;
  opts.bare = bare;

  QByteArray proxy = proxyUrl(url, opts.fetch_opts.proxy_opts.type);
  opts.fetch_opts.proxy_opts.url = proxy;

  Result result = git_clone(&repo, url.toUtf8(), path.toUtf8(), &opts);
  git_repository_free(repo);
  return result;
}

QByteArray Remote::proxyUrl(const QString &url, git_proxy_t &type) {
  type = GIT_PROXY_AUTO;

  QUrl tmp(url);
  QNetworkProxyQuery query(tmp);
  QList<QNetworkProxy> proxies =
      QNetworkProxyFactory::systemProxyForQuery(query);
  if (proxies.isEmpty())
    return QByteArray();

  QNetworkProxy proxy = proxies.first();
  if (proxy.type() == QNetworkProxy::NoProxy)
    type = GIT_PROXY_NONE;

  QString host = proxy.hostName();
  if (host.isEmpty())
    return QByteArray();

  type = GIT_PROXY_SPECIFIED;
  return QString("http://%1:%2").arg(host).arg(proxy.port()).toUtf8();
}

bool Remote::isLoggingEnabled() { return QSettings().value(kLogKey).toBool(); }

void Remote::setLoggingEnabled(bool enable) {
  QSettings().setValue(kLogKey, enable);
}

void Remote::log(const QString &text) {
  if (!isLoggingEnabled())
    return;

  QString name = QCoreApplication::applicationName();
  QDir tempDir = QDir::temp();
  tempDir.mkpath(name);
  tempDir.cd(name);

  QFile file(tempDir.filePath("remote.log"));
  if (!file.open(QFile::WriteOnly | QIODevice::Append))
    return;

  QString time = QTime::currentTime().toString(Qt::ISODateWithMs);
  QTextStream(&file) << time << " - " << text << Qt::endl;
}

} // namespace git
