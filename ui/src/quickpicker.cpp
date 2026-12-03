#include "quickpicker.h"

#include <QApplication>
#include <QEventLoop>
#include <QGraphicsDropShadowEffect>
#include <QKeyEvent>
#include <QLineEdit>
#include <QListWidget>
#include <QPainter>
#include <QStyledItemDelegate>
#include <QVBoxLayout>

namespace ferny {
namespace {

constexpr int kContextRole = Qt::UserRole + 1;
constexpr int kShortcutRole = Qt::UserRole + 2;

// Title on the left, context after it in the muted colour, shortcut on the
// right; the colours come from the palette (the theme).
class RowDelegate : public QStyledItemDelegate {
public:
    using QStyledItemDelegate::QStyledItemDelegate;

    void paint(QPainter *painter, const QStyleOptionViewItem &option,
               const QModelIndex &index) const override {
        QStyleOptionViewItem plain = option;
        initStyleOption(&plain, index);
        plain.text.clear();
        QApplication::style()->drawControl(QStyle::CE_ItemViewItem, &plain, painter, plain.widget);
        const QRect area = option.rect.adjusted(10, 0, -10, 0);
        const QString title = index.data(Qt::DisplayRole).toString();
        const QString context = index.data(kContextRole).toString();
        const QString shortcut = index.data(kShortcutRole).toString();
        const QFontMetrics metrics(option.font);
        const int shortcutWidth = shortcut.isEmpty() ? 0 : metrics.horizontalAdvance(shortcut) + 16;
        painter->save();
        painter->setPen(option.palette.color(QPalette::Text));
        const QRect titleRect = area.adjusted(0, 0, -shortcutWidth, 0);
        const QString shownTitle = metrics.elidedText(title, Qt::ElideRight, titleRect.width());
        painter->drawText(titleRect, Qt::AlignVCenter | Qt::AlignLeft, shownTitle);
        const int used = metrics.horizontalAdvance(shownTitle) + 12;
        painter->setPen(option.palette.color(QPalette::PlaceholderText));
        if (!context.isEmpty() && used < titleRect.width()) {
            painter->drawText(
                titleRect.adjusted(used, 0, 0, 0), Qt::AlignVCenter | Qt::AlignLeft,
                metrics.elidedText(context, Qt::ElideMiddle, titleRect.width() - used));
        }
        if (!shortcut.isEmpty()) {
            painter->drawText(area, Qt::AlignVCenter | Qt::AlignRight, shortcut);
        }
        painter->restore();
    }

    QSize sizeHint(const QStyleOptionViewItem &option, const QModelIndex &index) const override {
        QSize size = QStyledItemDelegate::sizeHint(option, index);
        size.setHeight(std::max(size.height(), QFontMetrics(option.font).height() + 10));
        return size;
    }
};

}  // namespace

QuickPicker::QuickPicker(QWidget *parent)
    : QWidget(parent, Qt::Popup | Qt::FramelessWindowHint),
      m_filter(new QLineEdit),
      m_list(new QListWidget) {
    setAttribute(Qt::WA_TranslucentBackground);
    // A painted shadow around the panel (floating popups only).
    auto *outer = new QVBoxLayout(this);
    outer->setContentsMargins(16, 6, 16, 22);
    auto *panel = new QFrame(this);
    panel->setObjectName(QStringLiteral("quickPicker"));
    auto *shadow = new QGraphicsDropShadowEffect(panel);
    shadow->setBlurRadius(24);
    shadow->setOffset(0, 6);
    shadow->setColor(QColor(0, 0, 0, 70));
    panel->setGraphicsEffect(shadow);
    outer->addWidget(panel);
    auto *column = new QVBoxLayout(panel);
    column->setContentsMargins(8, 8, 8, 8);
    column->setSpacing(6);
    m_filter->setParent(panel);
    m_list->setParent(panel);
    m_filter->setAccessibleName(tr("Quick Open"));
    m_list->setItemDelegate(new RowDelegate(m_list));
    m_list->setFrameShape(QFrame::NoFrame);
    m_list->setUniformItemSizes(true);
    m_list->setFocusPolicy(Qt::NoFocus);
    column->addWidget(m_filter);
    column->addWidget(m_list);
    m_filter->installEventFilter(this);
    connect(m_filter, &QLineEdit::textChanged, this, &QuickPicker::refresh);
    connect(m_filter, &QLineEdit::returnPressed, this, [this]() {
        m_chosen = m_list->currentRow();
        hide();
    });
    connect(m_list, &QListWidget::itemClicked, this, [this](QListWidgetItem *item) {
        m_chosen = m_list->row(item);
        hide();
    });
}

void QuickPicker::exec(QWidget *anchor, const QString &text, const QString &placeholder,
                       const QuickSource &source) {
    m_source = source;
    m_chosen = -1;
    m_filter->setPlaceholderText(placeholder);
    m_filter->setText(text);
    refresh();
    const int width = std::min(600, std::max(360, anchor->width() - 80));
    resize(width + 32, 380);
    const QPoint top = anchor->mapToGlobal(QPoint((anchor->width() - width) / 2 - 16, 0));
    move(top);
    show();
    m_filter->setFocus();
    m_filter->end(false);
    m_open = true;
    QEventLoop loop;  // the picker is a child of the window: it outlives the loop
    while (m_open) {
        loop.processEvents(QEventLoop::WaitForMoreEvents);
    }
    const QList<QuickItem> items = m_items;
    const int chosen = m_chosen;
    m_items.clear();
    if (chosen >= 0 && chosen < items.size() && items.at(chosen).run) {
        items.at(chosen).run();
    }
}

void QuickPicker::refresh() {
    m_items = m_source ? m_source(m_filter->text()) : QList<QuickItem>();
    m_list->clear();
    for (const QuickItem &item : std::as_const(m_items)) {
        auto *row = new QListWidgetItem(item.title, m_list);
        row->setData(kContextRole, item.context);
        row->setData(kShortcutRole, item.shortcut);
        row->setToolTip(item.context);
    }
    m_list->setCurrentRow(m_items.isEmpty() ? -1 : 0);
}

bool QuickPicker::eventFilter(QObject *watched, QEvent *event) {
    // Up and Down move through the rows while typing.
    if (watched == m_filter && event->type() == QEvent::KeyPress) {
        const int key = static_cast<QKeyEvent *>(event)->key();
        const int count = m_list->count();
        if ((key == Qt::Key_Down || key == Qt::Key_Up) && count > 0) {
            const int step = key == Qt::Key_Down ? 1 : -1;
            m_list->setCurrentRow((m_list->currentRow() + step + count) % count);
            return true;
        }
    }
    return QWidget::eventFilter(watched, event);
}

void QuickPicker::hideEvent(QHideEvent *event) {
    m_open = false;
    QWidget::hideEvent(event);
}

}  // namespace ferny
