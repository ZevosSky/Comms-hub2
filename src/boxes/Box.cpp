/**
 * @file Box.cpp
 * @brief See Box.h.
 */
#include "boxes/Box.h"

#include <QAccessible>
#include <QBoxLayout>
#include <QCheckBox>
#include <QClipboard>
#include <QFontInfo>
#include <QGuiApplication>
#include <QKeyEvent>
#include <QLineEdit>
#include <QPushButton>
#include <QScreen>
#include <QScrollArea>
#include <QScrollBar>

#include <algorithm>

namespace hub
{

/** A text as high as it is, up to a limit. Beyond that it scrolls. */
class Box::Paragraph : public QScrollArea
{
public:
    Paragraph(PlainText* text, int limit, QWidget* parent) : QScrollArea(parent), m_text(text), m_limit(limit)
    {
        setFrameShape(QFrame::NoFrame);
        setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        setFocusPolicy(Qt::NoFocus);                        // Page Up and Page Down work anywhere in the box.
        setWidgetResizable(true);
        setWidget(text);
        text->setAutoFillBackground(false);                 // setWidget() turns it on.
        viewport()->setAutoFillBackground(false);
        setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Preferred);
    }

    bool hasHeightForWidth() const override { return true; }
    int heightForWidth(int width) const override { return std::min(m_limit, m_text->heightForWidth(width)); }
    QSize sizeHint() const override { return m_text->sizeHint(); }
    QSize minimumSizeHint() const override { return sizeHint(); }

private:
    PlainText* m_text;
    int m_limit;
};

Box::Box(const QString& title, const QString& text, const QString& detail, const QStringList& buttons, QWidget* parent, int width)
    : Sheet(parent),
      m_text(new PlainText(text, QPalette::WindowText, this)),
      m_detail(new PlainText(detail, QPalette::PlaceholderText, this))
{
    setWindowTitle(title);
    setAccessibleName(text);
    setAccessibleDescription(detail);
    m_text->setObjectName(QStringLiteral("boxText"));
    m_detail->setObjectName(QStringLiteral("boxDetail"));
    m_paragraph = new Paragraph(m_detail, std::min(em(24), screen()->availableGeometry().height() / 2), this);

    auto* outer = new QVBoxLayout(this);
    outer->setContentsMargins(24 - Reach, 20, 24 - Reach, 20);
    outer->setSpacing(0);
    outer->setSizeConstraint(QLayout::SetFixedSize);
    outer->addStrut(em(width) + 2 * Reach);
    m_head = new QHBoxLayout;
    m_head->setContentsMargins(Reach, 0, Reach, 0);
    m_head->setSpacing(0);
    m_head->addWidget(m_text, 1);
    outer->addLayout(m_head);
    m_second = new QVBoxLayout;
    m_second->addWidget(m_paragraph);
    outer->addLayout(m_second);
    m_body = new QVBoxLayout;
    m_body->setSpacing(0);
    outer->addLayout(m_body);
    outer->addSpacing(22);
    auto* foot = new QHBoxLayout;
    foot->setContentsMargins(Reach, 0, Reach, 0);
    foot->setSpacing(8);
    foot->addStretch(1);
    for (const QString& label : buttons)
    {
        auto* button = new QPushButton(QString(label).replace(u'&', QStringLiteral("&&")), this);
        connect(button, &QPushButton::clicked, this, [this, answer = int(m_buttons.size())] { done(answer); });
        m_buttons.append(button);
        foot->addWidget(button);
    }
    outer->addLayout(foot);
    setDefault(0);
    makeRoom();
}

/** For the second text, if there is one. The room around it would be there even without. */
void Box::makeRoom()
{
    const bool speaks = !m_detail->text().isEmpty();
    m_paragraph->setVisible(speaks);
    m_second->setContentsMargins(Reach, speaks ? 4 : 0, Reach, 0);
}

void Box::setTexts(const QString& text, const QString& detail)
{
    m_text->setText(text);
    m_detail->setText(detail);
    setAccessibleName(text);
    setAccessibleDescription(detail);
    makeRoom();
    m_paragraph->updateGeometry();
    if (isVisible()) { announce(); }
}

/** Screen readers read a box aloud when it comes up, and again when it says something else. */
void Box::announce()
{
    QAccessibleEvent alert(this, QAccessible::Alert);
    QAccessible::updateAccessibility(&alert);
}

int Box::em(double count) const
{
    return qRound(count * QFontInfo(font()).pixelSize());
}

void Box::setDefault(int index)
{
    m_buttons.at(index)->setDefault(true);
    // A field that already has the focus keeps it.
    if (!focusWidget() || m_buttons.contains(focusWidget())) { m_buttons.at(index)->setFocus(Qt::OtherFocusReason); }
}

QPushButton* Box::defaultButton() const
{
    const auto found = std::ranges::find_if(m_buttons, &QPushButton::isDefault);
    return found == m_buttons.cend() ? nullptr : *found;
}

void Box::setWarning()
{
    auto* mark = new QLabel(QStringLiteral("!"), this);
    mark->setObjectName(QStringLiteral("boxMark"));
    mark->setTextFormat(Qt::PlainText);
    mark->setTextInteractionFlags(Qt::NoTextInteraction);
    mark->setAlignment(Qt::AlignCenter);
    mark->setAccessibleName(QStringLiteral("Warning"));
    m_head->insertWidget(0, mark, 0, Qt::AlignTop);
    m_head->insertSpacing(1, 10);
}

void Box::setCheckBox(QCheckBox* box)
{
    m_check = box;
    m_body->addSpacing(14);
    m_body->addWidget(box);
}

void Box::accept()
{
    const qsizetype index = m_buttons.indexOf(defaultButton());
    done(std::max(0, int(index)));
}

void Box::showEvent(QShowEvent* event)
{
    Sheet::showEvent(event);
    if (!event->spontaneous()) { announce(); }
}

void Box::keyPressEvent(QKeyEvent* event)
{
    QScrollBar* bar = m_paragraph->verticalScrollBar();
    if (event->matches(QKeySequence::Copy)) { QGuiApplication::clipboard()->setText(text() + QStringLiteral("\n\n") + detail()); }
    else if (event->key() == Qt::Key_PageUp || event->key() == Qt::Key_PageDown)
    {
        bar->triggerAction(event->key() == Qt::Key_PageUp ? QAbstractSlider::SliderPageStepSub : QAbstractSlider::SliderPageStepAdd);
    }
    else { Sheet::keyPressEvent(event); }
}

TextBox::TextBox(const QString& title, const QString& text, const QString& detail, const QString& value, const QStringList& buttons, QWidget* parent)
    : Box(title, text, detail, buttons, parent), m_field(new QLineEdit(value, this))
{
    m_field->setAccessibleName(detail.isEmpty() ? text : detail);
    auto* row = new QHBoxLayout;
    row->setContentsMargins(Reach - Ring, 12, Reach - Ring, 0);
    row->addWidget(m_field);
    body().addLayout(row);
    setTabOrder(m_field, this->buttons().constFirst());
    m_field->setFocus(Qt::OtherFocusReason);
    m_field->selectAll();
}

QString TextBox::value() const
{
    return m_field->text();
}

} // namespace hub
