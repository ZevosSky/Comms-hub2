/**
 * @file PickerModel.h
 * @brief What the sheet behind "+" offers: the ready-made apps, other programs, the hidden apps, and any address one types. No widgets.
 *
 * The program owns this, and it is the same in every theme: which apps, in which order, what a word finds, and what the
 * form is filled with afterwards. A view draws the texts and says which row was pressed.
 *
 * One may type a mail address to find its provider. It is used for nothing else, and none of what is made here repeats it.
 */
#pragma once

#include "ui/HubUi.h"

#include <QVector>

namespace hub::picker
{

/** One thing to pick. */
struct Row
{
    enum class Kind
    {
        Offer,                  ///< A ready-made app: goes on to the form.
        Program,                ///< A program of its own: into the rail at once. There is nothing to fill in.
        Hidden,                 ///< An app that is there already: shown again and opened.
        Address,                ///< Any other address: goes on to the form.
        Named,                  ///< Words nobody knows. Taken as a name: goes on to the form, where the address is typed.
    };

    Kind kind = Kind::Offer;
    QString name;
    QString note {};            ///< Small, behind the name: "one more", "hidden", and "added" of a program.
    QString spoken {};          ///< The whole row for a screen reader.
    QString app {};             ///< The id of the hidden one, or of the program.
    QUrl address {};            ///< Of the others: what the form begins with. Empty for words.
    Service picture {};         ///< Only for its icon.
    bool operator==(const Row&) const = default;
};

struct Group
{
    QString title;
    QString aside {};           ///< Small, beside the title.
    QVector<Row> rows {};
    bool operator==(const Group&) const = default;
};

struct Content
{
    QVector<Group> groups;      ///< What stands there before one types. Always filled: the sheet stays as high as they are.
    bool searching = false;
    QVector<Row> found;         ///< While searching, in place of the groups. The best match first.
    QString answer {};          ///< While searching, in place of rows: why there are none.
    QString hint {};            ///< The last line.
    QString description {};     ///< Of the field, for a screen reader: what stands below it now.
    QString heard {};           ///< The same while searching, said when it changes: what Enter takes, and how many there are.

    QVector<const Row*> rows() const; ///< Those one can press now, in their order.
    bool operator==(const Content&) const = default;
};

Content content(const HubSnapshot& snapshot, const QString& typed);

/** What the form begins with when a row was picked. */
struct Start
{
    ServiceDraft draft;
    QString nameHint {};        ///< Set when the name was taken and this one has a number.
};
Start start(const Row& row, const HubSnapshot& snapshot);

} // namespace hub::picker
