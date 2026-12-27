#include "siltemodemwidget.h"
#include "ui_siltemodemwidget.h"
#include "siltemodemservice.h"

#include <qf/core/assert.h>

#include <QDialog>

namespace CardReader::services {

SiLteModemWidget::SiLteModemWidget(QWidget *parent)
	: Super(parent)
	, ui(new Ui::SiLteModemWidget)
{
	setPersistentSettingsId("SiLteModemWidget");
	ui->setupUi(this);

	SiLteModemService *svc = service();
	if (svc) {
		SiLteModemSettings ss = svc->settings();
		ui->edModems->setText(ss.modems());
		ui->edPollInterval->setValue(ss.pollIntervalSec());
	}
	connect(ui->edModems, &QLineEdit::textChanged, this, &SiLteModemWidget::updateCenterLinks);
	updateCenterLinks();
}

SiLteModemWidget::~SiLteModemWidget()
{
	delete ui;
}

bool SiLteModemWidget::acceptDialogDone(int result)
{
	if (result == QDialog::Accepted) {
		saveSettings();
	}
	return true;
}

SiLteModemService *SiLteModemWidget::service()
{
	auto *svc = qobject_cast<SiLteModemService*>(Event::services::Service::serviceByName(SiLteModemService::serviceName()));
	QF_ASSERT(svc, SiLteModemService::serviceName() + " doesn't exist", return nullptr);
	return svc;
}

void SiLteModemWidget::updateCenterLinks()
{
	SiLteModemSettings ss;
	ss.setModems(ui->edModems->text());
	QStringList links;
	for (const QString &modem : ss.modemList()) {
		const QString url = QStringLiteral("https://center.sportident.com/admin/public/modems/") + modem;
		links << QStringLiteral("<a href=\"%1\">%2</a>").arg(url, modem);
	}
	ui->lblCenterLinks->setText(links.join(QStringLiteral(", ")));
}

void SiLteModemWidget::saveSettings()
{
	SiLteModemService *svc = service();
	if (svc) {
		const SiLteModemSettings old_ss = svc->settings();
		SiLteModemSettings ss = old_ss;
		ss.setModems(ui->edModems->text().trimmed());
		ss.setPollIntervalSec(ui->edPollInterval->value());
		if (ss.modemList() != old_ss.modemList()) {
			// download all punches of the changed modems
			ss.setLastPunchId(0);
		}
		svc->setSettings(ss);
	}
}

}
