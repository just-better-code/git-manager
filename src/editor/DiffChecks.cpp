// Copyright (c) 2026 Git Manager contributors. MIT License.
#include "DiffChecks.h"
#include "TextEditor.h"
#include <QObject>

namespace {
TextEditor::DiagnosticKind diagnosticKind(DiffChecks::Severity severity) {
  switch (severity) {
    case DiffChecks::Note: return TextEditor::Note;
    case DiffChecks::Warning: return TextEditor::Warning;
    case DiffChecks::Error: return TextEditor::Error;
  }
  return TextEditor::Error;
}
}

DiffChecks::Options DiffChecks::options(const git::Config &config) {
  Options result;
  auto rule = [&](const QString &key, const QString &legacy, Rule defaults) {
    Rule value;
    value.enabled = config.value<bool>("checks." + key + ".enabled", config.value<bool>("plugins." + legacy + ".enabled", defaults.enabled));
    value.kind = Severity(qBound(0, config.value<int>("checks." + key + ".kind",
        config.value<int>("plugins." + legacy + ".kind", defaults.kind)), 2));
    return value;
  };
  result.trailing = rule("whitespace.trailing", "Whitespace.trailing", result.trailing);
  result.tabs = rule("whitespace.tabs", "Whitespace.tabs", result.tabs);
  result.soft = rule("length.soft", "Line Length.soft", result.soft);
  result.hard = rule("length.hard", "Line Length.hard", result.hard);
  result.indentationOnly = config.value<int>("checks.whitespace.tab-scope", config.value<int>("plugins.Whitespace.tabs", 1)) == 1;
  result.ignoreBlank = config.value<bool>("checks.whitespace.ignore-blank", config.value<bool>("plugins.Whitespace.blank", false));
  result.softLimit = qBound(1, config.value<int>("checks.length.soft-limit", config.value<int>("plugins.Line Length.soft", 80)), 10000);
  result.hardLimit = qBound(result.softLimit, config.value<int>("checks.length.hard-limit", config.value<int>("plugins.Line Length.hard", 85)), 10000);
  return result;
}

void DiffChecks::apply(TextEditor *editor, const Options &options) {
  if (!editor) return;
  for (int line = 0; line < editor->lineCount(); ++line) {
    if (!(editor->markerGet(line) & (1 << TextEditor::Addition))) continue;
    auto text = editor->getLine(line);
    while (text.endsWith('\n') || text.endsWith('\r')) text.chop(1);
    int leading = 0;
    while (leading < text.size() && (text[leading] == ' ' || text[leading] == '\t')) ++leading;
    int trailing = text.size();
    while (trailing > 0 && (text[trailing - 1] == ' ' || text[trailing - 1] == '\t')) --trailing;
    if (options.trailing.enabled && trailing < text.size() && (!options.ignoreBlank || leading != text.size()))
      editor->addDiagnostic(line, {diagnosticKind(options.trailing.kind), QObject::tr("trailing whitespace added"),
          QObject::tr("Trailing whitespace is not allowed."), {trailing, int(text.size()) - trailing}, QStringLiteral("")});
    const auto tabText = options.indentationOnly ? text.left(leading) : text;
    if (options.tabs.enabled && tabText.contains('\t')) {
      auto replacement = QString::fromUtf8(tabText);
      replacement.replace('\t', QString(qMax(1, int(editor->tabWidth())), ' '));
      editor->addDiagnostic(line, {diagnosticKind(options.tabs.kind), QObject::tr("tab character added"),
          QObject::tr("Tab characters are not allowed in the configured scope."), {0, int(tabText.size())}, replacement});
    }
    if (text.isEmpty()) continue;
    const auto start = editor->positionFromLine(line);
    const auto width = editor->column(start + text.size());
    const bool hard = options.hard.enabled && width > options.hardLimit;
    const bool soft = options.soft.enabled && width > options.softLimit;
    if (hard || soft) {
      const auto position = int(editor->findColumn(line, hard ? options.hardLimit : options.softLimit) - start);
      editor->addDiagnostic(line, {diagnosticKind(hard ? options.hard.kind : options.soft.kind), QObject::tr("line exceeds length limit"),
          hard ? QObject::tr("Lines must not extend past column %1.").arg(options.hardLimit)
               : QObject::tr("Lines should not extend past column %1.").arg(options.softLimit),
          {position, int(text.size()) - position}, QString()});
    }
  }
}
