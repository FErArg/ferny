// Find/replace bar shown under the editor tabs. It only collects the query;
// MainWindow runs the search through the core (linear-time regex engine).
#pragma once

#include <QPoint>
#include <QString>
#include <QStringList>
#include <QWidget>

class QFrame;
class QLabel;
class QLineEdit;
class QToolButton;

namespace ferny {

class FindBar : public QWidget {
    Q_OBJECT

public:
    explicit FindBar(QWidget *parent = nullptr);

    // Shows the bar (with the replace row if `replace`), seeding the
    // pattern with `seed` when not empty, and focuses the pattern field.
    void open(bool replace, const QString &seed);

    QString pattern() const;
    QString replacement() const;
    // Core search flags: 1 regex, 2 match case, 4 whole word.
    quint32 flags() const;

    void setPattern(const QString &pattern);
    void setReplacement(const QString &replacement);
    void setFlags(quint32 flags);
    // Short feedback next to the fields ("Not found", "Invalid pattern").
    void setMessage(const QString &message);
    // Match counter ("3 of 17", "No results"); `error` shows it in red.
    void setCounter(const QString &text, bool error);
    // Shortcuts of the matching commands (native text), shown in tooltips so
    // they follow the user's keybindings.
    void setShortcutHints(const QStringList &findNext, const QStringList &findPrevious,
                          const QStringList &replace);
    // Floating over the editor (framed, no top line) or docked at the bottom.
    void setFloating(bool floating);
    bool isFloating() const { return m_floating; }

Q_SIGNALS:
    void findNext();
    void findPrevious();
    void replaceOne();
    void replaceAll();
    void closed();
    // The pattern or an option changed (drives live search).
    void queryChanged();
    // The user asked to float the bar over the editor or dock it.
    void floatingRequested(bool floating);
    // Floating only, from the grip: a mouse drag started, a drag ended at
    // `globalPos` outside the grip, or the grip was activated (click or
    // keyboard) to choose a corner.
    void cornerDragStarted();
    void cornerDragFinished(const QPoint &globalPos);
    void cornerPickRequested();

protected:
    void keyPressEvent(QKeyEvent *event) override;
    void paintEvent(QPaintEvent *event) override;
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    void setReplaceVisible(bool visible);
    void updateToggle();

    QLineEdit *m_pattern;
    QLineEdit *m_replacement;
    QWidget *m_replaceButtons;
    QToolButton *m_toggle;
    QToolButton *m_matchCase;
    QToolButton *m_wholeWord;
    QToolButton *m_regex;
    QToolButton *m_previous;
    QToolButton *m_next;
    QToolButton *m_float;
    QToolButton *m_grip;
    QFrame *m_line;
    bool m_floating = false;
    QLabel *m_counter;
    QLabel *m_message;
    QStringList m_replaceKeys;
};

}  // namespace ferny
