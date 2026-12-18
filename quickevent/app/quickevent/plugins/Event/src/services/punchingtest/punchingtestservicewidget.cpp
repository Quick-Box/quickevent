#include "punchingtestservicewidget.h"
#include "ui_punchingtestservicewidget.h"
#include "punchingtestservice.h"

#include "../service.h"
#include "../../eventplugin.h"

#include <qf/gui/framework/mainwindow.h>
#include <qf/core/assert.h>
#include <qf/core/sql/query.h>

#include <QDialog>

using qf::gui::framework::getPlugin;

namespace Event::services {

PunchingTestServiceWidget::PunchingTestServiceWidget(QWidget *parent)
	: Super(parent)
	, ui(new Ui::PunchingTestServiceWidget)
{
	setPersistentSettingsId("PunchingTestServiceWidget");
	ui->setupUi(this);
	ui->grpRelays->setVisible(getPlugin<EventPlugin>()->eventConfig().isRelays());

	PunchingTestService *svc = service();
	if (svc) {
		PunchingTestServiceSettings ss = svc->settings();
		ui->edPunchInterval->setValue(ss.punchInterval());
		ui->edClassFilter->setText(ss.classFilter());
		ui->edUnknownCardRate->setValue(ss.unknownCardRate());
		ui->edMissingStartRate->setValue(ss.missingStartRate());
		ui->edMissingFinishRate->setValue(ss.missingFinishRate());
		ui->edExtraPunchRate->setValue(ss.extraPunchRate());
		ui->edBadCheckRate->setValue(ss.badCheckRate());
		ui->edMispunchRate->setValue(ss.mispunchRate());
		ui->cbxShameStartEnabled->setChecked(ss.shameStartEnabled());
		ui->edShameStartOffsetMin->setValue(ss.shameStartOffsetMin());
		ui->grpRocServer->setChecked(ss.rocServerEnabled());
		ui->edRocServerPort->setValue(ss.rocServerPort());
		QString radio_codes = ss.radioCodes();
		if (radio_codes.isEmpty()) {
			// Suggested from the codes marked as radio
			QStringList codes;
			qf::core::sql::Query q;
			q.exec(QStringLiteral("SELECT code FROM codes WHERE radio ORDER BY code"));
			while (q.next()) {
				codes << q.value(0).toString();
			}
			radio_codes = codes.join(',');
		}
		ui->edRadioCodes->setText(radio_codes);
		ui->edRadioStartCode->setValue(ss.radioStartCode());
	}
}

PunchingTestServiceWidget::~PunchingTestServiceWidget()
{
	delete ui;
}

bool PunchingTestServiceWidget::acceptDialogDone(int result)
{
	if (result == QDialog::Accepted)
		saveSettings();
	return true;
}

PunchingTestService *PunchingTestServiceWidget::service()
{
	auto *svc = qobject_cast<PunchingTestService*>(
		Service::serviceByName(PunchingTestService::serviceName()));
	QF_ASSERT(svc, PunchingTestService::serviceName() + " doesn't exist", return nullptr);
	return svc;
}

void PunchingTestServiceWidget::saveSettings()
{
	PunchingTestService *svc = service();
	if (svc) {
		PunchingTestServiceSettings ss = svc->settings();
		ss.setPunchInterval(ui->edPunchInterval->value());
		ss.setClassFilter(ui->edClassFilter->text().trimmed());
		ss.setUnknownCardRate(ui->edUnknownCardRate->value());
		ss.setMissingStartRate(ui->edMissingStartRate->value());
		ss.setMissingFinishRate(ui->edMissingFinishRate->value());
		ss.setExtraPunchRate(ui->edExtraPunchRate->value());
		ss.setBadCheckRate(ui->edBadCheckRate->value());
		ss.setMispunchRate(ui->edMispunchRate->value());
		ss.setShameStartEnabled(ui->cbxShameStartEnabled->isChecked());
		ss.setShameStartOffsetMin(ui->edShameStartOffsetMin->value());
		ss.setRocServerEnabled(ui->grpRocServer->isChecked());
		ss.setRocServerPort(ui->edRocServerPort->value());
		ss.setRadioCodes(ui->edRadioCodes->text().trimmed());
		ss.setRadioStartCode(ui->edRadioStartCode->value());
		svc->setSettings(ss);
	}
}

} // namespace Event::services
