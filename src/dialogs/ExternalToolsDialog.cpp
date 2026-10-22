//
//          Copyright (c) 2016, Scientific Toolworks, Inc.
//
// This software is licensed under the MIT License. The LICENSE.md file
// describes the conditions under which this software may be distributed.
//
// Author: Shane Gramlich
//

#include "ExternalToolsDialog.h"
#include "conf/Settings.h"
#include "git/Config.h"
#include "tools/ExternalTool.h"
#include <QButtonGroup>
#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QGroupBox>
#include <QLabel>
#include <QLineEdit>
#include <QRadioButton>
#include <QScrollArea>
#include <QSet>
#include <QSettings>
#include <QSignalBlocker>
#include <QVBoxLayout>
#include <algorithm>

namespace {
struct Command {
  QString token;
  QString program;
  QString arguments;
};

Command splitCommand(const QString &command) {
  const auto text = command.trimmed();
  Command result;
  QChar quote;
  int i = 0;
  for (; i < text.size(); ++i) {
    const auto ch = text[i];
    if (quote.isNull() && ch.isSpace())
      break;
    if (ch == '\\' && quote != '\'' && i + 1 < text.size()) {
      const auto next = text[i + 1];
      if (quote.isNull() || next == '"' || next == '\\' || next == '$' ||
          next == '`') {
        result.program += next;
        ++i;
        continue;
      }
    }
    if (ch == quote) {
      quote = QChar();
    } else if (quote.isNull() && (ch == '\'' || ch == '"')) {
      quote = ch;
    } else {
      result.program += ch;
    }
  }
  result.token = text.left(i);
  result.arguments = text.mid(i).trimmed();
  return result;
}

QString quotedProgram(QString program) {
  program.replace('\\', "\\\\");
  program.replace('"', "\\\"");
  program.replace('$', "\\$");
  program.replace('`', "\\`");
  return '"' + program + '"';
}

QString withArguments(const QString &token, const QString &arguments) {
  return arguments.isEmpty() ? token : token + ' ' + arguments;
}

class ToolSelection : public QGroupBox {
public:
  ToolSelection(const QString &type, QWidget *parent)
      : QGroupBox(type == "diff" ? tr("Diff") : tr("Merge"), parent),
        mType(type), mConfig(git::Config::global()) {
    setObjectName(type + "ToolSelection");
    auto layout = new QVBoxLayout(this);
    mStatus = new QLabel(this);
    mStatus->setObjectName(type + "ToolStatus");
    mStatus->setWordWrap(true);
    mButtons = new QButtonGroup(this);
    const auto active = mConfig.value<QString>(type + ".tool");
    const auto customActive = QSettings().value(metadata("customSelection"));

    auto available = new QWidget(this);
    auto rows = new QFormLayout(available);
    rows->setContentsMargins(0, 0, 0, 0);
    rows->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    mBuiltIn = new QRadioButton(tr("Built-in Git Manager"), available);
    mBuiltIn->setObjectName(type + "Tool.builtin");
    mButtons->addButton(mBuiltIn);
    rows->addRow(mBuiltIn);
    connect(mBuiltIn, &QRadioButton::clicked, this,
            [this] { selectPreset(QString()); });
    if (active.isEmpty())
      mBuiltIn->setChecked(true);

    auto presets = ExternalTool::readBuiltInTools(type);
    std::sort(presets.begin(), presets.end());
    const auto defaults = git::Config::open(Settings::confDir().filePath("mergetools"));
    for (const auto &preset : presets) {
      if (!preset.found)
        continue;
      auto id = preset.name;
      auto command = mConfig.value<QString>(commandKey(id));
      if (!command.isEmpty() && splitCommand(command).program != preset.command) {
        id = "git-manager-preset-" + preset.name;
        int suffix = 2;
        while (true) {
          command = mConfig.value<QString>(commandKey(id));
          if (command.isEmpty() ||
              splitCommand(command).program == preset.command)
            break;
          id = "git-manager-preset-" + preset.name + '-' + QString::number(suffix++);
        }
      }
      mPresetIds.insert(id);
      const auto base = command.isEmpty()
                            ? withArguments(preset.command, preset.arguments)
                            : command;
      auto radio = new QRadioButton(preset.name, available);
      radio->setObjectName(type + "Tool." + preset.name);
      radio->setProperty("toolName", id);
      radio->setToolTip(preset.command);
      mButtons->addButton(radio);
      auto arguments = new QLineEdit(splitCommand(base).arguments, available);
      arguments->setObjectName(type + "Args." + preset.name);
      arguments->setToolTip(tr("Arguments passed to %1. Keep file placeholders quoted, "
                               "for example \"$LOCAL\" and \"$REMOTE\".")
                                .arg(preset.command));
      rows->addRow(radio, arguments);
      const bool shell = defaults.value<bool>(commandKey(preset.name).chopped(3) + "shell");
      auto save = [this, id, base, arguments, shell](bool selecting) {
        const auto edited = withArguments(splitCommand(base).token,
                                         arguments->text());
        const auto current = mConfig.value<QString>(commandKey(id));
        if (edited != (current.isEmpty() ? base : current) ||
            (selecting && id.startsWith("git-manager-preset-") &&
             mConfig.value<QString>(commandKey(id)).isEmpty())) {
          if (!saveValue(commandKey(id), edited))
            return false;
          if (id.startsWith("git-manager-preset-"))
            mConfig.setValue(commandKey(id).chopped(3) + "shell", shell);
        }
        return true;
      };
      connect(arguments, &QLineEdit::editingFinished, this,
              [save] { save(false); });
      connect(radio, &QRadioButton::clicked, this, [this, id, save] {
        if (save(true))
          selectPreset(id);
      });
      if (active == id && customActive.toString() != active)
        radio->setChecked(true);
    }
    auto scroll = new QScrollArea(this);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setMinimumHeight(65);
    scroll->setWidget(available);
    layout->addWidget(scroll, 1);

    auto customRow = new QHBoxLayout;
    mUseCustom = new QCheckBox(tr("Use custom"), this);
    mUseCustom->setObjectName(type + "UseCustom");
    mCustom = new QComboBox(this);
    mCustom->setObjectName(type + "CustomChoice");
    mCustom->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    mCustom->setMinimumContentsLength(10);
    mCustom->addItem(tr("Custom command"), "git-manager-custom");
    const auto prefix = type + "tool.";
    auto definitions = mConfig.glob(type + "tool\\..*\\.cmd");
    while (const auto entry = definitions.next()) {
      const auto key = entry.name();
      const auto name = key.mid(prefix.size(), key.size() - prefix.size() - 4);
      if (mPresetIds.contains(name) && name.startsWith("git-manager-preset-"))
        continue;
      if (mCustom->findData(name) < 0)
        mCustom->addItem(name, name);
    }
    mProgram = new QLineEdit(this);
    mProgram->setObjectName(type + "CustomCommand");
    mProgram->setPlaceholderText(tr("Executable"));
    mProgram->setToolTip(tr("Executable name or full path. Existing command templates "
                           "are preserved until edited."));
    mArguments = new QLineEdit(this);
    mArguments->setObjectName(type + "CustomArguments");
    mArguments->setPlaceholderText(tr("Arguments"));
    mArguments->setToolTip(type == "diff" ? "\"$LOCAL\" \"$REMOTE\""
                                         : "\"$BASE\" \"$LOCAL\" \"$REMOTE\" \"$MERGED\"");
    customRow->addWidget(mUseCustom);
    customRow->addWidget(mCustom);
    customRow->addWidget(mProgram, 1);
    customRow->addWidget(mArguments, 2);
    layout->addLayout(customRow);
    layout->addWidget(mStatus);

    const bool custom = !active.isEmpty() &&
                        (!mButtons->checkedButton() || customActive.toString() == active);
    auto saved = custom ? active : QSettings().value(metadata("customName")).toString();
    int index = mCustom->findData(saved);
    if (index < 0 && custom) {
      mCustom->addItem(saved, saved);
      index = mCustom->count() - 1;
    }
    mCustom->setCurrentIndex(qMax(0, index));
    loadCustom();
    mUseCustom->setChecked(custom);
    if (custom)
      clearRadios();
    updateCustomEnabled();
    connect(mUseCustom, &QCheckBox::toggled, this, [this](bool enabled) {
      updateCustomEnabled();
      if (enabled) {
        clearRadios();
        saveCustom();
      } else {
        mBuiltIn->click();
      }
    });
    connect(mCustom, &QComboBox::currentIndexChanged, this, [this] {
      loadCustom();
      if (mUseCustom->isChecked())
        saveCustom();
    });
    connect(mProgram, &QLineEdit::editingFinished, this, [this] { saveCustom(); });
    connect(mArguments, &QLineEdit::editingFinished, this, [this] { saveCustom(); });
  }

