#pragma once

#include <QAbstractItemView>
#include <QApplication>
#include <QComboBox>
#include <QLabel>
#include <QLineEdit>
#include <QSignalBlocker>
#include <QTableWidget>
#include <QVariant>
#include <QWidget>

namespace zlaf::qt {

inline QStringList combo_item_texts(const QComboBox *combo) {
    QStringList texts;
    if (!combo) return texts;
    texts.reserve(combo->count());
    for (int i = 0; i < combo->count(); ++i) {
        texts.append(combo->itemText(i));
    }
    return texts;
}

inline void setStyleSheetIfChanged(QWidget *widget, const QString &sheet) {
    if (!widget || widget->styleSheet() == sheet) return;
    widget->setStyleSheet(sheet);
}

inline void setStyleSheetIfChanged(QApplication *app, const QString &sheet) {
    if (!app || app->styleSheet() == sheet) return;
    app->setStyleSheet(sheet);
}

inline bool setDynamicPropertyIfChanged(QWidget *widget, const char *name, const QVariant &value) {
    if (!widget || !name) return false;
    if (widget->property(name) == value) return false;
    widget->setProperty(name, value);
    if (widget->style()) {
        widget->style()->unpolish(widget);
        widget->style()->polish(widget);
    }
    widget->update();
    return true;
}

/** @return true if items are in sync (unchanged or updated); false if deferred while popup/focused. */
inline bool syncComboItemsIfChanged(QComboBox *combo, const QStringList &items, const QVariantList &data = {},
                                    bool defer_if_interacting = true) {
    if (!combo) return true;
    if (combo_item_texts(combo) == items) return true;
    const bool popup_open = combo->view() &&
                            (combo->view()->isVisible() ||
                             (combo->view()->window() && combo->view()->window() != combo->window() &&
                              combo->view()->window()->isVisible()));
    if (defer_if_interacting && (combo->hasFocus() || popup_open)) {
        return false;
    }

    const QVariant prev_data = combo->currentData();
    const QString prev_text = combo->currentText();
    QSignalBlocker blocker(combo);
    combo->clear();
    if (data.size() == items.size()) {
        for (int i = 0; i < items.size(); ++i) {
            combo->addItem(items.at(i), data.at(i));
        }
    } else {
        combo->addItems(items);
    }
    int idx = combo->findText(prev_text);
    if (idx < 0 && prev_data.isValid()) {
        idx = combo->findData(prev_data);
    }
    if (idx >= 0) {
        combo->setCurrentIndex(idx);
    }
    return true;
}

inline void setEnabledIfChanged(QWidget *widget, bool enabled) {
    if (!widget || widget->isEnabled() == enabled) return;
    widget->setEnabled(enabled);
}

inline bool setTextIfCleanAndUnfocused(QLineEdit *edit, const QString &new_value, bool *user_dirty = nullptr) {
    if (!edit) return false;
    if (edit->hasFocus()) return false;
    if (user_dirty && *user_dirty) return false;
    if (edit->text() == new_value) return true;
    edit->setText(new_value);
    return true;
}

inline void setLabelTextIfChanged(QLabel *label, const QString &text) {
    if (!label || label->text() == text) return;
    label->setText(text);
}

/** Access protected QAbstractItemView editing state without subclassing every table. */
class TableStateAccess : public QTableWidget {
public:
    using QTableWidget::state;
    using QTableWidget::State;
    using QTableWidget::EditingState;
};

inline bool table_is_editing(const QTableWidget *table) {
    if (!table) return false;
    constexpr auto state_fn = &TableStateAccess::state;
    return (table->*state_fn)() == TableStateAccess::EditingState;
}

} // namespace zlaf::qt