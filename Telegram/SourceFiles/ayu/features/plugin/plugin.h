// This is the source code of VgxGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
#pragma once

#include "rpl/producer.h"

#include <QString>

class HistoryItem;

namespace AyuFeatures::Plugin {

	void Init();
	void OnEnabledChanged();
	void Restart();

	// Called from hooks (History::newItemAdded / History::addNewMessage)
	// with the added item.
	void NotifyItem(const HistoryItem *item);
	void NotifyMessage(const HistoryItem *item);

	[[nodiscard]] const QString &Status();
	[[nodiscard]] rpl::producer<QString> StatusValue();

} // namespace AyuFeatures::Plugin
