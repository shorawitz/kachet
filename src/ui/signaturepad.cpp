// SPDX-FileCopyrightText: 2026 David Christensen
// SPDX-License-Identifier: GPL-3.0-or-later

#include "signaturepad.h"
#include "signaturelibrary.h"

#include <KLocalizedString>
#include <KMessageBox>

#include <QComboBox>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLineEdit>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QTabletEvent>
#include <QVBoxLayout>

using namespace Qt::StringLiterals;

namespace
{
constexpr qreal BaseWidth = 3.0; // stroke width in pad pixels at medium pressure
constexpr qreal Baseline = 0.72; // the signature line, as a fraction of the height
} // namespace

SignaturePad::SignaturePad(QWidget *parent)
    : QWidget(parent)
{
    setFixedSize(CanvasWidth, CanvasHeight);
    setCursor(Qt::CrossCursor);
    setAttribute(Qt::WA_OpaquePaintEvent);
}

void SignaturePad::undoStroke()
{
    if (m_strokes.isEmpty())
        return;
    m_strokes.removeLast();
    update();
    Q_EMIT changed();
}

void SignaturePad::clear()
{
    m_strokes.clear();
    update();
    Q_EMIT changed();
}

void SignaturePad::drawStroke(QPainter &painter, const Stroke &stroke, const QColor &ink)
{
    auto pen = [&](qreal pressure) {
        QPen p(ink, BaseWidth * (0.4 + 1.2 * pressure), Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
        return p;
    };
    if (stroke.size() == 1) {
        painter.setPen(pen(stroke.first().pressure));
        painter.drawPoint(stroke.first().pos);
        return;
    }
    // A smooth curve through the midpoints, each point a control point; drawn piece by
    // piece so the width can follow the pressure.
    auto mid = [&](qsizetype i) { return (stroke.at(i).pos + stroke.at(i + 1).pos) / 2; };
    painter.setBrush(Qt::NoBrush);
    for (qsizetype i = 0; i + 1 < stroke.size(); ++i) {
        QPainterPath piece;
        const QPointF from = i == 0 ? stroke.first().pos : mid(i - 1);
        const QPointF to = i + 2 == stroke.size() ? stroke.last().pos : mid(i);
        piece.moveTo(from);
        if (i == 0)
            piece.lineTo(to);
        else
            piece.quadTo(stroke.at(i).pos, to);
        painter.setPen(pen((stroke.at(i).pressure + stroke.at(i + 1).pressure) / 2));
        painter.drawPath(piece);
    }
}

void SignaturePad::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.fillRect(rect(), Qt::white);
    const qreal y = height() * Baseline;
    p.setPen(QPen(QColor(0xbd, 0xc3, 0xc7), 1.5));
    p.drawLine(QPointF(48, y), QPointF(width() - 24, y));
    QFont f = font();
    f.setPixelSize(20);
    p.setFont(f);
    p.drawText(QPointF(20, y - 2), u"✕"_s);
    if (m_strokes.isEmpty()) {
        f.setPixelSize(14);
        p.setFont(f);
        p.setPen(QColor(0x95, 0xa5, 0xa6));
        p.drawText(QRectF(0, y + 8, width(), height() - y - 8), Qt::AlignHCenter | Qt::AlignTop, i18n("Sign above the line with the mouse or a pen"));
    }
    for (const Stroke &stroke : std::as_const(m_strokes))
        drawStroke(p, stroke, QColor(0x23, 0x26, 0x29));
}

QImage SignaturePad::render(const QColor &ink, qreal scale) const
{
    QImage img(qRound(CanvasWidth * scale), qRound(CanvasHeight * scale), QImage::Format_ARGB32_Premultiplied);
    img.fill(Qt::transparent);
    QPainter p(&img);
    p.setRenderHint(QPainter::Antialiasing);
    p.scale(scale, scale);
    for (const Stroke &stroke : m_strokes)
        drawStroke(p, stroke, ink);
    p.end();
    return img.convertToFormat(QImage::Format_ARGB32);
}

void SignaturePad::begin(QPointF pos, qreal pressure)
{
    m_drawing = true;
    m_strokes.append({{pos, pressure}});
    update();
}

