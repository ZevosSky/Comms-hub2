/**
 * @file FindBar.h
 * @brief The default bar for searching in the page.
 */
#pragma once

#include "ui/Views.h"
#include "ui/controls/Button.h"
#include "ui/controls/Input.h"
#include "ui/controls/Text.h"

#include <QTimer>

namespace hub
{

class FindBar : public FindBarView
{
    Q_OBJECT

public:
    explicit FindBar(QWidget* parent);
    void setAppName(const QString& name) override;
    void setResult(int active, int total) override;
    QString text() const override { return m_input->text(); }
    void setText(const QString& text) override;
    void focusText() override;
    bool hasFocusInside() const override;

protected:
    void paintEvent(QPaintEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    void search(bool forward);

    QTimer m_delay { this };                                ///< Runs only between a key press and the search it starts.
    Input* m_input;                                         // Children, owned by Qt's parent link.
    Label* m_count;
    SignButton* m_previous;
    SignButton* m_next;
    QList<SignButton*> m_signs;                             ///< All of them.
};

} // namespace hub
