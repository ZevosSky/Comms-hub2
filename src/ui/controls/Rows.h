/**
 * @file Rows.h
 * @brief Rows with a control at the right edge, for the panel and for dialogs: switch, choice, stepper.
 *
 * They know nothing of the panel's items; panel/PanelRows.h ties the two together. Each has a height that follows from its
 * width, so whoever places them asks heightForWidth(). `padding` on both sides is where the ground of a pointed row ends.
 */
#pragma once

#include "ui/Motion.h"
#include "ui/controls/Button.h"

#include <QCheckBox>
#include <QRadioButton>

namespace hub
{

/** A text and an on/off switch; the whole row turns it. A check box underneath, so screen readers announce it as one. */
class SwitchRow : public QCheckBox
{
    Q_OBJECT

public:
    /** `follows`: a click does not turn it, only says clicked(). It turns when setOn() says so: a refused change stays put. */
    SwitchRow(const QString& text, bool follows, QWidget* parent);
    void setLabel(const QString& text, const QString& toolTip);
    void setOn(bool on);                                ///< With movement once the row has been seen.

    bool hasHeightForWidth() const override { return true; }
    int heightForWidth(int width) const override;
    QSize sizeHint() const override;
    QSize minimumSizeHint() const override { return { 0, sizeHint().height() }; }

protected:
    void paintEvent(QPaintEvent* event) override;
    bool hitButton(const QPoint& position) const override { return rect().contains(position); }
    void nextCheckState() override;

private:
    QString m_label;
    bool m_follows;
    Tween* m_knob;                                      // A child.
    Warmth m_warmth { this };
};

/** One of the values a choice can have. */
class OptionButton : public QRadioButton
{
    Q_OBJECT

public:
    OptionButton(const QString& text, QWidget* parent);
    QSize sizeHint() const override;

protected:
    void paintEvent(QPaintEvent* event) override;
    bool hitButton(const QPoint& position) const override { return rect().contains(position); }
    void nextCheckState() override {}                   // The choice decides, not the click.
    /** When the list scrolls into sight, an option can come to lie below the pointer that opened it. */
    void mouseDoubleClickEvent(QMouseEvent* event) override;

private:
    QString m_label;
    Warmth m_warmth { this };
};

/** A text and its present value; a press opens the list of values below it, in place. */
class ChoiceRow : public QWidget
{
    Q_OBJECT

public:
    ChoiceRow(const QString& text, QWidget* parent);
    /** `meaning` is what the chosen one means. It is not shown, only said after the value. */
    void setOptions(const QStringList& options, int chosen, const QString& meaning = {});
    void setAvailable(bool available);
    void setOpen(bool open);
    bool isOpen() const { return m_open; }

    bool hasHeightForWidth() const override { return true; }
    int heightForWidth(int width) const override;
    QSize sizeHint() const override;

signals:
    void chosen(int option);
    void openChanged(bool open);
    void heightChanged();                               ///< While the list opens or closes.

protected:
    void resizeEvent(QResizeEvent* event) override;
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    class Head;
    void place();
    int listHeight() const;

    Head* m_head;                                       // Children, owned by Qt's parent link.
    QWidget* m_list;                                    ///< Clips the options while it opens.
    QVector<OptionButton*> m_options;
    Tween* m_spread;
    int m_chosen = -1;
    bool m_open = false;
};

/** A text, its value and two buttons that change it, repeating while held. The value is a button when it can be set back. */
class StepperRow : public QWidget
{
    Q_OBJECT

public:
    /** `vertical`: up and down instead of minus and plus. */
    StepperRow(const QString& text, bool vertical, QWidget* parent);
    void setValue(const QString& value, const QString& toolTip);
    void setSteps(const QString& lessName, const QString& lessTip, bool canLess, const QString& moreName, const QString& moreTip, bool canMore);
    void setReset(const QString& name, bool canReset);  ///< An empty name: the value is no button.
    void setColumn(int width);                          ///< Of the two step buttons, so that the values of several rows line up.
    int neededColumn() const;
    int leastWidth(const QString& value) const;         ///< Of a row without a text, while a press sets this value back.

    bool hasHeightForWidth() const override { return true; }
    int heightForWidth(int width) const override;
    QSize sizeHint() const override;

signals:
    void stepped(int direction);
    void resetRequested();

protected:
    void resizeEvent(QResizeEvent* event) override;
    void paintEvent(QPaintEvent* event) override;

private:
    class Step;
    class Value;
    void place();
    int labelWidth(int width) const;

    QString m_label;
    Value* m_value;                                     // Children, owned by Qt's parent link.
    Step* m_less;
    Step* m_more;
    int m_column = 0;
    bool m_isAsked = false;                             ///< Somebody has pressed, and the value has not changed yet.
};

namespace rows
{
inline constexpr int Padding = 8;                       ///< Left and right of a row's content.
int gap();                                              ///< Between a text and what follows it.
int height();                                           ///< Of a row with one line.
/** Height of a text of the body size in this width, by whole lines of the theme, at least one row high. */
int textHeight(const QString& text, int width);
void paintLabel(QPainter& painter, const QRect& row, int width, const QString& text, const QColor& colour, bool strong = false);
void paintHover(QPainter& painter, const QRect& rect, const ControlState& state);
}

} // namespace hub
