#include "rocclientwidget.h"
#include "ui_rocclientwidget.h"
#include "rocclient.h"

#include <plugins/Event/src/services/oresultsclient.h>
#include <plugins/Event/src/services/punchingtest/punchingtestservice.h>

#include <qf/core/assert.h>

#include <QDialog>

namespace CardReader::services {

RocClientWidget::RocClientWidget(QWidget *parent)
	: Super(parent)
	, ui(new Ui::RocClientWidget)
{
	setPersistentSettingsId("RocClientWidget");
	ui->setupUi(this);

	ui->cbxSource->addItem(tr("OResults"), static_cast<int>(RocSource::OResults));
	ui->cbxSource->addItem(tr("Custom URL"), static_cast<int>(RocSource::Custom));
	ui->cbxSource->addItem(tr("Punching Test"), static_cast<int>(RocSource::PunchingTest));

	RocClient *svc = service();
	if (svc) {
		RocClientSettings ss = svc->settings();
		ui->cbxSource->setCurrentIndex(ui->cbxSource->findData(ss.source()));
		ui->edUrl->setText(ss.url());
		ui->edUnitId->setValue(ss.unitId());
		ui->edPollInterval->setValue(ss.pollIntervalSec());
		ui->edStartCode->setValue(ss.startCode());
		ui->edFinishCode->setValue(ss.finishCode());
	}

	connect(ui->cbxSource, &QComboBox::currentIndexChanged, this, [this]() {
		if (ui->cbxSource->currentData().toInt() == static_cast<int>(RocSource::PunchingTest)) {
			// the same start code as the Punching Test sends, it sends no finish
			auto *punching_test = RocClient::punchingTestService();
			if (punching_test) {
				ui->edStartCode->setValue(punching_test->settings().radioStartCode());
			}
			ui->edFinishCode->setValue(0);
		}
		updateSourceControls();
	});
	updateSourceControls();

	if (svc) {
		auto update_redownload = [this, svc]() {
			ui->btRedownload->setEnabled(svc->isRunning());
		};
		connect(svc, &RocClient::statusChanged, this, update_redownload);
		update_redownload();
		connect(ui->btRedownload, &QPushButton::clicked, this, [this, svc]() {
			svc->redownloadAll(settingsFromUi(svc->settings()));
		});
	}
}

RocClientWidget::~RocClientWidget()
{
	delete ui;
}

bool RocClientWidget::acceptDialogDone(int result)
{
	if (result == QDialog::Accepted) {
		saveSettings();
	}
	return true;
}

RocClient *RocClientWidget::service()
{
	auto *svc = qobject_cast<RocClient*>(Event::services::Service::serviceByName(RocClient::serviceName()));
	QF_ASSERT(svc, RocClient::serviceName() + " doesn't exist", return nullptr);
	return svc;
}

void RocClientWidget::updateSourceControls()
{
	const auto source = static_cast<RocSource>(ui->cbxSource->currentData().toInt());
	const bool is_custom = source == RocSource::Custom;
	ui->edUrl->setEnabled(is_custom);
	ui->edUnitId->setEnabled(is_custom);
	ui->lblOResultsEvent->setEnabled(!is_custom);
	if (source == RocSource::PunchingTest) {
		const QUrl url = RocClient::punchingTestUrl();
		ui->lblOResultsEventCaption->setText(tr("Punching Test"));
		ui->lblOResultsEvent->setText(url.isEmpty() ? tr("Enable radio punches over ROC in the Punching Test service") : url.toString());
		return;
	}
	QString oresults_event = tr("API key is not set in the OResults service");
	auto *oresults = RocClient::oresultsClient();
	if (oresults && !oresults->apiKey().isEmpty()) {
		oresults_event = oresults->eventId() > 0
			? QStringLiteral("%1 (ID %2)").arg(oresults->eventName()).arg(oresults->eventId())
			: tr("Event ID will be resolved from the OResults API key");
	}
	ui->lblOResultsEventCaption->setText(tr("OResults event"));
	ui->lblOResultsEvent->setText(oresults_event);
}

RocClientSettings RocClientWidget::settingsFromUi(RocClientSettings ss) const
{
	ss.setSource(ui->cbxSource->currentData().toInt());
	ss.setUrl(ui->edUrl->text().trimmed());
	ss.setUnitId(ui->edUnitId->value());
	ss.setPollIntervalSec(ui->edPollInterval->value());
	ss.setStartCode(ui->edStartCode->value());
	ss.setFinishCode(ui->edFinishCode->value());
	return ss;
}

void RocClientWidget::saveSettings()
{
	RocClient *svc = service();
	if (svc) {
		svc->setSettings(settingsFromUi(svc->settings()));
	}
}

}
