// Copyright (c) 2026 Git Manager contributors. MIT License.
#include "DiffEditor.h"
#include "editor/TextEditor.h"
#include "conf/Settings.h"
#include <QApplication>
#include <QFontDatabase>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QScrollBar>
#include <QSyntaxHighlighter>
#include <QTextBlock>

class DiffSyntaxHighlighter : public QSyntaxHighlighter {
public:
  explicit DiffSyntaxHighlighter(DiffEditor *editor)
      : QSyntaxHighlighter(editor->document()), mLexer(new TextEditor(editor)) {
    mLexer->hide();
    connect(mLexer, &TextEditor::settingsChanged, this, [this] {
      if (mLoading) return;
      mFormats.clear();
      rehighlight();
    });
  }
  void configure(const QString &path, const QString &source,
                   const QList<DiffEditor::Line> &lines) {
    mLines = lines;
    if (mLoaded && path == mPath && source == mSource) return;
    mLoaded = true;
    mPath = path;
    mSource = source;
    mFormats.clear();
    // Avoid running a source lexer on generated/minified megabytes. The text
    // comparison remains usable; ordinary files use the existing Scintilla /
    // Lexilla / Scintillua language definitions and the current application theme.
    mEnabled = source.size() <= 2 * 1024 * 1024;
    if (mEnabled) {
      mLoading = true;
      mLexer->load(path, source);
      mLexer->colourise(0, -1);
      mLoading = false;
    }
  }
protected:
  void highlightBlock(const QString &text) override {
    const int row = currentBlock().blockNumber();
    if (row >= mLines.size()) return;
    const auto line = mLines[row];
    if (line.fold >= 0) {
      QTextCharFormat format;
      format.setForeground(QApplication::palette().color(QPalette::PlaceholderText));
      format.setFontItalic(true);
      setFormat(0, text.size(), format);
      return;
    }
    if (!mEnabled || line.sourceOffset < 0) return;
    int byte = line.sourceOffset;
    int start = 0, previous = -1;
    for (int i = 0; i < text.size();) {
      const auto character = text[i];
      const int units = character.isHighSurrogate() && i + 1 < text.size() ? 2 : 1;
      const int bytes = units == 2 ? 4 : character.unicode() < 0x80 ? 1
          : character.unicode() < 0x800 ? 2 : 3;
      const int style = mLexer->styleAt(byte);
      if (style != previous) {
        if (previous >= 0) setFormat(start, i - start, format(previous));
        start = i;
        previous = style;
      }
      byte += bytes;
      i += units;
    }
    if (previous >= 0) setFormat(start, text.size() - start, format(previous));
  }
private:
  QTextCharFormat format(int style) {
    if (mFormats.contains(style)) return mFormats.value(style);
    const auto color = mLexer->styleFore(style);
    QTextCharFormat value;
    value.setForeground(QColor(color & 0xff, (color >> 8) & 0xff, (color >> 16) & 0xff));
    value.setFontWeight(mLexer->styleBold(style) ? QFont::Bold : QFont::Normal);
    value.setFontItalic(mLexer->styleItalic(style));
    mFormats.insert(style, value);
    return value;
  }
  TextEditor *mLexer;
  QList<DiffEditor::Line> mLines;
  QHash<int, QTextCharFormat> mFormats;
  bool mEnabled = true;
  bool mLoading = false;
  bool mLoaded = false;
  QString mPath, mSource;
};

namespace {
class NumberGutter : public QWidget {
public:
  explicit NumberGutter(DiffEditor *editor) : QWidget(editor), mEditor(editor) {
    setObjectName("DiffLineNumbers");
  }
  void paintEvent(QPaintEvent *event) override { mEditor->paintNumbers(event); }
private:
  DiffEditor *mEditor;
};
}

