#include "ofeedclientwidget.h"
#include "ui_ofeedclientwidget.h"
#include "ofeedclient.h"
#include "ofeedwelcomedialog.h"
#include "toggleswitch.h"
#include "circulartimerwidget.h"

#include <qf/gui/framework/mainwindow.h>
#include <qf/gui/dialogs/messagebox.h>
#include <qf/gui/style.h>

#include <qf/core/assert.h>
#include <qf/core/log.h>

#include <QClipboard>
#include <QLocale>
#include <QTimer>
#include <QShowEvent>
#include <QDesktopServices>
#include <QFileDialog>
#include <QGuiApplication>
#include <QPixmap>
#include <QPointer>
#include <QUrl>
#include <QUrlQuery>

#include <initializer_list>

#include <plugins/Event/src/eventplugin.h>

namespace Event::services {

namespace {

QString docsBaseUrl()
{
	const bool isCzech = QLocale().language() == QLocale::Czech;
	return isCzech
		? QStringLiteral("https://docs.orienteerfeed.com/cs")
		: QStringLiteral("https://docs.orienteerfeed.com");
}

struct ParsedOFeedSetupLink {
	QString host_url;
	QString event_id;
	QString event_password;
	QString error;
};

QString firstNonEmptyQueryValue(const QUrlQuery &query, std::initializer_list<const char *> keys)
{
	for(const char *key : keys) {
		const QString value = query.queryItemValue(QString::fromLatin1(key), QUrl::FullyDecoded).trimmed();
		if(!value.isEmpty())
			return value;
	}
	return {};
}

QString userFacingHostUrl(const QString &host_url)
{
	QString value = host_url.trimmed();
	if(value.isEmpty())
		return {};

	if(!value.contains(QStringLiteral("://")))
		value.prepend(QStringLiteral("https://"));

	QUrl parsed_url = QUrl::fromUserInput(value);
	if(!parsed_url.isValid() || parsed_url.host().isEmpty())
		return {};

	QString host = parsed_url.host().toLower();
	if(host == QStringLiteral("api.orienteerfeed.com")) {
		parsed_url.setHost(QStringLiteral("orienteerfeed.com"));
	}
	else if(host == QStringLiteral("www.orienteerfeed.com")) {
		parsed_url.setHost(QStringLiteral("orienteerfeed.com"));
	}

	QUrl base_url;
	base_url.setScheme(parsed_url.scheme().isEmpty() ? QStringLiteral("https") : parsed_url.scheme());
	base_url.setHost(parsed_url.host());
	if(parsed_url.port() > 0)
		base_url.setPort(parsed_url.port());
	return base_url.toString();
}

QString eventWebsiteUrl(const QString &host_url, const QString &event_id)
{
	const QString base_host_url = userFacingHostUrl(host_url);
	const QString trimmed_event_id = event_id.trimmed();
	if(base_host_url.isEmpty() || trimmed_event_id.isEmpty())
		return {};

	QUrl url(base_host_url);
	url.setPath(QStringLiteral("/events/%1").arg(trimmed_event_id));
	return url.toString();
}

QString receiptEventLinkUrl(const QString &host_url, const QString &event_id)
{
	QString base_host_url = userFacingHostUrl(host_url);
	if(base_host_url.isEmpty())
		base_host_url = QStringLiteral("https://orienteerfeed.com");

	QUrl url(base_host_url);
	const QString trimmed_event_id = event_id.trimmed();
	if(trimmed_event_id.isEmpty())
		return url.toString();

	url.setPath(QStringLiteral("/events/%1").arg(trimmed_event_id));
	QUrlQuery query(url);
	query.addQueryItem(QStringLiteral("tab"), QStringLiteral("results"));
	url.setQuery(query);
	return url.toString();
}

ParsedOFeedSetupLink parseOFeedSetupLink(const QString &input)
{
	ParsedOFeedSetupLink result;
	const QString text = input.trimmed();
	if(text.isEmpty()) {
		result.error = QObject::tr("Clipboard does not contain OFeed setup link.");
		return result;
	}

	QUrl url(text);
	if(!url.isValid() || url.scheme().isEmpty()) {
		url = QUrl::fromUserInput(text);
	}

	QUrlQuery query;
	if(url.isValid() && !url.scheme().isEmpty()) {
		query = QUrlQuery(url);
	}
	if(!query.hasQueryItem(QStringLiteral("id"))
		&& !query.hasQueryItem(QStringLiteral("eventId"))
		&& !query.hasQueryItem(QStringLiteral("event_id"))
		&& text.contains(QLatin1Char('='))) {
		query = QUrlQuery(text);
	}

	result.host_url = userFacingHostUrl(firstNonEmptyQueryValue(query, {"url", "host", "hostUrl", "baseUrl", "base_url"}));
	result.event_id = firstNonEmptyQueryValue(query, {"id", "eventId", "event_id"});
	result.event_password = firstNonEmptyQueryValue(query, {"pwd", "password", "pass"});

	const QString auth = firstNonEmptyQueryValue(query, {"auth"});
	if(!auth.isEmpty() && auth.compare(QStringLiteral("basic"), Qt::CaseInsensitive) != 0) {
		result.error = QObject::tr("Unsupported auth type '%1' in setup link.").arg(auth);
		return result;
	}

	if(result.event_id.isEmpty() || result.event_password.isEmpty()) {
		result.error = QObject::tr("Setup link must contain id and pwd (or password) query parameters.");
	}
	return result;
}
}

OFeedClientWidget::OFeedClientWidget(QWidget *parent)
	: Super(parent)
	, ui(new Ui::OFeedClientWidget)
{
	setPersistentSettingsId("OFeedClientWidget");
	ui->setupUi(this);

	const QString base = docsBaseUrl();
	ui->lbDocsLinks->setText(
		QStringLiteral("<a href=\"%1/\">%2</a>"
					   "&nbsp;&nbsp;|&nbsp;&nbsp;"
					   "<a href=\"%3/getting-started\">%4</a>"
					   "&nbsp;&nbsp;|&nbsp;&nbsp;"
					   "<a href=\"%5/best-practice\">%6</a>"
					   "&nbsp;&nbsp;|&nbsp;&nbsp;"
					   "<a href=\"%7/category/tutorials/\">%8</a>"
					   "&nbsp;&nbsp;|&nbsp;&nbsp;"
					   "<a href=\"%9/integrations/quickevent/#how-does-the-service-work\">%10</a>"
					   "&nbsp;&nbsp;|&nbsp;&nbsp;"
					   "<a href=\"%11/support\">%12</a>")
			.arg(base, tr("About"))
			.arg(base, tr("Getting started"))
			.arg(base, tr("Best practices"))
			.arg(base, tr("Tutorials"))
			.arg(base, tr("How it works"))
			.arg(base, tr("Support"))
	);

	OFeedClient *svc = service();
	if(svc) {
		OFeedClientSettings ss = svc->settings();
		ui->edExportInterval->setValue(ss.exportIntervalSec());
		ui->edChangesInterval->setValue(ss.changesIntervalSec());
		ui->edCredentialCheckInterval->setValue(ss.credentialCheckIntervalMin());
		ui->edHostUrl->setText(userFacingHostUrl(svc->hostUrl()));
		ui->edEventId->setText(svc->eventId());
		ui->edEventPassword->setText(svc->eventPassword());
		ui->additionalSettingsRunXmlValidation->setChecked(svc->runXmlValidation());
		ui->additionalSettingsPrintEventImageOnReceipt->setChecked(svc->printEventImageOnReceipt());
		ui->edReceiptImageHeight->setValue(svc->receiptImageHeightMm());
		ui->lbReceiptImageHeight->setEnabled(svc->printEventImageOnReceipt());
		ui->edReceiptImageHeight->setEnabled(svc->printEventImageOnReceipt());
		ui->lbEventImageCacheStatus->setEnabled(svc->printEventImageOnReceipt());
		ui->additionalSettingsPrintEventQrCodeOnReceipt->setChecked(svc->printEventQrCodeOnReceipt());
		ui->edReceiptEventLink->setText(svc->receiptEventLinkUrl());
		ui->edReceiptEventQrCodeCaption->setText(svc->receiptEventQrCodeCaption());
		ui->edReceiptEventQrCodeCaption->setPlaceholderText(svc->defaultReceiptEventQrCodeCaption());
		ui->lbReceiptEventLink->setEnabled(svc->printEventQrCodeOnReceipt());
		ui->edReceiptEventLink->setEnabled(svc->printEventQrCodeOnReceipt());
		ui->lbReceiptEventQrCodeCaption->setEnabled(svc->printEventQrCodeOnReceipt());
		ui->edReceiptEventQrCodeCaption->setEnabled(svc->printEventQrCodeOnReceipt());
		ui->lbEventImageCacheStatus->setText(svc->hasCachedEventImage() ? tr("Cached image is available") : tr("No cached image"));
		ui->lbEventImagePreview->setEnabled(svc->printEventImageOnReceipt());
		updateEventImagePreview();
		ui->processChangesOnOffButton->setChecked(svc->runStartChangesProcessing());
		ui->processOfficeChangesOnOffButton->setChecked(svc->runOfficeChangesProcessing());
		ui->uploadStartListOnOffButton->setChecked(svc->uploadStartList());
		ui->uploadResultsOnOffButton->setChecked(svc->uploadResults());
		ui->uploadCoursesOnOffButton->setChecked(svc->uploadCourses());
		ui->uploadRentalCardsOnOffButton->setChecked(svc->uploadRentalCards());
		updateCredentialStatus(svc->credentialsValid() == 1);
		connect(svc, &OFeedClient::credentialsStatusChanged, this, &OFeedClientWidget::updateCredentialStatus);
		ui->edInstanceName->setText(OFeedClient::instanceName());
		ui->lbSourceId->setText(OFeedClient::sourceId());
		updateHeartbeatStatus();
		connect(svc, &OFeedClient::statusMessageChanged, this, &OFeedClientWidget::updateHeartbeatStatus);
	}
	m_exportTimerIndicator = new CircularTimerWidget(this);
	m_exportTimerIndicator->setToolTip(tr("Time until next automatic export"));
	ui->exportIntervalLayout->addWidget(m_exportTimerIndicator);

	m_changesTimerIndicator = new CircularTimerWidget(this);
	m_changesTimerIndicator->setToolTip(tr("Time until next changes download"));
	ui->changesIntervalLayout->addWidget(m_changesTimerIndicator);

	m_credentialTimerIndicator = new CircularTimerWidget(this);
	m_credentialTimerIndicator->setToolTip(tr("Time until next credential check"));
	ui->credentialCheckIntervalLayout->addWidget(m_credentialTimerIndicator);

	if(svc) {
		connect(svc, &OFeedClient::exportTimerFired, m_exportTimerIndicator, &CircularTimerWidget::markJustFired);
		connect(svc, &OFeedClient::changesTimerFired, m_changesTimerIndicator, &CircularTimerWidget::markJustFired);
		connect(svc, &OFeedClient::credentialCheckFired, m_credentialTimerIndicator, &CircularTimerWidget::markJustFired);
	}

	m_uiTickTimer = new QTimer(this);
	m_uiTickTimer->setInterval(1000);
	connect(m_uiTickTimer, &QTimer::timeout, this, &OFeedClientWidget::updateTimerIndicators);

	syncReceiptEventLinkWithDefaults();

	connect(ui->btExportResultsXml30, &QPushButton::clicked, this, &OFeedClientWidget::onBtExportResultsXml30Clicked);
	connect(ui->btExportStartListXml30, &QPushButton::clicked, this, &OFeedClientWidget::onBtExportStartListXml30Clicked);
	connect(ui->btUploadCourses, &QPushButton::clicked, this, &OFeedClientWidget::onBtUploadCoursesClicked);
	connect(ui->btProcessChanges, &QPushButton::clicked, this, &OFeedClientWidget::onBtProcessChangesClicked);
	connect(ui->processChangesOnOffButton, &QAbstractButton::toggled, this, [this](bool checked) {
		OFeedClient *svc = service();
		if(svc)
			svc->setRunStartChangesProcessing(checked);
	});
	connect(ui->processOfficeChangesOnOffButton, &QAbstractButton::toggled, this, [this](bool checked) {
		OFeedClient *svc = service();
		if(svc)
			svc->setRunOfficeChangesProcessing(checked);
	});
	connect(ui->uploadStartListOnOffButton, &QAbstractButton::toggled, this, [this](bool checked) {
		OFeedClient *svc = service();
		if(svc) {
			svc->setUploadStartList(checked);
		}
		updateTimerIndicators();
	});
	connect(ui->uploadResultsOnOffButton, &QAbstractButton::toggled, this, [this](bool checked) {
		OFeedClient *svc = service();
		if(svc) {
			svc->setUploadResults(checked);
		}
		updateTimerIndicators();
	});
	connect(ui->uploadCoursesOnOffButton, &QAbstractButton::toggled, this, [this](bool checked) {
		OFeedClient *svc = service();
		if(svc) {
			svc->setUploadCourses(checked);
		}
	});
	connect(ui->uploadRentalCardsOnOffButton, &QAbstractButton::toggled, this, [this](bool checked) {
		OFeedClient *svc = service();
		if(svc) {
			svc->setUploadRentalCards(checked);
		}
	});
	connect(ui->btContinueToSynchronization, &QPushButton::clicked, this, [this]() {
		ui->tabWidget->setCurrentWidget(ui->tabSynchronization);
	});
	connect(ui->btContinueToReceipt, &QPushButton::clicked, this, [this]() {
		ui->tabWidget->setCurrentWidget(ui->tabReceipt);
	});
	connect(ui->btPasteSetupLink, &QPushButton::clicked, this, &OFeedClientWidget::onBtPasteSetupLinkClicked);
	connect(ui->btTestConnection, &QPushButton::clicked, this, &OFeedClientWidget::onBtTestConnectionClicked);
	connect(ui->btUploadRentalCards, &QPushButton::clicked, this, &OFeedClientWidget::onBtUploadRentalCardsClicked);
	connect(ui->btRefreshEventImage, &QPushButton::clicked, this, &OFeedClientWidget::onBtRefreshEventImageClicked);
	connect(ui->btOpenEventWebsite, &QToolButton::clicked, this, &OFeedClientWidget::onBtOpenEventWebsiteClicked);
	const QIcon show_password_icon = qf::gui::Style::icon("eye");
	const QIcon hide_password_icon = qf::gui::Style::icon("eye-off");
	const QIcon open_event_website_icon = qf::gui::Style::icon("globe");
	ui->btOpenEventWebsite->setIcon(open_event_website_icon);
	const auto update_password_visibility = [this, show_password_icon, hide_password_icon](bool visible) {
		ui->edEventPassword->setEchoMode(visible ? QLineEdit::EchoMode::Normal : QLineEdit::EchoMode::Password);
		ui->btToggleEventPasswordVisibility->setIcon(visible ? hide_password_icon : show_password_icon);
		ui->btToggleEventPasswordVisibility->setToolTip(visible ? tr("Hide password value") : tr("Show password value"));
	};
	connect(ui->btToggleEventPasswordVisibility, &QToolButton::toggled, this, update_password_visibility);
	update_password_visibility(ui->btToggleEventPasswordVisibility->isChecked());
	connect(ui->additionalSettingsPrintEventImageOnReceipt, &QAbstractButton::toggled, this, [this](bool on) {
		ui->lbReceiptImageHeight->setEnabled(on);
		ui->edReceiptImageHeight->setEnabled(on);
		ui->lbEventImageCacheStatus->setEnabled(on);
		ui->lbEventImagePreview->setEnabled(on);
		updateTestConnectionState();
	});
	connect(ui->additionalSettingsPrintEventQrCodeOnReceipt, &QAbstractButton::toggled, this, [this](bool on) {
		ui->lbReceiptEventLink->setEnabled(on);
		ui->edReceiptEventLink->setEnabled(on);
		ui->lbReceiptEventQrCodeCaption->setEnabled(on);
		ui->edReceiptEventQrCodeCaption->setEnabled(on);
	});
	connect(ui->edHostUrl, &QLineEdit::textChanged, this, [this]() {
		updateTestConnectionState();
		syncReceiptEventLinkWithDefaults();
	});
	connect(ui->edEventId, &QLineEdit::textChanged, this, [this]() {
		updateTestConnectionState();
		syncReceiptEventLinkWithDefaults();
	});
	connect(ui->edEventPassword, &QLineEdit::textChanged, this, &OFeedClientWidget::updateTestConnectionState);
	updateTestConnectionState();
}

OFeedClientWidget::~OFeedClientWidget()
{
	delete ui;
}

void OFeedClientWidget::showEvent(QShowEvent *event)
{
	Super::showEvent(event);
	updateTimerIndicators();
	m_uiTickTimer->start();
	OFeedClient *svc = service();
	if(svc && !svc->introTourShowed()) {
		svc->setIntroTourShowed(true);
		auto *dlg = new OFeedWelcomeDialog(this);
		dlg->setAttribute(Qt::WA_DeleteOnClose);
		dlg->show();
	}
}

void OFeedClientWidget::hideEvent(QHideEvent *event)
{
	Super::hideEvent(event);
	m_uiTickTimer->stop();
}

bool OFeedClientWidget::acceptDialogDone(int result)
{
	if(result == QDialog::Accepted) {
		if(!saveSettings()) {
			return false;
		}
	}
	return true;
}

OFeedClient *OFeedClientWidget::service()
{
	auto *svc = qobject_cast<OFeedClient*>(Service::serviceByName(OFeedClient::serviceName()));
	QF_ASSERT(svc, OFeedClient::serviceName() + " doesn't exist", return nullptr);
	return svc;
}

bool OFeedClientWidget::saveSettings()
{
	OFeedClient *svc = service();
	if(svc) {
		OFeedClientSettings ss = svc->settings();
		ss.setExportIntervalSec(ui->edExportInterval->value());
		ss.setChangesIntervalSec(ui->edChangesInterval->value());
		ss.setCredentialCheckIntervalMin(ui->edCredentialCheckInterval->value());
		svc->setSettings(ss);
		svc->setHostUrl(ui->edHostUrl->text().trimmed());
		svc->setEventId(ui->edEventId->text().trimmed());
		svc->setEventPassword(ui->edEventPassword->text().trimmed());
		svc->setRunXmlValidation(ui->additionalSettingsRunXmlValidation->isChecked());
		svc->setPrintEventImageOnReceipt(ui->additionalSettingsPrintEventImageOnReceipt->isChecked());
		svc->setReceiptImageHeightMm(ui->edReceiptImageHeight->value());
		svc->setPrintEventQrCodeOnReceipt(ui->additionalSettingsPrintEventQrCodeOnReceipt->isChecked());
		svc->setReceiptEventLinkUrl(ui->edReceiptEventLink->text().trimmed());
		svc->setReceiptEventQrCodeCaption(ui->edReceiptEventQrCodeCaption->text().trimmed());
		OFeedClient::setInstanceName(ui->edInstanceName->text());
	}
	return true;
}

void OFeedClientWidget::onBtExportResultsXml30Clicked()
{
	OFeedClient *svc = service();
	if(svc) {
		saveSettings();
		qfInfo() << OFeedClient::serviceName() + " [results - manual upload]";
		svc->exportResultsIofXml3(true);
	}
}

void OFeedClientWidget::onBtExportStartListXml30Clicked()
{
	OFeedClient *svc = service();
	if(svc) {
		saveSettings();
		qfInfo() << OFeedClient::serviceName() + " [startlist - manual upload]";
		svc->exportStartListIofXml3();
	}
}

void OFeedClientWidget::onBtUploadCoursesClicked()
{
	OFeedClient *svc = service();
	if(svc) {
		saveSettings();
		qfInfo() << OFeedClient::serviceName() + " [courses - manual upload]";
		svc->syncCourses();
	}
}

void OFeedClientWidget::onBtProcessChangesClicked()
{
	OFeedClient *svc = service();
	if(svc) {
		if(!svc->runStartChangesProcessing() && !svc->runOfficeChangesProcessing()) {
			qf::gui::dialogs::MessageBox::showWarning(this, tr("No changes processing is switched on. Enable processing of requested changes in the settings."));
			return;
		}
		saveSettings();
		qfInfo() << OFeedClient::serviceName() + " [process changes - manual trigger]";
		svc->processChanges();
	}
}

void OFeedClientWidget::onBtPasteSetupLinkClicked()
{
	const QClipboard *clipboard = QGuiApplication::clipboard();
	const QString clipboard_text = clipboard ? clipboard->text(QClipboard::Clipboard).trimmed() : QString();
	const ParsedOFeedSetupLink parsed_link = parseOFeedSetupLink(clipboard_text);
	if(!parsed_link.error.isEmpty()) {
		qf::gui::dialogs::MessageBox::showError(this, parsed_link.error);
		return;
	}

	if(!parsed_link.host_url.isEmpty())
		ui->edHostUrl->setText(parsed_link.host_url);
	ui->edEventId->setText(parsed_link.event_id);
	ui->edEventPassword->setText(parsed_link.event_password);

	ui->lbConnectionTestResult->setStyleSheet("color:#0a7a2f;");
	ui->lbConnectionTestResult->setText(tr("Setup link parsed. Credentials were filled in."));
	updateTestConnectionState();
}

void OFeedClientWidget::onBtUploadRentalCardsClicked()
{
	OFeedClient *svc = service();
	if(svc) {
		saveSettings();
		qfInfo() << OFeedClient::serviceName() + " [rental cards - manual upload]";
		svc->syncRentalCards();
	}
}

void OFeedClientWidget::onBtTestConnectionClicked()
{
	OFeedClient *svc = service();
	if(!svc) {
		return;
	}

	m_isTestConnectionRunning = true;
	ui->btTestConnection->setText(tr("Testing..."));
	ui->lbConnectionTestResult->setStyleSheet("color:#666;");
	ui->lbConnectionTestResult->setText(tr("Testing connection..."));
	updateTestConnectionState();

	const QString host_url = ui->edHostUrl->text().trimmed();
	const QString event_id = ui->edEventId->text().trimmed();
	const QString event_password = ui->edEventPassword->text().trimmed();
	QPointer<OFeedClientWidget> widget_guard(this);

	svc->testConnection(host_url, event_id, event_password, [widget_guard](bool success, const QString &message) {
		if(!widget_guard) {
			return;
		}
		widget_guard->m_isTestConnectionRunning = false;
		widget_guard->ui->btTestConnection->setText(OFeedClientWidget::tr("Test connection"));
		widget_guard->ui->lbConnectionTestResult->setStyleSheet(success ? "color:#0a7a2f;" : "color:#b00020;");
		widget_guard->ui->lbConnectionTestResult->setText(message);
		if(success) {
			widget_guard->ui->lbCredentialWarning->setVisible(false);
		}
		widget_guard->updateTestConnectionState();
	});
}

void OFeedClientWidget::onBtRefreshEventImageClicked()
{
	OFeedClient *svc = service();
	if(!svc)
		return;

	saveSettings();
	m_isImageRefreshRunning = true;
	ui->lbEventImageCacheStatus->setStyleSheet("color:#666;");
	ui->lbEventImageCacheStatus->setText(tr("Refreshing image cache..."));
	updateTestConnectionState();

	QPointer<OFeedClientWidget> widget_guard(this);
	svc->refreshEventImageCache([widget_guard, svc](bool success, const QString &message) {
		if(!widget_guard)
			return;
		widget_guard->m_isImageRefreshRunning = false;
		widget_guard->ui->lbEventImageCacheStatus->setStyleSheet(success ? "color:#0a7a2f;" : "color:#b00020;");
		widget_guard->ui->lbEventImageCacheStatus->setText(message);
		if(success) {
			// image height was derived from the downloaded image, don't save the stale spin box value back
			widget_guard->ui->edReceiptImageHeight->setValue(svc->receiptImageHeightMm());
		}
		widget_guard->updateEventImagePreview();
		widget_guard->updateTestConnectionState();
	});
}

void OFeedClientWidget::onBtOpenEventWebsiteClicked()
{
	const QString event_website_url = eventWebsiteUrl(ui->edHostUrl->text(), ui->edEventId->text());
	if(event_website_url.isEmpty())
		return;
	QDesktopServices::openUrl(QUrl(event_website_url));
}

QString OFeedClientWidget::defaultReceiptEventLink() const
{
	return receiptEventLinkUrl(ui->edHostUrl->text(), ui->edEventId->text());
}

void OFeedClientWidget::syncReceiptEventLinkWithDefaults()
{
	const QString current_link = ui->edReceiptEventLink->text().trimmed();
	const QString default_link = defaultReceiptEventLink();
	if(current_link.isEmpty() || current_link == m_lastAutoReceiptEventLink) {
		ui->edReceiptEventLink->setText(default_link);
	}
	ui->edReceiptEventLink->setPlaceholderText(default_link);
	m_lastAutoReceiptEventLink = default_link;
}

void OFeedClientWidget::updateTestConnectionState()
{
	const bool has_required_credentials = !ui->edHostUrl->text().trimmed().isEmpty()
		&& !ui->edEventId->text().trimmed().isEmpty()
		&& !ui->edEventPassword->text().trimmed().isEmpty();
	const bool can_refresh_event_image = has_required_credentials
		&& ui->additionalSettingsPrintEventImageOnReceipt->isChecked()
		&& !m_isImageRefreshRunning;
	const QString event_website_url = eventWebsiteUrl(ui->edHostUrl->text(), ui->edEventId->text());
	const bool has_event_website_url = !event_website_url.isEmpty();
	ui->btOpenEventWebsite->setEnabled(has_event_website_url);
	ui->btOpenEventWebsite->setToolTip(has_event_website_url ? tr("Open event page in browser") : tr("Fill Url and Event id to open event page"));
	ui->btTestConnection->setEnabled(has_required_credentials && !m_isTestConnectionRunning);
	ui->btRefreshEventImage->setEnabled(can_refresh_event_image);
	// setup is expected to go credentials → synchronization → receipt, lock the later steps until credentials are filled in
	ui->tabWidget->setTabEnabled(ui->tabWidget->indexOf(ui->tabSynchronization), has_required_credentials);
	ui->tabWidget->setTabEnabled(ui->tabWidget->indexOf(ui->tabReceipt), has_required_credentials);
	ui->btContinueToSynchronization->setEnabled(has_required_credentials);
	ui->btContinueToSynchronization->setToolTip(has_required_credentials
		? tr("Continue with the synchronization setup")
		: tr("Fill in the credentials to continue with the synchronization setup"));
}

void OFeedClientWidget::updateTimerIndicators()
{
	OFeedClient *svc = service();
	// setProgress() decides visibility itself, so hide the indicators of disabled sections afterwards
	m_exportTimerIndicator->setProgress(
		svc ? svc->exportTimerRemainingMs() : -1,
		svc ? svc->exportTimerIntervalMs() : 0
	);
	if(!svc || !(svc->uploadStartList() || svc->uploadResults())) {
		m_exportTimerIndicator->hide();
	}
	m_changesTimerIndicator->setProgress(
		svc ? svc->changesTimerRemainingMs() : -1,
		svc ? svc->changesTimerIntervalMs() : 0
	);
	if(!svc || !(svc->runStartChangesProcessing() || svc->runOfficeChangesProcessing())) {
		m_changesTimerIndicator->hide();
	}
	m_credentialTimerIndicator->setProgress(
		svc ? svc->credentialCheckRemainingMs() : -1,
		svc ? svc->credentialCheckIntervalMs() : 0
	);
}

void OFeedClientWidget::updateEventImagePreview()
{
	static constexpr int PREVIEW_HEIGHT_PX = 64;
	OFeedClient *svc = service();
	QPixmap image;
	if(svc) {
		image.loadFromData(QByteArray::fromBase64(svc->cachedEventImageBase64().toLatin1()));
	}
	if(image.isNull()) {
		ui->lbEventImagePreview->clear();
		ui->lbEventImagePreview->setVisible(false);
		return;
	}
	const qreal device_pixel_ratio = devicePixelRatioF();
	const int height = qMin(PREVIEW_HEIGHT_PX, image.height());
	QPixmap preview = image.scaledToHeight(qRound(height * device_pixel_ratio), Qt::SmoothTransformation);
	preview.setDevicePixelRatio(device_pixel_ratio);
	ui->lbEventImagePreview->setPixmap(preview);
	ui->lbEventImagePreview->setVisible(true);
}

void OFeedClientWidget::updateCredentialStatus(bool valid)
{
	OFeedClient *svc = service();
	if(!svc)
		return;
	const bool known_invalid = !valid && svc->credentialsValid() == 0;
	ui->lbCredentialWarning->setVisible(known_invalid);
	if(known_invalid)
		ui->lbCredentialWarning->setStyleSheet(QStringLiteral("color:#b00020; background:#fff3cd; padding:4px; border-radius:3px;"));
}

void OFeedClientWidget::updateHeartbeatStatus()
{
	OFeedClient *svc = service();
	if(!svc) {
		return;
	}
	QString text = svc->statusMessage();
	if(text.isEmpty()) {
		text = svc->isRunning() ? tr("Connecting…") : tr("Service is not running");
	}
	// the status message can describe a later failure, keep the last confirmed heartbeat visible
	const QDateTime last_heartbeat_at = svc->lastHeartbeatAt();
	if(last_heartbeat_at.isValid()) {
		text += "\n" + tr("Last confirmed heartbeat: %1").arg(last_heartbeat_at.toString(QStringLiteral("HH:mm:ss")));
	}
	ui->lbHeartbeatStatus->setText(text);
	const NecroLogLevel level = svc->statusMessageLevel();
	ui->lbHeartbeatStatus->setStyleSheet(level == NecroLogLevel::Error ? QStringLiteral("color:#b00020;")
		: level == NecroLogLevel::Warning ? QStringLiteral("color:#b26a00;") : QString());
}
}
