#pragma once
#include "ayu/features/stats/stats_model.h"
#include <QtGui/QPainter>
#include <QtCore/QLocale>
#include <cmath>

namespace VgxStats {
inline void Draw(QPainter &p, const Stats &s, const QString &status, bool complete,
		QColor fg, QColor accent, QDate today) {
	const auto locale = QLocale(QLocale::Russian);
	const auto number = [&](qint64 n) { return locale.toString(n); };
	auto tint = accent;
	tint.setAlpha(26);
	auto muted = fg;
	muted.setAlpha(175);
	p.setRenderHint(QPainter::Antialiasing);
	const auto label = [&](int x,int y,int w,int size,QString text,QColor color,
			bool bold=false,bool right=false) {
		auto font = p.font();
		font.setPixelSize(size);
		font.setBold(bold);
		p.setFont(font);
		p.setPen(color);
		p.drawText(QRect(x,y,w,size+8),Qt::AlignVCenter|(right ? Qt::AlignRight : Qt::AlignLeft),
			p.fontMetrics().elidedText(text,Qt::ElideRight,w));
	};
	const auto tile = [&](int x,int y,int w,int h,QColor color,int r=10) {
		p.setPen(Qt::NoPen);
		p.setBrush(color);
		p.drawRoundedRect(QRectF(x,y,w,h),r,r);
	};
	const auto row = [&](int y,QString title,QString value) {
		label(18,y,172,13,title,muted);
		label(188,y,194,13,value,fg,true,true);
	};
	label(18,0,364,12,status,accent,true);
	if (!s.total()) {
		label(18,40,364,15,complete ? QStringLiteral("Нет обычных сообщений")
			: QStringLiteral("Статистика появится после загрузки"),fg);
		return;
	}
	const auto date = [](QDate d) {return d.toString(QStringLiteral("dd.MM.yyyy"));};
	const auto streak = Calculate(s.days,today);
	label(18,21,364,12,date(s.days.firstKey())+QStringLiteral(" — ")+date(s.days.lastKey()),muted);
	tile(16,51,368,100,tint);
	label(30,62,202,13,QStringLiteral("Серия общения"),fg,true);
	label(235,62,132,13,QStringLiteral("Рекорд"),fg,true,true);
	label(30,83,200,25,number(streak.active)+QStringLiteral(" дн."),accent,true);
	label(232,83,135,25,number(streak.best)+QStringLiteral(" дн."),fg,true,true);
	const auto mask = s.days.value(today).mask;
	label(30,120,343,12,mask==3 ? QStringLiteral("Сегодня обменялись сообщениями")
		: mask==1 ? QStringLiteral("Сегодня ждём ответ собеседника")
		: mask==2 ? QStringLiteral("Для серии сегодня нужен ваш ответ")
		: QStringLiteral("Сегодня нужно написать друг другу"),muted);
	label(18,162,208,16,QStringLiteral("Сообщения"),fg,true);
	label(217,158,165,20,number(s.total()),fg,true,true);
	tile(18,191,364,7,tint,3);
	const auto share = int(364.*s.count[1]/s.total());
	if (share) tile(18,191,share,7,accent,3);
	label(18,203,180,13,QStringLiteral("Вы   ")+number(s.count[1]),accent,true);
	label(190,203,192,13,QStringLiteral("Собеседник   ")+number(s.count[0]),fg,true,true);
	label(18,240,364,15,QStringLiteral("Активность за 20 недель"),fg,true);
	int peak = 0;
	QDate best;
	for (auto i=s.days.begin();i!=s.days.end();++i) {
		if (i.value().count>peak) {peak=i.value().count; best=i.key();}
	}
	const auto start = today.addDays(1-today.dayOfWeek()-19*7);
	for (int i=0;i<140;++i) {
		const auto d = start.addDays(i);
		if (d>today) break;
		const auto n = s.days.value(d).count;
		auto color = n ? accent : fg;
		color.setAlpha(n ? 65+int(190*std::sqrt(double(n)/peak)) :
			(!complete && d<s.days.firstKey() ? 5 : 24));
		tile(44+(i/7)*17,272+(i%7)*13,14,10,color,3);
	}
	label(18,268,25,10,QStringLiteral("Пн"),muted);
	label(18,307,25,10,QStringLiteral("Чт"),muted);
	label(18,346,25,10,QStringLiteral("Вс"),muted);
	row(370,QStringLiteral("Самый активный день"),date(best)+QStringLiteral("  ·  ")+number(peak));
	row(393,QStringLiteral("Дней с сообщениями"),number(s.days.size()));
	label(18,428,364,15,QStringLiteral("По местному времени"),fg,true);
	const auto max = *std::max_element(s.hours.begin(),s.hours.end());
	for (int i=0;i<24;++i) {
		const auto h = std::max(2,int(55.*s.hours[i]/max));
		tile(20+i*15,516-h,10,h,s.hours[i] ? accent : tint,3);
		if (!(i%6)) label(18+i*15,518,50,11,QString::number(i)+QStringLiteral(":00"),muted);
	}
	const auto avg = [&](int i) {
		if (!s.replies[i]) return QStringLiteral("—");
		const auto n = s.delay[i]/s.replies[i];
		return n<60 ? number(n)+QStringLiteral(" с") : number(n/60)+QStringLiteral(" мин");
	};
	label(18,549,364,15,QStringLiteral("Диалог   ·   вы / собеседник"),fg,true);
	row(579,QStringLiteral("В среднем до ответа"),avg(1)+QStringLiteral("  /  ")+avg(0));
	const auto starts = [&](int i) {return number(s.starts[i]+(complete && int(s.nextOut)==i));};
	row(603,QStringLiteral("Начали беседу"),starts(1)+QStringLiteral("  /  ")+starts(0));
	label(18,628,364,11,QStringLiteral("Перерыв от 6 часов начинает новую беседу."),muted);
	row(663,QStringLiteral("Фото / видео"),number(s.photos)+QStringLiteral("  /  ")+number(s.videos));
	row(687,QStringLiteral("Голосовые"),number(s.voice)+QStringLiteral("  ·  ")+number(s.seconds/60)
		+QStringLiteral(" мин ")+number(s.seconds%60)+QStringLiteral(" с"));
	row(711,QStringLiteral("Стикеры"),number(s.stickers));
	row(735,QStringLiteral("Длиннейший текст"),number(s.longest)+QStringLiteral(" симв."));
	label(18,772,364,15,QStringLiteral("Часто в переписке"),fg,true);
	label(18,801,364,13,s.rank(0),fg);
	label(18,826,364,14,s.rank(1),fg);
	label(18,852,364,13,QStringLiteral("Стикеры   ")+s.rank(2),fg);
	label(18,890,364,15,QStringLiteral("Последние 12 месяцев"),fg,true);
	std::array<int,12> months = {};
	const auto first = QDate(today.year(),today.month(),1).addMonths(-11);
	for (auto i=s.days.lowerBound(first);i!=s.days.end();++i) {
		const auto index = 12*(i.key().year()-first.year())+i.key().month()-first.month();
		if (index>=0 && index<12) months[index]+=i.value().count;
	}
	const auto high = std::max(1,*std::max_element(months.begin(),months.end()));
	for (int i=0;i<12;++i) {
		const auto h=std::max(2,int(52.*months[i]/high));
		tile(19+i*30,980-h,23,h,months[i]?accent:tint,4);
		label(19+i*30,982,29,10,first.addMonths(i).toString(QStringLiteral("MM")),muted);
	}
	row(1008,QStringLiteral("За текущий месяц"),number(months.back()));
	row(1031,QStringLiteral("Ночью · 00–06"),number(s.hours[0]+s.hours[1]+s.hours[2]+s.hours[3]+s.hours[4]+s.hours[5]));
	label(18,1070,364,11,QStringLiteral("Для серии каждый пишет хотя бы раз в день."),muted);
	label(18,1089,364,11,complete ? QStringLiteral("Учтена доступная история без служебных событий.")
		: QStringLiteral("Частичная выборка. Серия и рекорд могут быть больше."),muted);
}
} // namespace VgxStats
