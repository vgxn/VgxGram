// This is the source code of VgxGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
#include "ayu/features/bubbles/bubble_styles.h"
#include "history/history_item.h"
#include "history/history.h"
#include "main/main_session.h"
#include "data/data_peer.h"
#include "core/application.h"
#include "settings.h"
#include <QtCore/QBuffer>
#include <QtCore/QDir>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtCore/QSaveFile>
#include <QtCore/QTimer>
#include <QtCore/QUuid>
#include <QtCore/QXmlStreamReader>
#include <QtGui/QImageReader>
#include <QtSvg/QSvgRenderer>
#include <QtWidgets/QApplication>
#include <QtWidgets/QFileDialog>
#include <QtWidgets/QMessageBox>

#include "ayu/ayu_settings.h"
#include "ui/chat/chat_style.h"
#include <QtGui/QLinearGradient>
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
constexpr auto kDecorationOverflow = 14;

struct Palette {
	QColor bg;
	QColor fg;
	QColor date;
	QColor link;
	QColor border;
	QColor accent;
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
			.accent = QColor(0x7b, 0x2c, 0xbf),
		};
	case S::DuckFrog:
		return {
			.bg = QColor(0xfa, 0xeb, 0xc2),
			.fg = QColor(0x26, 0x1b, 0x11),
			.date = QColor(0x86, 0x57, 0x29),
			.link = QColor(0xf5, 0x7f, 0x17),
			.border = QColor(0xf5, 0x7f, 0x17),
			.accent = QColor(0xf5, 0x7f, 0x17),
		};
	case S::BuffCat:
		return {
			.bg = QColor(0xff, 0xcc, 0x80),
			.fg = QColor(0x4e, 0x34, 0x2e),
			.date = QColor(0xe6, 0x51, 0x00),
			.link = QColor(0xbf, 0x36, 0x0c),
			.border = QColor(0xd8, 0x43, 0x15),
			.accent = QColor(0xd8, 0x43, 0x15),
		};
	case S::Capybara:
		return {
			.bg = QColor(0xd7, 0xcc, 0xc8),
			.fg = QColor(0x3e, 0x27, 0x23),
			.date = QColor(0x6d, 0x4c, 0x41),
			.link = QColor(0x4e, 0x34, 0x2e),
			.border = QColor(0x79, 0x55, 0x48),
			.accent = QColor(0x79, 0x55, 0x48),
		};
	case S::Frog:
		return {
			.bg = QColor(0xc8, 0xe6, 0xc9),
			.fg = QColor(0x1b, 0x5e, 0x20),
			.date = QColor(0x2e, 0x7d, 0x32),
			.link = QColor(0x1b, 0x5e, 0x20),
			.border = QColor(0x2e, 0x7d, 0x32),
			.accent = QColor(0x2e, 0x7d, 0x32),
		};
	case S::CatDog:
		return {
			.bg = QColor(0xb3, 0xe5, 0xfc),
			.fg = QColor(0x01, 0x57, 0x9b),
			.date = QColor(0x02, 0x77, 0xbd),
			.link = QColor(0x01, 0x57, 0x9b),
			.border = QColor(0x02, 0x77, 0xbd),
			.accent = QColor(0x02, 0x77, 0xbd),
		};
	case S::Facepalm:
		// Dark bubble with a thin gold frame and purple corner accents,
		// like the TikTok bubble style.
		return {
			.bg = QColor(0x2b, 0x2b, 0x2e),
			.fg = QColor(0xf1, 0xed, 0xe3),
			.date = QColor(0xd9, 0xb4, 0x5c),
			.link = QColor(0xe6, 0xc4, 0x74),
			.border = QColor(0xc7, 0xa1, 0x45),
			.accent = QColor(0x62, 0x2f, 0xc9),
		};
	case S::InLove:
		return {
			.bg = QColor(0xff, 0xcd, 0xd2),
			.fg = QColor(0xb7, 0x1c, 0x1c),
			.date = QColor(0xc6, 0x28, 0x28),
			.link = QColor(0xb7, 0x1c, 0x1c),
			.border = QColor(0xc6, 0x28, 0x28),
			.accent = QColor(0xc6, 0x28, 0x28),
		};
	default:
		return {};
	}
}

} // namespace

