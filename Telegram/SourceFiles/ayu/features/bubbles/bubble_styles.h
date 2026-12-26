// This is the source code of VgxGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
#pragma once

#include <QtCore/QRect>

class QPainter;

namespace Ui {
class ChatStyle;
} // namespace Ui

namespace AyuFeatures::BubbleStyles {

// Applies the configured outgoing bubble palette to an already finalized
// chat style. Incoming bubbles keep the theme colors.
void Apply(Ui::ChatStyle &style);

// How many pixels the style sticker may paint above the bubble top
// (used to extend the repaint area of a message).
[[nodiscard]] int DecorationOverflow();

// Paints the style sticker over the top-right corner of an outgoing bubble.
// Coordinates are message-local, `bubble` is the bubble rectangle.
void PaintOutgoingDecoration(
	QPainter &p,
	const QRect &bubble,
	int outerWidth);

} // namespace AyuFeatures::BubbleStyles
