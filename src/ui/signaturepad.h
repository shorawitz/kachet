// SPDX-FileCopyrightText: 2026 David Christensen
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QDialog>
#include <QList>
#include <QPointF>
#include <QWidget>

class QComboBox;
class QLineEdit;
class QPushButton;
class SignatureLibrary;

// A strip of paper with a signature line, to sign on with the mouse or a pen tablet.
// Strokes are smoothed, and with a pen their width follows the pressure.
class SignaturePad : public QWidget
{
    Q_OBJECT
public:
    static constexpr int CanvasWidth = 600;
    static constexpr int CanvasHeight = 200;

    explicit SignaturePad(QWidget *parent = nullptr);

    bool isEmpty() const { return m_strokes.isEmpty(); }
    int strokeCount() const { return int(m_strokes.size()); }
    void undoStroke();
    void clear();

    // The strokes in `ink` on a transparent background, `scale` times the pad's size,
    // so the signature stays sharp when placed at its usual 2 inches.
    QImage render(const QColor &ink, qreal scale = 3.0) const;

Q_SIGNALS:
    void changed();

protected:
    void paintEvent(QPaintEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void tabletEvent(QTabletEvent *event) override;

private:
    struct Point {
        QPointF pos;
        qreal pressure; // 0..1; the mouse counts as 0.5
    };
    using Stroke = QList<Point>;

    static void drawStroke(QPainter &painter, const Stroke &stroke, const QColor &ink);
    void begin(QPointF pos, qreal pressure);
    void extend(QPointF pos, qreal pressure);
    void end();

    QList<Stroke> m_strokes;
    bool m_drawing = false;
};

// Draw New Signature: the pad, a name and an ink colour; saves into the signature library.
class DrawSignatureDialog : public QDialog
{
    Q_OBJECT
public:
    DrawSignatureDialog(SignatureLibrary &library, QWidget *parent = nullptr);

    SignaturePad *pad() const { return m_pad; }
    QLineEdit *nameEdit() const { return m_name; }
    QComboBox *inkChoice() const { return m_ink; }
    QPushButton *saveButton() const { return m_save; }
    // Where the signature was stored, once the dialog is accepted.
    QString savedPath() const { return m_savedPath; }

    void accept() override;

private:
    SignatureLibrary &m_library;
    SignaturePad *m_pad;
    QLineEdit *m_name;
    QComboBox *m_ink;
    QPushButton *m_save;
    QString m_savedPath;
};
