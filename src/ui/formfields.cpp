// SPDX-FileCopyrightText: 2026 David Christensen
// SPDX-License-Identifier: GPL-3.0-or-later

#include "formfields.h"

#include <QCursor>
#include <QGraphicsSceneMouseEvent>
#include <QPainter>

#include <KLocalizedString>

#include <poppler-form.h>

FormFieldItem::FormFieldItem(Poppler::FormField *field, Kind kind, int page, const QRectF &rect, QGraphicsItem *parent)
    : QGraphicsObject(parent)
    , m_field(field)
    , m_kind(kind)
    , m_page(page)
    , m_size(rect.size())
{
    setPos(rect.topLeft());
    setAcceptHoverEvents(true);
    setCursor(kind == Kind::Text || kind == Kind::MultilineText || kind == Kind::Password ? Qt::IBeamCursor : Qt::PointingHandCursor);
    setToolTip(kind == Kind::Signature ? i18n("Click to sign here digitally") : m_field->uiName());
}

QString FormFieldItem::name() const
{
    const QString ui = m_field->uiName();
    return ui.isEmpty() ? m_field->fullyQualifiedName() : ui;
}

QVariant FormFieldItem::value() const
{
    switch (m_kind) {
    case Kind::Text:
    case Kind::MultilineText:
    case Kind::Password:
        return static_cast<Poppler::FormFieldText *>(m_field)->text();
    case Kind::CheckBox:
    case Kind::Radio:
        return static_cast<Poppler::FormFieldButton *>(m_field)->state();
    case Kind::Signature:
        return {};
    case Kind::Choice: {
        auto *choice = static_cast<Poppler::FormFieldChoice *>(m_field);
        QVariantList chosen;
        for (int i : choice->currentChoices())
            chosen << i;
        return QVariantList{QVariant(chosen), choice->isEditable() ? choice->editChoice() : QString()};
    }
    }
    return {};
}

void FormFieldItem::setRequired(bool required)
{
    m_required = required;
    update();
}

bool FormFieldItem::isEmpty() const
{
    switch (m_kind) {
    case Kind::Text:
    case Kind::MultilineText:
    case Kind::Password:
        return value().toString().trimmed().isEmpty();
    case Kind::Choice: {
        const QVariantList v = value().toList();
        return v.value(0).toList().isEmpty() && v.value(1).toString().trimmed().isEmpty();
    }
    case Kind::CheckBox:
    case Kind::Radio:
    case Kind::Signature:
        return false; // "required" isn't checked for these
    }
    return false;
}

void FormFieldItem::setValue(const QVariant &value)
{
    switch (m_kind) {
    case Kind::Text:
    case Kind::MultilineText:
    case Kind::Password: {
        auto *text = static_cast<Poppler::FormFieldText *>(m_field);
        text->setText(value.toString());
        // The value as the form's format shows it ("1234.5" as "$1,234.50").
        const QString shown = FieldFormat::shown(m_rule, value.toString());
        if (shown != value.toString())
            text->setAppearanceText(shown);
        break;
    }
    case Kind::CheckBox:
    case Kind::Radio:
        static_cast<Poppler::FormFieldButton *>(m_field)->setState(value.toBool());
        break;
    case Kind::Signature:
        break;
    case Kind::Choice: {
        auto *choice = static_cast<Poppler::FormFieldChoice *>(m_field);
        const QVariantList v = value.toList();
        QList<int> chosen;
        for (const QVariant &i : v.value(0).toList())
            chosen << i.toInt();
        const QString edited = v.value(1).toString();
        if (choice->isEditable() && chosen.isEmpty())
            choice->setEditChoice(edited);
        else
            choice->setCurrentChoices(chosen);
        break;
    }
    }
    update();
}

void FormFieldItem::setFocusRing(bool on)
{
    if (m_ring == on)
        return;
    m_ring = on;
    update();
}

QRectF FormFieldItem::boundingRect() const
{
    return QRectF(QPointF(0, 0), m_size);
}

void FormFieldItem::paint(QPainter *painter, const QStyleOptionGraphicsItem *, QWidget *)
{
    // Light blue, like Okular's "Show Forms", a little stronger under the pointer.
    painter->setPen(Qt::NoPen);
    const QColor tint = m_kind == Kind::Signature ? QColor(0xf6, 0x74, 0x00) : QColor(0x3d, 0xae, 0xe9);
    painter->setBrush(QColor(tint.red(), tint.green(), tint.blue(), m_hover || m_ring ? 70 : 38));
    painter->drawRect(boundingRect());
    if (m_required && isEmpty()) {
        // Required and still empty: a red outline, until it's filled in.
        QPen pen(QColor(0xda, 0x44, 0x53), 1.5);
        pen.setCosmetic(true);
        painter->setPen(pen);
        painter->setBrush(Qt::NoBrush);
        painter->drawRect(boundingRect());
    }
    if (m_ring) {
        QPen pen(QColor(0x3d, 0xae, 0xe9), 2);
        pen.setCosmetic(true);
        painter->setPen(pen);
        painter->setBrush(Qt::NoBrush);
        painter->drawRect(boundingRect());
    }
}

void FormFieldItem::mousePressEvent(QGraphicsSceneMouseEvent *event)
{
    if (event->button() != Qt::LeftButton) {
        event->ignore();
        return;
    }
    event->accept();
    Q_EMIT activated(this);
}

void FormFieldItem::hoverEnterEvent(QGraphicsSceneHoverEvent *)
{
    m_hover = true;
    update();
}

void FormFieldItem::hoverLeaveEvent(QGraphicsSceneHoverEvent *)
{
    m_hover = false;
    update();
}
