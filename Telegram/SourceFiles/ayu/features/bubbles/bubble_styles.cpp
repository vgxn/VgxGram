// This is the source code of VgxGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
#include "ayu/features/bubbles/bubble_styles.h"

#include "ayu/ayu_settings.h"
#include "ui/chat/chat_style.h"
#include "ui/emoji_config.h"
#include "ui/style/style_core_scale.h"

#include <QtCore/QPointF>
#include <QtCore/QString>
#include <QtGui/QColor>
#include <QtGui/QPainter>
#include <QtGui/QPainterPath>
#include <QtGui/QPen>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>

namespace AyuFeatures::BubbleStyles {
namespace {

// Maximum amount of pixels the style decoration sticks out above the bubble.
constexpr auto kDecorationOverflow = 10;

struct Palette {
	QColor bg;
	QColor fg;
	QColor date;
	QColor link;
	QColor border;
	QColor sparkle;
	const char *emoji = nullptr;
	const char *extra = nullptr;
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
			.border = QColor(0xc2, 0x18, 0x5b),
			.sparkle = QColor(0xff, 0xe4, 0xf0),
			.emoji = "\xF0\x9F\x8C\xB8",
			.extra = "\xE2\x9C\xA8",
		};
	case S::DuckFrog:
		return {
			.bg = QColor(0xff, 0xf5, 0x9d),
			.fg = QColor(0x5d, 0x40, 0x37),
			.date = QColor(0xf9, 0xa8, 0x25),
			.link = QColor(0xf5, 0x7f, 0x17),
			.border = QColor(0xf5, 0x7f, 0x17),
			.sparkle = QColor(0xff, 0xfd, 0xe7),
			.emoji = "\xF0\x9F\xA6\x86",
			.extra = "\xF0\x9F\x90\xB8",
		};
	case S::BuffCat:
		return {
			.bg = QColor(0xff, 0xcc, 0x80),
			.fg = QColor(0x4e, 0x34, 0x2e),
			.date = QColor(0xe6, 0x51, 0x00),
			.link = QColor(0xbf, 0x36, 0x0c),
			.border = QColor(0xd8, 0x43, 0x15),
			.sparkle = QColor(0xff, 0xec, 0xd1),
			.emoji = "\xF0\x9F\x90\xB1",
			.extra = "\xF0\x9F\x92\xAA",
		};
	case S::Capybara:
		return {
			.bg = QColor(0xd7, 0xcc, 0xc8),
			.fg = QColor(0x3e, 0x27, 0x23),
			.date = QColor(0x6d, 0x4c, 0x41),
			.link = QColor(0x4e, 0x34, 0x2e),
			.border = QColor(0x79, 0x55, 0x48),
			.sparkle = QColor(0xf3, 0xec, 0xe7),
			.emoji = "\xF0\x9F\xA6\xAB",
			.extra = "\xF0\x9F\x8D\x8A",
		};
	case S::Frog:
		return {
			.bg = QColor(0xc8, 0xe6, 0xc9),
			.fg = QColor(0x1b, 0x5e, 0x20),
			.date = QColor(0x2e, 0x7d, 0x32),
			.link = QColor(0x1b, 0x5e, 0x20),
			.border = QColor(0x2e, 0x7d, 0x32),
			.sparkle = QColor(0xe8, 0xf5, 0xe9),
			.emoji = "\xF0\x9F\x90\xB8",
			.extra = "\xF0\x9F\x8D\x80",
		};
	case S::CatDog:
		return {
			.bg = QColor(0xb3, 0xe5, 0xfc),
			.fg = QColor(0x01, 0x57, 0x9b),
			.date = QColor(0x02, 0x77, 0xbd),
			.link = QColor(0x01, 0x57, 0x9b),
			.border = QColor(0x02, 0x77, 0xbd),
			.sparkle = QColor(0xe1, 0xf5, 0xfe),
			.emoji = "\xF0\x9F\x90\xB6",
			.extra = "\xF0\x9F\x90\xB1",
		};
	case S::Facepalm:
		return {
			.bg = QColor(0xd1, 0xc4, 0xe9),
			.fg = QColor(0x31, 0x1b, 0x92),
			.date = QColor(0x45, 0x27, 0xa0),
			.link = QColor(0x31, 0x1b, 0x92),
			.border = QColor(0x45, 0x27, 0xa0),
			.sparkle = QColor(0xed, 0xe7, 0xf6),
			.emoji = "\xF0\x9F\xA4\xA6",
			.extra = "\xF0\x9F\x92\xAB",
		};
	case S::InLove:
		return {
			.bg = QColor(0xff, 0xcd, 0xd2),
			.fg = QColor(0xb7, 0x1c, 0x1c),
			.date = QColor(0xc6, 0x28, 0x28),
			.link = QColor(0xb7, 0x1c, 0x1c),
			.border = QColor(0xc6, 0x28, 0x28),
			.sparkle = QColor(0xff, 0xeb, 0xee),
			.emoji = "\xE2\x9D\xA4",
			.extra = "\xF0\x9F\x92\x95",
		};
	default:
		return {};
	}
}

