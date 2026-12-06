//
//          Copyright (c) 2016, Scientific Toolworks, Inc.
//
// This software is licensed under the MIT License. The LICENSE.md file
// describes the conditions under which this software may be distributed.
//
// Author: Jason Haslam
//

#include "ToolBar.h"
#include "History.h"
#include "MainWindow.h"
#include "qtsupport.h"
#include "RepoView.h"
#include "RemoteActions.h"
#include "GitFlowDialog.h"
#include "MenuBar.h"
#include "Icons.h"
#include "SearchField.h"
#include "app/Application.h"
#include "dialogs/PullRequestDialog.h"
#include "git/Branch.h"
#include "git/Commit.h"
#include "ui/HotkeyManager.h"
#include "dialogs/SettingsDialog.h"
#include <QAction>
#include <QButtonGroup>
#include <QHBoxLayout>
#include <QMenu>
#include <QPainter>
#include <QPainterPath>
#include <QStyleOptionToolButton>
#include <QToolButton>
#include <QWindow>
#include <QtMath>
#include <QRegularExpression>
#include <QDialog>
#include <QDialogButtonBox>
#include <QListWidget>
#include <QCheckBox>
#include <QPushButton>
#include <QSettings>
#include <QLabel>
#include <QVBoxLayout>
#include <QFutureWatcher>
#include <QTimer>
#include <QtConcurrent>

namespace {

QStringList defaultCommands() {
  return {"pull", "fetch", "sync", "push", "separator", "commit", "separator", "stage", "unstage", "discard",
          "separator", "stash", "applyStash", "separator", "perspective", "gitFlow", "merge",
          "rebase", "spacer", "search"};
}

const int kButtonWidth = 36;
const int kButtonHeight = 24;
const int kToolBarHeight = 32;
const QString kStarredQuery = "is:starred";
const QString kStyleSheet = "QToolButton {"
                            "  border-radius: 4px;"
                            "  padding: 0px 4px 0px 4px"
                            "}"
                            "QToolButton:enabled:hover:!pressed {"
                            "  background: palette(mid)"
                            "}"
                            "QToolButton:enabled:pressed,"
                            "QToolButton:enabled:checked:pressed {"
                            "  background: palette(dark)"
                            "}"
                            "QToolButton#first {"
                            "  border-top-right-radius: 0px;"
                            "  border-bottom-right-radius: 0px"
                            "}"
                            "QToolButton#middle {"
                            "  border-left: none;"
                            "  border-radius: 0px"
                            "}"
                            "QToolButton#last {"
                            "  border-left: none;"
                            "  border-top-left-radius: 0px;"
                            "  border-bottom-left-radius: 0px"
                            "}"
                            "QToolButton::menu-button {"
                            "  border: none;"
                            "  width: 10px"
                            "}"
                            "QToolButton::menu-button:enabled:hover:!pressed {"
                            "  background: palette(mid)"
                            "}"
                            "QToolButton::menu-button:enabled:pressed {"
                            "  background: palette(dark)"
                            "}";

void drawPopupChevron(qreal width, qreal height, QPainter &painter,
                      const QBrush &brush) {
  // Draw relative to lower right corner.
  qreal x = width - 9.5;
  qreal y = height - 6.5;

  QPainterPath path;
  path.moveTo(x, y);
  path.lineTo(x + 3, y + 3);
  path.lineTo(x + 6, y);

  painter.setPen(QPen(brush, 1.5));
  painter.drawPath(path);
}

class Spacer : public QWidget {
public:
  Spacer(int width = -1, QWidget *parent = nullptr)
      : QWidget(parent), mWidth(width) {
    setAttribute(Qt::WA_TransparentForMouseEvents);
    if (width < 0)
      setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
  }

  QSize sizeHint() const override {
    return QSize(qMax(0, mWidth), kToolBarHeight);
  }

private:
  int mWidth;
};

class Button : public QToolButton {
public:
  Button(QWidget *parent = nullptr) : QToolButton(parent) {}

  QSize sizeHint() const override { return QSize(kButtonWidth, kButtonHeight); }
};

QMenu *dropdownMenu(QToolButton *button) {
  if (button->menu()) return button->menu();
  return button->defaultAction() ? button->defaultAction()->menu() : nullptr;
}

class SidebarButton : public Button {
public:
  enum Kind { Left, Right };

  SidebarButton(Kind kind, QWidget *parent = nullptr)
      : Button(parent), mKind(kind) {}

  void paintEvent(QPaintEvent *event) {
    Button::paintEvent(event);

    QStyleOptionToolButton opt;
    initStyleOption(&opt);

    QColor color = opt.palette.buttonText().color();
    QColor light = (isEnabled() && isActiveWindow()) ? color.lighter() : color;

    QPainter painter(this);
    painter.setPen(QPen(color, 1.0));
    if (window()->windowHandle()->devicePixelRatio() > 1.0)
      painter.setRenderHint(QPainter::Antialiasing);

    qreal dx = 2.0;
    qreal x = width() / 2.0;
    qreal y = height() / 2.0;
    if (mKind == Right)
      dx = -dx; // invert

    painter.drawRect(QRectF(x - 8, y - 7, 16, 13));
    painter.drawLine(QLineF(x - dx, y - 7, x - dx, y + 6));

    qreal dx2x = 2 * dx;
    qreal dx3x = 3 * dx;
    painter.setPen(QPen(light, 1.0));
    painter.drawLine(QLineF(x - dx3x, y - 4, x - dx2x, y - 4));
    painter.drawLine(QLineF(x - dx3x, y - 2, x - dx2x, y - 2));
    painter.drawLine(QLineF(x - dx3x, y, x - dx2x, y));
  }

private:
  Kind mKind;
};

class HistoryButton : public Button {
public:
  enum Kind { Prev, Next };

  HistoryButton(Kind kind, QWidget *parent = nullptr)
      : Button(parent), mKind(kind) {}

  QSize sizeHint() const override {
    return QSize(QToolButton::sizeHint().width(), kButtonHeight);
  }

  void paintEvent(QPaintEvent *event) override {
    Button::paintEvent(event);

    QStyleOptionToolButton opt;
    initStyleOption(&opt);

    QPainter painter(this);
    painter.setPen(QPen(opt.palette.buttonText(), 1.5));
    painter.setRenderHint(QPainter::Antialiasing);

    qreal dx = 2.5;
    qreal dy = 5.0;
    qreal x = width() / 2.0;
    qreal y = height() / 2.0;
    if (mKind == Prev)
      dx = -dx; // invert

    QPainterPath path;
    path.moveTo(x - dx, y - dy);
    path.lineTo(x + dx, y);
    path.lineTo(x - dx, y + dy);

    painter.drawPath(path);
  }

private:
  Kind mKind;
};

class RemoteButton : public Button {
  Q_OBJECT

public:
  enum Kind { Fetch, Pull, Push };

  RemoteButton(Kind kind, QWidget *parent = nullptr)
      : Button(parent), mKind(kind) {}

