// This is the source code of VgxGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
#pragma once

#include "ui/chat/message_bubble.h"

class QPainter;

namespace Ui {
class ChatStyle;
} // namespace Ui

namespace AyuFeatures::BubbleStyles {

// Applies the configured outgoing bubble palette to an already finalized
// chat style. Incoming bubbles keep the theme colors.
void Apply(Ui::ChatStyle &style);

// How many pixels the style decoration may paint above the bubble top
// (used to extend the repaint area of a message).
[[nodiscard]] int DecorationOverflow();

// Paints the theme frame and corner stickers of a styled outgoing bubble:
// a rounded border with corner ornaments, the main character on the top-left
// corner, a small companion on the top-right corner and sparkles.
// Coordinates are message-local, `bubble` is the bubble rectangle.
void PaintOutgoingDecoration(
	QPainter &p,
	const QRect &bubble,
	const Ui::BubbleRounding &rounding,
	int outerWidth);

} // namespace AyuFeatures::BubbleStyles
