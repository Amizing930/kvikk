#pragma once

#include <QByteArray>
#include <QColor>
#include <QImage>
#include <QObject>
#include <QPointF>
#include <QRect>
#include <QString>
#include <QVariantMap>

#include <mutex>
#include <optional>

// Finds colors and text on screen, using tesseract. Takes screenshots with grim on Hyprland, KWin on
// KDE and the desktop portal on others. Can be called from any thread.
namespace Screen {

// Returns desktop coordinates.
std::optional<QPoint> findColor(const QRect &area, const QColor &color, int tolerance);
std::optional<QPoint> findText(const QRect &area, const QString &text);

QImage grab(const QRect &area);
// All screens, and what the picture covers. The first time, GNOME asks the user.
QImage everything();
QRect desktop();
// The last screenshot was refused. GNOME only asks the user while Kvikk's window is in front.
bool refused();
// Screenshots go through the desktop portal, which may have to ask.
bool asks();
QImage fromPortal(int timeout);
// The matching pixel closest to the middle of all matches.
std::optional<QPointF> colorIn(const QImage &image, const QColor &color, int tolerance);
// Finds a text in tesseract's TSV output.
std::optional<QPointF> textIn(const QByteArray &table, const QString &text);

} // namespace Screen

// The portal's answer to one screenshot. Deletes itself, and the picture if it came too late.
class PortalAnswer : public QObject {
    Q_OBJECT

public:
    bool arrived();
    // Stops waiting. Gives the file, or nothing if there isn't one yet.
    QString take();

public slots:
    void response(uint result, const QVariantMap &results);

private:
    std::mutex m_mutex;
    QString m_file;
    bool m_arrived = false;
    bool m_left = false;
};
