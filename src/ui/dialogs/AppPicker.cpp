/**
 * @file AppPicker.cpp
 * @brief See AppPicker.h.
 */
#include "ui/dialogs/AppPicker.h"

#include "ui/controls/Button.h"
#include "ui/controls/Rows.h"
#include "ui/controls/TextBlock.h"
#include "ui/dialogs/SheetHead.h"

#include <QApplication>
#include <QKeyEvent>
#include <QPainter>

#include <algorithm>

namespace hub
{

namespace
{

constexpr int TypedMaximum = 2048;
constexpr int Bar = 8;                                      // The scroll bar's. It lies in the right margin.
constexpr int BelowField = 20;                              // From the field's ground to the list.
constexpr int AboveHint = 14;
constexpr int Icon = 24;
constexpr int IconGap = 12;
constexpr int NoteGap = 8;
constexpr int EnterGap = 16;
constexpr int Heading = 24;
constexpr int GroupGap = 18;
constexpr double HoverWhileSearching = 0.5;                 // The pointer that happens to lie there looks less chosen than what Enter takes.

/** The most of a list that ends in the middle of a row: that says it goes on. */
int halfRowWithin(const QVector<QRect>& rows, int most)
{
    int end = 0;
    for (const QRect& row : rows) { if (const int middle = row.top() + row.height() / 2; middle <= most) { end = std::max(end, middle); } }
    return end;
}

QString enterWord() { return QStringLiteral("Enter"); }

} // namespace

/** Where everything lies in the list. */
struct AppPickerSheet::Places
{
    QVector<QRect> rows;                                    ///< With the ground, which stands out around icon and name.
    QVector<int> headings;
    int height = 0;
};

/** One app: its icon, its name and what one should know about it. */
class AppPickerSheet::Entry : public ShellButton
{
public:
    Entry(AppPickerSheet& sheet, QWidget* parent) : ShellButton(parent), m_sheet(sheet)
    {
        setFocusPolicy(Qt::NoFocus);
        setCursor(Qt::PointingHandCursor);
        setOnce(true);                                      // The sheet has another face after the first click.
    }

    const picker::Row& row() const { return m_row; }

    void render(const picker::Row& row)
    {
        if (m_row == row) { return; }
        m_row = row;
        nameIt();
        update();
    }

    /** Enter takes it. `fromField`: although the keyboard is in the field, so it is this row's ground that says it. */
    void setMarked(bool withWord, bool fromField)
    {
        if (m_withWord == withWord && m_fromField == fromField) { return; }
        m_withWord = withWord;
        m_fromField = fromField;
        nameIt();
        update();
    }

    static double naturalWidth(const picker::Row& row)
    {
        const Theme& theme = theme::current();
        const double note = row.note.isEmpty() ? 0 : NoteGap + textblock::width(row.note, theme.font(Text::Small));
        return 2 * rows::Padding + theme.measure(Icon) + IconGap + textblock::width(row.name, theme.font(Text::Body)) + note;
    }

protected:
    void paintEvent(QPaintEvent*) override
    {
        const Theme& theme = theme::current();
        QPainter painter(this);
        ControlState state = controlState();
        if (m_fromField)
        {
            theme::fillRounded(painter, rect(), theme.measures().rowRadius, theme.colours().picked);
            state.warmth = 0;
        }
        else if (m_sheet.m_picker.content.searching) { state.warmth *= HoverWhileSearching; }
        rows::paintHover(painter, rect(), state);

        const int side = theme.measure(Icon);
        paintServiceIcon(painter, QRectF(rows::Padding, (height() - side) / 2, side, side), m_row.picture, theme.iconLook(false));

        const int line = theme.line(Text::Body);
        const int top = (height() - line) / 2;
        const QFont small = theme.font(Text::Small);
        const int smallLine = theme.line(Text::Small);
        const int smallTop = top + textblock::baseline(theme.font(Text::Body), line) - textblock::baseline(small, smallLine); // All on one baseline.
        const double left = rows::Padding + side + IconGap;
        const double room = nameRoom();
        const double width = std::min(textblock::width(m_row.name, theme.font(Text::Body)), room);
        painter.setPen(theme.colours().ink);
        textblock::paint(painter, QRectF(left, top, width, line), m_row.name, theme.font(Text::Body), line, Qt::AlignLeft, 1);
        painter.setPen(theme.colours().quiet);
        if (!m_row.note.isEmpty()) { textblock::paint(painter, QRectF(left + width + NoteGap, smallTop, noteWidth(), smallLine), m_row.note, small, smallLine); }
        if (m_withWord) { textblock::paint(painter, QRectF(left, smallTop, this->width() - rows::Padding - left, smallLine), enterWord(), small, smallLine, Qt::AlignRight); }
    }

