// Copyright (c) 2026 Git Manager contributors. MIT License.
#include "Icons.h"
#include <QApplication>
#include <QFile>
#include <QIconEngine>
#include <QPainter>
#include <QPalette>
#include <QSvgRenderer>

namespace {
class LucideEngine : public QIconEngine {
public:
  explicit LucideEngine(const QByteArray &svg, QPalette::ColorRole role) : mSvg(svg), mRole(role) {}
  QIconEngine *clone() const override { return new LucideEngine(mSvg, mRole); }
  QString key() const override { return QStringLiteral("GitManager.Lucide"); }
  bool isNull() override { return mSvg.isEmpty(); }

  void paint(QPainter *painter, const QRect &rect, QIcon::Mode mode,
             QIcon::State) override {
    const auto palette = QApplication::palette();
    const auto group = mode == QIcon::Disabled ? QPalette::Disabled : QPalette::Active;
    const auto role = mode == QIcon::Selected ? QPalette::HighlightedText
        : mode == QIcon::Disabled ? QPalette::WindowText : mRole;
    auto svg = mSvg;
    svg.replace("currentColor", palette.color(group, role).name(QColor::HexRgb).toUtf8());
    QSvgRenderer renderer(svg);
    QSizeF size = renderer.viewBoxF().size();
    size.scale(rect.size(), Qt::KeepAspectRatio);
    const QRectF target(QRectF(rect).center() -
                            QPointF(size.width() / 2, size.height() / 2), size);
    painter->save();
    renderer.render(painter, target);
    painter->restore();
  }

  QPixmap pixmap(const QSize &size, QIcon::Mode mode, QIcon::State state) override {
    return scaledPixmap(size, mode, state, 1);
  }
  QList<QSize> availableSizes(QIcon::Mode, QIcon::State) override {
    // Desktop shells serialize window icons using these advertised sizes.
    return {{16, 16}, {24, 24}, {32, 32}, {48, 48}, {64, 64}, {128, 128}, {256, 256}};
  }

  QPixmap scaledPixmap(const QSize &size, QIcon::Mode mode,
                       QIcon::State state, qreal scale) override {
    // Before Qt 6.8 QIcon passed device pixels to this method.
#if QT_VERSION < QT_VERSION_CHECK(6, 8, 0)
    const QSize logicalSize = (QSizeF(size) / scale).toSize();
#else
    const QSize logicalSize = size;
#endif
    QPixmap result(logicalSize * scale);
    result.fill(Qt::transparent);
    result.setDevicePixelRatio(scale);
    QPainter painter(&result);
    paint(&painter, QRect(QPoint(), logicalSize), mode, state);
    return result;
  }

private:
  QByteArray mSvg;
  QPalette::ColorRole mRole;
};
}

QIcon Icons::get(const QString &name, QPalette::ColorRole role) {
  QFile file(":/lucide/" + name + ".svg");
  if (!file.open(QIODevice::ReadOnly)) return {};
  return QIcon(new LucideEngine(file.readAll(), role));
}

QIcon Icons::flow(const QString &operation) {
  return get("command-flow-" + operation);
}