namespace {
using S = MessageBubbleStyle;

void DrawFrame(QPainter &p, QRectF box, S id, bool selected) {
	p.save();
	p.setRenderHint(QPainter::Antialiasing);
	if (id == S::Default) {
		p.setPen(Qt::NoPen);
		p.setBrush(QColor(43, 91, 242));
		p.drawRoundedRect(box, 19, 19);
		p.restore();
		return;
	}
	const auto c = PaletteFor(id);
	const auto dark = id == S::Facepalm;
	const auto gold = id == S::DuckFrog || dark;
	const auto edge = gold ? QColor(226, 169, 56) : c.border;
	const auto ink = edge.darker(175);
	const auto radius = dark ? 2.5 : (id == S::InLove ? 10. : 6.);
	auto rim = QLinearGradient(box.topLeft(), box.bottomLeft());
	rim.setColorAt(0, edge.lighter(136));
	rim.setColorAt(.52, edge);
	rim.setColorAt(1, edge.darker(125));
	p.setPen(QPen(ink, .85));
	p.setBrush(rim);
	p.drawRoundedRect(box, radius, radius);
	p.setPen(QPen(dark ? c.accent : ink, .65));
	p.setBrush(selected ? Selected(c.bg) : c.bg);
	p.drawRoundedRect(box.adjusted(2,2,-2,-2),radius-2,radius-2);
	const auto line = QColor(66, 37, 34);
	const auto cream = QColor(255, 244, 211);
	const auto blush = QColor(255, 142, 130);
	const auto oval = [&](double x,double y,double a,double b,QColor fill,bool outline=false) {
		p.setPen(outline ? QPen(line,.85) : QPen(Qt::NoPen));
		p.setBrush(fill);
		p.drawEllipse(QPointF(x,y),a,b);
	};
	const auto poly = [&](std::initializer_list<QPointF> pts,QColor fill) {
		p.setPen(QPen(line,.7,Qt::SolidLine,Qt::RoundCap,Qt::RoundJoin));
		p.setBrush(fill);
		p.drawPolygon(pts.begin(), int(pts.size()));
	};
	const auto heart = [&](QColor fill) {
		QPainterPath path;
		path.moveTo(0,6);
		path.cubicTo(-14,-2,-5,-10,0,-5);
		path.cubicTo(5,-10,14,-2,0,6);
		p.setPen(QPen(ink,.9));
		p.setBrush(fill);
		p.drawPath(path);
		oval(-3,-3,1.4,.8,Qt::white);
	};
	const auto animal = [&](S kind) {
		const auto frog = kind == S::Frog;
		const auto cat = kind == S::BuffCat;
		const auto dog = kind == S::CatDog;
		const auto duck = kind == S::DuckFrog;
		const auto fur = frog ? QColor(141,210,91) : duck ? QColor(255,209,61)
			: cat ? QColor(254,165,74) : dog ? cream : QColor(193,133,86);
		if (cat) {
			poly({{-8,-2},{-7,-10},{-1,-6},{7,-10},{8,-2}},fur);
		} else if (!duck) {
			for (int i : {-1,1}) oval(i*5,-5,3,3,fur,true);
		}
		oval(0,0,8.4,6.6,fur,true);
		for (int i : {-1,1}) {
			if (dog) oval(i*7,-2,2.7,5,QColor(145,81,49),true);
			if (frog) oval(i*4,-5,2.8,2.6,cream);
			const auto eye = frog ? -5. : -1.6;
			oval(i*3.8,eye,1.15,1.55,line);
			oval(i*3.8-.3,eye-.5,.4,.45,Qt::white);
			oval(i*5.2,1.5,1.35,.8,blush);
			oval(i*4.8,6,2,1.6,fur,true);
		}
		if (duck) {
			oval(0,1.8,3.8,1.7,QColor(255,135,30),true);
		} else if (frog) {
			p.setPen(QPen(line,1.));
			p.setBrush(Qt::NoBrush);
			p.drawArc(QRectF(-3,-2,6,5),200*16,140*16);
		} else {
			oval(0,2,3.7,2.5,cream);
			oval(0,.8,1.5,1,line);
			oval(0,2.7,.55,.65,line);
		}
	};
	for (int side : {0,1}) {
		p.save();
		const auto top = (id == S::DuckFrog || id == S::CatDog) ? side : !side;
		p.translate(side ? box.right()-4 : box.left()+2,
			top ? box.top()+1 : box.bottom()-2);
		const auto size = side ? .69 : .94;
		p.scale(size,size);
		if (id == S::InLove) {
			p.rotate(side ? 18 : -20);
			heart(side ? QColor(255,115,152) : QColor(230,29,76));
		} else if (id == S::OliviaRodrigo) {
			for (int i : {-1,1}) {
				oval(i*4,-3,4,5,QColor(175,114,230),true);
				oval(i*3,3,3,3,QColor(239,164,232),true);
				oval(i*5,-4,1.3,1.7,cream);
			}
			oval(0,0,1.4,5,line);
		} else if (dark) {
			if (!side) {
				poly({{-9,-9},{-4,-6},{0,-7},{4,-6},{9,-9},{7,3},{0,10},{-7,3}},QColor(30,27,39));
				for (int i : {-1,1}) {
					p.setPen(QPen(edge,1.1));
					p.drawLine(QPointF(i*7,-6),QPointF(i*2,3));
					p.drawLine(QPointF(i*6,-1),QPointF(i*2,1));
					p.drawLine(QPointF(i*5,4),QPointF(0,8));
				}
			} else {
				poly({{-6,0},{0,-7},{6,0},{0,6}},c.accent);
			}
		} else if (id == S::DuckFrog || id == S::CatDog) {
			animal(id == S::DuckFrog ? (side ? S::Frog : id) : (side ? id : S::BuffCat));
		} else if (!side) {
			animal(id);
		} else if (id == S::Capybara) {
			oval(0,0,6,5,QColor(255,161,40),true);
			oval(2,-5,3,1.7,QColor(98,159,58),true);
		} else if (id == S::BuffCat) {
			p.rotate(-30);
			p.fillRect(QRectF(-8,-1,16,2),line);
			for (int i : {-1,1}) p.fillRect(QRectF(i*6-2,-5,4,10),line);
		} else {
			for (int i=0;i<5;++i) {
				oval(0,-4,2.6,4,cream,true);
				p.rotate(72);
			}
			oval(0,0,3,3,QColor(255,187,48));
		}
		p.restore();
	}
	p.restore();
}
} // namespace