[[nodiscard]] qreal RadiusOf(Ui::BubbleCornerRounding corner) {
	using C = Ui::BubbleCornerRounding;
	switch (corner) {
	case C::Large:
	case C::Tail:
		return Ui::BubbleRadiusLarge();
	case C::Small:
		return Ui::BubbleRadiusSmall();
	default:
		return 0.;
	}
}

[[nodiscard]] QPainterPath RoundedPath(
		const QRectF &r,
		qreal topLeft,
		qreal topRight,
		qreal bottomRight,
	qreal bottomLeft) {
	const auto clampRadius = [&](qreal radius) {
		return std::clamp(radius, 0., std::min(r.width(), r.height()) / 2.);
	};
	const auto tl = clampRadius(topLeft);
	const auto tr = clampRadius(topRight);
	const auto br = clampRadius(bottomRight);
	const auto bl = clampRadius(bottomLeft);

	auto path = QPainterPath();
	path.moveTo(r.left() + tl, r.top());
	path.lineTo(r.right() - tr, r.top());
	if (tr > 0.) {
		path.arcTo(
			QRectF(r.right() - 2 * tr, r.top(), 2 * tr, 2 * tr),
			90., -90.);
	} else {
		path.lineTo(r.right(), r.top());
	}
	path.lineTo(r.right(), r.bottom() - br);
	if (br > 0.) {
		path.arcTo(
			QRectF(r.right() - 2 * br, r.bottom() - 2 * br, 2 * br, 2 * br),
			0., -90.);
	} else {
		path.lineTo(r.right(), r.bottom());
	}
	path.lineTo(r.left() + bl, r.bottom());
	if (bl > 0.) {
		path.arcTo(
			QRectF(r.left(), r.bottom() - 2 * bl, 2 * bl, 2 * bl),
			-90., -90.);
	} else {
		path.lineTo(r.left(), r.bottom());
	}
	path.lineTo(r.left(), r.top() + tl);
	if (tl > 0.) {
		path.arcTo(
			QRectF(r.left(), r.top(), 2 * tl, 2 * tl),
			180., -90.);
	} else {
		path.lineTo(r.left(), r.top());
	}
	path.closeSubpath();
	return path;
}

void DrawEmoji(
		QPainter &p,
		EmojiPtr emoji,
		qreal x,
		qreal y,
		qreal size) {
	if (!emoji) {
		return;
	}
	const auto sprite = Ui::Emoji::GetSizeLarge();
	const auto base = std::max(1., qreal(sprite) / style::DevicePixelRatio());
	p.save();
	p.setRenderHint(QPainter::SmoothPixmapTransform, true);
	p.translate(x, y);
	p.scale(size / base, size / base);
	Ui::Emoji::Draw(p, emoji, sprite, 0, 0);
	p.restore();
}

void DrawEmoji(
		QPainter &p,
		const char *utf8,
		qreal x,
		qreal y,
		qreal size) {
	if (!utf8) {
		return;
	}
	const auto emoji = Ui::Emoji::Find(QString::fromUtf8(utf8));
	if (emoji) {
		DrawEmoji(p, emoji, x, y, size);
	}
}

void DrawSparkle(QPainter &p, QPointF c, qreal r, const QColor &color) {
	const auto inner = r * 0.30;
	auto path = QPainterPath();
	path.moveTo(c.x(), c.y() - r);
	path.quadTo(
		c.x() + inner * 0.6, c.y() - inner,
		c.x() + r, c.y());
	path.quadTo(
		c.x() + inner, c.y() + inner * 0.6,
		c.x(), c.y() + r);
	path.quadTo(
		c.x() - inner * 0.6, c.y() + inner,
		c.x() - r, c.y());
	path.quadTo(
		c.x() - inner, c.y() - inner * 0.6,
		c.x(), c.y() - r);
	path.closeSubpath();
	p.fillPath(path, color);
}