  void paintEvent(QPaintEvent *event) override {
    Button::paintEvent(event);

    QStyleOptionToolButton opt;
    initStyleOption(&opt);

    QPainter painter(this);
    painter.setPen(QPen(opt.palette.buttonText(), 1.0));
    painter.setRenderHint(QPainter::Antialiasing);

    qreal x = width() / 2.0;
    qreal y = height() / 2.0;

    QPainterPath path;
    if (mKind == Fetch) {
      path.moveTo(x + 8, y - 6);
      path.quadTo(x + 8, y - 2, x - 1, y - 2);
      path.lineTo(x - 1, y - 6);
      path.lineTo(x - 7, y);
      path.lineTo(x - 1, y + 6);
      path.lineTo(x - 1, y + 2);
      path.quadTo(x + 8, y + 2, x + 8, y - 6);
    } else if (mKind == Pull) {
      path.moveTo(x - 7, y);
      path.lineTo(x - 1, y - 6);
      path.lineTo(x - 1, y - 2);
      path.lineTo(x + 7, y - 2);
      path.lineTo(x + 7, y + 2);
      path.lineTo(x - 1, y + 2);
      path.lineTo(x - 1, y + 6);
      path.lineTo(x - 7, y);
    } else {
      path.moveTo(x + 7, y);
      path.lineTo(x + 1, y + 6);
      path.lineTo(x + 1, y + 2);
      path.lineTo(x - 7, y + 2);
      path.lineTo(x - 7, y - 2);
      path.lineTo(x + 1, y - 2);
      path.lineTo(x + 1, y - 6);
      path.lineTo(x + 7, y);
    }

    // Draw outline on high resolution displays.
    if (window()->windowHandle()->devicePixelRatio() > 1.0) {
      painter.drawPath(path);
    } else {
      painter.fillPath(path, opt.palette.buttonText());
    }

    if (popupMode() == QToolButton::MenuButtonPopup) {
      drawPopupChevron(width(), height(), painter, opt.palette.buttonText());
    }

    // Draw badge.
    if (mBadge > 0) {
#ifdef Q_OS_LINUX
      QFont font = painter.font();
      font.setPointSize(font.pointSize() - 2);
      painter.setFont(font);
#endif

      QString text = (mBadge > 999) ? tr("999+") : QString::number(mBadge);
      QFontMetrics fm = painter.fontMetrics();

      int w = fm.horizontalAdvance(text) + 8;
      QRect rect(width() - w - 2, 2, w, fm.lineSpacing() + 2);

      Theme *theme = Application::theme();
      auto state = Theme::BadgeState::Notification;
      QColor color = theme->badge(Theme::BadgeRole::Background, state);
      color.setAlphaF(0.6);
      painter.setBrush(color);
      painter.setPen(Qt::NoPen);
      painter.drawRoundedRect(rect, 6, 6);

      painter.setPen(theme->badge(Theme::BadgeRole::Foreground, state));
      painter.drawText(rect, Qt::AlignHCenter | Qt::AlignVCenter, text);
    }
  }

  void setBadge(int badge) {
    mBadge = badge;
    update();
  }

private:
  Kind mKind;
  int mBadge = 0;
};

class StashButton : public Button {
public:
  enum Kind { Stash, Pop };

  StashButton(Kind kind, QWidget *parent = nullptr)
      : Button(parent), mKind(kind) {}

  void paintEvent(QPaintEvent *event) override {
    Button::paintEvent(event);

    QStyleOptionToolButton opt;
    initStyleOption(&opt);

    QPainter painter(this);
    painter.setPen(QPen(opt.palette.buttonText(), 1.0));
    if (window()->windowHandle()->devicePixelRatio() > 1.0)
      painter.setRenderHint(QPainter::Antialiasing);

    qreal x = width() / 2.0;
    qreal y = height() / 2.0;
    int offset = (mKind == Pop) ? 1 : 0;

    painter.drawRect(QRectF(x - 7, y - 6 - offset, 14, 4 - offset));
    painter.drawRect(QRectF(x - 6, y - 2, 12, 8));
    painter.drawLine(QLineF(x - 3, y, x + 3, y));
  }

private:
  Kind mKind;
};

class CheckButton : public Button {
public:
  CheckButton(QWidget *parent = nullptr) : Button(parent) {}

  void paintEvent(QPaintEvent *event) override {
    Button::paintEvent(event);

    QStyleOptionToolButton opt;
    initStyleOption(&opt);

    QPainter painter(this);
    painter.setPen(QPen(opt.palette.buttonText(), 1));
    painter.setRenderHint(QPainter::Antialiasing);

    qreal x = width() / 2.0;
    qreal y = height() / 2.0;

    QPainterPath path;
    path.moveTo(x - 1, y + 2);
    path.lineTo(x - 3, y - 1);
    path.lineTo(x - 7, y - 1);
    path.lineTo(x - 2, y + 6);
    path.lineTo(x + 1, y + 6);
    path.lineTo(x + 7, y - 6);
    path.lineTo(x + 3, y - 6);
    path.closeSubpath();

    // Draw outline on high resolution displays.
    if (window()->windowHandle()->devicePixelRatio() > 1.0) {
      painter.drawPath(path);
    } else {
      painter.fillPath(path, opt.palette.buttonText());
    }
  }
};

class RefreshButton : public Button {
  Q_OBJECT

public:
  RefreshButton(QWidget *parent = nullptr) : Button(parent) {
    setObjectName("RefreshButton");
    setToolTip(tr("Refresh"));
  }

  void paintEvent(QPaintEvent *event) override {
    Button::paintEvent(event);

    QStyleOptionToolButton opt;
    initStyleOption(&opt);

    QPainter painter(this);
    painter.setPen(QPen(opt.palette.buttonText(), 1.5));
    painter.setRenderHint(QPainter::Antialiasing);

    qreal x = width() / 2.0;
    qreal y = height() / 2.0;

    // Subtract a diagonal rectangle from the clip area.
    QPainterPath clip;
    clip.addRect(rect());

    QPainterPath path;
    path.moveTo(x - 8, y);
    path.lineTo(x + 8, y - 4);
    path.lineTo(x + 8, y);
    path.lineTo(x - 8, y + 4);
    path.closeSubpath();

    painter.setClipPath(clip.subtracted(path));
    painter.drawEllipse(QPointF(x, y), 6, 6);
    painter.setClipping(false);

    QPainterPath path1;
    path1.moveTo(x - 9, y - 1);
    path1.lineTo(x - 6, y + 2);
    path1.lineTo(x - 3, y - 1);
    path1.closeSubpath();
    painter.fillPath(path1, opt.palette.buttonText());

    QPainterPath path2;
    path2.moveTo(x + 9, y + 1);
    path2.lineTo(x + 6, y - 2);
    path2.lineTo(x + 3, y + 1);
    path2.closeSubpath();
    painter.fillPath(path2, opt.palette.buttonText());
  }
};

class PullRequestButton : public Button {
  Q_OBJECT

public:
  PullRequestButton(QWidget *parent = nullptr) : Button(parent) {
    setObjectName("PullRequestButton");
    setToolTip(tr("Create Pull Request"));
  }

  void paintEvent(QPaintEvent *event) override {
    Button::paintEvent(event);

    QStyleOptionToolButton opt;
    initStyleOption(&opt);

    QPainter painter(this);
    painter.setPen(QPen(opt.palette.buttonText(), 1.25));
    painter.setRenderHint(QPainter::Antialiasing);

    qreal x = width() / 2.0;
    qreal y = height() / 2.0;

    QPainterPath path;
    path.addEllipse(x - 6, y - 7, 4, 4);
    path.addEllipse(x - 6, y + 3, 4, 4);
    path.addEllipse(x + 3, y, 4, 4);

    path.moveTo(x - 4, y + 3);
    path.lineTo(x - 4, y - 3);
    path.quadTo(x - 2, y + 2, x + 2, y + 2);
    painter.drawPath(path);
  }
};

class LogButton : public Button {
public:
  LogButton(QWidget *parent = nullptr) : Button(parent) {}

