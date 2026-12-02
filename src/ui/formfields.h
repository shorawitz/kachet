// SPDX-FileCopyrightText: 2026 David Christensen
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "fieldformat.h"

#include <QGraphicsObject>
#include <QVariant>

namespace Poppler
{
class FormField;
}

// A fill-in field the PDF itself defines (AcroForm), over its place on the page:
// highlighted in light blue (an empty signature field, waiting for a digital signature,
// in yellow), with a pointer that says what clicking does. The page's
// own rendering shows the field's value; clicking asks the view to change it.
class FormFieldItem : public QGraphicsObject
{
    Q_OBJECT
public:
    enum { Type = UserType + 3 };
    int type() const override { return Type; }

    enum class Kind { Text, MultilineText, Password, CheckBox, Radio, Choice, Signature };

    FormFieldItem(Poppler::FormField *field, Kind kind, int page, const QRectF &rect, QGraphicsItem *parent);

    Poppler::FormField *field() const { return m_field; }
    Kind kind() const { return m_kind; }
    int page() const { return m_page; }
    QString name() const;

    // The field's value: QString for text, bool for a check box or radio button,
    // QList<int> (as a QVariantList) of chosen entries plus edited text for a choice.
    QVariant value() const;
    // Sets the value in the document (the caller re-renders the page).
    void setValue(const QVariant &value);

    // The outline shown when Tab moves onto a check box, radio button or choice.
    void setFocusRing(bool on);
    bool hasFocusRing() const { return m_ring; }
    bool isTextKind() const { return m_kind == Kind::Text || m_kind == Kind::MultilineText || m_kind == Kind::Password; }

    // What the form's maker allows in a text field (a number, a date...), and how the
    // value is shown on the page.
    const FieldFormat::Rule &rule() const { return m_rule; }
    void setRule(const FieldFormat::Rule &rule) { m_rule = rule; }
    // Marked required by the form's maker: outlined in red while empty.
    bool isRequired() const { return m_required; }
    void setRequired(bool required);
    bool isEmpty() const;

    QRectF boundingRect() const override;
    void paint(QPainter *painter, const QStyleOptionGraphicsItem *option, QWidget *widget) override;

Q_SIGNALS:
    void activated(FormFieldItem *item);

protected:
    void mousePressEvent(QGraphicsSceneMouseEvent *event) override;
    void hoverEnterEvent(QGraphicsSceneHoverEvent *event) override;
    void hoverLeaveEvent(QGraphicsSceneHoverEvent *event) override;

private:
    Poppler::FormField *m_field;
    Kind m_kind;
    int m_page;
    QSizeF m_size;
    bool m_hover = false;
    bool m_ring = false;
    FieldFormat::Rule m_rule;
    bool m_required = false;
};
