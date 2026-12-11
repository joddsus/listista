#pragma once

#include <QImage>
#include <QListView>
#include <QString>

#include "folderviews.h"

class ListerDelegate;

// A lister. It holds no behaviour of its own: keys are translated into a
// command id and emitted, so the same action can later be a button, a menu
// entry or a script call.
class ListerView : public QListView
{
    Q_OBJECT

public:
    explicit ListerView(QWidget *parent = nullptr);

    QString currentName() const;

    // The drag-start decision, with no window system involved. A drag payload
    // is text/uri-list, and a URL cannot carry a name whose bytes are not
    // valid UTF-8, so such a selection must not start a drag.
    // True when the drag was refused: `dragRefused` has already carried the
    // sentence the window shows. False means the drag may start, which is what
    // `startDrag` does next. The method is public so the real window can be
    // driven by a test without a mouse or a window system.
    bool refuseDragForRawNames();

    // The lister's view of a folder mode. Miller columns are the panel's
    // stacked body rather than this widget, so they are not accepted here.
    FolderViews::Mode folderViewMode() const;
    void setFolderViewMode(FolderViews::Mode mode);

signals:
    void commandRequested(const QString &commandId);
    void itemActivated(const QModelIndex &index);
    void contextMenuRequested(const QPoint &globalPos);
    void imageDropped(const QImage &image);
    // A drag of a name that has no URL form is refused before it starts.
    void dragRefused(const QString &reason);

private:
    ListerDelegate *m_delegate = nullptr;

protected:
    void keyPressEvent(QKeyEvent *event) override;
    void mouseDoubleClickEvent(QMouseEvent *event) override;
    void contextMenuEvent(QContextMenuEvent *event) override;
    void dragEnterEvent(QDragEnterEvent *event) override;
    void dropEvent(QDropEvent *event) override;
    void startDrag(Qt::DropActions supportedActions) override;
};
