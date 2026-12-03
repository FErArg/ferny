// Quick picker (v0.6.54): a frameless popup at the top of the editor with
// a filter field and a list of rows (title, context, shortcut). It replaces
// the old pick-list dialog; MainWindow supplies the rows for each text
// (prefixes `>` commands, `@` symbols, `:` line, none = open documents).
#pragma once

#include <QFrame>
#include <QList>
#include <QString>

#include <functional>

class QLineEdit;
class QListWidget;

namespace ferny {

struct QuickItem {
    QString title;
    QString context;
    QString shortcut;
    std::function<void()> run;
};

using QuickSource = std::function<QList<QuickItem>(const QString &text)>;

class QuickPicker : public QWidget {
    Q_OBJECT

public:
    explicit QuickPicker(QWidget *parent);

    // Shows the picker over the top of `anchor` with `text` in the field,
    // waits until it closes and then runs the chosen row, if any.
    void exec(QWidget *anchor, const QString &text, const QString &placeholder,
              const QuickSource &source);

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;
    void hideEvent(QHideEvent *event) override;

private:
    void refresh();

    QLineEdit *m_filter;
    QListWidget *m_list;
    QuickSource m_source;
    QList<QuickItem> m_items;
    int m_chosen = -1;
    bool m_open = false;
};

}  // namespace ferny
