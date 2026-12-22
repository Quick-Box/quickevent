#include "flycheckplugin.h"
#include "flycheckwidget.h"
#include "shortcuts.h"
#include "partwidget.h"

#include <qf/gui/framework/mainwindow.h>

namespace FlyCheck {

FlyCheckPlugin::FlyCheckPlugin(QObject *parent)
	: Super("FlyCheck", parent)
{
	connect(this, &FlyCheckPlugin::installed, this, &FlyCheckPlugin::onInstalled, Qt::QueuedConnection);
}

void FlyCheckPlugin::onInstalled()
{
	qf::gui::framework::initPluginWidget<FlyCheckWidget, ::PartWidget>(tr("Fly &check"), featureId(), Shortcuts::ModuleFlyCheck);
}

}