namespace {
struct Pack {
	QString name;
	Palette colors;
	QImage frame;
	QImage background;
	std::array<QImage,4> corners;
	int inset = 0;
	bool motion = false;
};

QImage Decode(const QString &source) {
	const auto raw = QByteArray::fromBase64(source.toLatin1(),
		QByteArray::AbortOnBase64DecodingErrors);
	if (raw.isEmpty() || raw.size() > 512*1024) return {};
	if (raw.trimmed().startsWith("<svg")) {
		// Allow only self-contained vector primitives.
		QXmlStreamReader xml(raw);
		auto count = 0;
		while (!xml.atEnd()) {
			xml.readNext();
			if (xml.isDTD() || xml.isProcessingInstruction()) return {};
			if (!xml.isStartElement()) continue;
			const auto tag = xml.name().toString();
			static const auto tags = QStringList{
				u"svg"_q,u"g"_q,u"rect"_q,u"circle"_q,u"ellipse"_q,u"line"_q,
				u"path"_q,u"polygon"_q,u"polyline"_q};
			if (!tags.contains(tag) || ++count > 512) return {};
			for (const auto &a : xml.attributes()) {
				if (a.name() == u"href" || a.name() == u"style"
					|| a.value().contains(u"url", Qt::CaseInsensitive)) return {};
			}
		}
		if (xml.hasError()) return {};
		QSvgRenderer svg(raw);
		const auto size = svg.defaultSize();
		if (!svg.isValid() || size.isEmpty() || size.width()>512 || size.height()>512) return {};
		QImage image(size,QImage::Format_ARGB32_Premultiplied);
		image.fill(Qt::transparent);
		QPainter p(&image);
		svg.render(&p);
		return image;
	}
	QBuffer buffer;
	buffer.setData(raw);
	buffer.open(QIODevice::ReadOnly);
	QImageReader reader(&buffer);
	const auto format = reader.format();
	if (format != "png" && format != "webp") return {};
	const auto size = reader.size();
	if (size.isEmpty() || size.width()>512 || size.height()>512) return {};
	return reader.read().convertToFormat(QImage::Format_ARGB32_Premultiplied);
}

bool Parse(const QJsonObject &o, Pack &pack) {
	pack.name = o.value(u"name"_q).toString().simplified();
	if (o.value(u"version"_q).toInt()!=2 || pack.name.isEmpty()
		|| pack.name.size()>36 || pack.name.contains(u'&')) return false;
	const auto color = [&](QString field) { return QColor(o.value(field).toString()); };
	pack.colors = { color(u"backgroundColor"_q),color(u"text"_q),
		color(u"date"_q),color(u"link"_q),color(u"border"_q),color(u"border"_q) };
	for (const auto &c : {pack.colors.bg,pack.colors.fg,pack.colors.date,
			pack.colors.link,pack.colors.border}) {
		if (!c.isValid() || c.alpha()!=255) return false;
	}
	pack.motion = o.value(u"animate"_q).toBool();
	pack.inset = o.value(u"inset"_q).toInt();
	const auto load = [&](QString key,QImage &target) {
		if (!o.contains(key)) return true;
		target = Decode(o.value(key).toString());
		return !target.isNull();
	};
	if (!load(u"frame"_q,pack.frame) || !load(u"background"_q,pack.background)) return false;
	if (!pack.frame.isNull() && (pack.inset<1 || 2LL*pack.inset>=
			std::min(pack.frame.width(),pack.frame.height()))) return false;
	return load(u"topLeft"_q,pack.corners[0]) && load(u"topRight"_q,pack.corners[1])
		&& load(u"bottomLeft"_q,pack.corners[2]) && load(u"bottomRight"_q,pack.corners[3]);
}

QString Root() {
	return cWorkingDir() + u"tdata/ayu/bubbles2/"_q;
}

bool Save(const QString &name, const QJsonObject &o) {
	if (!QDir().mkpath(Root())) return false;
	QSaveFile file(Root()+name);
	const auto bytes = QJsonDocument(o).toJson(QJsonDocument::Compact);
	return file.open(QIODevice::WriteOnly) && file.write(bytes)==bytes.size() && file.commit();
}

QJsonObject Read(const QString &path) {
	QFile file(path);
	if (!file.open(QIODevice::ReadOnly) || file.size()>4*1024*1024) return {};
	return QJsonDocument::fromJson(file.read(4*1024*1024)).object();
}

struct Library {
	QJsonObject prefs;
	QMap<QString,Pack> packs;
	rpl::event_stream<> changes;
	QHash<const void*,std::function<void()>> pending;
	Library() : prefs(Read(Root()+u"settings.json"_q)) {
		const auto files = QDir(Root()).entryList({u"*.vgxbubble"_q},QDir::Files);
		for (const auto &file : files) {
			Pack pack;
			if (packs.size()>=16) break;
			if (Parse(Read(Root()+file),pack)) packs.insert(file,pack);
		}
	}
};
Library &LibraryData() {
	static Library data;
	return data;
}

Palette Colors(const QString &id) {
	if (id.endsWith(u".vgxbubble"_q)) return LibraryData().packs.value(id).colors;
	return PaletteFor(S(id.toInt()));
}

void Nine(QPainter &p,QRectF box,const QImage &image,int inset) {
	const auto n = std::min({inset/2., box.width()/2., box.height()/2.});
	const double x[] = {box.left(),box.left()+n,box.right()-n,box.right()};
	const double y[] = {box.top(),box.top()+n,box.bottom()-n,box.bottom()};
	const int u[] = {0,inset,image.width()-inset,image.width()};
	const int v[] = {0,inset,image.height()-inset,image.height()};
	for (int j=0;j!=3;++j) for (int i=0;i!=3;++i) {
		p.drawImage(QRectF(x[i],y[j],x[i+1]-x[i],y[j+1]-y[j]),image,
			QRectF(u[i],v[j],u[i+1]-u[i],v[j+1]-v[j]));
	}
}
} // namespace

