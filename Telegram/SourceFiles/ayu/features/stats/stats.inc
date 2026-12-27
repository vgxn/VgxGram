// Included once in context_menu.cpp.
#include "ayu/features/stats/stats.h"
#include "ayu/features/stats/stats_draw.h"
#include "ui/layers/generic_box.h"
#include "styles/style_boxes.h"
#include "ui/style/style_core_scale.h"
#include "history/history_item.h"
#include "data/data_types.h"
#include <QtCore/QTimer>
#include <QtCore/QCoreApplication>
#include <map>
#include <QtCore/QPointer>
#include <QtCore/QSettings>
#include "settings.h"

namespace VgxStats {
namespace {
struct Live {
	Days days;
	bool enabled = false;
	bool complete = false;
	QDate calculated;
	QString label;
};
using Key = std::pair<uint64,uint64>;
std::map<Key,Live> Cache;
rpl::event_stream<> &Events() {
	static rpl::event_stream<> events;
	return events;
}
Key Id(PeerData *peer) {
	return {peer->session().uniqueId(),peer->id.value};
}
void Refresh(Live &live) {
	live.calculated = QDate::currentDate();
	const auto n = Calculate(live.days,live.calculated).active;
	const auto lowerBound = !live.complete && !live.days.isEmpty()
		&& live.days.firstKey().daysTo(live.calculated) <= n;
	live.label = (n>0 && live.enabled)
		? u" 🔥 "_q+QString::number(n)+(lowerBound ? u"+"_q : QString()) : QString();
}
void ScheduleDayChange() {
	static bool pending = false;
	if (pending) return;
	pending = true;
	const auto now = QDateTime::currentDateTime();
	const auto tomorrow = now.date().addDays(1).startOfDay();
	QTimer::singleShot(int(std::max<qint64>(1000,now.msecsTo(tomorrow)+500)),
		QCoreApplication::instance(),[] {
			pending = false;
			for (auto &entry : Cache) Refresh(entry.second);
			Events().fire({});
			if (!Cache.empty()) ScheduleDayChange();
		});
}
void Media(Stats &s,const MTPDmessage &m) {
	const auto media = m.vmedia();
	if (!media) return;
	if (media->type()==mtpc_messageMediaPhoto) ++s.photos;
	if (media->type()!=mtpc_messageMediaDocument) return;
	const auto doc = media->c_messageMediaDocument().vdocument();
	if (!doc || doc->type()!=mtpc_document) return;
	bool video = false;
	for (const auto &a : doc->c_document().vattributes().v) {
		if (a.type()==mtpc_documentAttributeSticker) {
			++s.stickers;
			const auto alt = qs(a.c_documentAttributeSticker().valt());
			if (!alt.isEmpty()) ++s.stickerNames[alt];
			return;
		} else if (a.type()==mtpc_documentAttributeVideo) {
			video = true;
		} else if (a.type()==mtpc_documentAttributeAudio) {
			const auto &audio = a.c_documentAttributeAudio();
			if (audio.is_voice()) {
				++s.voice;
				s.seconds += audio.vduration().v;
			}
		}
	}
	if (video) ++s.videos;
}

struct Scan : std::enable_shared_from_this<Scan> {
	Stats stats;
	PeerData *peer = nullptr;
	QPointer<Ui::RpWidget> view;
	QString status;
	int offset = 0;
	int seen = 0;
	int expected = 0;
	mtpRequestId request = 0;
	bool all = false;
	bool complete = false;
	bool closed = false;
	bool error = false;
	rpl::variable<QString> action{u"Вся история"_q};
	rpl::variable<QString> toggle{u"Огонёк"_q};

