// SPDX-FileCopyrightText: 2026 David Christensen
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QColor>
#include <QHash>
#include <QVariant>

#include <functional>
#include <QList>
#include <QPointF>
#include <QSizeF>
#include <QString>
#include <QUndoCommand>

#include "overlayitems.h"

class FormFieldItem;
class QGraphicsItem;
class ImageOverlayItem;
class TextOverlayItem;

// Every overlay stays in the scene for the life of the document; "removing" one hides it.
// So the scene alone owns the items and no command ever deletes one or holds a dangling
// pointer. The stack is cleared before the scene whenever a document closes.
//
// Commands built for a change the user already made on screen (a drag, typing) pass
// alreadyDone = true, so pushing them doesn't apply the change a second time.

class AddOverlayCommand : public QUndoCommand
{
public:
    AddOverlayCommand(QGraphicsItem *item, const QString &text, bool alreadyDone);
    void undo() override;
    void redo() override;

private:
    QGraphicsItem *m_item;
    bool m_skipRedo;
};

class RemoveOverlaysCommand : public QUndoCommand
{
public:
    explicit RemoveOverlaysCommand(const QList<QGraphicsItem *> &items);
    void undo() override;
    void redo() override;

private:
    QList<QGraphicsItem *> m_items;
};

class MoveOverlaysCommand : public QUndoCommand
{
public:
    MoveOverlaysCommand(const QHash<QGraphicsItem *, QPointF> &before, const QHash<QGraphicsItem *, QPointF> &after);
    void undo() override;
    void redo() override;

private:
    QHash<QGraphicsItem *, QPointF> m_before;
    QHash<QGraphicsItem *, QPointF> m_after;
    bool m_skipRedo = true;
};

class ResizeImageCommand : public QUndoCommand
{
public:
    ResizeImageCommand(ImageOverlayItem *item, const QSizeF &before);
    void undo() override;
    void redo() override;

private:
    ImageOverlayItem *m_item;
    QSizeF m_before;
    QSizeF m_after;
    bool m_skipRedo = true;
};

// Typing or colouring words in an existing box; a box edited down to nothing is hidden,
// as if removed.
class EditTextCommand : public QUndoCommand
{
public:
    EditTextCommand(TextOverlayItem *item, const TextOverlayItem::Content &before);
    void undo() override;
    void redo() override;

private:
    TextOverlayItem *m_item;
    TextOverlayItem::Content m_before;
    TextOverlayItem::Content m_after;
    bool m_skipRedo = true;
};

class TextColorCommand : public QUndoCommand
{
public:
    // The whole box takes the colour, including words coloured separately before.
    TextColorCommand(const QList<TextOverlayItem *> &items, const QColor &color);
    void undo() override;
    void redo() override;

private:
    QList<TextOverlayItem *> m_items;
    QList<TextOverlayItem::Content> m_before;
    QColor m_after;
};

// Filling in one of the PDF's own fields (a radio button switches its group together).
// Values are applied switched-off first, so a radio group never has two buttons on.
class FieldValueCommand : public QUndoCommand
{
public:
    FieldValueCommand(const QList<FormFieldItem *> &fields, const QVariantList &before, const QVariantList &after, const QString &text,
                      std::function<void(int page)> changed);
    void undo() override;
    void redo() override;

private:
    void apply(const QVariantList &values);

    QList<FormFieldItem *> m_fields;
    QVariantList m_before;
    QVariantList m_after;
    std::function<void(int page)> m_changed;
};

// Ctrl+] / Ctrl+[ presses in a row on the same boxes undo together.
class TextSizeCommand : public QUndoCommand
{
public:
    TextSizeCommand(const QList<TextOverlayItem *> &items, qreal delta);
    void undo() override;
    void redo() override;
    int id() const override { return 1; }
    bool mergeWith(const QUndoCommand *other) override;

private:
    QList<TextOverlayItem *> m_items;
    QList<qreal> m_before;
    QList<qreal> m_after;
};
