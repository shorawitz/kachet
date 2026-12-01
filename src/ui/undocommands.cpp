// SPDX-FileCopyrightText: 2026 David Christensen
// SPDX-License-Identifier: GPL-3.0-or-later

#include "undocommands.h"
#include "formfields.h"
#include "overlayitems.h"

#include <KLocalizedString>

namespace
{
void setShown(QGraphicsItem *item, bool shown)
{
    if (!shown)
        item->setSelected(false);
    item->setVisible(shown);
}
} // namespace

AddOverlayCommand::AddOverlayCommand(QGraphicsItem *item, const QString &text, bool alreadyDone)
    : QUndoCommand(text)
    , m_item(item)
    , m_skipRedo(alreadyDone)
{
}

void AddOverlayCommand::undo()
{
    setShown(m_item, false);
}

void AddOverlayCommand::redo()
{
    if (std::exchange(m_skipRedo, false))
        return;
    setShown(m_item, true);
}

RemoveOverlaysCommand::RemoveOverlaysCommand(const QList<QGraphicsItem *> &items)
    : QUndoCommand(i18np("Remove", "Remove %1 Items", items.size()))
    , m_items(items)
{
}

void RemoveOverlaysCommand::undo()
{
    for (QGraphicsItem *item : std::as_const(m_items)) {
        setShown(item, true);
        item->setSelected(true);
    }
}

void RemoveOverlaysCommand::redo()
{
    for (QGraphicsItem *item : std::as_const(m_items))
        setShown(item, false);
}

MoveOverlaysCommand::MoveOverlaysCommand(const QHash<QGraphicsItem *, QPointF> &before, const QHash<QGraphicsItem *, QPointF> &after)
    : QUndoCommand(i18n("Move"))
    , m_before(before)
    , m_after(after)
{
}

void MoveOverlaysCommand::undo()
{
    for (auto it = m_before.constBegin(); it != m_before.constEnd(); ++it)
        it.key()->setPos(it.value());
}

void MoveOverlaysCommand::redo()
{
    if (std::exchange(m_skipRedo, false))
        return;
    for (auto it = m_after.constBegin(); it != m_after.constEnd(); ++it)
        it.key()->setPos(it.value());
}

ResizeImageCommand::ResizeImageCommand(ImageOverlayItem *item, const QSizeF &before)
    : QUndoCommand(i18n("Resize"))
    , m_item(item)
    , m_before(before)
    , m_after(item->size())
{
}

void ResizeImageCommand::undo()
{
    m_item->setSize(m_before);
}

void ResizeImageCommand::redo()
{
    if (std::exchange(m_skipRedo, false))
        return;
    m_item->setSize(m_after);
}

EditTextCommand::EditTextCommand(TextOverlayItem *item, const TextOverlayItem::Content &before)
    : QUndoCommand(i18n("Edit Text"))
    , m_item(item)
    , m_before(before)
    , m_after(item->content())
{
    if (m_after.text.trimmed().isEmpty()) {
        setText(i18n("Remove Text"));
        setShown(m_item, false);
    }
}

void EditTextCommand::undo()
{
    m_item->setContent(m_before);
    setShown(m_item, true);
}

void EditTextCommand::redo()
{
    if (std::exchange(m_skipRedo, false))
        return;
    m_item->setContent(m_after);
    setShown(m_item, !m_after.text.trimmed().isEmpty());
}

TextColorCommand::TextColorCommand(const QList<TextOverlayItem *> &items, const QColor &color)
    : QUndoCommand(i18n("Change Text Colour"))
    , m_items(items)
    , m_after(color)
{
    for (TextOverlayItem *item : items)
        m_before.append(item->content());
}

void TextColorCommand::undo()
{
    for (qsizetype i = 0; i < m_items.size(); ++i)
        m_items.at(i)->setContent(m_before.at(i));
}

void TextColorCommand::redo()
{
    for (qsizetype i = 0; i < m_items.size(); ++i)
        m_items.at(i)->setContent({m_before.at(i).text, m_after, {}});
}

FieldValueCommand::FieldValueCommand(const QList<FormFieldItem *> &fields, const QVariantList &before, const QVariantList &after, const QString &text,
                                     std::function<void(int page)> changed)
    : QUndoCommand(text)
    , m_fields(fields)
    , m_before(before)
    , m_after(after)
    , m_changed(std::move(changed))
{
}

void FieldValueCommand::apply(const QVariantList &values)
{
    QList<int> pages;
    for (bool on : {false, true}) {
        for (qsizetype i = 0; i < m_fields.size(); ++i) {
            const QVariant &v = values.at(i);
            const bool isOn = v.typeId() != QMetaType::Bool || v.toBool();
            if (isOn != on)
                continue;
            m_fields.at(i)->setValue(v);
            if (!pages.contains(m_fields.at(i)->page()))
                pages << m_fields.at(i)->page();
        }
    }
    for (int page : std::as_const(pages))
        m_changed(page);
}

void FieldValueCommand::undo()
{
    apply(m_before);
}

void FieldValueCommand::redo()
{
    apply(m_after);
}

TextSizeCommand::TextSizeCommand(const QList<TextOverlayItem *> &items, qreal delta)
    : QUndoCommand(delta > 0 ? i18n("Bigger Text") : i18n("Smaller Text"))
    , m_items(items)
{
    for (TextOverlayItem *item : items) {
        m_before.append(item->fontSize());
        m_after.append(qBound(4.0, item->fontSize() + delta, 72.0));
    }
}

void TextSizeCommand::undo()
{
    for (qsizetype i = 0; i < m_items.size(); ++i)
        m_items.at(i)->setFontSize(m_before.at(i));
}

void TextSizeCommand::redo()
{
    for (qsizetype i = 0; i < m_items.size(); ++i)
        m_items.at(i)->setFontSize(m_after.at(i));
}

bool TextSizeCommand::mergeWith(const QUndoCommand *other)
{
    const auto *next = static_cast<const TextSizeCommand *>(other);
    if (next->m_items != m_items)
        return false;
    m_after = next->m_after;
    setText(next->text());
    return true;
}
