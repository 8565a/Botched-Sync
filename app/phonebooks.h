// zunesync — your audiobooks on your phone, with your place kept in step.
//
// The Botched Sync phone app's books tab shows this computer's audiobooks and plays their
// parts, fetched with friend sync's "want" (only by your own phone: messages carry
// owner = this computer's id). Where you are in each book (part and spot) goes both
// ways, and the newest one wins, so you can switch between the phone and this computer.
//
//   phone -> computer
//     book-get {owner}                           your books, and where you are in each
//     book-pos {owner, id, part, ms, at}         where you are now (part counts from 1)
//     book-cover-get {owner, id}                 a book's cover
//   computer -> phone
//     book-list {books:[{id, title, author, series, seriesIndex, parts:[{k, title, ms, size, ext}]}],
//                positions:{id:[part, ms, at]}}  on asking, and again when your books change
//     book-pos {id, part, ms, at}                you listened on this computer
//     book-cover {id, img}                       base64 JPEG, up to 400 px
// A book's id is its author + title (as Botched Sync shows them), so it survives moving files.
// License: GPL-3.0-or-later
#pragma once

#include <QByteArray>
#include <QJsonObject>
#include <QObject>
#include <QSet>
#include <QTimer>

class FriendSync;
class Library;

class PhoneBooks : public QObject
{
    Q_OBJECT
public:
    PhoneBooks(FriendSync *friends, Library *library, QObject *parent = nullptr);

private:
    void onMessage(const QJsonObject &m);
    QJsonObject listMessage() const;
    void pushChanges();

    FriendSync *m_friends;
    Library *m_library;
    QSet<QString> m_phones;   // your phones that asked for the list
    QByteArray m_sent;        // hash of the list last sent
    QTimer m_debounce;
};
