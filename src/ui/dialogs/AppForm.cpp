/**
 * @file AppForm.cpp
 * @brief See AppForm.h.
 */
#include "ui/dialogs/AppForm.h"

#include "core/ConfigStore.h"
#include "ui/Format.h"
#include "ui/dialogs/SheetHead.h"

#include <QButtonGroup>
#include <QGridLayout>
#include <QPainter>
#include <QRadioButton>

namespace hub
{

namespace
{

constexpr int Columns = 8;
constexpr int NameMaximum = 80;
constexpr int AddressMaximum = 2048;

QString builtin(const IconChoice& choice)
{
    return QStringLiteral("builtin:") + choice.key;
}

/** What a screen reader calls it. */
QString nameOf(const QAbstractButton& button)
{
    return button.accessibleName().isEmpty() ? button.text() : button.accessibleName();
}

} // namespace

/** One picture to choose. A radio button underneath, so the arrow keys and screen readers work. */
class AppFormSheet::Picture : public QRadioButton
{
public:
    Picture(const AppFormLook& look, const QString& icon, const QString& file, const QString& label, const Service& app, QWidget* parent)
        : QRadioButton(parent), m_look(look), m_icon(icon), m_file(file), m_app(app)
    {
        m_app.icon = icon;
        name(label);
        setCursor(Qt::PointingHandCursor);
        setAttribute(Qt::WA_Hover);
        setFixedSize(look.picture, look.picture);
    }

    const QString& icon() const { return m_icon; }
    const QString& file() const { return m_file; }

    void name(const QString& label)
    {
        if (accessibleName() == label) { return; }
        setAccessibleName(label);
        setToolTip(label);
    }

    /** Name and address decide what is shown where there is no picture. */
    void setApp(Service app)
    {
        app.icon = m_icon;
        if (m_app == app) { return; }
        m_app = std::move(app);
        update();
    }

protected:
    bool hitButton(const QPoint& position) const override { return rect().contains(position); }