  void paintEvent(QPaintEvent *event) {
    Button::paintEvent(event);

    QStyleOptionToolButton opt;
    initStyleOption(&opt);

    QColor color = opt.palette.buttonText().color();
    QColor light = (isEnabled() && isActiveWindow()) ? color.lighter() : color;

    QPainter painter(this);
    painter.setPen(QPen(color, 1.0));
    if (window()->windowHandle()->devicePixelRatio() > 1.0)
      painter.setRenderHint(QPainter::Antialiasing);

    qreal x = width() / 2.0;
    qreal y = height() / 2.0;

    painter.drawRect(QRectF(x - 8, y - 7, 16, 13));
    painter.drawLine(QLineF(x - 8, y, x + 8, y));

    painter.setPen(QPen(light, 1.0));
    painter.drawLine(QLineF(x - 6, y + 2, x + 6, y + 2));
    painter.drawLine(QLineF(x - 6, y + 4, x + 6, y + 4));
  }
};

class SettingsButton : public Button {
public:
  SettingsButton(QWidget *parent = nullptr) : Button(parent) {}

  void paintEvent(QPaintEvent *event) override {
    Button::paintEvent(event);

    QStyleOptionToolButton opt;
    initStyleOption(&opt);

    QPainter painter(this);
    painter.setPen(QPen(opt.palette.buttonText(), 2.25));
    painter.setRenderHint(QPainter::Antialiasing);

    qreal x = width() / 2.0;
    qreal y = height() / 2.0;

    // radii
    qreal inner = 4;
    qreal outer = 6.5;

    QPainterPath path;
    path.addEllipse(QPointF(x, y), inner, inner);
    for (int i = 0; i < 8; ++i) {
      qreal angle = i * M_PI_4; // in radians
      path.moveTo(x + qCos(angle) * inner, y + qSin(angle) * inner);
      path.lineTo(x + qCos(angle) * outer, y + qSin(angle) * outer);
    }

    painter.drawPath(path);

    drawPopupChevron(width(), height(), painter, opt.palette.buttonText());
  }
};

class StarButton : public Button {
public:
  StarButton(QWidget *parent = nullptr) : Button(parent) { setCheckable(true); }

  void paintEvent(QPaintEvent *event) override {
    Button::paintEvent(event);

    QStyleOptionToolButton opt;
    initStyleOption(&opt);

    QPainter painter(this);
    painter.setPen(QPen(opt.palette.buttonText(), 1.25));
    painter.setRenderHints(QPainter::Antialiasing);

    // Calculate outer radius and vertices.
    qreal r = 8.0;
    qreal x = width() / 2.0;
    qreal y = (height() / 2.0) + 1.0;
    qreal x1 = r * qCos(M_PI / 10.0);
    qreal y1 = -r * qSin(M_PI / 10.0);
    qreal x2 = r * qCos(17.0 * M_PI / 10.0);
    qreal y2 = -r * qSin(17.0 * M_PI / 10.0);

    // Calculate inner radius and verices.
    qreal xi = ((y1 + r) * x2) / (y2 + r);
    qreal ri = qSqrt(qPow(xi, 2.0) + qPow(y1, 2.0));
    qreal xi1 = ri * qCos(3.0 * M_PI / 10.0);
    qreal yi1 = -ri * qSin(3.0 * M_PI / 10.0);
    qreal xi2 = ri * qCos(19.0 * M_PI / 10.0);
    qreal yi2 = -ri * qSin(19.0 * M_PI / 10.0);

    QPolygonF polygon({QPointF(0, -r), QPointF(xi1, yi1), QPointF(x1, y1),
                       QPointF(xi2, yi2), QPointF(x2, y2), QPointF(0, ri),
                       QPointF(-x2, y2), QPointF(-xi2, yi2), QPointF(-x1, y1),
                       QPointF(-xi1, yi1)});

    if (isChecked())
      painter.setBrush(Application::theme()->star());
    painter.drawPolygon(polygon.translated(x, y));
  }
};

class SegmentedButton : public QWidget {
public:
  SegmentedButton(QWidget *parent = nullptr) : QWidget(parent) {
    mLayout = new QHBoxLayout(this);
    mLayout->setContentsMargins(0, 0, 0, 0);
    mLayout->setSpacing(0);
  }

  void addButton(QAbstractButton *button, const QString &text = QString(),
                 bool checkable = false) {
    button->setToolTip(text);
    button->setCheckable(checkable);

    mLayout->addWidget(button);
    mButtons.addButton(button, mButtons.buttons().size());

    if (mButtons.buttons().size() > 1) {
      mButtons.buttons().first()->setObjectName("first");
      mButtons.buttons().last()->setObjectName("last");
    }

    for (int i = 1; i < mButtons.buttons().size() - 1; ++i)
      mButtons.buttons().at(i)->setObjectName("middle");
  }

private:
  QHBoxLayout *mLayout;
  QButtonGroup mButtons;
};

class TerminalButton : public Button {
public:
  TerminalButton(QWidget *parent = nullptr) : Button(parent) {}

  void paintEvent(QPaintEvent *event) {
    Button::paintEvent(event);

    QStyleOptionToolButton opt;
    initStyleOption(&opt);

    QColor color = opt.palette.buttonText().color();
    QColor light = (isEnabled() && isActiveWindow()) ? color.lighter() : color;

    QPainter painter(this);
    painter.setPen(QPen(color, 1.0));
    if (window()->windowHandle()->devicePixelRatio() > 1.0)
      painter.setRenderHint(QPainter::Antialiasing);

    qreal x = width() / 2.0;
    qreal y = height() / 2.0;

    painter.drawRect(QRectF(x - 8, y - 7, 16, 13));

    painter.setPen(QPen(light, 1.0));
    painter.drawLine(QLineF(x - 6, y - 5, x - 4, y - 3));
    painter.drawLine(QLineF(x - 6, y - 1, x - 4, y - 3));

    painter.drawLine(QLineF(x - 2, y - 1, x, y - 1));
  }
};

class FileManagerButton : public Button {
public:
  FileManagerButton(QWidget *parent = nullptr) : Button(parent) {}

  void paintEvent(QPaintEvent *event) {
    Button::paintEvent(event);

    QStyleOptionToolButton opt;
    initStyleOption(&opt);

    QColor color = opt.palette.buttonText().color();

    QPainter painter(this);
    painter.setPen(QPen(color, 1.0));
    if (window()->windowHandle()->devicePixelRatio() > 1.0)
      painter.setRenderHint(QPainter::Antialiasing);

    qreal x = width() / 2.0;
    qreal y = height() / 2.0;

    painter.drawPolygon(
        QPolygonF({QPointF(16, 13), QPointF(0, 13), QPointF(0, 0),
                   QPointF(7, 0), QPointF(7, 2), QPointF(16, 2)})
            .translated(x - 8, y - 7));
  }
};

static Hotkey terminalHotkey = HotkeyManager::registerHotkey(
    nullptr, "tools/terminal", "Tools/Open Terminal");

static Hotkey fileManagerHotkey = HotkeyManager::registerHotkey(
    nullptr, "tools/fileManager", "Tools/Open File Manager");

} // namespace

