/**
 * @file Box.h
 * @brief One question or message: a heading, what belongs to it, and the answers. For every box that is not a form.
 *
 * What the solid button says is what Enter does, and Escape always gives the safe answer. All texts are plain by their
 * type. However long a text is, the buttons stay on the screen.
 */
#pragma once

#include "boxes/PlainText.h"
#include "boxes/Sheet.h"

#include <QList>
#include <QStringList>

class QBoxLayout;
class QCheckBox;
class QLineEdit;
class QPushButton;

namespace hub
{

class Box : public Sheet
{
    Q_OBJECT

public:
    /**
     * `buttons` from left to right. The answer is an index into this list; exec(), finished() and result() give it. The
     * first is always the safe one: Escape and closing the window give it, and it has Enter until told otherwise. What was
     * asked for is the last. `width` counts letters of the size of an "m".
     */
    Box(const QString& title, const QString& text, const QString& detail, const QStringList& buttons, QWidget* parent, int width = 28);

    void setDefault(int index);                             ///< Which one Enter gives.
    void setWarning();                                      ///< A mark before the heading.
    void setCheckBox(QCheckBox* box);                       ///< Takes ownership.

    QString text() const { return m_text->text(); }
    QString detail() const { return m_detail->text(); }
    const QList<QPushButton*>& buttons() const { return m_buttons; }
    QPushButton* defaultButton() const;
    QCheckBox* checkBox() const { return m_check; }

    void accept() override;                                 ///< The answer of the solid button.
    void reject() override { done(0); }

protected:
    /** For a box that goes on to a next question. */
    void setTexts(const QString& text, const QString& detail);
    /** Between the texts and the buttons. Reaches further out than they do on both sides, for rows with a ground of their own. */
    QBoxLayout& body() { return *m_body; }
    static constexpr int Reach = 8;
    static constexpr int Ring = 2;                          ///< The focus ring of a field lies this far outside its ground.
    void showEvent(QShowEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;
    int em(double count) const;                             ///< So many letters of the size of an "m", in pixels.

private:
    class Paragraph;
    void announce();
    void makeRoom();

    PlainText* m_text;                                      // Children, owned by Qt's parent link.
    PlainText* m_detail;
    Paragraph* m_paragraph;
    QBoxLayout* m_second;                                   ///< Keeps the detail away from the text.
    QBoxLayout* m_head;
    QBoxLayout* m_body;
    QList<QPushButton*> m_buttons;
    QCheckBox* m_check = nullptr;
};

/** The same with a line to type in. The field has the focus. */
class TextBox : public Box
{
    Q_OBJECT

public:
    TextBox(const QString& title, const QString& text, const QString& detail, const QString& value, const QStringList& buttons, QWidget* parent);
    QString value() const;

private:
    QLineEdit* m_field;                                     // A child.
};

} // namespace hub
