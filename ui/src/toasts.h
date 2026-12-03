// Toasts (v0.6.54): short notices stacked at the bottom right of the
// editor area. Only errors and the results of actions the user started
// become toasts (MainWindow::showMessage decides); every toast is also in
// the Message Window and announced to screen readers. Errors stay until
// dismissed, others hide after 4 s; at most three are shown. Plugins never
// raise toasts.
#pragma once

#include <QWidget>

namespace ferny {

class ToastStack : public QWidget {
    Q_OBJECT

public:
    // Floats over `host` (the editor area) and follows its size.
    explicit ToastStack(QWidget *host);

    void push(const QString &text, bool error);
    int count() const;

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    void place();

    QWidget *m_host;
};

}  // namespace ferny
