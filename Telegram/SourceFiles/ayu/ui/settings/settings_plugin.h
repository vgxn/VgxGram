// This is the source code of VgxGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
#pragma once

#include "settings/settings_common.h"
#include "settings/settings_common_session.h"

class QDragEnterEvent;
class QDropEvent;

namespace Window {
class SessionController;
} // namespace Window

namespace Settings {

class VgxPlugin : public Section<VgxPlugin> {
public:
	VgxPlugin(
		QWidget *parent,
		not_null<Window::SessionController*> controller);

	[[nodiscard]] rpl::producer<QString> title() override;

protected:
	void dragEnterEvent(QDragEnterEvent *e) override;
	void dropEvent(QDropEvent *e) override;

private:
	void setupContent();
};

[[nodiscard]] Type VgxPluginId();

} // namespace Settings
