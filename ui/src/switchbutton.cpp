#include "switchbutton.h"

#include <QPainter>
#include <QPropertyAnimation>
#include <algorithm>

namespace ferny {
namespace {

constexpr int kTrackWidth = 32;
constexpr int kTrackHeight = 18;
constexpr int kGap = 8;

}  // namespace

SwitchButton::SwitchButton(const QString &text, QWidget *parent)
    : QAbstractButton(parent), m_animation(new QPropertyAnimation(this, "knob", this)) {
    setText(text);
    setCheckable(true);
    setFocusPolicy(Qt::StrongFocus);
    setCursor(Qt::PointingHandCursor);
    m_animation->setDuration(120);
    connect(this, &QAbstractButton::toggled, this, [this](bool on) {
        m_animation->stop();
        if (isVisible()) {
            m_animation->setStartValue(m_knob);
            m_animation->setEndValue(on ? 1.0 : 0.0);
            m_animation->start();
        } else {
            setKnob(on ? 1.0 : 0.0);
        }
    });
}

QSize SwitchButton::sizeHint() const {
    const QFontMetrics metrics = fontMetrics();
    const int textWidth = text().isEmpty() ? 0 : kGap + metrics.horizontalAdvance(text());
    return {kTrackWidth + 4 + textWidth, std::max(kTrackHeight + 4, metrics.height() + 4)};
}

void SwitchButton::setKnob(qreal position) {
    m_knob = position;
    update();
}

void SwitchButton::paintEvent(QPaintEvent *) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QPalette &pal = palette();
    const QRectF track(2, (height() - kTrackHeight) / 2.0, kTrackWidth, kTrackHeight);
    const qreal radius = kTrackHeight / 2.0;
    if (!isEnabled()) {
        p.setOpacity(0.5);
    }
    // Off: a bordered track; on: filled with the accent.
    const QColor off = pal.color(QPalette::Mid);
    const QColor on = pal.color(QPalette::Accent);
    QColor fill = off;
    fill.setRedF(off.redF() + (on.redF() - off.redF()) * m_knob);
    fill.setGreenF(off.greenF() + (on.greenF() - off.greenF()) * m_knob);
    fill.setBlueF(off.blueF() + (on.blueF() - off.blueF()) * m_knob);
    p.setPen(Qt::NoPen);
    p.setBrush(fill);
    p.drawRoundedRect(track, radius, radius);
    const qreal size = kTrackHeight - 4;
    const qreal x = track.left() + 2 + (kTrackWidth - 4 - size) * m_knob;
    p.setBrush(QColor(Qt::white));
    p.drawEllipse(QRectF(x, track.top() + 2, size, size));
    if (hasFocus()) {
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(on, 2));
        p.drawRoundedRect(track.adjusted(-1, -1, 1, 1), radius + 1, radius + 1);
    }
    if (!text().isEmpty()) {
        p.setPen(pal.color(QPalette::WindowText));
        const QRect label(static_cast<int>(track.right()) + kGap, 0,
                          width() - static_cast<int>(track.right()) - kGap, height());
        p.drawText(label, Qt::AlignVCenter | Qt::AlignLeft | Qt::TextShowMnemonic, text());
    }
}

}  // namespace ferny
