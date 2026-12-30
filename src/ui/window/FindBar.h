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

/** What a theme may set, in pixels. As it stands here it is the default's. */
struct FindBarLook
{
    int field = 0;                                          ///< Height of the field. 0: as every field.
    bool ringInside = false;                                ///< The field begins at the very edge.
    QMargins margins { 6, 0, 8, 0 };                        ///< From the grounds of the field and the signs.
    int count = 112;                                        ///< Least width of "3 of 12", with its margins.
    QMargins countMargins { 12, 0, 12, 0 };
    QSize sign { 32, 32 };
    int beforeSigns = 2;
    int signGap = 2;
    int beforeClose = 10;
};

class FindBar : public FindBarView
{
    Q_OBJECT

public:
    FindBar(const FindBarLook& look, QWidget* parent);
    void setAppName(const QString& name) override;
    void setResult(int active, int total) override;
    QString text() const override { return m_input->text(); }
    void setText(const QString& text) override;
    void focusText() override;
    bool hasFocusInside() const override;

protected:
    void paintEvent(QPaintEvent* event) override;
    bool event(QEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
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
    bool m_isGiven = false;                                 ///< The program itself puts the word there.
};

} // namespace hub
