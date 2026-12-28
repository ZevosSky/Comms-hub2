/**
 * @file SourceList.h
 * @brief A list to choose one thing from while the things in it come and go: windows that open and close.
 */
#pragma once

#include <QListView>

namespace hub
{

/**
 * Only the user chooses. A list of Qt's own passes the choice on to the next row when the chosen one goes, and what is
 * shared then is a window that nobody has pointed at.
 */
class SourceList final : public QListView
{
    Q_OBJECT

public:
    explicit SourceList(QWidget* parent);

protected:
    bool event(QEvent* event) override;
    void rowsAboutToBeRemoved(const QModelIndex& parent, int start, int end) override;
};

} // namespace hub
