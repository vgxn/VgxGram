// This is the source code of VgxGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
#include "ayu/features/bubbles/bubble_styles.h"

#include "ui/chat/chat_style.h"

#include <QtGui/QColor>

#include <cstring>

namespace AyuFeatures::BubbleStyles {
namespace {

struct Palette {
	QColor outBg;
	QColor inBg;
	QColor outFg;
	QColor inFg;
	QColor outDate;
	QColor inDate;
	QColor outLink;
	QColor inLink;
	const char *emoji = nullptr;
};

[[nodiscard]] QColor Mix(QColor a, QColor b, qreal t) {
	const auto mixChannel = [&](int x, int y) {
		return int(std::lround(x + (y - x) * t));
	};
	return QColor(
		mixChannel(a.red(), b.red()),
		mixChannel(a.green(), b.green()),
		mixChannel(a.blue(), b.blue()),
		mixChannel(a.alpha(), b.alpha()));
}

[[nodiscard]] QColor Selected(QColor color) {
	return Mix(color, QColor(0, 0, 0), 0.14);
}

[[nodiscard]] Palette PaletteFor(MessageBubbleStyle style) {
	switch (style) {
	case MessageBubbleStyle::OliviaRodrigo:
		return {
			.outBg = QColor(0xf8, 0xbb, 0xd0),
			.inBg = QColor(0xfc, 0xe4, 0xec),
			.outFg = QColor(0x4a, 0x14, 0x8c),
			.inFg = QColor(0x4a, 0x14, 0x8c),
			.outDate = QColor(0xc2, 0x18, 0x5b),
			.inDate = QColor(0xc2, 0x18, 0x5b),
			.outLink = QColor(0xad, 0x14, 0x57),
			.inLink = QColor(0xad, 0x14, 0x57),
			.emoji = "\xF0\x9F\x8C\xB8",
		};
	case MessageBubbleStyle::DuckFrog:
		return {
			.outBg = QColor(0xff, 0xf5, 0x9d),
			.inBg = QColor(0xff, 0xfd, 0xe7),
			.outFg = QColor(0x5d, 0x40, 0x37),
			.inFg = QColor(0x5d, 0x40, 0x37),
			.outDate = QColor(0xf9, 0xa8, 0x25),
			.inDate = QColor(0xf9, 0xa8, 0x25),
			.outLink = QColor(0xf5, 0x7f, 0x17),
			.inLink = QColor(0xf5, 0x7f, 0x17),
			.emoji = "\xF0\x9F\xA6\x86",
		};
	case MessageBubbleStyle::BuffCat:
		return {
			.outBg = QColor(0xff, 0xcc, 0x80),
			.inBg = QColor(0xff, 0xe0, 0xb2),
			.outFg = QColor(0x4e, 0x34, 0x2e),
			.inFg = QColor(0x4e, 0x34, 0x2e),
			.outDate = QColor(0xe6, 0x51, 0x00),
			.inDate = QColor(0xe6, 0x51, 0x00),
			.outLink = QColor(0xbf, 0x36, 0x0c),
			.inLink = QColor(0xbf, 0x36, 0x0c),
			.emoji = "\xF0\x9F\x90\xB1",
		};
	case MessageBubbleStyle::Capybara:
		return {
			.outBg = QColor(0xd7, 0xcc, 0xc8),
			.inBg = QColor(0xef, 0xeb, 0xe9),
			.outFg = QColor(0x3e, 0x27, 0x23),
			.inFg = QColor(0x3e, 0x27, 0x23),
			.outDate = QColor(0x6d, 0x4c, 0x41),
			.inDate = QColor(0x6d, 0x4c, 0x41),
			.outLink = QColor(0x4e, 0x34, 0x2e),
			.inLink = QColor(0x4e, 0x34, 0x2e),
			.emoji = "\xF0\x9F\xA6\xAB",
		};
	case MessageBubbleStyle::Frog:
		return {
			.outBg = QColor(0xc8, 0xe6, 0xc9),
			.inBg = QColor(0xe8, 0xf5, 0xe9),
			.outFg = QColor(0x1b, 0x5e, 0x20),
			.inFg = QColor(0x1b, 0x5e, 0x20),
			.outDate = QColor(0x2e, 0x7d, 0x32),
			.inDate = QColor(0x38, 0x8e, 0x3c),
			.outLink = QColor(0x1b, 0x5e, 0x20),
			.inLink = QColor(0x1b, 0x5e, 0x20),
			.emoji = "\xF0\x9F\x90\xB8",
		};
	case MessageBubbleStyle::CatDog:
		return {
			.outBg = QColor(0xb3, 0xe5, 0xfc),
			.inBg = QColor(0xe1, 0xf5, 0xfe),
			.outFg = QColor(0x01, 0x57, 0x9b),
			.inFg = QColor(0x01, 0x57, 0x9b),
			.outDate = QColor(0x02, 0x77, 0xbd),
			.inDate = QColor(0x02, 0x77, 0xbd),
			.outLink = QColor(0x01, 0x57, 0x9b),
			.inLink = QColor(0x01, 0x57, 0x9b),
			.emoji = "\xF0\x9F\x90\xB6",
		};
	case MessageBubbleStyle::Facepalm:
		return {
			.outBg = QColor(0xd1, 0xc4, 0xe9),
			.inBg = QColor(0xed, 0xe7, 0xf6),
			.outFg = QColor(0x31, 0x1b, 0x92),
			.inFg = QColor(0x31, 0x1b, 0x92),
			.outDate = QColor(0x45, 0x27, 0xa0),
			.inDate = QColor(0x45, 0x27, 0xa0),
			.outLink = QColor(0x31, 0x1b, 0x92),
			.inLink = QColor(0x31, 0x1b, 0x92),
			.emoji = "\xF0\x9F\xA4\xA6",
		};
	case MessageBubbleStyle::InLove:
		return {
			.outBg = QColor(0xff, 0xcd, 0xd2),
			.inBg = QColor(0xff, 0xeb, 0xee),
			.outFg = QColor(0xb7, 0x1c, 0x1c),
			.inFg = QColor(0xb7, 0x1c, 0x1c),
			.outDate = QColor(0xc6, 0x28, 0x28),
			.inDate = QColor(0xc6, 0x28, 0x28),
			.outLink = QColor(0xb7, 0x1c, 0x1c),
			.inLink = QColor(0xb7, 0x1c, 0x1c),
			.emoji = "\xE2\x9D\xA4",
		};
	default:
		return {};
	}
}

} // namespace

void Apply(Ui::ChatStyle &style) {
	const auto colors = PaletteFor(
		AyuSettings::getInstance().messageBubbleStyle());
	if (!colors.outBg.isValid()) {
		return;
	}
	const auto set = [&](const char *name, const QColor &color) {
		style.setColor(
			QLatin1String(name, int(std::strlen(name))),
			color);
	};
	set("msgOutBg", colors.outBg);
	set("msgOutBgSelected", Selected(colors.outBg));
	set("msgInBg", colors.inBg);
	set("msgInBgSelected", Selected(colors.inBg));
	set("historyTextOutFg", colors.outFg);
	set("historyTextOutFgSelected", colors.outFg);
	set("historyTextInFg", colors.inFg);
	set("historyTextInFgSelected", colors.inFg);
	set("msgOutMonoFg", colors.outFg);
	set("msgInMonoFg", colors.inFg);
	set("msgOutDateFg", colors.outDate);
	set("msgOutDateFgSelected", colors.outDate);
	set("msgInDateFg", colors.inDate);
	set("msgInDateFgSelected", colors.inDate);
	set("mediaOutFg", colors.outDate);
	set("mediaInFg", colors.inDate);
	set("historyLinkOutFg", colors.outLink);
	set("historyLinkOutFgSelected", colors.outLink);
	set("historyLinkInFg", colors.inLink);
	set("historyLinkInFgSelected", colors.inLink);
	set("historyFileNameOutFg", colors.outFg);
	set("historyFileNameInFg", colors.inFg);
	set("msgFileThumbLinkOutFg", colors.outLink);
	set("msgFileThumbLinkInFg", colors.inLink);
}

QString Decoration(MessageBubbleStyle style) {
	const auto emoji = PaletteFor(style).emoji;
	return emoji ? QString::fromUtf8(emoji) : QString();
}

} // namespace AyuFeatures::BubbleStyles
