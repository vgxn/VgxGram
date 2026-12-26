// This is the source code of VgxGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
#pragma once

#include "ayu/ayu_settings.h"

namespace Ui {
class ChatStyle;
} // namespace Ui

namespace AyuFeatures::BubbleStyles {

// Applies the configured bubble palette to an already finalized chat style.
void Apply(Ui::ChatStyle &style);

// Emoji decoration drawn behind the bubble content, empty for Default.
[[nodiscard]] QString Decoration(MessageBubbleStyle style);

} // namespace AyuFeatures::BubbleStyles
