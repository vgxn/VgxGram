// This is the source code of VgxGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
#pragma once

#include "ui/chat/message_bubble.h"

class QPainter;
class HistoryItem;
#include <QtCore/QMap>
#include <functional>

namespace Ui {
class ChatStyle;
} // namespace Ui

namespace AyuFeatures::BubbleStyles {

QString ChatKey(const HistoryItem *item);
QString Resolve(const QString &chat,bool outgoing,bool inherit = true);
void Select(const QString &chat,bool outgoing,const QString &id);
QMap<QString,QString> Packs();
void Import();
rpl::producer<> Changes();
const Ui::ChatStyle *PaletteForMessage(const Ui::ChatStyle *base,const QString &id,bool outgoing);
void PaintFrame(QPainter &p,const QRect &bubble,const QString &id,bool selected,
	bool paused,const void *owner,std::function<void()> repaint);
int DecorationOverflow();

} // namespace AyuFeatures::BubbleStyles
