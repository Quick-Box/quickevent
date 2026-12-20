#pragma once

#include <qf/gui/framework/plugin.h>

namespace FlyCheck {

class FlyCheckPlugin : public qf::gui::framework::Plugin
{
	Q_OBJECT
	using Super = qf::gui::framework::Plugin;
public:
	FlyCheckPlugin(QObject *parent = nullptr);
private:
	void onInstalled();
};

}