    void paintEvent(QPaintEvent*) override
    {
        const Theme& theme = theme::current();
        QPainter painter(this);
        const double radius = m_look.pictureRadius;
        if (isChecked() && theme.hasDrops()) { theme.paintDrop(painter, QRectF(rect()).adjusted(1, 1, -1, -1), radius); }
        else if (isChecked()) { theme::fillRounded(painter, rect(), radius, theme.colours().picked); }
        else if (underMouse()) { theme::fillRounded(painter, rect(), radius, theme.colours().over); }
        const double rim = (m_look.picture - m_look.icon) / 2.0;
        const QRectF place(rim, rim, m_look.icon, m_look.icon);
        if (m_file.isEmpty()) { paintServiceIcon(painter, place, m_app, theme.iconLook(false)); }
        else
        {
            const int pixels = qRound(m_look.icon * devicePixelRatioF());
            if (m_picture.width() != pixels) { m_picture = loadPicture(m_file, pixels); }
            painter.setRenderHint(QPainter::SmoothPixmapTransform);
            painter.drawImage(place, m_picture);
        }
        if (hasFocus()) { theme.paintFocus(painter, rect(), radius); }
    }

private:
    const AppFormLook& m_look;                              ///< The form's, which owns this.
    QString m_icon;
    QString m_file;
    Service m_app;
    QImage m_picture;
};

AppFormSheet::AppFormSheet(const AppFormLook& look, QWidget* parent) : AppFormView(parent), m_look(look)
{
    const Theme& theme = theme::current();
    setFixedWidth(theme.measure(look.width));
    auto* outer = new QVBoxLayout(this);
    outer->setContentsMargins(look.margins);
    outer->setSpacing(0);

    const SheetHead head(look.title, this);
    head.row->setContentsMargins(8, 0, 0, SheetHead::Below - Input::Ring);
    m_title = head.title;
    outer->addLayout(head.row);

    // The pictures stand 6 px further left than the fields, so that what is seen of them begins on the same line.
    auto* grid = new QGridLayout;
    grid->setContentsMargins(8, 0, 8 - Input::Ring, 0);
    grid->setSpacing(0);
    grid->setColumnMinimumWidth(0, theme.measure(look.labels));
    grid->setColumnStretch(1, 1);
    int row = 0;
    const auto field = [&](const QString& name, const QString& placeholder, int limit, Input*& input, Label*& message)
    {
        auto* caption = new Label(Text::Body, &Colours::ink, this);
        caption->setPlain(name);
        input = new Input(this);
        input->setAccessibleName(name);
        input->setPlaceholderText(placeholder);
        input->setMaxLength(limit);
        caption->setBuddy(input);
        message = new Label(Text::Small, &Colours::bad, this);
        message->setContentsMargins(Input::Ring, 5 - Input::Ring, 0, Input::Ring);
        message->hide();
        auto* column = new QVBoxLayout;
        column->setContentsMargins(6 - Input::Ring, 0, 0, look.fieldGap - 2 * Input::Ring);
        column->setSpacing(0);
        column->addWidget(input);
        column->addWidget(message);
        const int line = theme.line(Text::Body);
        caption->setContentsMargins(0, (input->sizeHint().height() - line) / 2, 8, 0);
        grid->addWidget(caption, row, 0, Qt::AlignTop);
        grid->addLayout(column, row, 1);
        ++row;
    };
    field(QStringLiteral("Name"), QStringLiteral("For example Outlook"), NameMaximum, m_name, m_nameMessage);
    field(QStringLiteral("Web address"), QStringLiteral("For example outlook.office.com"), AddressMaximum, m_address, m_addressMessage);

    auto* caption = new Label(Text::Body, &Colours::ink, this);
    caption->setPlain(QStringLiteral("Icon"));
    caption->setContentsMargins(0, (look.picture - theme.line(Text::Body)) / 2 + Input::Ring, 0, 0);
    grid->addWidget(caption, row, 0, Qt::AlignTop);
    auto* pictures = new QVBoxLayout;
    pictures->setContentsMargins(0, Input::Ring, 0, 0);
    pictures->setSpacing(0);
    m_pictures = new QButtonGroup(this);
    m_pictureGrid = new QGridLayout;
    m_pictureGrid->setSpacing(0);
    m_pictureGrid->setColumnStretch(Columns, 1);
    pictures->addLayout(m_pictureGrid);
    auto* own = new TextButton(QStringLiteral("Choose a picture…"), ButtonLook::Command, this, Glyph::Picture);
    own->setTexts({}, QStringLiteral("PNG, JPEG, GIF, WebP, ICO or SVG, up to 2 MB"));
    m_pictureProblem = new Label(Text::Small, &Colours::bad, this);
    m_pictureProblem->setContentsMargins(theme.measure(theme.measures().commandReach), 5, 0, 0);
    auto* below = new QVBoxLayout;
    const int reach = theme.measure(theme.measures().commandReach); // The words of a command stand on the edge of the fields.
    below->setContentsMargins(6 - reach, look.own, Input::Ring, 0);
    below->setSpacing(0);
    below->addWidget(own, 0, Qt::AlignLeft);
    below->addWidget(m_pictureProblem);
    pictures->addLayout(below);
    grid->addLayout(pictures, row, 1);
    outer->addLayout(grid);

    outer->addSpacing(look.enabled);
    m_enabled = new SwitchRow(QStringLiteral("Show on this device"), false, this);
    outer->addWidget(m_enabled);
    m_builtIn = new Label(Text::Small, &Colours::quiet, this);
    m_builtIn->setContentsMargins(8, 0, 8, 0);
    m_builtIn->setPlain(QStringLiteral("Built-in apps can be hidden and shown again."));
    outer->addWidget(m_builtIn);
    m_problem = new Label(Text::Body, &Colours::bad, this);
    m_problem->setContentsMargins(8, 14, 8, 0);
    outer->addWidget(m_problem);

    auto* foot = new QHBoxLayout;
    foot->setContentsMargins(8 - reach, look.foot, 8, 0);
    foot->setSpacing(look.buttonGap);
    m_back = new TextButton(QStringLiteral("Back"), look.buttons, this, Glyph::Back);
    m_remove = new TextButton(QStringLiteral("Remove app"), look.buttons, this, Glyph::Trash);
    auto* cancel = new TextButton(QStringLiteral("Cancel"), look.buttons, this, Glyph::Close);
    if (look.buttons == ButtonLook::Large) { for (TextButton* button : { m_back, m_remove, cancel }) { button->setMinimumWidth(button->sizeHint().width() + 2 * theme.measure(2)); } } // As wide as in a box.
    m_save = new TextButton({}, ButtonLook::Main, this);
    m_save->setDefault(true);
    foot->addWidget(m_back);
    foot->addWidget(m_remove);
    foot->addStretch(1);
    foot->addWidget(cancel);
    foot->addWidget(m_save);
    outer->addLayout(foot);

    // The way with Tab: fields first, the sign at the top last.
    QWidget::setTabOrder(m_save, head.close);

    const auto changed = [this] { if (!m_rendering) { emit edited(); } };
    for (Input* input : { m_name, m_address })
    {
        connect(input, &QLineEdit::textChanged, this, changed);
        connect(input, &QLineEdit::editingFinished, this, changed);
        connect(input, &QLineEdit::returnPressed, this, [this] { if (!m_save->isEnabled()) { emit saveRequested(); } });
    }
    connect(m_enabled, &QCheckBox::toggled, this, changed);
    connect(m_pictures, &QButtonGroup::idClicked, this, changed);
    connect(own, &QPushButton::clicked, this, &AppFormView::pictureRequested);
    connect(m_back, &QPushButton::clicked, this, &AppFormView::backRequested);
    connect(m_remove, &QPushButton::clicked, this, &AppFormView::removeRequested);
    connect(cancel, &QPushButton::clicked, this, &AppFormView::cancelRequested);
    connect(head.close, &QPushButton::clicked, this, &AppFormView::cancelRequested);
    connect(m_save, &QPushButton::clicked, this, &AppFormView::saveRequested);
}

void AppFormSheet::showPictures()
{
    const ServiceDraft& draft = m_form.draft;
    Service app;                                            // For the letter that stands in for a missing picture.
    app.id = draft.id;
    app.name = draft.name;
    app.url = m_form.address;
    app.builtIn = m_form.builtIn;
    const auto add = [&](const QString& icon, const QString& file, const QString& label)
    {
        const int index = int(m_pictures->buttons().size());
        auto* picture = new Picture(m_look, icon, file, label, app, this);
        m_pictures->addButton(picture, index);
        m_pictureGrid->addWidget(picture, index / Columns, index % Columns);
        picture->show();
        QWidget::setTabOrder(index == 0 ? static_cast<QWidget*>(m_address) : m_pictures->button(index - 1), picture);
    };
    if (m_pictures->buttons().isEmpty())
    {
        for (const IconChoice& choice : iconLibrary()) { add(builtin(choice), {}, choice.label); }
    }
    const bool known = draft.iconFile.isEmpty() && std::ranges::any_of(iconLibrary(), [&draft](const IconChoice& choice) { return builtin(choice) == draft.icon; });
    // One more place for a picture of one's own: a second one replaces the first.
    const QString own = known ? m_ownPicture : draft.iconFile.isEmpty() ? draft.icon : draft.iconFile;
    if (own != m_ownPicture)
    {
        if (!m_ownPicture.isEmpty()) { delete m_pictures->buttons().last(); }
        m_ownPicture = own;
        if (!own.isEmpty()) { add(draft.icon, draft.iconFile, QStringLiteral("Your own picture")); }
    }
    for (QAbstractButton* button : m_pictures->buttons())
    {
        auto* picture = static_cast<Picture*>(button);
        if (picture->icon() == draft.icon && picture->file() == draft.iconFile) { button->setChecked(true); }
        picture->setApp(app);
    }
    // The last of the library stands for "none of its own": there it shows what the app gets instead.
    const IconChoice& none = iconLibrary().back();
    static_cast<Picture*>(m_pictures->button(int(iconLibrary().size()) - 1))->name(m_form.pictureName.isEmpty() ? none.label : m_form.pictureName);
}

void AppFormSheet::render(const AppForm& form)
{
    m_rendering = true;
    m_form = form;
    const ServiceDraft& draft = form.draft;
    const bool first = m_title->text().isEmpty();
    if (first)
    {
        m_title->setPlain(form.isNew ? QStringLiteral("Add an app") : QStringLiteral("Edit ") + format::singleLine(draft.name, NameMaximum));
        m_save->setWord(form.isNew ? QStringLiteral("Add app") : QStringLiteral("Save"));
        m_back->setVisible(form.canGoBack);
        m_remove->setVisible(!form.isNew && !form.builtIn);
        m_builtIn->setVisible(form.builtIn);
        m_name->setText(draft.name);
        m_address->setText(draft.address);
        m_address->setCursorPosition(0);
    }
    const auto say = [](Label* label, const QString& text)
    {
        label->setPlain(text);
        label->setVisible(!text.isEmpty());
    };
    const bool nameless = !form.nameProblem.isEmpty();
    m_nameMessage->setColour(nameless ? &Colours::bad : &Colours::quiet);
    say(m_nameMessage, nameless ? form.nameProblem : form.nameHint);
    m_name->setProblem(nameless);
    m_name->setAccessibleDescription(m_nameMessage->text());
    const bool wrong = !form.addressProblem.isEmpty();
    m_addressMessage->setColour(wrong ? &Colours::bad : &Colours::quiet);
    say(m_addressMessage, wrong ? form.addressProblem : form.addressHint);
    m_address->setProblem(wrong);
    m_address->setAccessibleDescription(m_addressMessage->text());
    showPictures();
    say(m_pictureProblem, form.pictureProblem);
    m_enabled->setOn(draft.enabled);
    say(m_problem, form.problem);
    m_save->setEnabled(form.canSave);
    if (first) { takeFocus(); }                             // By now the pictures are there.
    m_rendering = false;
}

void AppFormSheet::takeFocus()
{
    // Another text size makes the whole form anew. Whoever was on a button is on it again, and nobody is nowhere.
    const auto buttons = findChildren<QAbstractButton*>();
    const auto same = std::ranges::find_if(buttons, [this](const QAbstractButton* one) { return !m_form.focus.isEmpty() && nameOf(*one) == m_form.focus && one->isEnabled() && !one->isHidden(); });
    if (same != buttons.end())
    {
        (*same)->setFocus(Qt::OtherFocusReason);
        return;
    }
    Input* const input = m_form.focus == QLatin1String("address") ? m_address : m_name;
    input->setFocus(Qt::OtherFocusReason);
    if (m_form.cursor >= 0) { input->setCursorPosition(m_form.cursor); }
    else if (m_form.isNew && input == m_name) { input->selectAll(); }
}

AppForm AppFormSheet::form() const
{
    AppForm now = m_form;
    now.draft.name = m_name->text();
    now.draft.address = m_address->text();
    now.draft.enabled = m_enabled->isChecked();
    if (const auto* picture = static_cast<const Picture*>(m_pictures->checkedButton()))
    {
        now.draft.icon = picture->icon();
        now.draft.iconFile = picture->file();
    }
    const QWidget* focus = window()->focusWidget();
    const auto* const button = qobject_cast<const QAbstractButton*>(focus);
    now.focus = focus == m_name ? QStringLiteral("name") : focus == m_address ? QStringLiteral("address") : button && isAncestorOf(button) ? nameOf(*button) : QString();
    const bool whole = m_name->hasSelectedText() && m_name->selectedText().size() == m_name->text().size();
    now.cursor = focus == m_name ? (whole ? -1 : m_name->cursorPosition()) : focus == m_address ? m_address->cursorPosition() : -1;
    return now;
}

} // namespace hub
