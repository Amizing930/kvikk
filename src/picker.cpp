#include "picker.h"

#include <QGuiApplication>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QScreen>

void Picker::open(const QImage &picture, const QRect &desktop, bool drag, Picked picked) {
    QScreen *screen = QGuiApplication::primaryScreen();
    if (picture.isNull() || !screen || desktop.isEmpty())
        return;
    if (const QWindow *front = QGuiApplication::focusWindow())
        screen = front->screen();
    const double scale = double(picture.width()) / desktop.width();
    const QRect part = screen->geometry().translated(-desktop.topLeft());
    auto *picker = new Picker;
    picker->m_picture = picture.copy(QRectF(part.x() * scale, part.y() * scale, part.width() * scale, part.height() * scale).toRect());
    picker->m_drag = drag;
    picker->m_picked = std::move(picked);
    picker->setTitle("Kvikk");
    picker->setScreen(screen);
    picker->setGeometry(screen->geometry());
    picker->setCursor(Qt::CrossCursor);
    picker->showFullScreen();
    picker->requestActivate();
}

void Picker::paintEvent(QPaintEvent *) {
    QPainter painter(this);
    const QRect all(QPoint(), size());
    painter.drawImage(all, m_picture);
    painter.fillRect(all, QColor(0, 0, 0, 90));
    if (m_pressed && m_drag) {
        const QRect area = QRect(m_from, m_to).normalized();
        painter.setClipRect(area);
        painter.drawImage(all, m_picture);
        painter.setClipping(false);
        painter.setPen(QPen(Qt::white, 2));
        painter.drawRect(area);
    }
    const QString text = m_drag ? QCoreApplication::translate("Picker", "Drag around the area. Escape cancels.")
                                : QCoreApplication::translate("Picker", "Click the spot. Escape cancels.");
    QRect box = painter.fontMetrics().boundingRect(text).adjusted(-16, -10, 16, 10);
    box.moveCenter(QPoint(width() / 2, 48));
    painter.fillRect(box, Qt::black);
    painter.setPen(Qt::white);
    painter.drawText(box, Qt::AlignCenter, text);
}

void Picker::mousePressEvent(QMouseEvent *event) {
    m_pressed = true;
    m_from = m_to = event->position().toPoint();
    update();
}

void Picker::mouseMoveEvent(QMouseEvent *event) {
    m_to = event->position().toPoint();
    if (m_pressed)
        update();
}

void Picker::mouseReleaseEvent(QMouseEvent *event) {
    if (!m_pressed)
        return;
    m_to = event->position().toPoint();
    const QRect area = m_drag ? QRect(m_from, m_to).normalized() : QRect(m_to, QSize(1, 1));
    if (m_drag && (area.width() < 4 || area.height() < 4)) {
        m_pressed = false;
        update();
        return;
    }
    const QPoint pixel(qBound(0, m_to.x() * m_picture.width() / qMax(1, width()), m_picture.width() - 1),
                       qBound(0, m_to.y() * m_picture.height() / qMax(1, height()), m_picture.height() - 1));
    m_picked(area.translated(screen()->geometry().topLeft()), m_picture.pixelColor(pixel));
    close();
    deleteLater();
}

void Picker::keyPressEvent(QKeyEvent *event) {
    if (event->key() == Qt::Key_Escape) {
        close();
        deleteLater();
    }
}