DiffEditor::DiffEditor(QWidget *parent) : QPlainTextEdit(parent) {
  setReadOnly(true);
  setLineWrapMode(QPlainTextEdit::NoWrap);
  setFrameShape(QFrame::NoFrame);
  auto settings = Settings::instance();
  QFont font = QFontDatabase::systemFont(QFontDatabase::FixedFont);
  const auto family = settings->value(Setting::Id::FontFamily).toString();
  const int size = settings->value(Setting::Id::FontSize).toInt();
  if (!family.isEmpty()) font.setFamily(family);
  if (size > 0) font.setPointSize(size);
  setFont(font);
  mGutter = new NumberGutter(this);
  mOuterScroll = new QScrollBar(Qt::Vertical, this);
  mOuterScroll->setObjectName("DiffOuterScroll");
  setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
  mSyntax = new DiffSyntaxHighlighter(this);
  const QString scrollStyle = QStringLiteral(
      "QScrollBar:vertical { width: 8px; background: palette(base); margin: 0; }"
      "QScrollBar:horizontal { height: 8px; background: palette(base); margin: 0; }"
      "QScrollBar::handle { background: palette(mid); border-radius: 3px; }"
      "QScrollBar::handle:vertical { min-height: 24px; }"
      "QScrollBar::handle:horizontal { min-width: 24px; }"
      "QScrollBar::handle:hover { background: palette(dark); }"
      "QScrollBar::add-line, QScrollBar::sub-line { width: 0; height: 0; }"
      "QScrollBar::add-page, QScrollBar::sub-page { background: transparent; }");
  mOuterScroll->setStyleSheet(scrollStyle);
  horizontalScrollBar()->setStyleSheet(scrollStyle);
  connect(verticalScrollBar(), &QScrollBar::rangeChanged, this, [this](int min, int max) {
    mOuterScroll->setRange(min, max);
    positionGutter();
  });
  connect(verticalScrollBar(), &QScrollBar::valueChanged, mOuterScroll, &QScrollBar::setValue);
  connect(mOuterScroll, &QScrollBar::valueChanged, verticalScrollBar(), &QScrollBar::setValue);
  setOuterEdge(Qt::LeftEdge);
  connect(this, &QPlainTextEdit::updateRequest, this, [this] {
    positionGutter();
    mGutter->update();
  });
}

DiffEditor::~DiffEditor() {
  disconnect(this, nullptr, this, nullptr);
  for (auto child : findChildren<QObject *>())
    disconnect(child, nullptr, this, nullptr);
}

void DiffEditor::setOuterEdge(Qt::Edge edge) {
  mOuterEdge = edge;
  setLayoutDirection(Qt::LeftToRight);
  viewport()->setLayoutDirection(Qt::LeftToRight);
  horizontalScrollBar()->setLayoutDirection(Qt::LeftToRight);
  auto option = document()->defaultTextOption();
  option.setTextDirection(Qt::LeftToRight);
  option.setAlignment(Qt::AlignLeft);
  document()->setDefaultTextOption(option);
  positionGutter();
}

void DiffEditor::positionGutter() {
  const bool scrolling = verticalScrollBar()->maximum() > verticalScrollBar()->minimum();
  const int scrollWidth = scrolling ? 8 : 0;
  const int margin = mNumberWidth + scrollWidth;
  const QMargins margins(mOuterEdge == Qt::LeftEdge ? margin : 0, 0,
                         mOuterEdge == Qt::RightEdge ? margin : 0, 0);
  if (viewportMargins() != margins) setViewportMargins(margins);
  const auto area = viewport()->geometry();
  mGutter->setGeometry(mOuterEdge == Qt::LeftEdge ? area.left() - mNumberWidth
                                                : area.right() + 1,
                       area.top(), mNumberWidth, area.height());
  mOuterScroll->setPageStep(verticalScrollBar()->pageStep());
  mOuterScroll->setSingleStep(verticalScrollBar()->singleStep());
  mOuterScroll->setGeometry(mOuterEdge == Qt::LeftEdge ? 0 : mGutter->geometry().right() + 1,
                            area.top(), 8, area.height());
  mOuterScroll->setVisible(scrolling);
}

