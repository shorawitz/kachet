// SPDX-FileCopyrightText: 2026 David Christensen
// SPDX-License-Identifier: GPL-3.0-or-later

#include "incrementalsave.h"

#include <QList>
#include <QRegularExpression>

#include <qpdf/Buffer.hh>
#include <qpdf/Pl_Buffer.hh>
#include <qpdf/Pl_Flate.hh>
#include <qpdf/QPDF.hh>
#include <qpdf/QPDFObjectHandle.hh>

#include <algorithm>
#include <map>

namespace
{
enum class IndexKind { Table, Stream };

struct LastIndex {
    qint64 offset = -1;
    IndexKind kind = IndexKind::Table;
};

// Where the file's newest index starts ("startxref" near the end) and which kind it is:
// a classic "xref" table or a cross-reference stream object. An update adds the same kind.
std::optional<LastIndex> lastIndex(const QByteArray &pdf)
{
    const qsizetype at = pdf.lastIndexOf("startxref");
    if (at < 0)
        return std::nullopt;
    qsizetype i = at + 9;
    while (i < pdf.size() && QByteArrayView(" \r\n\t").contains(pdf.at(i)))
        ++i;
    qsizetype end = i;
    while (end < pdf.size() && pdf.at(end) >= '0' && pdf.at(end) <= '9')
        ++end;
    bool ok = false;
    const qint64 offset = pdf.mid(i, end - i).toLongLong(&ok);
    if (!ok || offset <= 0 || offset >= at)
        return std::nullopt;
    const QByteArray head = pdf.mid(offset, 32);
    if (head.startsWith("xref"))
        return LastIndex{offset, IndexKind::Table};
    static const QRegularExpression object(QStringLiteral("^\\d+\\s+\\d+\\s+obj\\b"));
    if (object.match(QString::fromLatin1(head)).hasMatch())
        return LastIndex{offset, IndexKind::Stream};
    return std::nullopt;
}

QByteArray bytesOf(const std::shared_ptr<Buffer> &buffer)
{
    return QByteArray(reinterpret_cast<const char *>(buffer->getBuffer()), qsizetype(buffer->getSize()));
}

QByteArray deflate(const QByteArray &data)
{
    Pl_Buffer out("deflated");
    Pl_Flate flate("deflate", &out, Pl_Flate::a_deflate);
    flate.write(reinterpret_cast<const unsigned char *>(data.constData()), size_t(data.size()));
    flate.finish();
    return bytesOf(out.getBufferSharedPointer());
}

// One object as it goes into the file. Streams Kachet made are stored raw, so they are
// compressed here, the way a full save would.
QByteArray serialize(QPDFObjectHandle object)
{
    const QPDFObjGen id = object.getObjGen();
    QByteArray out = QByteArray::number(id.getObj()) + ' ' + QByteArray::number(id.getGen()) + " obj\n";
    if (object.isStream()) {
        QByteArray data = bytesOf(object.getRawStreamData());
        QPDFObjectHandle dict = object.getDict().shallowCopy();
        if (!dict.hasKey("/Filter") && !data.isEmpty()) {
            const QByteArray packed = deflate(data);
            if (packed.size() < data.size()) {
                data = packed;
                dict.replaceKey("/Filter", QPDFObjectHandle::newName("/FlateDecode"));
            }
        }
        dict.replaceKey("/Length", QPDFObjectHandle::newInteger(data.size()));
        out += QByteArray::fromStdString(dict.unparse()) + "\nstream\n" + data + "\nendstream";
    } else {
        out += QByteArray::fromStdString(object.unparseResolved());
    }
    out += "\nendobj\n";
    return out;
}

bool same(QPDFObjectHandle a, QPDFObjectHandle b)
{
    if (a.isStream() != b.isStream())
        return false;
    // Kachet only adds streams and never replaces an existing stream's data, so a
    // stream is the same when its dictionary is.
    if (a.isStream())
        return a.getDict().unparse() == b.getDict().unparse();
    return a.unparseResolved() == b.unparseResolved();
}

// The index's runs of consecutive object numbers: [first, count] pairs.
QList<std::pair<int, int>> runs(const std::map<int, std::pair<qint64, int>> &entries)
{
    QList<std::pair<int, int>> out;
    for (const auto &[id, entry] : entries) {
        if (!out.isEmpty() && out.last().first + out.last().second == id)
            ++out.last().second;
        else
            out.append({id, 1});
    }
    return out;
}

void putBigEndian(QByteArray &out, quint64 value, int bytes)
{
    for (int i = bytes - 1; i >= 0; --i)
        out += char((value >> (8 * i)) & 0xff);
}
} // namespace