  ~ToolSelection() override {
    for (auto child : findChildren<QObject *>())
      disconnect(child, nullptr, this, nullptr);
  }

private:
  QString commandKey(const QString &name) const {
    return mType + "tool." + name + ".cmd";
  }
  QString metadata(const QString &key) const {
    return "externalTools/" + mType + '/' + key;
  }
  bool saveValue(const QString &key, const QString &value) {
    if (!value.contains(QChar::Null)) {
      mConfig.setValue(key, value);
      if (git::Config::global().value<QString>(key) == value) {
        mStatus->clear();
        return true;
      }
    }
    mStatus->setText(tr("Could not save the external tool to Git configuration."));
    return false;
  }
  void selectPreset(const QString &id) {
    if (!saveValue(mType + ".tool", id))
      return;
    QSettings().setValue(metadata("customSelection"), QString());
    const QSignalBlocker blocker(mUseCustom);
    mUseCustom->setChecked(false);
    updateCustomEnabled();
  }
  void clearRadios() {
    mButtons->setExclusive(false);
    for (auto button : mButtons->buttons())
      button->setChecked(false);
    mButtons->setExclusive(true);
  }
  void updateCustomEnabled() {
    for (auto widget : QList<QWidget *>{mCustom, mProgram, mArguments})
      widget->setEnabled(mUseCustom->isChecked());
  }
  void loadCustom() {
    mOriginal = mConfig.value<QString>(commandKey(mCustom->currentData().toString()));
    const auto parsed = splitCommand(mOriginal);
    mProgram->setText(parsed.program);
    mArguments->setText(parsed.arguments);
  }
  void saveCustom() {
    if (!mUseCustom->isChecked())
      return;
    if (mProgram->text().trimmed().isEmpty()) {
      mStatus->setText(tr("Enter a custom executable to activate it."));
      return;
    }
    const auto original = splitCommand(mOriginal);
    const auto token = mProgram->text() == original.program
                           ? original.token : quotedProgram(mProgram->text());
    const auto command = mProgram->text() == original.program &&
                                 mArguments->text() == original.arguments
                             ? mOriginal : withArguments(token, mArguments->text());
    const auto id = mCustom->currentData().toString();
    if (command != mOriginal && !saveValue(commandKey(id), command))
      return;
    if (!saveValue(mType + ".tool", id))
      return;
    mOriginal = command;
    QSettings().setValue(metadata("customSelection"), id);
    QSettings().setValue(metadata("customName"), id);
  }

  QString mType;
  git::Config mConfig;
  QSet<QString> mPresetIds;
  QButtonGroup *mButtons = nullptr;
  QRadioButton *mBuiltIn = nullptr;
  QCheckBox *mUseCustom = nullptr;
  QComboBox *mCustom = nullptr;
  QLineEdit *mProgram = nullptr;
  QLineEdit *mArguments = nullptr;
  QLabel *mStatus = nullptr;
  QString mOriginal;
};
} // namespace

ExternalToolsDialog::ExternalToolsDialog(const QString &type, QWidget *parent)
    : QDialog(parent) {
  setObjectName("ExternalToolsDialog");
  setAttribute(Qt::WA_DeleteOnClose);
  setWindowTitle(tr("External Diff and Merge"));
  setModal(false);
  resize(900, 380);
  auto layout = new QVBoxLayout(this);
  auto diff = new ToolSelection("diff", this);
  auto merge = new ToolSelection("merge", this);
  layout->addWidget(diff, 1);
  layout->addWidget(merge, 1);
  auto buttons = new QDialogButtonBox(QDialogButtonBox::Close, this);
  connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::close);
  layout->addWidget(buttons);
  (type == "merge" ? merge : diff)->setFocus();
}
