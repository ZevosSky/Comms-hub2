/**
 * @file WordChoice.h
 * @brief A choice with all its values in sight: words beside each other, the one that holds in strong ink.
 *
 * The other form of ChoiceRow, for themes with room for it. A radio group: Tab reaches the chosen word, the arrows choose.
 * In a theme that has drops the word that holds stands on one, and the drop glides to the next.
 */
#pragma once

#include "ui/controls/Button.h"

#include <QRadioButton>

namespace hub
{

class Drop;

class WordChoice : public QWidget
{
    Q_OBJECT

public:
    WordChoice(const QString& text, QWidget* parent);
    /** `names` are the whole words for screen readers. `unit` stands once behind all of them. */
    void setWords(const QStringList& words, const QStringList& names, const QString& unit);
    /** `meaning` is what this option means. It is not shown, only said after the label. */
    void setChosen(int option, const QString& meaning = {});
    void setAvailable(bool available);

    bool hasHeightForWidth() const override { return true; }
    int heightForWidth(int width) const override { return place(width, false); }
    QSize sizeHint() const override;

signals:
    void chosen(int option);

protected:
    void resizeEvent(QResizeEvent* event) override;
    void paintEvent(QPaintEvent* event) override;

private:
    class Word;
    /** Beside the label if all of them fit, else below it from its left edge, in as many lines as needed. */
    int place(int width, bool apply) const;
    QRectF dropOf(int option) const;                    ///< The drop below this word.
    void step(int option);                              ///< With the keyboard: goes there and chooses it.

    QString m_label;
    QString m_unit;
    QVector<Word*> m_words;                             // Children, owned by Qt's parent link.
    Drop* m_drop = nullptr;                             ///< Only in a theme that has drops.
    int m_chosen = -1;
    bool m_available = true;
    mutable QPointF m_unitPlace;                        ///< Set by place().
};

} // namespace hub