ToolBar::ToolBar(MainWindow *parent) : QToolBar(parent) {
  Q_ASSERT(parent);

  setMovable(false);
  setObjectName("toolbar");
  setStyleSheet(kStyleSheet);

  // Disable the built-in context menu.
  setContextMenuPolicy(Qt::CustomContextMenu);
  connect(this, &QWidget::customContextMenuRequested, this, [this](const QPoint &point) {
    for (auto target = childAt(point); target && target != this; target = target->parentWidget())
      if (auto button = qobject_cast<QToolButton *>(target); button && dropdownMenu(button)) {
        dropdownMenu(button)->popup(mapToGlobal(point)); return;
      }
    QMenu menu(this);
    auto compact = menu.addAction(Icons::get("panels-top-left"), tr("Compact Mode"));
    compact->setObjectName("ToolbarCompactMode");
    compact->setCheckable(true);
    compact->setChecked(toolButtonStyle() == Qt::ToolButtonIconOnly);
    connect(compact, &QAction::toggled, this, [this](bool enabled) {
      setToolButtonStyle(enabled ? Qt::ToolButtonIconOnly
                                : Qt::ToolButtonTextUnderIcon);
      QSettings().setValue("toolbar/textBelowIcons", !enabled);
    });
    menu.addSeparator();
    auto configure = menu.addAction(Icons::get("settings"), tr("Configure Toolbar..."));
    connect(configure, &QAction::triggered, this, &ToolBar::configureCommands);
    menu.exec(mapToGlobal(point));
  });

  addWidget(new Spacer(4, this));

  SidebarButton *sidebarButton = new SidebarButton(SidebarButton::Left, this);
  sidebarButton->setToolTip(tr("Show repository sidebar"));
  addWidget(sidebarButton);
  connect(sidebarButton, &QAbstractButton::clicked,
          [parent] { parent->setSideBarVisible(!parent->isSideBarVisible()); });

  addWidget(new Spacer(4, this));

  addWidget(new Spacer(4, this));

  SegmentedButton *historyButton = new SegmentedButton(this);
  addWidget(historyButton);

  mPrevButton = new HistoryButton(HistoryButton::Prev, historyButton);
  mPrevButton->setEnabled(false);
  historyButton->addButton(mPrevButton, tr("Previous"));
  connect(mPrevButton, &QAbstractButton::clicked,
          [this] { currentView()->history()->prev(); });

  QMenu *prevMenu = new QMenu(mPrevButton);
  mPrevButton->setMenu(prevMenu);
  connect(prevMenu, &QMenu::triggered, [this](QAction *action) {
    currentView()->history()->setIndex(action->data().toInt());
  });

  mNextButton = new HistoryButton(HistoryButton::Next, historyButton);
  mNextButton->setEnabled(false);
  historyButton->addButton(mNextButton, tr("Next"));
  connect(mNextButton, &QAbstractButton::clicked,
          [this] { currentView()->history()->next(); });

  QMenu *nextMenu = new QMenu(mNextButton);
  mNextButton->setMenu(nextMenu);
  connect(nextMenu, &QMenu::triggered, [this](QAction *action) {
    currentView()->history()->setIndex(action->data().toInt());
  });

  addWidget(new Spacer(4, this));

  SegmentedButton *remote = new SegmentedButton(this);
  addWidget(remote);

  mFetchButton = new RemoteButton(RemoteButton::Fetch, remote);
  remote->addButton(mFetchButton, tr("Fetch"));
  connect(mFetchButton, &Button::clicked, [this] { currentView()->fetch(); });

  mPullButton = new RemoteButton(RemoteButton::Pull, remote);
  mPullButton->setPopupMode(QToolButton::MenuButtonPopup);
  remote->addButton(mPullButton, tr("Pull"));

  // Add pull button menu.
  QMenu *pullMenu = new QMenu(mPullButton);
  mPullButton->setMenu(pullMenu);

  QAction *mergeAction = pullMenu->addAction(Icons::get("command-merge"), tr("Merge"));
  connect(mergeAction, &QAction::triggered,
          [this] { currentView()->pull(RepoView::Merge); });

  QAction *rebaseAction = pullMenu->addAction(Icons::get("command-rebase"), tr("Rebase"));
  connect(rebaseAction, &QAction::triggered,
          [this] { currentView()->pull(RepoView::Rebase); });

  connect(mPullButton, &Button::clicked, [this] { currentView()->pull(); });

  mPushButton = new RemoteButton(RemoteButton::Push, remote);
  remote->addButton(mPushButton, tr("Push"));
  connect(mPushButton, &Button::clicked, [this] { currentView()->push(); });

  addWidget(new Spacer(4, this));

  mCheckoutButton = new CheckButton(this);
  mCheckoutButton->setToolTip(tr("Checkout"));
  addWidget(mCheckoutButton);
  connect(mCheckoutButton, &Button::clicked,
          [this] { currentView()->promptToCheckout(); });

  addWidget(new Spacer(4, this));

  SegmentedButton *stashButtons = new SegmentedButton(this);
  addWidget(stashButtons);

  mStashButton = new StashButton(StashButton::Stash, stashButtons);
  mStashButton->setEnabled(false);
  stashButtons->addButton(mStashButton, tr("Stash"));
  connect(mStashButton, &Button::clicked,
          [this] { currentView()->promptToStash(); });

  mStashPopButton = new StashButton(StashButton::Pop, stashButtons);
  stashButtons->addButton(mStashPopButton, tr("Pop Stash"));
  connect(mStashPopButton, &Button::clicked,
          [this] { currentView()->popStash(); });

  addWidget(new Spacer(4, this));

  mRefreshButton = new RefreshButton(this);
  addWidget(mRefreshButton);
  connect(mRefreshButton, &Button::clicked,
          [this] { currentView()->refresh(); });

  if (!qgetenv("GITTYUP_OAUTH").isEmpty()) {
    addWidget(new Spacer(4, this));

    mPullRequestButton = new PullRequestButton(this);
    addWidget(mPullRequestButton);
    connect(mPullRequestButton, &Button::clicked, [this] {
      PullRequestDialog *dialog = new PullRequestDialog(currentView());
      dialog->open();
    });
  }

  addSeparator();
  mStageAction = addAction(tr("Stage"));
  mStageAction->setToolTip(tr("Stage selected files"));
  connect(mStageAction, &QAction::triggered, this, [this] { if (currentView()) currentView()->stageSelection(true); });
  mUnstageAction = addAction(tr("Unstage"));
  connect(mUnstageAction, &QAction::triggered, this, [this] { if (currentView()) currentView()->stageSelection(false); });
  mDiscardAction = addAction(tr("Discard"));
  mDiscardAction->setObjectName("command.discard");
  mDiscardAction->setToolTip(tr("Discard staged and working changes in selected files. Selected new files are deleted after confirmation; other files are kept."));
  connect(mDiscardAction, &QAction::triggered, this, [this] { if (auto view = currentView()) view->discardSelection(); });
  mCommitAction = addAction(tr("Commit"));
  connect(mCommitAction, &QAction::triggered, this, [this] { if (currentView()) currentView()->commit(); });
  mFlowAction = addAction(tr("Git Flow"));
  mFlowAction->setEnabled(false);
  mFlowAction->setToolTip(tr("Reading Git Flow branch context…"));
  mFlowAction->setProperty("toolbarLabel", tr("Git Flow"));
  mFlowMenu = new QMenu(this);
  mFlowMenu->setObjectName("GitFlowToolbarMenu");
  mFlowAction->setMenu(mFlowMenu);
  connect(mFlowAction, &QAction::triggered, this, &ToolBar::openFlowPrimary);
  connect(mFlowMenu, &QMenu::aboutToShow, this, &ToolBar::requestFlowContext);
  connect(mFlowMenu, &QMenu::aboutToHide, this, [this] {
    // A selected action is triggered after aboutToHide. Keep it alive until
    // that event has finished, then rebuild from the latest asynchronous read.
    QTimer::singleShot(0, this, [this] {
      if (mFlowMenuRebuildPending && !mFlowMenu->isVisible())
        applyFlowContext(mFlowContext);
    });
  });
  mFlowTimer = new QTimer(this);
  mFlowTimer->setSingleShot(true);
  mFlowTimer->setInterval(40);
  connect(mFlowTimer, &QTimer::timeout, this, [this] {
    if (mFlowReadRunning || !mFlowReadPending || mFlowWorkdir.isEmpty()) return;
    mFlowReadRunning = true;
    mFlowReadPending = false;
    const auto generation = mFlowGeneration;
    const auto workdir = mFlowWorkdir;
    auto watcher = new QFutureWatcher<git::GitFlowContext>(this);
    connect(watcher, &QFutureWatcher<git::GitFlowContext>::finished, this,
            [this, watcher, generation, workdir] {
      const auto context = watcher->result();
      watcher->deleteLater();
      mFlowReadRunning = false;
      if (generation == mFlowGeneration && workdir == mFlowWorkdir)
        applyFlowContext(context);
      if (mFlowReadPending) mFlowTimer->start();
    });
    watcher->setFuture(QtConcurrent::run([workdir] { return git::GitFlowContext::read(workdir); }));
  });
  mPerspectiveAction = new QAction(tr("History Perspective"), this);
  mPerspectiveAction->setObjectName("command.togglePerspective");
  mPerspectiveAction->setProperty("toolbarLabel", tr("Switch Perspective"));
  connect(mPerspectiveAction, &QAction::triggered, this, [this] {
    if (auto view = currentView())
      view->setWorkspaceLayout(view->workspaceLayout() == RepoView::WorkingTreeLayout
          ? RepoView::HistoryLayout : RepoView::WorkingTreeLayout);
  });

  addWidget(new Spacer(-1, this));

  mTerminalButton = new TerminalButton(this);
  mTerminalButton->setToolTip(tr("Open Terminal"));
  addWidget(mTerminalButton);
  connect(mTerminalButton, &Button::clicked,
          [this] { currentView()->openTerminal(); });

  QShortcut *shortcut = new QShortcut(this);
  terminalHotkey.use(shortcut);
  connect(shortcut, &QShortcut::activated, mTerminalButton, &Button::click);

  addWidget(new Spacer(4, this));

  mFileManagerButton = new FileManagerButton(this);
  mFileManagerButton->setToolTip(tr("Open file manager"));
  addWidget(mFileManagerButton);
  connect(mFileManagerButton, &Button::clicked,
          [this] { currentView()->openFileManager(); });

  shortcut = new QShortcut(this);
  fileManagerHotkey.use(shortcut);
  connect(shortcut, &QShortcut::activated, mFileManagerButton, &Button::click);

  addWidget(new Spacer(4, this));

  SettingsButton *configButton = new SettingsButton(this);
  configButton->setToolTip(tr("Configure Settings"));
  addWidget(configButton);

  configButton->setPopupMode(
      QToolButton::InstantPopup); // Add pull button menu.
  QMenu *configMenu = new QMenu(configButton);
  configButton->setMenu(configMenu);

  mRepoConfigAction = configMenu->addAction(Icons::get("settings"), tr("Repository settings"));
  connect(mRepoConfigAction, &QAction::triggered,
          [this] { currentView()->configureSettings(); });

  QAction *appConfigAction = configMenu->addAction(Icons::get("settings"), tr("Application settings"));
  connect(appConfigAction, &QAction::triggered,
          [] { SettingsDialog::openSharedInstance(); });

  addWidget(new Spacer(4, this));

  mLogButton = new LogButton(this);
  mLogButton->setToolTip(tr("Show Log"));
  addWidget(mLogButton);
  connect(mLogButton, &Button::clicked, [this] {
    RepoView *view = this->currentView();
    view->setLogVisible(!view->isLogVisible());
  });

  addWidget(new Spacer(4, this));

  mStarButton = new StarButton(this);
  mStarButton->setToolTip(tr("Show Starred Commits"));
  addWidget(mStarButton);

  addWidget(new Spacer(4, this));

  mSearchField = new SearchField(this);
  mSearchAction = addWidget(mSearchField);
  mSearchAction->setText(tr("Search"));

#if 0
  SidebarButton *searchButton = new SidebarButton(SidebarButton::Right, this);
  addWidget(searchButton);
  connect(searchButton, &SidebarButton::clicked, [] {
    // ...
  });
#endif

  addWidget(new Spacer(4, this));

  // Hook up star button to search field.
  connect(mStarButton, &QToolButton::toggled, [this](bool checked) {
    QStringList terms = mSearchField->text().split(QRegularExpression("\\s+"));
    if (checked) {
      terms.append(kStarredQuery);
    } else {
      terms.removeAll(kStarredQuery);
    }

    mSearchField->setText(terms.join(' '));
  });

  connect(mSearchField, &SearchField::textChanged, [this](const QString &text) {
    QSignalBlocker blocker(mStarButton);
    (void)blocker;

    QStringList terms = mSearchField->text().split(QRegularExpression("\\s+"));
    mStarButton->setChecked(terms.contains(kStarredQuery));
  });

  for (const auto &command : MenuBar::instance(parent)->toolbarCommands())
    if (command.second) mCommands.insert(command.first, command.second);
  mCommands.remove("history");
  mCommands.remove("main");
  mCommands.insert("perspective", mPerspectiveAction);
  mCommands.insert("search", mSearchAction);
  mCommands.insert("gitFlow", mFlowAction);
  mCommands.insert("stage", mStageAction);
  mCommands.insert("unstage", mUnstageAction);
  mCommands.insert("discard", mDiscardAction);
  mCommands.insert("commit", mCommitAction);
  createFlowCommands();
  for (bool pushFirst : {true, false}) {
    const auto id = pushFirst ? QString("syncPushThenPull") : QString("syncPullThenPush");
    auto action = new QAction(Icons::get("refresh-cw"), pushFirst ? tr("Push, then Pull") : tr("Pull, then Push"), this);
    connect(action, &QAction::triggered, this, [this, pushFirst] { if (auto view = currentView()) view->synchronize(pushFirst); });
    mCommands.insert(id, action);
  }
  auto latestStash = new QAction(Icons::get("archive-restore"), tr("Apply Latest Stash"), this);
  connect(latestStash, &QAction::triggered, this, [this] { RemoteActions::applyLatestStash(currentView()); });
  mCommands.insert("applyLatestStash", latestStash);
  const RemoteActions::Provider provider = [this] { return currentView(); };
  mCommandMenus.insert("fetch", RemoteActions::fetchMenu(this, provider));
  mCommandMenus.insert("sync", RemoteActions::syncMenu(this, provider));
  mCommandMenus.insert("applyStash", RemoteActions::applyStashMenu(this, provider));
  if (auto apply = mCommands.value("applyStash")) apply->setProperty("toolbarLabel", tr("Apply"));
  if (auto sync = mCommands.value("sync")) {
    sync->setProperty("toolbarLabel", tr("Sync"));
    const auto updateHint = [sync] {
      sync->setToolTip(RemoteActions::pushFirst() ? tr("Synchronize: Push, then Pull")
                                                 : tr("Synchronize: Pull, then Push"));
    };
    updateHint();
    for (auto choice : mCommandMenus.value("sync")->actions())
      connect(choice, &QAction::triggered, this, updateHint);
  }
  const QMap<QString, QString> icons{
      {"fetch", "cloud-download"}, {"fetchAll", "cloud-download"},
      {"pull", "arrow-down-to-line"}, {"push", "cloud-upload"},
      {"sync", "refresh-cw"}, {"fetchMore", "cloud-download"}, {"setDepth", "cloud-download"},
      {"recoverStaging", "archive-restore"},
      {"conflictSolver", "git-pull-request-arrow"}, {"blame", "user"},
      {"ignore", "file-x"}, {"cherryPick", "git-commit-horizontal"}, {"revert", "refresh-cw"},
      {"commit", "git-commit-horizontal"}, {"amend", "command-amend"},
      {"stage", "command-stage"}, {"stageAll", "command-stage"},
      {"indexEditor", "git-compare-arrows"},
      {"reset", "git-commit-vertical"},
      {"unstage", "command-unstage"}, {"unstageAll", "command-unstage"},
      {"discard", "refresh-cw"},
      {"stash", "archive"}, {"applyStash", "archive-restore"}, {"popStash", "archive-restore"},
      {"stashSelection", "archive"}, {"renameStash", "tag"},
      {"refresh", "refresh-cw"}, {"merge", "command-merge"},
      {"rebase", "command-rebase"}, {"gitFlow", "command-flow-start"},
      {"interactiveRebase", "git-compare-arrows"}, {"bisect", "git-branch"},
      {"stepRebase", "arrow-right"}, {"modifyCommit", "pencil"},
      {"splitCommit", "git-fork"}, {"editCommitMessage", "message-square"},
      {"editCommitAuthor", "user"}, {"squashCommits", "git-merge"},
      {"subtreeAdd", "git-branch"}, {"subtreePull", "cloud-download"},
      {"subtreeSplit", "git-branch"}, {"subtreePush", "cloud-upload"},
      {"checkout", "arrow-right"}, {"newBranch", "git-branch"},
      {"perspective", "command-history"}, {"search", "search"},
      {"output", "terminal"}};
  for (auto it = mCommands.cbegin(); it != mCommands.cend(); ++it) {
    it.value()->setProperty("toolbarCommandId", it.key());
    if (it.value()->objectName().isEmpty()) it.value()->setObjectName("toolbar." + it.key());
    // Do not delegate to the desktop icon theme: it can mix colors and styles.
    if (icons.contains(it.key())) it.value()->setIcon(Icons::get(icons.value(it.key())));
  }
  QSettings settings;
  auto commands = settings.value("toolbar/commands", defaultCommands()).toStringList();
  if (settings.value("toolbar/configVersion", 0).toInt() < 2 && !commands.contains("search")) {
    if (!commands.contains("spacer")) commands << "spacer";
    commands << "search";
  }
  if (settings.value("toolbar/configVersion", 0).toInt() < 3) {
    auto legacyDefaults = defaultCommands();
    legacyDefaults.removeOne("discard");
    legacyDefaults.removeOne("fetch");
    legacyDefaults.replace(legacyDefaults.indexOf("sync"), "fetch");
    if (commands == legacyDefaults) commands = defaultCommands();
  }
  if (settings.value("toolbar/configVersion", 0).toInt() < 4) {
    auto previousDefaults = defaultCommands();
    previousDefaults.removeOne("discard");
    previousDefaults.removeOne("fetch");
    if (commands == previousDefaults) commands = defaultCommands();
  }
  if (settings.value("toolbar/configVersion", 0).toInt() < 5) {
    auto previousDefaults = defaultCommands();
    previousDefaults.removeOne("discard");
    if (commands == previousDefaults) commands = defaultCommands();
  }
  applyCommands(commands, settings.value("toolbar/textBelowIcons", true).toBool());
}

