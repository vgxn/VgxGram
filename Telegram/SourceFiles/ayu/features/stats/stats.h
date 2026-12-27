#pragma once
class PeerData;
class HistoryItem;
namespace Window { class SessionController; }
namespace VgxStats {
void Show(not_null<Window::SessionController*> controller,not_null<PeerData*> peer);
QString Badge(PeerData *peer);
void Observe(not_null<HistoryItem*> item);
rpl::producer<> Changed();
} // namespace VgxStats