    void resizeEvent(QResizeEvent* event) override
    {
        ShellButton::resizeEvent(event);
        nameIt();
    }

    void keyPressEvent(QKeyEvent* event) override
    {
        if (!m_sheet.handleKey(this, event)) { ShellButton::keyPressEvent(event); }
    }

    void focusInEvent(QFocusEvent* event) override
    {
        ShellButton::focusInEvent(event);
        m_sheet.mark();
        m_sheet.m_scroll->reveal(geometry(), theme::current().measure(m_sheet.m_look.row) / 2);
    }

    void focusOutEvent(QFocusEvent* event) override
    {
        ShellButton::focusOutEvent(event);
        m_sheet.mark();
    }

private:
    double noteWidth() const { return m_row.note.isEmpty() ? 0 : textblock::width(m_row.note, theme::current().font(Text::Small)); }
    double nameRoom() const
    {
        const Theme& theme = theme::current();
        const double note = m_row.note.isEmpty() ? 0 : NoteGap + noteWidth();
        const double word = m_withWord ? EnterGap + textblock::width(enterWord(), theme.font(Text::Small)) : 0;
        return std::max(0.0, width() - 2 * rows::Padding - theme.measure(Icon) - IconGap - note - word);
    }
    void nameIt()
    {
        const bool cut = textblock::width(m_row.name, theme::current().font(Text::Body)) > nameRoom();
        setTexts(m_row.spoken, cut ? m_row.name : QString());
    }

