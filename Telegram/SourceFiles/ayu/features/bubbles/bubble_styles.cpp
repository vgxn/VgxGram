// This is the source code of VgxGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
#include "ayu/features/bubbles/bubble_styles.h"

#include "ayu/ayu_settings.h"
#include "ui/chat/chat_style.h"
#include "ui/emoji_config.h"
#include "ui/style/style_core_scale.h"

#include <QtCore/QString>
#include <QtGui/QColor>
#include <QtGui/QPainter>

#include <algorithm>
#include <cmath>
#include <cstring>

namespace AyuFeatures::BubbleStyles {
namespace {

// Maximum amount of pixels the sticker sticks out above the bubble top.
constexpr auto kDecorationOverflow = 12;

struct Palette {
	QColor bg;
	QColor fg;
	QColor date;
	QColor link;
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
	using S = MessageBubbleStyle;
	switch (style) {
	case S::OliviaRodrigo:
		return {
			.bg = QColor(0xf8, 0xbb, 0xd0),
			.fg = QColor(0x4a, 0x14, 0x8c),
			.date = QColor(0xc2, 0x18, 0x5b),
			.link = QColor(0xad, 0x14, 0x57),
			.emoji = "\xF0\x9F\x8C\xB8",
		};
	case S::DuckFrog:
		return {
			.bg = QColor(0xff, 0xf5, 0x9d),
			.fg = QColor(0x5d, 0x40, 0x37),
			.date = QColor(0xf9, 0xa8, 0x25),
			.link = QColor(0xf5, 0x7f, 0x17),
			.emoji = "\xF0\x9F\xA6\x86",
		};
	case S::BuffCat:
		return {
			.bg = QColor(0xff, 0xcc, 0x80),
			.fg = QColor(0x4e, 0x34, 0x2e),
			.date = QColor(0xe6, 0x51, 0x00),
			.link = QColor(0xbf, 0x36, 0x0c),
			.emoji = "\xF0\x9F\x90\xB1",
		};
	case S::Capybara:
		return {
			.bg = QColor(0xd7, 0xcc, 0xc8),
			.fg = QColor(0x3e, 0x27, 0x23),
			.date = QColor(0x6d, 0x4c, 0x41),
			.link = QColor(0x4e, 0x34, 0x2e),
			.emoji = "\xF0\x9F\xA6\xAB",
		};
	case S::Frog:
		return {
			.bg = QColor(0xc8, 0xe6, 0xc9),
			.fg = QColor(0x1b, 0x5e, 0x20),
			.date = QColor(0x2e, 0x7d, 0x32),
			.link = QColor(0x1b, 0x5e, 0x20),
			.emoji = "\xF0\x9F\x90\xB8",
		};
	case S::CatDog:
		return {
			.bg = QColor(0xb3, 0xe5, 0xfc),
			.fg = QColor(0x01, 0x57, 0x9b),
			.date = QColor(0x02, 0x77, 0xbd),
			.link = QColor(0x01, 0x57, 0x9b),
			.emoji = "\xF0\x9F\x90\xB6",
		};
	case S::Facepalm:
		return {
			.bg = QColor(0xd1, 0xc4, 0xe9),
			.fg = QColor(0x31, 0x1b, 0x92),
			.date = QColor(0x45, 0x27, 0xa0),
			.link = QColor(0x31, 0x1b, 0x92),
			.emoji = "\xF0\x9F\xA4\xA6",
		};
	case S::InLove:
		return {
			.bg = QColor(0xff, 0xcd, 0xd2),
			.fg = QColor(0xb7, 0x1c, 0x1c),
			.date = QColor(0xc6, 0x28, 0x28),
			.link = QColor(0xb7, 0x1c, 0x1c),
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
	if (!colors.bg.isValid()) {
		return;
	}
	const auto set = [&](const char *name, const QColor &color) {
		style.setColor(
			QLatin1String(name, int(std::strlen(name))),
			color);
	};
	// Only outgoing bubbles are styled; incoming keep the theme palette.
	set("msgOutBg", colors.bg);
	set("msgOutBgSelected", Selected(colors.bg));
	set("historyTextOutFg", colors.fg);
	set("historyTextOutFgSelected", colors.fg);
	set("msgOutMonoFg", colors.fg);
	set("msgOutDateFg", colors.date);
	set("msgOutDateFgSelected", colors.date);
	set("mediaOutFg", colors.date);
	set("historyLinkOutFg", colors.link);
	set("historyLinkOutFgSelected", colors.link);
	set("historyFileNameOutFg", colors.fg);
	set("msgFileThumbLinkOutFg", colors.link);
}

int DecorationOverflow() {
	return kDecorationOverflow;
}

void PaintOutgoingDecoration(
		QPainter &p,
		const QRect &bubble,
		int outerWidth) {
	if (bubble.isEmpty()) {
		return;
	}
	const auto colors = PaletteFor(
		AyuSettings::getInstance().messageBubbleStyle());
	if (!colors.emoji) {
		return;
	}
	const auto emoji = Ui::Emoji::Find(QString::fromUtf8(colors.emoji));
	if (!emoji) {
		return;
	}
	const auto sprite = Ui::Emoji::GetSizeLarge();
	const auto base = std::max(1, sprite / style::DevicePixelRatio());
	const auto size = std::clamp((bubble.height() + 10) / 2, 28, 38);
	// The sticker sits on the top-right corner of the bubble: a part of it
	// overlaps the bubble, the rest sticks out to the right and above.
	const auto inside = (size * 45 + 50) / 100;
	const auto above = (size * 30 + 50) / 100;
	auto x = bubble.x() + bubble.width() - inside;
	if (outerWidth > 0) {
		x = std::min(x, outerWidth - size - 2);
	}
	const auto y = bubble.y() - above;
	p.save();
	p.setRenderHint(QPainter::SmoothPixmapTransform, true);
	p.translate(x, y);
	p.scale(float64(size) / base, float64(size) / base);
	Ui::Emoji::Draw(p, emoji, sprite, 0, 0);
	p.restore();
}

} // namespace AyuFeatures::BubbleStyles