void ToolBar::applyCommands(const QStringList &ids, bool textBelowIcons) {
  for (auto action : actions()) removeAction(action);
  qDeleteAll(mGeneratedActions);
  mGeneratedActions.clear();
  mCommandIds.clear();
  setToolButtonStyle(textBelowIcons ? Qt::ToolButtonTextUnderIcon : Qt::ToolButtonIconOnly);
  setIconSize(QSize(22, 22));
  for (const auto &savedId : ids) {
    const auto id = savedId == "history" || savedId == "main" ? QString("perspective") : savedId;
    if (id == "separator") {
      mGeneratedActions << addSeparator();
      mCommandIds << id;
    } else if (id == "spacer") {
      auto space = new QWidget(this);
      space->setObjectName("ToolbarFlexibleSpacer");
      space->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
      mGeneratedActions << addWidget(space);
      mCommandIds << id;
    } else if (mCommands.contains(id) && !mCommandIds.contains(id)) {
      addAction(mCommands.value(id));
      if (auto button = qobject_cast<QToolButton *>(widgetForAction(mCommands.value(id)))) {
        const auto label = mCommands.value(id)->property("toolbarLabel");
        if (label.isValid() && (id == "sync" || id == "applyStash")) {
          button->setText(label.toString());
          connect(mCommands.value(id), &QAction::changed, button, [button, label] {
            button->setText(label.toString());
          });
        }
        if (auto menu = mCommandMenus.value(id)) {
          button->setMenu(menu);
          button->setPopupMode(QToolButton::MenuButtonPopup);
        }
        if (id == "gitFlow") button->setPopupMode(QToolButton::MenuButtonPopup);
        if (dropdownMenu(button)) installDropdownContext(button);
      }
      mCommandIds << id;
    }
  }
  if (!mCommandIds.contains("spacer")) {
    auto space = new QWidget(this);
    space->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    mGeneratedActions << addWidget(space);
  }
  if (!mCommandIds.contains("search")) mSearchField->clear();
  QSettings().setValue("toolbar/configVersion", 5);
  QSettings().setValue("toolbar/commands", mCommandIds);
  QSettings().setValue("toolbar/textBelowIcons", textBelowIcons);
}

