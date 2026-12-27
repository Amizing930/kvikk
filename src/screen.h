#pragma once

#include <QByteArray>
#include <QColor>
#include <QImage>
#include <QPointF>
#include <QRect>
#include <QString>

#include <optional>

// Finds colors and text on screen, using grim and tesseract. Screenshots stay in memory. Can be
// called from any thread.
namespace Screen {

// Returns desktop coordinates.
std::optional<QPoint> findColor(const QRect &area, const QColor &color, int tolerance);
std::optional<QPoint> findText(const QRect &area, const QString &text);

QImage grab(const QRect &area);
// The matching pixel closest to the middle of all matches.
std::optional<QPointF> colorIn(const QImage &image, const QColor &color, int tolerance);
// Finds a text in tesseract's TSV output.
std::optional<QPointF> textIn(const QByteArray &table, const QString &text);

} // namespace Screen