void DrawDiamond(QPainter &p, QPointF c, qreal r, const QColor &color) {
	auto path = QPainterPath();
	path.moveTo(c.x(), c.y() - r);
	path.lineTo(c.x() + r, c.y());
	path.lineTo(c.x(), c.y() + r);
	path.lineTo(c.x() - r, c.y());
	path.closeSubpath();
	p.fillPath(path, color);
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
		const Ui::BubbleRounding &rounding,
		int outerWidth) {
	if (bubble.isEmpty()) {
		return;
	}
	const auto colors = PaletteFor(
		AyuSettings::getInstance().messageBubbleStyle());
	if (!colors.bg.isValid() || !colors.border.isValid()) {
		return;
	}

	const auto rect = QRectF(bubble);
	const auto tl = RadiusOf(rounding.topLeft);
	const auto tr = RadiusOf(rounding.topRight);
	const auto br = RadiusOf(rounding.bottomRight);
	const auto bl = RadiusOf(rounding.bottomLeft);

	p.save();
	p.setRenderHint(QPainter::Antialiasing, true);

	// 1. Outer theme border.
	const auto outerInset = 2.2;
	const auto outerRect = rect.adjusted(
		outerInset, outerInset, -outerInset, -outerInset);
	const auto outerWidthPen = 2.4;
	auto outerPen = QPen(colors.border, outerWidthPen);
	outerPen.setJoinStyle(Qt::RoundJoin);
	outerPen.setCapStyle(Qt::RoundCap);
	p.setPen(outerPen);
	p.setBrush(Qt::NoBrush);
	p.drawPath(RoundedPath(
		outerRect,
		std::max(0., tl - outerInset),
		std::max(0., tr - outerInset),
		std::max(0., br - outerInset),
		std::max(0., bl - outerInset)));

	// 2. Inner thin frame line.
	const auto innerInset = 5.6;
	const auto innerRect = rect.adjusted(
		innerInset, innerInset, -innerInset, -innerInset);
	const auto innerRadii = std::array<qreal, 4>{
		std::max(0., tl - innerInset),
		std::max(0., tr - innerInset),
		std::max(0., br - innerInset),
		std::max(0., bl - innerInset),
	};
	if (innerRect.width() > 8. && innerRect.height() > 8.) {
		auto innerPen = QPen(colors.border, 1.0);
		innerPen.setJoinStyle(Qt::RoundJoin);
		auto lineColor = colors.border;
		lineColor.setAlphaF(0.55);
		innerPen.setColor(lineColor);
		p.setPen(innerPen);
		p.drawPath(RoundedPath(
			innerRect,
			innerRadii[0],
			innerRadii[1],
			innerRadii[2],
			innerRadii[3]));

		// Corner ornaments: a small gem on each inner-line corner.
		const auto diag = 0.7071;
		const auto gem = [&](qreal radius, QPointF cornerCenter, qreal sx, qreal sy) {
			const auto offset = radius * diag;
			DrawDiamond(
				p,
				QPointF(cornerCenter.x() + sx * offset, cornerCenter.y() + sy * offset),
				2.3,
				colors.border);
		};
		gem(innerRadii[0],
			QPointF(innerRect.left() + innerRadii[0], innerRect.top() + innerRadii[0]),
			1., 1.);
		gem(innerRadii[1],
			QPointF(innerRect.right() - innerRadii[1], innerRect.top() + innerRadii[1]),
			-1., 1.);
		gem(innerRadii[2],
			QPointF(innerRect.right() - innerRadii[2], innerRect.bottom() - innerRadii[2]),
			-1., -1.);
		gem(innerRadii[3],
			QPointF(innerRect.left() + innerRadii[3], innerRect.bottom() - innerRadii[3]),
			1., -1.);
	}

	// 3. Characters: the main one sits on the top-left corner, half
	// overlapping the bubble; a smaller companion on the top-right corner.
	// Sizes follow the bubble height so they stay compact like in TikTok.
	const auto mainSize = std::clamp(bubble.height() * 0.80, 16., 26.);
	const auto extraSize = std::clamp(mainSize * 0.58, 11., 16.);
	const auto mainX = bubble.x() - mainSize * 0.55;
	const auto mainY = bubble.y() - mainSize * 0.22;
	auto extraX = bubble.right() - extraSize * 0.62;
	if (outerWidth > 0) {
		extraX = std::min(extraX, outerWidth - extraSize);
	}
	const auto extraY = bubble.y() - extraSize * 0.32;

	DrawEmoji(p, colors.emoji, mainX, mainY, mainSize);
	DrawEmoji(p, colors.extra, extraX, extraY, extraSize);

	// 4. Small sparkles just inside the top corners of the frame.
	const auto sparkleLeft = QPointF(
		bubble.x() + mainSize * 0.58,
		bubble.y() + 7.);
	const auto sparkleRight = QPointF(
		bubble.right() - extraSize * 0.85,
		bubble.y() + 8.);
	const auto gemBottom = QPointF(
		bubble.right() - 7.,
		bubble.bottom() - 7.);
	auto soft = colors.border;
	soft.setAlphaF(0.80);
	auto shadow = colors.border;
	shadow.setAlphaF(0.30);
	p.setPen(Qt::NoPen);
	DrawSparkle(p, sparkleLeft, 3.2, shadow);
	DrawSparkle(p, sparkleLeft, 2.4, soft);
	DrawSparkle(p, sparkleLeft, 1.1, colors.sparkle);
	DrawSparkle(p, sparkleRight, 2.7, shadow);
	DrawSparkle(p, sparkleRight, 2.0, soft);
	DrawSparkle(p, sparkleRight, 0.9, colors.sparkle);
	DrawDiamond(p, gemBottom, 1.8, soft);

	p.restore();
}

} // namespace AyuFeatures::BubbleStyles