void ToolBar::configureCommands() {
  QDialog dialog(this);
  dialog.setObjectName("ConfigureToolbar");
  dialog.setWindowTitle(tr("Configure Toolbar"));
  dialog.resize(660, 620);
  auto layout = new QVBoxLayout(&dialog);
  auto columns = new QHBoxLayout;
  auto available = new QListWidget(&dialog);
  available->setObjectName("AvailableCommands");
  auto selected = new QListWidget(&dialog);
  selected->setObjectName("SelectedCommands");
  selected->setDragDropMode(QAbstractItemView::InternalMove);
  auto item = [this](const QString &id, QListWidget *list) {
    auto action = mCommands.value(id);
    const auto label = action && action->property("toolbarLabel").isValid()
        ? action->property("toolbarLabel").toString()
        : action ? action->text() : id == "spacer" ? tr("↔ Flexible Spacer") : tr("────────");
    auto entry = new QListWidgetItem(action ? action->icon() : QIcon(), label, list);
    entry->setData(Qt::UserRole, id);
  };
  for (auto it = mCommands.cbegin(); it != mCommands.cend(); ++it) item(it.key(), available);
  item("separator", available);
  item("spacer", available);
  for (const auto &id : mCommandIds) item(id, selected);
  auto availableColumn = new QVBoxLayout;
  availableColumn->addWidget(new QLabel(tr("Available"), &dialog));
  availableColumn->addWidget(available);
  auto selectedColumn = new QVBoxLayout;
  selectedColumn->addWidget(new QLabel(tr("Selected — drag to reorder"), &dialog));
  selectedColumn->addWidget(selected);
  auto controls = new QVBoxLayout;
  controls->addStretch();
  auto add = new QPushButton(tr("Add →"), &dialog);
  auto remove = new QPushButton(tr("← Remove"), &dialog);
  controls->addWidget(add);
  controls->addWidget(remove);
  controls->addStretch();
  auto addSelected = [available, selected, item] {
    if (!available->currentItem()) return;
    QString id = available->currentItem()->data(Qt::UserRole).toString();
    if (id != "separator" && id != "spacer") {
      for (int i = 0; i < selected->count(); ++i)
        if (selected->item(i)->data(Qt::UserRole).toString() == id) return;
    }
    item(id, selected);
  };
  connect(add, &QPushButton::clicked, &dialog, addSelected);
  connect(available, &QListWidget::itemDoubleClicked, &dialog, addSelected);
  connect(remove, &QPushButton::clicked, &dialog, [selected] {
    delete selected->takeItem(selected->currentRow());
  });
  columns->addLayout(availableColumn);
  columns->addLayout(controls);
  columns->addLayout(selectedColumn);
  layout->addLayout(columns, 1);
  auto textBelow = new QCheckBox(tr("Show text below icons"), &dialog);
  textBelow->setChecked(toolButtonStyle() == Qt::ToolButtonTextUnderIcon);
  layout->addWidget(textBelow);
  auto buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel |
                                       QDialogButtonBox::RestoreDefaults, &dialog);
  connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
  connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
  connect(buttons->button(QDialogButtonBox::RestoreDefaults), &QPushButton::clicked, &dialog,
          [selected, item, textBelow] {
    selected->clear();
    for (const auto &id : defaultCommands()) item(id, selected);
    textBelow->setChecked(true);
  });
  layout->addWidget(buttons);
  if (dialog.exec() != QDialog::Accepted) return;
  QStringList ids;
  for (int i = 0; i < selected->count(); ++i) ids << selected->item(i)->data(Qt::UserRole).toString();
  applyCommands(ids, textBelow->isChecked());
}

