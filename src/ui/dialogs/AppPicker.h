/**
 * @file AppPicker.h
 * @brief The default picture of the first step of adding an app: a field, and below it names in two columns.
 *
 * No frames, no ground behind the icons and no lines. The words order the list, the icons help to find one again.
 */
#pragma once

#include "ui/Views.h"
#include "ui/controls/Input.h"
#include "ui/controls/Scroll.h"
#include "ui/controls/Text.h"

namespace hub
{

class SignButton;

/** What a theme may set, in pixels. As it stands here it is the default's. The first three are as in AppFormLook. */
struct AppPickerLook
{
    int width = 520;
    QMargins margins { 16, 16, 16, 20 };
    int title = 4;
    Text name = Text::Body;                                 ///< Of an app.
    int row = 34;
};

class AppPickerSheet : public AppPickerView
{
    Q_OBJECT

public:
    AppPickerSheet(const AppPickerLook& look, QWidget* parent);
    ~AppPickerSheet() override;
    void render(const AppPicker& picker) override;
    AppPicker picker() const override;

protected:
    bool eventFilter(QObject* watched, QEvent* event) override; ///< Of the field: Enter picks, Down goes to the rows. Of "Close", too.
    void resizeEvent(QResizeEvent* event) override;

private:
    class Entry;
    struct Places;

    Places placesOf(const QVector<picker::Group>& groups, int columns) const;
    int columnsFor(const QVector<picker::Group>& groups) const;
    void place();
    void fitRoom();
    void placeVeils();
    void mark();                                            ///< The row that Enter means, and the one where Tab stops.
    int focused() const;
    void focusEntry(int index);
    bool handleKey(const Entry* entry, QKeyEvent* event);
    bool typeOn(QKeyEvent* event);                          ///< Whoever types is searching, wherever the keyboard is.

    const AppPickerLook m_look;
    AppPicker m_picker;                                     ///< As rendered last; the field holds what is newer.
    bool m_rendering = false;                               ///< Our own changes are not the user's.
    bool m_rendered = false;
    bool m_leftByTab = false;                               ///< The field: what is typed next begins a new search.
    Input* m_field;                                         // Children, owned by Qt's parent link.
    QWidget* m_list;
    QuietScroll* m_scroll;
    Veil* m_above;
    Veil* m_below;
    QVector<Entry*> m_entries;                              ///< Of m_list. Kept while somebody types; those too many are hidden.
    QVector<std::pair<Label*, Label*>> m_headings;          ///< Of m_list, too: title and aside.
    Label* m_answer;
    Label* m_hint;
    SignButton* m_close;
};

} // namespace hub