int DiffEditor::gutterWidth() const {
  int largest = 1;
  for (const auto &line : mLines) largest = qMax(largest, line.number);
  return 12 + fontMetrics().horizontalAdvance(QLatin1Char('9')) * QString::number(largest).size();
}

void DiffEditor::setContent(const QString &path, const QString &source,
                            const QStringList &text, const QList<Line> &lines) {
  mLines = lines;
  mSyntax->configure(path, source, lines);
  setPlainText(text.join('\n'));
  mSyntax->rehighlight();
  mNumberWidth = gutterWidth();
  setOuterEdge(mOuterEdge);
  mGutter->update();
}

qreal DiffEditor::rowY(int row) const {
  const auto block = document()->findBlockByNumber(row);
  if (block.isValid()) return blockBoundingGeometry(block).translated(contentOffset()).top();
  if (row >= document()->blockCount())
    return blockBoundingGeometry(document()->lastBlock()).translated(contentOffset()).bottom();
  return 0;
}
qreal DiffEditor::rowHeight() const { return blockBoundingRect(document()->firstBlock()).height(); }
int DiffEditor::firstVisibleRow() const { return firstVisibleBlock().blockNumber(); }

void DiffEditor::setChangeBorders(const QList<Border> &borders) {
  mBorders = borders;
  viewport()->update();
}

void DiffEditor::paintEvent(QPaintEvent *event) {
  QPlainTextEdit::paintEvent(event);
  QPainter painter(viewport());
  painter.setClipRect(event->rect());
  for (const auto &border : mBorders) {
    painter.setPen(border.color);
    const qreal top = rowY(border.first);
    const qreal bottom = rowY(border.first + border.count);
    if (bottom < 0 || top > viewport()->height()) continue;
    painter.drawLine(QPointF(0, top), QPointF(viewport()->width(), top));
    if (border.count) painter.drawLine(QPointF(0, bottom), QPointF(viewport()->width(), bottom));
  }
}

void DiffEditor::resizeEvent(QResizeEvent *event) {
  QPlainTextEdit::resizeEvent(event);
  positionGutter();
}

void DiffEditor::paintNumbers(QPaintEvent *event) {
  QPainter painter(mGutter);
  painter.fillRect(event->rect(), palette().color(QPalette::AlternateBase));
  painter.setPen(palette().color(QPalette::PlaceholderText));
  painter.setFont(font());
  auto block = firstVisibleBlock();
  qreal top = blockBoundingGeometry(block).translated(contentOffset()).top();
  while (block.isValid()) {
    const int row = block.blockNumber();
    if (top > event->rect().bottom()) break;
    const auto height = blockBoundingRect(block).height();
    if (row < mLines.size() && mLines[row].number > 0)
      painter.drawText(QRectF(5, top, mGutter->width() - 10, height),
                       (mOuterEdge == Qt::LeftEdge ? Qt::AlignRight : Qt::AlignLeft) |
                           Qt::AlignVCenter | Qt::TextForceLeftToRight,
                       QString::number(mLines[row].number));
    top += height;
    block = block.next();
  }
}

void DiffEditor::mouseReleaseEvent(QMouseEvent *event) {
  const int row = cursorForPosition(event->position().toPoint()).blockNumber();
  const int fold = row < mLines.size() ? mLines[row].fold : -1;
  QPlainTextEdit::mouseReleaseEvent(event);
  if (event->button() == Qt::LeftButton && fold >= 0) emit foldActivated(fold);
}

void DiffEditor::keyPressEvent(QKeyEvent *event) {
  const int row = textCursor().blockNumber();
  if ((event->key() == Qt::Key_Return || event->key() == Qt::Key_Space) &&
      row < mLines.size() && mLines[row].fold >= 0) {
    emit foldActivated(mLines[row].fold);
    event->accept();
  } else QPlainTextEdit::keyPressEvent(event);
}
