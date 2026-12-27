#pragma once
#include <QtCore/QDateTime>
#include <QtCore/QHash>
#include <QtCore/QMap>
#include <QtCore/QRegularExpression>
#include <QtCore/QStringList>
#include <algorithm>
#include <array>

namespace VgxStats {
struct Day {
	int count = 0;
	int mask = 0;
	void mark(bool out) { mask |= out ? 1 : 2; }
};
using Days = QMap<QDate,Day>;

struct Series {
	int active = 0;
	int best = 0;
	bool todayDone = false;
};
inline Series Calculate(const Days &days, QDate today) {
	Series result;
	int length = 0;
	QDate last;
	for (auto i = days.begin(); i != days.end(); ++i) {
		if (i.key() > today || i.value().mask != 3) continue;
		length = last.isValid() && last.daysTo(i.key()) == 1 ? length + 1 : 1;
		last = i.key();
		result.best = std::max(length,result.best);
	}
	result.todayDone = last == today;
	if (result.todayDone || last == today.addDays(-1)) result.active = length;
	return result;
}

struct Stats {
	Days days;
	std::array<int,24> hours = {};
	std::array<int,2> count = {}, replies = {}, starts = {};
	std::array<qint64,2> delay = {};
	qint64 next = 0;
	bool nextOut = false;
	int photos = 0, videos = 0, voice = 0, stickers = 0, longest = 0;
	qint64 seconds = 0;
	QHash<QString,int> words, emoji, stickerNames;
	mutable int ranked = -1;
	mutable std::array<QString,3> ranks;
	const QString &rank(int i) const {
		if (ranked!=total()) {
			ranks = {top(words),top(emoji),top(stickerNames)};
			ranked = total();
		}
		return ranks[i];
	}
	int total() const { return count[0]+count[1]; }

	// Telegram pages arrive newest first. Keep the boundary across pages.
	void add(qint64 ts,bool out,const QString &text) {
		const auto local = QDateTime::fromSecsSinceEpoch(ts);
		auto &day = days[local.date()];
		day.mark(out);
		++day.count;
		++hours[local.time().hour()];
		++count[out];
		if (next) {
			const auto gap = next-ts;
			if (gap >= 6*3600) ++starts[nextOut];
			else if (gap >= 0 && out != nextOut) {
				++replies[nextOut];
				delay[nextOut] += gap;
			}
		}
		next = ts;
		nextOut = out;
		longest = std::max(longest,int(text.toUcs4().size()));
		static const QRegularExpression tokens(QStringLiteral(
			"[\\p{L}]{3,}|[\\x{1F300}-\\x{1FAFF}\\x{2600}-\\x{27BF}]"));
		auto it = tokens.globalMatch(text);
		while (it.hasNext()) {
			const auto token = it.next().captured().toLower();
			auto &table = token.at(0).isLetter() ? words : emoji;
			if (token.size() <= 40 && (table.size()<50000 || table.contains(token))) {
				++table[token];
			}
		}
	}
	static QString top(const QHash<QString,int> &table) {
		std::array<std::pair<int,QString>,3> best = {};
		for (auto i=table.begin();i!=table.end();++i) {
			auto v = std::make_pair(i.value(),i.key());
			for (auto &entry : best) if (v>entry) std::swap(v,entry);
		}
		QStringList names;
		for (const auto &entry : best) if (entry.first) names.push_back(
			entry.second+QStringLiteral(" ×")+QString::number(entry.first));
		return names.isEmpty() ? QStringLiteral("—") : names.join(QStringLiteral("   "));
	}
};
} // namespace VgxStats
