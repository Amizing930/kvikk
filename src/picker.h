#pragma once

#include <QImage>
#include <QRasterWindow>

#include <functional>

// Shows a picture of the screen and lets the user click a spot or drag an area. For desktops where
// slurp doesn't work.
class Picker : public QRasterWindow {
public:
    // Desktop coordinates and the color of the spot. Not called when cancelled.
    using Picked = std::function<void(const QRect &area, const QColor &color)>;

    // picture covers desktop.
    static void open(const QImage &picture, const QRect &desktop, bool drag, Picked picked);

protected:
    void paintEvent(QPaintEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;

private:
    QImage m_picture; // only this screen
    bool m_drag = false;
    bool m_pressed = false;
    QPoint m_from, m_to;
    Picked m_picked;
};