void SignaturePad::extend(QPointF pos, qreal pressure)
{
    if (!m_drawing || m_strokes.isEmpty())
        return;
    // Skip points closer than a pixel: they add nothing but jitter.
    if (QLineF(m_strokes.last().last().pos, pos).length() < 1.0)
        return;
    m_strokes.last().append({pos, pressure});
    update();
}

void SignaturePad::end()
{
    if (!m_drawing)
        return;
    m_drawing = false;
    Q_EMIT changed();
}

void SignaturePad::mousePressEvent(QMouseEvent *event)
{
    if (event->button() == Qt::LeftButton)
        begin(event->position(), 0.5);
}

void SignaturePad::mouseMoveEvent(QMouseEvent *event)
{
    if (event->buttons() & Qt::LeftButton)
        extend(event->position(), 0.5);
}

void SignaturePad::mouseReleaseEvent(QMouseEvent *event)
{
    if (event->button() == Qt::LeftButton) {
        extend(event->position(), 0.5);
        end();
    }
}

void SignaturePad::tabletEvent(QTabletEvent *event)
{
    // Pens give pressure; accepting the event stops Qt also sending it as a mouse event.
    switch (event->type()) {
    case QEvent::TabletPress:
        begin(event->position(), event->pressure());
        break;
    case QEvent::TabletMove:
        if (event->pressure() > 0)
            extend(event->position(), event->pressure());
        break;
    case QEvent::TabletRelease:
        end();
        break;
    default:
        break;
    }
    event->accept();
}

DrawSignatureDialog::DrawSignatureDialog(SignatureLibrary &library, QWidget *parent)
    : QDialog(parent)
    , m_library(library)
    , m_pad(new SignaturePad(this))
    , m_name(new QLineEdit(this))
    , m_ink(new QComboBox(this))
{
    setWindowTitle(i18n("Draw New Signature"));

    // A name not already in the library: Signature, Signature 2, ...
    QString name = i18n("Signature");
    QStringList taken;
    for (const SignatureLibrary::Entry &e : library.entries())
        taken << e.name;
    for (int n = 2; taken.contains(name); ++n)
        name = i18n("Signature %1", n);
    m_name->setText(name);
    m_ink->addItem(i18n("Black"), QColor(Qt::black));
    m_ink->addItem(i18n("Blue"), QColor(0x1a, 0x3d, 0x9c));

    auto *undo = new QPushButton(QIcon::fromTheme(u"edit-undo"_s), i18n("&Undo Stroke"), this);
    auto *clear = new QPushButton(QIcon::fromTheme(u"edit-clear"_s), i18n("C&lear"), this);
    connect(undo, &QPushButton::clicked, m_pad, &SignaturePad::undoStroke);
    connect(clear, &QPushButton::clicked, m_pad, &SignaturePad::clear);

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel, this);
    m_save = buttons->button(QDialogButtonBox::Save);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);

    auto update = [this, undo, clear] {
        const bool any = !m_pad->isEmpty();
        m_save->setEnabled(any && !m_name->text().trimmed().isEmpty());
        undo->setEnabled(any);
        clear->setEnabled(any);
    };
    connect(m_pad, &SignaturePad::changed, this, update);
    connect(m_name, &QLineEdit::textChanged, this, update);
    update();

    auto *form = new QFormLayout;
    form->addRow(i18n("Name:"), m_name);
    form->addRow(i18n("Ink:"), m_ink);
    auto *padButtons = new QHBoxLayout;
    padButtons->addWidget(undo);
    padButtons->addWidget(clear);
    padButtons->addStretch();
    auto *layout = new QVBoxLayout(this);
    layout->addWidget(m_pad);
    layout->addLayout(padButtons);
    layout->addLayout(form);
    layout->addWidget(buttons);
    layout->setSizeConstraint(QLayout::SetFixedSize);
}

void DrawSignatureDialog::accept()
{
    const QString name = m_name->text().trimmed();
    for (const SignatureLibrary::Entry &e : m_library.entries()) {
        if (e.name == name
            && KMessageBox::warningContinueCancel(this, i18n("A signature called “%1” already exists. Replace it?", name), QString(), KStandardGuiItem::overwrite())
                != KMessageBox::Continue)
            return;
    }
    m_savedPath = m_library.store(m_pad->render(m_ink->currentData().value<QColor>()), name);
    if (m_savedPath.isEmpty()) {
        KMessageBox::error(this, i18n("Could not save the signature."));
        return;
    }
    QDialog::accept();
}
