#include "toasts.h"

#include <QAccessible>
#include <QEvent>
#include <QFrame>
#include <QGraphicsDropShadowEffect>
#include <QHBoxLayout>
#include <QLabel>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>

#include "theme.h"

namespace ferny {
namespace {

constexpr int kMaxToasts = 3;
constexpr int kWidth = 340;

}  // namespace

ToastStack::ToastStack(QWidget *host) : QWidget(host->parentWidget()), m_host(host) {
    setAttribute(Qt::WA_TranslucentBackground);
    auto *column = new QVBoxLayout(this);
    column->setContentsMargins(12, 12, 12, 12);
    column->setSpacing(8);
    column->setSizeConstraint(QLayout::SetFixedSize);
    host->installEventFilter(this);
    hide();
}

int ToastStack::count() const {
    return layout()->count();
}

void ToastStack::push(const QString &text, bool error) {
    while (count() >= kMaxToasts) {
        QLayoutItem *oldest = layout()->takeAt(0);
        oldest->widget()->deleteLater();
        delete oldest;
    }
    auto *toast = new QFrame(this);
    toast->setObjectName(QStringLiteral("toast"));
    toast->setProperty("error", error);
    toast->setFixedWidth(kWidth);
    auto *shadow = new QGraphicsDropShadowEffect(toast);
    shadow->setBlurRadius(18);
    shadow->setOffset(0, 4);
    shadow->setColor(QColor(0, 0, 0, 60));
    toast->setGraphicsEffect(shadow);
    auto *row = new QHBoxLayout(toast);
    row->setContentsMargins(12, 8, 6, 8);
    auto *label = new QLabel(toast);
    label->setTextFormat(Qt::PlainText);  // messages may carry file names
    label->setWordWrap(true);
    label->setText(text);
    row->addWidget(label, 1);
    auto *close = new QToolButton(toast);
    close->setIcon(themedIcon(QStringLiteral(":/lucide/x.svg")));
    close->setIconSize(QSize(14, 14));
    close->setAutoRaise(true);
    close->setToolTip(tr("Dismiss"));
    close->setAccessibleName(tr("Dismiss"));
    row->addWidget(close, 0, Qt::AlignTop);
    const auto remove = [this, toast]() {
        layout()->removeWidget(toast);
        toast->deleteLater();
        if (count() == 0) {
            hide();
        }
        place();
    };
    connect(close, &QToolButton::clicked, toast, remove);
    if (!error) {
        QTimer::singleShot(4000, toast, remove);
    }
    layout()->addWidget(toast);
    show();
    raise();
    place();
    QAccessibleEvent alert(label, QAccessible::Alert);
    QAccessible::updateAccessibility(&alert);
}

bool ToastStack::eventFilter(QObject *watched, QEvent *event) {
    if (watched == m_host && (event->type() == QEvent::Resize || event->type() == QEvent::Move)) {
        place();
    }
    return QWidget::eventFilter(watched, event);
}

void ToastStack::place() {
    adjustSize();
    const QRect area = m_host->geometry();
    move(area.right() - width(), area.bottom() - height());
}

}  // namespace ferny