void ToolBar::updateButtons(int ahead, int behind) {
  updateRemote(ahead, behind);
  updateHistory();
  updateStash();
  updateView();
  updateSearch();

  RepoView *view = currentView();
  mRefreshButton->setEnabled(view);
  updateRepository();
  if (mPullRequestButton)
    mPullRequestButton->setEnabled(view);
  mCheckoutButton->setEnabled(view && !view->repo().isBare());
}

void ToolBar::updateRepository() {
  RepoView *view = currentView();
  MenuBar::instance(this)->updateFileCommands();
  mFlowAction->setEnabled(view && !view->repo().isBare() &&
                          view->repo().workdir().path() == mFlowContext.workdir);
  mStageAction->setEnabled(view && view->isStageEnabled());
  mUnstageAction->setEnabled(view && view->isUnstageEnabled());
  mDiscardAction->setEnabled(view && view->isDiscardSelectionEnabled());
  mCommitAction->setEnabled(view && view->isCommitEnabled());
  for (const auto &id : {"syncPushThenPull", "syncPullThenPush"})
    if (auto action = mCommands.value(id)) action->setEnabled(view && !view->repo().isBare());
  if (auto action = mCommands.value("applyLatestStash"))
    action->setEnabled(view && !view->repo().isBare() && view->repo().stashRef().isValid());
  requestFlowContext();
}

void ToolBar::installDropdownContext(QToolButton *button) {
  if (button->property("dropdownContextInstalled").toBool()) return;
  button->setProperty("dropdownContextInstalled", true);
  button->setContextMenuPolicy(Qt::CustomContextMenu);
  connect(button, &QWidget::customContextMenuRequested, button, [button](const QPoint &point) {
    if (auto menu = dropdownMenu(button)) menu->popup(button->mapToGlobal(point));
  });
}

void ToolBar::createFlowCommands() {
  auto command = [this](const QString &id, const QString &title, const QString &operation, const QString &topic = {}) {
    auto action = new QAction(Icons::flow(operation), title, this); action->setEnabled(false);
    action->setProperty("toolbarLabel", title); action->setProperty("flowOperation", operation); action->setProperty("flowTopic", topic);
    mCommands.insert(id, action); mFlowCommands.insert(id, action);
    connect(action, &QAction::triggered, this, [this, action, operation, topic] {
      auto view = currentView();
      if (!action->isEnabled() || !view || view->repo().workdir().path() != mFlowContext.workdir) return;
      const auto head = view->repo().head();
      const auto branch = head.isValid() && head.isLocalBranch() ? head.name() : QString();
      if (operation != "configure" && operation != "continue" && operation != "abort" && branch != mFlowContext.branch) {
        requestFlowContext(); return;
      }
      auto dialog = new GitFlowDialog(view);
      if (operation == "configure") dialog->selectConfiguration();
      else if (operation == "continue" || operation == "abort") dialog->selectRecovery(operation == "abort");
      else dialog->selectOperation(topic.isEmpty() ? mFlowContext.topic : topic, operation,
          operation == "start" || operation == "track" ? QString() : mFlowContext.name);
      dialog->open();
    });
  };
  for (const auto &topic : {QString("feature"), QString("release"), QString("hotfix"), QString("bugfix"), QString("support")}) {
    const auto name = topic == "feature" ? tr("Feature") : topic == "release" ? tr("Release")
        : topic == "hotfix" ? tr("Hotfix") : topic == "bugfix" ? tr("Bugfix") : tr("Support");
    const auto suffix = topic.left(1).toUpper() + topic.mid(1);
    command("flowStart" + suffix, tr("Start %1").arg(name), "start", topic);
    command("flowTrack" + suffix, tr("Track %1").arg(name), "track", topic);
    if (topic != "support") command("flowFinish" + suffix, tr("Finish %1").arg(name), "finish", topic);
  }
  command("flowIntegrate", tr("Integrate Parent"), "update");
  command("flowPublish", tr("Publish Current Git Flow Branch"), "publish");
  command("flowContinue", tr("Continue Git Flow"), "continue");
  command("flowAbort", tr("Abort Git Flow"), "abort");
  command("flowConfigure", tr("Configure Git Flow"), "configure");
}

void ToolBar::updateFlowCommands(const git::GitFlowContext &context) {
  const bool pending = context.recovery.active || !context.recovery.error.isEmpty();
  const bool available = currentView() && !currentView()->repo().isBare() && context.workdir == currentView()->repo().workdir().path();
  const bool operations = available && context.available && context.configuration.initialized && context.error.isEmpty() && !pending;
  for (auto action : mFlowCommands) {
    const auto operation = action->property("flowOperation").toString(), topic = action->property("flowTopic").toString();
    bool enabled = false;
    if (operation == "configure") enabled = available && !pending;
    else if (operation == "continue" || operation == "abort") enabled = available && context.available && context.recovery.active && context.error.isEmpty();
    else if (operation == "start" || operation == "track") enabled = operations && context.configuration.topics.contains(topic) && (operation != "track" || context.remoteAvailable);
    else if (operation == "update") enabled = operations && context.canIntegrate;
    else if (operation == "finish") enabled = operations && context.canFinish && context.topic == topic;
    else if (operation == "publish") enabled = operations && !context.topic.isEmpty() && context.remoteAvailable;
    action->setEnabled(enabled);
  }
  if (auto integrate = mFlowCommands.value("flowIntegrate")) integrate->setText(context.parent.isEmpty() ? tr("Integrate Parent") : tr("Integrate %1").arg(context.parent));
}

ToolBar::~ToolBar() {
  if (mFlowTimer) mFlowTimer->stop();
  for (auto watcher : findChildren<QFutureWatcherBase *>())
    disconnect(watcher, nullptr, this, nullptr);
}

void ToolBar::requestFlowContext() {
  if (!mFlowTimer) return;
  auto view = currentView();
  const auto workdir = view && !view->repo().isBare() ? view->repo().workdir().path() : QString();
  if (workdir != mFlowWorkdir) {
    mFlowWorkdir = workdir;
    mFlowContext = {};
    mFlowAction->setEnabled(false);
    mFlowAction->setText(workdir.isEmpty() ? tr("Git Flow") : tr("Loading Git Flow…"));
    mFlowAction->setProperty("flowPrimaryAction", QString("loading"));
    mFlowMenu->clear();
    for (auto action : mFlowCommands) action->setEnabled(false);
  }
  ++mFlowGeneration;
  mFlowReadPending = !workdir.isEmpty();
  if (mFlowReadPending) mFlowTimer->start();
}

void ToolBar::openFlowPrimary() {
  auto view = currentView();
  if (!view || view->repo().workdir().path() != mFlowContext.workdir) return;
  auto dialog = new GitFlowDialog(view);
  if (!mFlowContext.available ||
      (!mFlowContext.error.isEmpty() && mFlowContext.primary != git::GitFlowContext::Recover)) {
    dialog->selectConfiguration();
    dialog->open();
    return;
  }
  switch (mFlowContext.primary) {
  case git::GitFlowContext::Configure: dialog->selectConfiguration(); break;
  case git::GitFlowContext::Recover: dialog->selectRecovery(); break;
  case git::GitFlowContext::Start:
    dialog->selectOperation(mFlowContext.configuration.topics.contains("feature")
        ? "feature" : mFlowContext.configuration.topics.value(0), "start");
    break;
  case git::GitFlowContext::Integrate:
    dialog->selectOperation(mFlowContext.topic, "update", mFlowContext.name); break;
  case git::GitFlowContext::Finish:
    dialog->selectOperation(mFlowContext.topic, "finish", mFlowContext.name); break;
  }
  dialog->open();
}