QString ChatKey(const HistoryItem *item) {
	return QString::number(item->history()->session().uniqueId()) + u'/'
		+ QString::number(item->history()->peer->id.value);
}

QString Resolve(const QString &chat,bool outgoing,bool inherit) {
	const auto &lib = LibraryData();
	const auto suffix = outgoing ? u"/out"_q : u"/in"_q;
	auto id = lib.prefs.value(chat+suffix).toString();
	if (id.isEmpty() && !chat.isEmpty() && inherit) id = lib.prefs.value(suffix).toString();
	if (id.isEmpty() && (chat.isEmpty() || inherit)) {
		id = outgoing ? QString::number(int(AyuSettings::getInstance().messageBubbleStyle())) : u"0"_q;
	}
	if (id.endsWith(u".vgxbubble"_q) && !lib.packs.contains(id)) return u"0"_q;
	return id;
}

void Select(const QString &chat,bool outgoing,const QString &id) {
	auto &lib = LibraryData();
	auto prefs = lib.prefs;
	const auto key = chat+(outgoing ? u"/out"_q : u"/in"_q);
	if (id.isEmpty()) prefs.remove(key);
	else prefs.insert(key,id);
	if (!Save(u"settings.json"_q,prefs)) {
		QMessageBox::warning(nullptr,u"VgxGram"_q,u"Не удалось сохранить оформление."_q);
		return;
	}
	lib.prefs = prefs;
	lib.changes.fire({});
}