std::optional<QByteArray> IncrementalSave::append(const QByteArray &base, QPDF &changed)
{
    // Objects in an encrypted file must be encrypted too, and a file qpdf had to repair
    // to read has no sound index to add to: both are rewritten instead.
    if (changed.isEncrypted() || changed.anyWarnings())
        return std::nullopt;
    const std::optional<LastIndex> previous = lastIndex(base);
    if (!previous)
        return std::nullopt;

    // The base as it is on disk, to tell what changed.
    QPDF original;
    original.setSuppressWarnings(true);
    original.processMemoryFile("base", base.constData(), size_t(base.size()));
    if (original.anyWarnings())
        return std::nullopt;

    std::vector<QPDFObjectHandle> toWrite;
    int highest = 0;
    for (QPDFObjectHandle &object : changed.getAllObjects()) {
        const QPDFObjGen id = object.getObjGen();
        highest = std::max(highest, id.getObj());
        QPDFObjectHandle before = original.getObject(id);
        if (!before.isInitialized() || before.isNull() || !same(object, before))
            toWrite.push_back(object);
    }
    if (toWrite.empty())
        return base;
    std::sort(toWrite.begin(), toWrite.end(), [](QPDFObjectHandle &a, QPDFObjectHandle &b) {
        return a.getObjGen().getObj() < b.getObjGen().getObj();
    });

    QPDFObjectHandle trailer = changed.getTrailer();
    const QPDFObjectHandle oldSize = trailer.getKey("/Size");
    int size = std::max(highest + 1, oldSize.isInteger() ? int(oldSize.getIntValue()) : 0);

    QByteArray out = base;
    if (!out.endsWith('\n') && !out.endsWith('\r'))
        out += '\n';
    std::map<int, std::pair<qint64, int>> entries; // object number -> offset, generation
    for (QPDFObjectHandle &object : toWrite) {
        entries[object.getObjGen().getObj()] = {out.size(), object.getObjGen().getGen()};
        out += serialize(object);
    }

    // The update's trailer: what the document is, and where the previous index is.
    std::map<std::string, QPDFObjectHandle> keys = {{"/Prev", QPDFObjectHandle::newInteger(previous->offset)}};
    for (const char *key : {"/Root", "/Info", "/ID"})
        if (trailer.hasKey(key))
            keys[key] = trailer.getKey(key);

    const qint64 indexAt = out.size();
    if (previous->kind == IndexKind::Table) {
        keys["/Size"] = QPDFObjectHandle::newInteger(size);
        out += "xref\n";
        for (const auto &[first, count] : runs(entries)) {
            out += QByteArray::number(first) + ' ' + QByteArray::number(count) + '\n';
            for (int id = first; id < first + count; ++id) {
                const auto &[offset, generation] = entries.at(id);
                out += QByteArray::number(offset).rightJustified(10, '0') + ' ' + QByteArray::number(generation).rightJustified(5, '0') + " n \n";
            }
        }
        out += "trailer\n" + QByteArray::fromStdString(QPDFObjectHandle::newDictionary(keys).unparse()) + '\n';
    } else {
        // A cross-reference stream is an object itself, and lists itself.
        const int self = size++;
        entries[self] = {indexAt, 0};
        const int offsetBytes = out.size() < (qint64(1) << 32) ? 4 : 8;
        QByteArray rows;
        QPDFObjectHandle index = QPDFObjectHandle::newArray();
        for (const auto &[first, count] : runs(entries)) {
            index.appendItem(QPDFObjectHandle::newInteger(first));
            index.appendItem(QPDFObjectHandle::newInteger(count));
            for (int id = first; id < first + count; ++id) {
                const auto &[offset, generation] = entries.at(id);
                rows += char(1);
                putBigEndian(rows, quint64(offset), offsetBytes);
                putBigEndian(rows, quint64(generation), 2);
            }
        }
        const QByteArray packed = deflate(rows);
        keys["/Type"] = QPDFObjectHandle::newName("/XRef");
        keys["/Size"] = QPDFObjectHandle::newInteger(size);
        keys["/Index"] = index;
        keys["/W"] = QPDFObjectHandle::newArray(
            {QPDFObjectHandle::newInteger(1), QPDFObjectHandle::newInteger(offsetBytes), QPDFObjectHandle::newInteger(2)});
        keys["/Filter"] = QPDFObjectHandle::newName("/FlateDecode");
        keys["/Length"] = QPDFObjectHandle::newInteger(packed.size());
        out += QByteArray::number(self) + " 0 obj\n" + QByteArray::fromStdString(QPDFObjectHandle::newDictionary(keys).unparse()) + "\nstream\n" + packed
            + "\nendstream\nendobj\n";
    }
    out += "startxref\n" + QByteArray::number(indexAt) + "\n%%EOF\n";
    return out;
}

std::optional<QByteArray> IncrementalSave::beforeLastUpdate(const QByteArray &pdf, qint64 base)
{
    if (base <= 0 || base >= pdf.size())
        return std::nullopt;
    const QByteArray before = pdf.left(base);
    const std::optional<LastIndex> previous = lastIndex(before);
    if (!previous)
        return std::nullopt;
    // Exactly one update after it, and that update points back at its index.
    const QByteArray update = pdf.mid(base);
    if (update.count("startxref") != 1 || !update.contains(QByteArray("/Prev " + QByteArray::number(previous->offset))))
        return std::nullopt;
    return before;
}
