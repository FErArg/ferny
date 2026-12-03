// An on/off switch (v0.6.52): a checkable button painted as a track and a
// knob, with its text on the right like a check box. Keyboard (Space),
// focus ring and accessible name come from QAbstractButton; only the knob
// animates.
#pragma once

#include <QAbstractButton>

class QPropertyAnimation;

namespace ferny {

class SwitchButton : public QAbstractButton {
    Q_OBJECT
    Q_PROPERTY(qreal knob READ knob WRITE setKnob)

public:
    explicit SwitchButton(const QString &text, QWidget *parent = nullptr);

    QSize sizeHint() const override;
    QSize minimumSizeHint() const override { return sizeHint(); }

    qreal knob() const { return m_knob; }
    void setKnob(qreal position);

protected:
    void paintEvent(QPaintEvent *event) override;
    bool hitButton(const QPoint &pos) const override { return rect().contains(pos); }

private:
    qreal m_knob = 0.0;  // 0 = off, 1 = on
    QPropertyAnimation *m_animation;
};

}  // namespace ferny