rpl::producer<> Changes() {
	return LibraryData().changes.events();
}

QMap<QString,QString> Packs() {
	QMap<QString,QString> result;
	const auto &packs = LibraryData().packs;
	for (auto i=packs.begin();i!=packs.end();++i) result.insert(i.key(),i.value().name);
	return result;
}

void Import() {
	const auto path = QFileDialog::getOpenFileName(nullptr,u"Импорт оформления"_q,
		QString(),u"VgxGram (*.vgxbubble)"_q);
	if (path.isEmpty()) return;
	auto &lib = LibraryData();
	const auto o = Read(path);
	Pack pack;
	if (!Parse(o,pack)) {
		QMessageBox::warning(nullptr,u"VgxGram"_q,u"Проверьте формат пакета v2, цвета и изображения до 512 × 512."_q);
		return;
	}
	const auto id = QUuid::createUuid().toString(QUuid::WithoutBraces)+u".vgxbubble"_q;
	for (const auto &existing : std::as_const(lib.packs)) {
		if (existing.name == pack.name) {
			QMessageBox::information(nullptr,u"VgxGram"_q,u"Название уже используется."_q);
			return;
		}
	}
	if (lib.packs.size()>=16 || !Save(id,o)) {
		QMessageBox::warning(nullptr,u"VgxGram"_q,u"Не удалось сохранить пакет. Лимит — 16 пакетов."_q);
		return;
	}
	lib.packs.insert(id,pack);
	QMessageBox::information(nullptr,u"VgxGram"_q,pack.name+u" — доступно в меню «Стиль пузыря»."_q);
}