	void publish() {
		if (!view || closed) return;
		if (complete || !all || error) {
			auto &live = Cache[Id(peer)];
			if (complete || live.days.isEmpty()) {
				live.days = stats.days;
				live.complete = complete;
			}
			else for (auto i=stats.days.begin();i!=stats.days.end();++i) {
				live.days[i.key()].mask |= i.value().mask;
			}
			Refresh(live);
			Events().fire({});
		}
		action = complete ? u"Обновить"_q : error ? u"Повторить"_q
			: all ? u"Пауза"_q : u"Вся история"_q;
		status = error ? u"Загрузка прервана · доступно "_q+QString::number(seen)
			: complete ? u"Вся доступная история"_q
			: (all ? u"Загрузка · "_q : u"Выборка · "_q)+QString::number(seen)
				+(expected ? u" из "_q+QString::number(expected) : u" записей"_q);
		view->update();
	}
	void fetch() {
		if (closed || request || !view || complete) return;
		const auto weak = weak_from_this();
		request = peer->session().api().request(MTPmessages_GetHistory(
			peer->input(),MTP_int(offset),MTP_int(0),MTP_int(0),MTP_int(100),
			MTP_int(0),MTP_int(0),MTP_long(0))).done([weak](const MTPmessages_Messages &result) {
			const auto self = weak.lock();
			if (!self || self->closed || !self->view) return;
			self->request = 0;
			result.match([&](const MTPDmessages_messages &data) {
				self->page(data.vmessages().v,true);
			},[&](const MTPDmessages_messagesSlice &data) {
				self->expected = data.vcount().v;
				self->page(data.vmessages().v,false);
			},[&](const auto &) {
				self->error = true;
				self->publish();
			});
		}).fail([weak] {
			if (const auto self = weak.lock()) {
				self->request = 0;
				self->error = true;
				self->publish();
			}
		}).send();
	}
	void page(const QVector<MTPMessage> &list,bool last) {
		const auto previous = offset;
		for (const auto &message : list) {
			const auto id = IdFromMessage(message).bare;
			if (id<=0 || (offset && id>=offset)) continue;
			offset = int(id);
			++seen;
			if (message.type()!=mtpc_message) continue;
			const auto &m = message.c_message();
			stats.add(m.vdate().v,m.is_out(),qs(m.vmessage()));
			Media(stats,m);
		}
		complete = last || list.isEmpty();
		error = !list.isEmpty() && previous==offset;
		if (error) complete = false;
		publish();
		if (all && !error && !complete && view) {
			QTimer::singleShot(400,view.data(),[weak=weak_from_this()] {
				if (const auto self=weak.lock(); self && self->all && !self->error) self->fetch();
			});
		}
	}
	void click() {
		const auto retry = error;
		if (complete) {
			stats = Stats();
			seen = expected = offset = 0;
			complete = all = false;
		} else if (!error) {
			all = !all;
		}
		error = false;
		publish();
		if (retry || all || !offset) fetch();
		else if (!request) {
			action = u"Продолжить"_q;
		}
	}
};
} // namespace

rpl::producer<> Changed() { return Events().events(); }

QString Badge(PeerData *peer) {
	if (!peer || !peer->isUser()) return {};
	const auto i = Cache.find(Id(peer));
	if (i==Cache.end() || !i->second.enabled) return {};
	auto &live = i->second;
	if (live.calculated!=QDate::currentDate()) Refresh(live);
	return live.label;
}
void Observe(not_null<HistoryItem*> item) {
	if (!item->isRegular() || item->id.bare<=0) return;
	const auto i=Cache.find(Id(item->history()->peer));
	if (i==Cache.end()) return;
	auto &live=i->second;
	auto &day=live.days[QDateTime::fromSecsSinceEpoch(item->date()).date()];
	const auto old=day.mask;
	day.mark(item->out());
	if (old!=day.mask) {
		Refresh(live);
		Events().fire({});
	}
}
void Show(not_null<Window::SessionController*> controller,not_null<PeerData*> peer) {
	controller->show(Box([=](not_null<Ui::GenericBox*> box) {
		box->setTitle(rpl::single(u"Статистика переписки"_q));
		box->setWidth(style::ConvertScale(430));
		const auto scan = std::make_shared<Scan>();
		scan->peer = peer;
		const auto canvas = box->addRow(object_ptr<Ui::RpWidget>(box),QMargins());
		scan->view = canvas;
		scan->status = u"Загружаем последние 100 записей…"_q;
		canvas->resize(style::ConvertScale(400),style::ConvertScale(1120));
		canvas->paintRequest() | rpl::on_next([=] {
			QPainter p(canvas);
			const auto scale = std::min(canvas->width()/400.,style::ConvertScale(100)/100.);
			p.translate((canvas->width()-400*scale)/2.,0.);
			p.scale(scale,scale);
			Draw(p,scan->stats,scan->status,scan->complete,
				st::windowFg->c,st::windowActiveTextFg->c,QDate::currentDate());
		},canvas->lifetime());
		const auto key = Id(peer);
		const auto toggle = [=](bool flip) {
			auto &live=Cache[key];
			QSettings prefs(cWorkingDir()+u"tdata/vgx_stats.ini"_q,QSettings::IniFormat);
			const auto field = QString::number(key.first)+u"/"_q+QString::number(key.second);
			live.enabled = flip ? !live.enabled : prefs.value(field,true).toBool();
			if (flip) prefs.setValue(field,live.enabled);
			scan->toggle = live.enabled ? u"Скрыть 🔥"_q : u"Показать 🔥"_q;
			Refresh(live);
			Events().fire({});
		};
		toggle(false);
		ScheduleDayChange();
		box->addButton(scan->action.value(),[=] { scan->click(); });
		box->addButton(scan->toggle.value(),[=] { toggle(true); });
		box->addButton(rpl::single(u"Закрыть"_q),[=] { box->closeBox(); });
		box->boxClosing() | rpl::on_next([=] {
			scan->closed = true;
			if (scan->request) peer->session().api().request(scan->request).cancel();
		},box->lifetime());
		scan->fetch();
	}));
}
} // namespace VgxStats