    AppPickerSheet& m_sheet;                                ///< An ancestor, so it outlives this.
    picker::Row m_row;
    bool m_withWord = false;
    bool m_fromField = false;
};

AppPickerSheet::AppPickerSheet(const AppPickerLook& look, QWidget* parent) : AppPickerView(parent), m_look(look)
{
    const Theme& theme = theme::current();
    setFixedWidth(theme.measure(look.width));
    auto* outer = new QVBoxLayout(this);
    outer->setContentsMargins(look.margins - QMargins(0, 0, Bar, 0));
    outer->setSpacing(0);

    const SheetHead head(look.title, this);
    head.title->setPlain(QStringLiteral("Add an app"));
    head.row->setContentsMargins(rows::Padding, 0, Bar, SheetHead::Below - Input::Ring);
    m_close = head.close;
    outer->addLayout(head.row);

    m_field = new Input(this);
    m_field->setAccessibleName(QStringLiteral("Name or web address"));
    m_field->setPlaceholderText(QStringLiteral("Name or web address"));
    m_field->setMaxLength(TypedMaximum);
    m_field->installEventFilter(this);
    auto* field = new QHBoxLayout;
    field->setContentsMargins(rows::Padding - Input::Ring, 0, rows::Padding + Bar - Input::Ring, BelowField - Input::Ring);
    field->addWidget(m_field);
    outer->addLayout(field);

    m_list = new QWidget;
    m_answer = new Label(Text::Body, &Colours::quiet, m_list);
    m_answer->hide();
    m_scroll = new QuietScroll(m_list, true, this);
    m_scroll->setFixedHeight(0);
    outer->addWidget(m_scroll);

    m_above = new Veil(&Colours::group, true, this);
    m_below = new Veil(&Colours::group, false, this);
    connect(m_scroll->verticalScrollBar(), &QScrollBar::valueChanged, this, &AppPickerSheet::placeVeils);
    connect(m_scroll->verticalScrollBar(), &QScrollBar::rangeChanged, this, &AppPickerSheet::placeVeils);

    m_hint = new Label(Text::Small, &Colours::quiet, this);
    m_hint->setContentsMargins(rows::Padding, AboveHint, rows::Padding + Bar, 0);
    outer->addWidget(m_hint);

    QWidget::setTabOrder(m_field, m_close);
    connect(m_field, &QLineEdit::textChanged, this, [this](const QString& text) { if (!m_rendering) { emit typed(text); } });
    connect(m_close, &QPushButton::clicked, this, &AppPickerView::cancelRequested);
    m_close->installEventFilter(this);
}

/** The rows go first: one with the keyboard still tells this when it loses it. */
AppPickerSheet::~AppPickerSheet()
{
    delete m_scroll;
}

// -------------------------------------------------------------------------------------------------------------- places

AppPickerSheet::Places AppPickerSheet::placesOf(const QVector<picker::Group>& groups, int columns) const
{
    const Theme& theme = theme::current();
    const int row = theme.measure(m_look.row);
    const int column = (width() - m_look.margins.left() - m_look.margins.right()) / columns;
    Places places;
    for (const picker::Group& group : groups)
    {
        if (places.height > 0) { places.height += GroupGap; }
        if (!group.title.isEmpty())
        {
            places.headings.append(places.height);
            places.height += theme.measure(Heading);
        }
        // Read downwards, one column after the other.
        const int count = int(group.rows.size());
        const int lines = (count + columns - 1) / columns;
        for (int index = 0; index < count; ++index) { places.rows.append({ index / lines * column, places.height + index % lines * row, column, row }); }
        places.height += lines * row;
    }
    return places;
}

/** The names of what comes with the program are never cut. One that somebody else has thought of can be. */
int AppPickerSheet::columnsFor(const QVector<picker::Group>& groups) const
{
    const int half = (width() - m_look.margins.left() - m_look.margins.right()) / 2;
    using Kind = picker::Row::Kind;
    const auto fits = [&](const picker::Row& row) { return (row.kind != Kind::Offer && row.kind != Kind::Program) || Entry::naturalWidth(row) <= half; };
    return std::ranges::all_of(groups, [&](const picker::Group& group) { return std::ranges::all_of(group.rows, fits); }) ? 2 : 1;
}

void AppPickerSheet::place()
{
    const picker::Content& content = m_picker.content;
    const Theme& theme = theme::current();
    const QVector<picker::Group> found { { .title = {}, .rows = content.found } };
    const QVector<picker::Group>& groups = content.searching ? found : content.groups;
    const Places places = placesOf(groups, content.searching ? 1 : columnsFor(groups));
    for (qsizetype index = 0; index < places.rows.size(); ++index) { m_entries.at(index)->setGeometry(places.rows.at(index)); }

    const int inner = width() - m_look.margins.left() - m_look.margins.right() - 2 * rows::Padding;
    for (qsizetype index = 0; index < places.headings.size(); ++index)
    {
        const auto& [title, aside] = m_headings.at(index);
        const int line = theme.line(Text::Body);
        const int top = places.headings.at(index) + (theme.measure(Heading) - line) / 2;
        const int wide = std::min(title->sizeHint().width(), inner);
        title->setGeometry(rows::Padding, top, wide, line);
        const int from = rows::Padding + wide + NoteGap;
        aside->setGeometry(from, top + title->baseline() - aside->baseline(), std::max(0, rows::Padding + inner - from), theme.line(Text::Small));
    }

    const int row = theme.measure(m_look.row);
    const int above = (row - theme.line(Text::Body)) / 2;   // Where the name of a first row would stand.
    m_answer->setGeometry(rows::Padding, above, inner, m_answer->heightForWidth(inner));
    m_list->setMinimumHeight(content.answer.isEmpty() ? places.height : above + m_answer->height());
}

/** As high as the groups need, whatever is found, so that nothing jumps while one types. In a low window less, and the rows scroll. */
void AppPickerSheet::fitRoom()
{
    const Theme& theme = theme::current();
    const picker::Content& content = m_picker.content;
    const int other = sizeHint().height() - m_scroll->minimumHeight() - (m_hint->contentsMargins().top() - AboveHint); // All that is not the list.
    const Places groups = placesOf(content.groups, columnsFor(content.groups));
    int high = groups.height;
    if (const int most = m_picker.room - other; high > most)
    {
        const int least = theme.measure(Heading) + 2 * theme.measure(m_look.row) + theme.measure(m_look.row) / 2;
        high = std::max(least, halfRowWithin(groups.rows, most));
    }
    // What is found has its rows elsewhere. The rest of the room stays free, and the sheet as high as it was.
    const Places found = placesOf({ { .title = {}, .rows = content.found } }, 1);
    const int list = content.searching && found.height > high ? halfRowWithin(found.rows, high) : high;
    m_scroll->setFixedHeight(list);
    m_hint->setContentsMargins(rows::Padding, AboveHint + high - list, rows::Padding + Bar, 0);
    // The scroll area and the veils learn of a new height from an event. They have to know at once.
    layout()->activate();
    m_list->resize(m_scroll->viewport()->width(), std::max(m_scroll->viewport()->height(), m_list->minimumHeight()));
}

/** Where the rows go on. Beside the scroll bar, which lies in the margin. */
void AppPickerSheet::placeVeils()
{
    const QScrollBar* bar = m_scroll->verticalScrollBar();
    const QRect list(m_scroll->pos(), m_scroll->viewport()->size());
    m_above->setGeometry(list.left(), list.top(), list.width(), Veil::Height);
    m_below->setGeometry(list.left(), list.bottom() + 1 - Veil::Height, list.width(), Veil::Height);
    m_above->setVisible(bar->value() > bar->minimum());
    m_below->setVisible(bar->value() < bar->maximum());
}

void AppPickerSheet::resizeEvent(QResizeEvent* event)
{
    AppPickerView::resizeEvent(event);
    layout()->activate();
    placeVeils();
}

// ----------------------------------------------------------------------------------------------------------- rendering

void AppPickerSheet::render(const AppPicker& picker)
{
    if (m_rendered && m_picker == picker) { return; }
    m_rendering = true;
    const int before = focused();
    const picker::Row kept = before >= 0 ? m_entries.at(before)->row() : picker::Row();
    const bool other = m_picker.content.searching != picker.content.searching || m_picker.typed != picker.typed;
    m_picker = picker;
    const picker::Content& content = m_picker.content;

    const QVector<const picker::Row*> rows = content.rows();
    while (m_entries.size() < rows.size())
    {
        auto* entry = new Entry(*this, m_list);
        const int index = int(m_entries.size());
        connect(entry, &QPushButton::clicked, this, [this, index] { emit picked(index); });
        QWidget::setTabOrder(m_entries.isEmpty() ? static_cast<QWidget*>(m_field) : m_entries.back(), entry);
        QWidget::setTabOrder(entry, m_close);
        m_entries.append(entry);
    }
    for (qsizetype index = 0; index < rows.size(); ++index) { m_entries.at(index)->render(*rows.at(index)); }

    const qsizetype titles = content.searching ? 0 : content.groups.size();
    while (m_headings.size() < titles)
    {
        m_headings.emplaceBack(new Label(Text::Body, &Colours::ink, m_list, true, Label::Fit::Cut),
                               new Label(Text::Small, &Colours::quiet, m_list, false, Label::Fit::Cut));
    }
    for (qsizetype index = 0; index < titles; ++index)
    {
        m_headings.at(index).first->setPlain(content.groups.at(index).title);
        m_headings.at(index).second->setPlain(content.groups.at(index).aside);
    }
    m_answer->setPlain(content.answer);
    m_hint->setPlain(content.hint);
    m_field->setAccessibleDescription(content.answer.isEmpty() ? content.description : content.answer);
    place();
    for (qsizetype index = 0; index < m_entries.size(); ++index) { m_entries.at(index)->setVisible(index < rows.size()); }
    for (qsizetype index = 0; index < m_headings.size(); ++index)
    {
        m_headings.at(index).first->setVisible(index < titles);
        m_headings.at(index).second->setVisible(index < titles && !m_headings.at(index).second->text().isEmpty());
    }
    m_answer->setVisible(!content.answer.isEmpty());
    fitRoom();
    if (other) { m_scroll->verticalScrollBar()->setValue(0); }

    if (!m_rendered)
    {
        m_field->setText(picker.typed);
        m_field->setCursorPosition(picker.cursor);
        if (picker.row >= 0 && picker.row < rows.size()) { focusEntry(picker.row); }
        else { m_field->setFocus(Qt::OtherFocusReason); }
    }
    else if (before >= 0)
    {
        const auto same = std::ranges::find_if(rows, [&](const picker::Row* row) { return row->name == kept.name && row->address == kept.address; });
        if (same != rows.end()) { focusEntry(int(same - rows.begin())); }
        else { m_field->setFocus(Qt::OtherFocusReason); }
    }
    m_rendered = true;
    m_rendering = false;
    mark();
}

AppPicker AppPickerSheet::picker() const
{
    AppPicker now = m_picker;
    now.typed = m_field->text();
    now.cursor = m_field->cursorPosition();
    now.row = focused();
    return now;
}

void AppPickerSheet::mark()
{
    if (m_rendering) { return; }
    const int count = int(m_picker.content.rows().size());
    const bool searching = m_picker.content.searching;
    const int now = focused();
    const int marked = !searching ? -1 : std::max(now, 0);
    int stop = now;
    for (int index = 0; stop < 0 && index < count; ++index) { if (m_entries.at(index)->focusPolicy() == Qt::TabFocus) { stop = index; } }
    stop = std::max(stop, 0);
    for (int index = 0; index < int(m_entries.size()); ++index)
    {
        Entry* entry = m_entries.at(index);
        entry->setMarked(index == marked, index == marked && now < 0);
        const Qt::FocusPolicy policy = index == stop && index < count ? Qt::TabFocus : Qt::NoFocus;
        if (entry->focusPolicy() != policy) { entry->setFocusPolicy(policy); }
    }
}

// ----------------------------------------------------------------------------------------------------------- keyboard

int AppPickerSheet::focused() const
{
    const QWidget* focus = window()->focusWidget();
    const auto found = std::ranges::find_if(m_entries, [focus](const Entry* entry) { return entry == focus; });
    return found == m_entries.end() ? -1 : int(found - m_entries.begin());
}

void AppPickerSheet::focusEntry(int index)
{
    m_entries.at(index)->setFocus(Qt::TabFocusReason);
}

bool AppPickerSheet::eventFilter(QObject* watched, QEvent* event)
{
    if (watched == m_field && event->type() == QEvent::FocusIn) { m_leftByTab = false; }
    if (event->type() != QEvent::KeyPress) { return AppPickerView::eventFilter(watched, event); }
    auto* key = static_cast<QKeyEvent*>(event);
    if (watched != m_field) { return typeOn(key); }
    const QVector<const picker::Row*> rows = m_picker.content.rows();
    const int count = int(rows.size());
    const bool searching = m_picker.content.searching;
    switch (key->key())
    {
    case Qt::Key_Return:
    case Qt::Key_Enter:
        // Never on to the dialog, which would press a button of its own choice.
        if (searching && !key->isAutoRepeat()) { emit picked(count > 0 ? 0 : -1); }
        return true;
    case Qt::Key_Down:
        if (count > 0) { focusEntry(searching && count > 1 ? 1 : 0); } // The first one is marked already.
        return true;
    case Qt::Key_Tab:
        // A name, Tab, the address: as in the form itself.
        if (key->modifiers() == Qt::NoModifier && count == 1 && rows.front()->kind == picker::Row::Kind::Named)
        {
            if (!key->isAutoRepeat()) { emit picked(0); }
            return true;
        }
        m_leftByTab = true;
        return false;
    case Qt::Key_Backtab: m_leftByTab = true; return false;
    default: return false;
    }
}

bool AppPickerSheet::handleKey(const Entry* entry, QKeyEvent* event)
{
    const int count = int(m_picker.content.rows().size());
    const QPoint from = entry->geometry().center();
    // The nearest one on that side: `ahead` says how far it lies in the direction of the key, `beside` how far off the line.
    const auto go = [&](auto ahead, auto beside)
    {
        int best = -1;
        QPoint least;
        for (int index = 0; index < count; ++index)
        {
            const QPoint way = m_entries.at(index)->geometry().center() - from;
            const QPoint cost(ahead(way), std::abs(beside(way)));
            if (cost.x() <= 0) { continue; }
            if (best < 0 || cost.x() < least.x() || (cost.x() == least.x() && cost.y() < least.y())) { best = index; least = cost; }
        }
        if (best >= 0) { focusEntry(best); }
        return best >= 0;
    };
    const auto across = [&](int side)
    {
        // In the other column the same line, or the last one it has there.
        int best = -1;
        for (int index = 0; index < count; ++index)
        {
            const QPoint way = m_entries.at(index)->geometry().center() - from;
            if (way.x() * side > 0 && (best < 0 || std::abs(way.y()) < std::abs(m_entries.at(best)->geometry().center().y() - from.y()))) { best = index; }
        }
        if (best >= 0) { focusEntry(best); }
    };
    switch (event->key())
    {
    case Qt::Key_Down: go([](QPoint way) { return way.y(); }, [](QPoint way) { return way.x(); }); return true;
    case Qt::Key_Up:
        if (!go([](QPoint way) { return -way.y(); }, [](QPoint way) { return way.x(); })) { m_field->setFocus(Qt::TabFocusReason); }
        return true;
    case Qt::Key_Left: across(-1); return true;
    case Qt::Key_Right: across(1); return true;
    case Qt::Key_Home: focusEntry(0); return true;
    case Qt::Key_End: focusEntry(count - 1); return true;
    default: return typeOn(event);
    }
}

bool AppPickerSheet::typeOn(QKeyEvent* event)
{
    const bool letter = !event->text().isEmpty() && event->text().front().isPrint() && event->key() != Qt::Key_Space;
    if (!(letter || event->key() == Qt::Key_Backspace) || (event->modifiers() & (Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier))) { return false; }
    const bool anew = m_leftByTab;
    m_field->setFocus(Qt::OtherFocusReason);
    if (anew) { m_field->selectAll(); }
    QApplication::sendEvent(m_field, event);
    return true;
}

} // namespace hub