void ToolBar::applyFlowContext(const git::GitFlowContext &context) {
  mFlowContext = context;
  updateFlowCommands(context);
  const bool pending = context.recovery.active || !context.recovery.error.isEmpty();
  const bool operations = context.available && context.configuration.initialized &&
                          context.error.isEmpty() && !pending;
  const auto topicName = context.topic == "feature" ? tr("Feature")
      : context.topic == "release" ? tr("Release") : context.topic == "hotfix" ? tr("Hotfix")
      : context.topic == "support" ? tr("Support") : context.topic;
  QString hint, action, title;
  switch (context.primary) {
  case git::GitFlowContext::Configure:
    hint = tr("Configure this repository's Git Flow workflow."); action = "configure"; title = tr("Configure Git Flow"); break;
  case git::GitFlowContext::Start:
    hint = tr("Start a new Git Flow feature."); action = "start"; title = tr("Start Feature"); break;
  case git::GitFlowContext::Integrate:
    hint = tr("Integrate %1 into %2 (%3 parent commits to include).")
        .arg(context.parent, context.branch).arg(context.parentAhead);
    action = "update"; title = tr("Integrate %1").arg(context.parent); break;
  case git::GitFlowContext::Finish:
    hint = context.topic == "feature" ? tr("Finish Feature %1 into %2.").arg(context.name, context.parent)
                                     : tr("Finish Git Flow %1 %2.").arg(context.topic, context.name);
    action = "finish"; title = tr("Finish %1").arg(topicName); break;
  case git::GitFlowContext::Recover:
    hint = tr("Continue or abort the pending Git Flow operation."); action = "recovery"; title = tr("Git Flow Recovery"); break;
  }
  if (!context.error.isEmpty()) {
    hint = context.error;
    if (context.primary != git::GitFlowContext::Recover) { title = tr("Configure Git Flow"); action = "configure"; }
  } else if (!context.available) {
    hint = tr("Git Flow engine is unavailable. Open configuration for details.");
    title = tr("Configure Git Flow"); action = "configure";
  }
  mFlowAction->setText(title);
  mFlowAction->setToolTip(hint);
  mFlowAction->setIcon(Icons::flow(action));
  mFlowAction->setProperty("flowPrimaryAction", action);
  mFlowAction->setEnabled(currentView() && !currentView()->repo().isBare());
  // aboutToShow starts a context read. Replacing its actions while the menu is
  // open can delete the hovered/pressed action before mouseRelease triggers it.
  if (mFlowMenu->isVisible()) {
    mFlowMenuRebuildPending = true;
    return;
  }
  mFlowMenuRebuildPending = false;
  mFlowMenu->clear();
  QPointer<RepoView> owner = currentView();
  auto operation = [this, owner](const QString &label, const QString &topic,
                                const QString &op, const QString &name, bool enabled) {
    auto item = mFlowMenu->addAction(Icons::flow(op), label);
    item->setEnabled(enabled);
    item->setProperty("flowOperation", op);
    item->setProperty("flowTopic", topic);
    if ((op == "publish" || op == "track") && !mFlowContext.remoteAvailable)
      item->setToolTip(tr("Configure the Git Flow remote before publishing or tracking a branch."));
    connect(item, &QAction::triggered, this, [this, owner, topic, op, name] {
      if (!owner || owner != currentView()) return;
      auto dialog = new GitFlowDialog(owner);
      dialog->selectOperation(topic, op, name);
      dialog->open();
    });
  };
  if (pending) {
    for (bool abort : {false, true}) {
      auto item = mFlowMenu->addAction(Icons::flow(abort ? "abort" : "continue"),
          abort ? tr("Abort Pending Operation…") : tr("Continue Pending Operation…"));
      item->setEnabled(context.available && context.recovery.active && context.error.isEmpty());
      connect(item, &QAction::triggered, this, [this, owner, abort] {
        if (!owner || owner != currentView()) return;
        auto dialog = new GitFlowDialog(owner);
        dialog->selectRecovery(abort);
        dialog->open();
      });
    }
  } else {
    operation(tr("Start Feature…"), "feature", "start", {}, operations && context.configuration.topics.contains("feature"));
    if (!context.topic.isEmpty()) {
      operation(tr("Integrate %1…").arg(context.parent), context.topic, "update", context.name,
                operations && context.canIntegrate);
      if (context.topic != "support")
        operation(tr("Finish %1…").arg(topicName), context.topic, "finish", context.name,
                  operations && context.canFinish);
      operation(tr("Publish %1…").arg(context.topic), context.topic, "publish", context.name,
                operations && context.remoteAvailable);
    }
    mFlowMenu->addSeparator();
    for (const auto &topic : context.configuration.topics) {
      if (topic != "feature") operation(tr("Start %1…").arg(topic), topic, "start", {}, operations);
      operation(tr("Track %1…").arg(topic), topic, "track", {}, operations && context.remoteAvailable);
    }
  }
  mFlowMenu->addSeparator();
  auto configure = mFlowMenu->addAction(Icons::flow("configure"), tr("Configure…"));
  configure->setObjectName("ConfigureToolbarGitFlow");
  configure->setEnabled(!pending);
  connect(configure, &QAction::triggered, this, [this, owner] {
    if (!owner || owner != currentView()) return;
    auto dialog = new GitFlowDialog(owner);
    dialog->selectConfiguration();
    dialog->open();
  });
}

void ToolBar::updateRemote(int ahead, int behind) {
  static_cast<RemoteButton *>(mPushButton)->setBadge(ahead);
  static_cast<RemoteButton *>(mPullButton)->setBadge(behind);

  RepoView *view = currentView();
  mFetchButton->setEnabled(view);
  mPullButton->setEnabled(view && !view->repo().isBare());
  mPushButton->setEnabled(view);
}

void ToolBar::updateHistory() {
  RepoView *view = currentView();
  History *history = view ? view->history() : nullptr;
  mPrevButton->setEnabled(history && history->hasPrev());
  mNextButton->setEnabled(history && history->hasNext());

  if (history) {
    history->updatePrevMenu(mPrevButton->menu());
    history->updateNextMenu(mNextButton->menu());
    for (auto menu : {mPrevButton->menu(), mNextButton->menu()})
      for (auto action : menu->actions()) if (!action->isSeparator() && action->icon().isNull()) action->setIcon(Icons::get("git-commit-horizontal"));
  }
}

void ToolBar::updateStash() {
  RepoView *view = currentView();
  mStashButton->setEnabled(view && view->canStashChanges());
  mStashPopButton->setEnabled(view && view->repo().stashRef().isValid());
}

void ToolBar::updateView() {
  RepoView *view = currentView();
  const bool history = view && view->workspaceLayout() == RepoView::HistoryLayout;
  mPerspectiveAction->setEnabled(view);
  mPerspectiveAction->setText(history ? tr("Main Perspective") : tr("History Perspective"));
  mPerspectiveAction->setIcon(Icons::get(history ? "panels-top-left" : "command-history"));
  mTerminalButton->setEnabled(view);
  mFileManagerButton->setEnabled(view);
  mRepoConfigAction->setEnabled(view);
  mLogButton->setEnabled(view);
  if (view) {
    bool visible = view->isLogVisible();
    mLogButton->setToolTip(visible ? tr("Hide Log") : tr("Show Log"));
  }
}

void ToolBar::updateSearch() {
  RepoView *view = currentView();
  mStarButton->setEnabled(view);
  mSearchField->setEnabled(view);
}

RepoView *ToolBar::currentView() const {
  return static_cast<MainWindow *>(parent())->currentView();
}

#include "ToolBar.moc"
