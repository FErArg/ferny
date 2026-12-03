// Preferences and keyboard-shortcut dialogs. Both are built from data the
// core provides (setting descriptors, command registry); nothing about
// individual settings or commands is hard-coded here.
#pragma once

#include <QDialog>
#include <QHash>
#include <QList>
#include <QString>
#include <QStringList>

#include "ferny_bridge/src/core_object.cxxqt.h"

class QAbstractButton;
class QScrollArea;
class QStackedWidget;
class QTableWidget;
class QWidget;

namespace ferny {

class PreferencesDialog : public QDialog {
    Q_OBJECT

public:
    // `configDir` holds the user's colour schemes and theme overrides
    // (empty: Duplicate and Import are off, no overrides shown).
    explicit PreferencesDialog(FernyCore &core, QWidget *parent = nullptr,
                               const QString &configDir = QString());

    // Writes every edited value into the core (validated there). Returns
    // the keys the core rejected. Edits are also written one by one as
    // they happen (settingChanged).
    QStringList apply();

    // Test support (H5.2): the setting keys with an editor, and the
    // category titles in display order.
    QStringList editedKeys() const;
    QStringList pageTitles() const;
    // Shows the dialog at its default size and reports whether every page
    // fits without scroll bars.
    bool pagesFit();

signals:
    // The General category links to the shortcuts editor; the window owns
    // its save/cancel behaviour.
    void editShortcutsRequested();
    // A setting was written to the core (changes apply immediately); the
    // window saves and applies the settings.
    void settingChanged(const QString &key);
    // A rejected value (the editor shows the old one again on reopen).
    void settingRejected(const QString &key);
    // Duplicate wrote a scheme file the user wants to edit.
    void openFileRequested(const QString &path);

private:
    void commit(const QString &key);
    QString valueOf(QWidget *editor) const;
    void refreshThemeWidgets();

    FernyCore &m_core;
    QString m_configDir;
    QHash<QString, QWidget *> m_editors;
    QStringList m_pageTitles;
    QStackedWidget *m_stack = nullptr;
    QList<QScrollArea *> m_pages;
    QList<QAbstractButton *> m_themeButtons;   // ui.theme cards
    QList<QAbstractButton *> m_accentButtons;  // ui.accent swatches
};

class ShortcutsDialog : public QDialog {
    Q_OBJECT

public:
    explicit ShortcutsDialog(FernyCore &core, QWidget *parent = nullptr);

private:
    void editRow(int row);
    void refreshRow(int row);

    FernyCore &m_core;
    QTableWidget *m_table;
    QStringList m_ids;
};

}  // namespace ferny