void PaintFrame(QPainter &p,const QRect &bubble,const QString &id,bool selected,
		bool paused,const void *owner,std::function<void()> repaint) {
	const auto k = style::ConvertScale(100)/100.;
	p.save();
	p.translate(bubble.topLeft());
	p.scale(k,k);
	const auto box = QRectF(0,-3,bubble.width()/k,bubble.height()/k+6);
	auto &lib = LibraryData();
	const auto it = lib.packs.constFind(id);
	if (it==lib.packs.cend()) {
		DrawFrame(p,box,S(id.toInt()),selected);
	} else {
		const auto &pack = it.value();
		p.setRenderHint(QPainter::Antialiasing);
		p.setRenderHint(QPainter::SmoothPixmapTransform);
		QPainterPath path;
		path.addRoundedRect(box,6,6);
		p.fillPath(path,pack.colors.bg);
		if (!pack.background.isNull()) {
			p.save();
			p.setClipPath(path,Qt::IntersectClip);
			p.drawImage(box,pack.background);
			p.restore();
		}
		if (!pack.frame.isNull()) Nine(p,box,pack.frame,pack.inset);
		else p.strokePath(path,QPen(pack.colors.border,1.5));
		if (selected) p.fillPath(path,QColor(40,85,180,65));
		const auto animate = pack.motion && !paused && std::any_of(
			pack.corners.begin(),pack.corners.end(),[](const QImage &i) { return !i.isNull(); });
		const auto shift = animate ? std::sin(crl::now()*.004)*1.2 : 0.;
		for (int i=0;i<4;++i) {
			const auto &image = pack.corners[i];
			if (image.isNull()) continue;
			const auto size = QSizeF(image.size()).scaled(16,14,Qt::KeepAspectRatio);
			const auto center = QPointF((i%2) ? box.right()-2 : box.left()+2,
				(i<2 ? box.top()+1 : box.bottom()-2)+shift);
			p.drawImage(QRectF(center-QPointF(size.width()/2,size.height()/2),size),image);
		}
		if (animate && (!p.hasClipping() || !p.clipBoundingRect().isEmpty())) {
			if (lib.pending.isEmpty()) {
				QTimer::singleShot(65,qApp,[] {
					auto batch = std::exchange(LibraryData().pending,{});
					for (const auto &fn : batch) fn();
				});
			}
			lib.pending.insert(owner,std::move(repaint));
		}
	}
	p.restore();
}


const Ui::ChatStyle *PaletteForMessage(const Ui::ChatStyle *base,const QString &id,bool outgoing) {
	struct Entry {
		const Ui::ChatStyle *source = nullptr;
		int version = -1;
		QString id;
		std::unique_ptr<Ui::ChatStyle> palette;
	};
	static std::array<Entry,8> cache;
	static unsigned cursor = 0;
	static const auto cleanup = QObject::connect(qApp,&QCoreApplication::aboutToQuit,[] {
		for (auto &entry : cache) entry.palette.reset();
	});
	const auto key = id+(outgoing ? u"/out"_q : u"/in"_q);
	for (auto &entry : cache) {
		if (entry.palette && entry.source==base && entry.version==base->paletteVersion()
			&& entry.id==key) return entry.palette.get();
	}
	const auto c = Colors(id);
	if (!c.bg.isValid()) return base;
	auto &entry = cache[cursor++ % cache.size()];
	entry.id = key;
	entry.version = base->paletteVersion();
	entry.source = base;
	entry.palette = std::make_unique<Ui::ChatStyle>(base);
	const auto set = [&](const char *field,QColor color) {
		auto name = QByteArray(field);
		if (!outgoing) name.replace("Out","In");
		entry.palette->setColor(QLatin1String(name.constData(),int(name.size())),color);
	};
	set("msgOutBg",c.bg);
	set("msgOutBgSelected",Selected(c.bg));
	set("historyTextOutFg",c.fg);
	set("historyTextOutFgSelected",c.fg);
	set("msgOutMonoFg",c.fg);
	set("msgOutDateFg",c.date);
	set("msgOutDateFgSelected",c.date);
	set("mediaOutFg",c.date);
	set("historyLinkOutFg",c.link);
	set("historyLinkOutFgSelected",c.link);
	set("historyFileNameOutFg",c.fg);
	set("msgFileThumbLinkOutFg",c.link);
	return entry.palette.get();
}

int DecorationOverflow() {
	return style::ConvertScale(13);
}

} // namespace AyuFeatures::BubbleStyles
