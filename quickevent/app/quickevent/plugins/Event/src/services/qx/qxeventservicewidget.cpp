#include "qxeventservicewidget.h"
#include "ui_qxeventservicewidget.h"

#include "qxeventservice.h"

#include "../../eventplugin.h"

#include <qf/gui/framework/mainwindow.h>
#include <qf/gui/dialogs/filedialog.h>
#include <qf/gui/dialogs/messagebox.h>
#include <qf/core/assert.h>

#include <shv/iotqt/rpc/deviceconnection.h>
#include <shv/iotqt/rpc/rpccall.h>
#include <shv/coreqt/rpc.h>

#include <QFileDialog>
#include <QUrlQuery>
#include <QClipboard>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QJsonDocument>
#include <QCryptographicHash>
#include <QPointer>
#include <QSaveFile>
#include <QTemporaryDir>
#include <QMessageBox>

#include <algorithm>

using qf::gui::framework::getPlugin;

namespace Event::services::qx {

namespace {
constexpr auto QX_API_TOKEN_META_KEY = "qx_api_token";
// keys of the result of the SHV file node stat method
constexpr int FILE_STAT_SIZE = 1;
constexpr int FILE_STAT_MAX_WRITE = 5;
constexpr int FILE_STAT_MAX_READ = 6;
// server inflates and verifies the whole database
constexpr int PUSH_DB_COMMIT_TIMEOUT_MSEC = 60 * 1000;
// server copies, respectively hashes the whole database
constexpr int PULL_DB_SNAPSHOT_TIMEOUT_MSEC = 60 * 1000;
constexpr int PULL_DB_SHA1_TIMEOUT_MSEC = 60 * 1000;
}

QxEventServiceWidget::QxEventServiceWidget(QWidget *parent)
	: Super(parent)
	, ui(new Ui::QxEventServiceWidget)
{
	setPersistentSettingsId("QxEventServiceWidget");
	ui->setupUi(this);

	setMessage("");

	auto *svc = service();
	Q_ASSERT(svc);
	auto settings = svc->qxSettings();
	ui->edServerUrl->setText(settings.shvBrokerUrl());
	ui->edApiToken->setText(svc->apiToken());
	ui->edEventId->setValue(svc->eventId());
	ui->cbxNewEventDbMode->addItems(QxEventService::eventDbModes());
	setEventDbModeSelectorVisible(false);
	// Set button opens the mode selector, the second click closes it without any change
	connect(ui->btSetEventDbMode, &QAbstractButton::clicked, this, [this]() {
		setEventDbModeSelectorVisible(!ui->cbxNewEventDbMode->isVisible());
	});
	// activated is emitted on user selection only
	connect(ui->cbxNewEventDbMode, &QComboBox::activated, this, &QxEventServiceWidget::requestEventDbModeChange);
	connect(ui->btStartStopService, &QAbstractButton::clicked, this, &QxEventServiceWidget::startStopService);
	connect(svc, &Service::statusChanged, this, &QxEventServiceWidget::updateServiceStatus);
	connect(svc, &Service::statusMessageChanged, this, &QxEventServiceWidget::updateServiceStatus);
	connect(svc, &QxEventService::eventDbModeChanged, this, &QxEventServiceWidget::updateServiceStatus);
	updateServiceStatus();

	connect(ui->btPushEventDb, &QAbstractButton::clicked, this, &QxEventServiceWidget::pushEventDb);
	connect(ui->btPullEventDb, &QAbstractButton::clicked, this, &QxEventServiceWidget::pullEventDb);

	connect(ui->btQxQxOrg, &QRadioButton::toggled, this, &QxEventServiceWidget::setConnectionType);
	connect(ui->btLocalhost, &QRadioButton::toggled, this, &QxEventServiceWidget::setConnectionType);
	connect(ui->btDefaultLocalhostUrl, &QAbstractButton::clicked, this, [this]() {
		ui->edServerUrl->setText(QxEventServiceSettings::defaultBrokerUrl(true));
	});
	ui->btQxQxOrg->setChecked(!settings.isLocalBroker());
}

QxEventServiceWidget::~QxEventServiceWidget()
{
	// pending push callbacks are bound to this widget, they will never finish the push
	setRecChngSignalsPostponed(false);
	delete ui;
}

void QxEventServiceWidget::setMessage(const QString &msg, MessageType msg_type)
{
	if (msg.isEmpty()) {
		ui->lblStatus->setStyleSheet({});
	}
	else {
		switch (msg_type) {
		case MessageType::Ok:
			ui->lblStatus->setStyleSheet("background: lightgreen");
			break;
		case MessageType::Error:
			ui->lblStatus->setStyleSheet("background: salmon");
			break;
		case MessageType::Progress:
			ui->lblStatus->setStyleSheet("background: orange");
			break;
		}
	}
	ui->lblStatus->setText(msg);
}

bool QxEventServiceWidget::acceptDialogDone(int result)
{
	if(result == QDialog::Accepted) {
		if(!saveSettings()) {
			return false;
		}
	}
	return true;
}

QxEventService *QxEventServiceWidget::service()
{
	auto *svc = qobject_cast<QxEventService*>(Service::serviceByName(QxEventService::serviceId()));
	QF_ASSERT(svc, QxEventService::serviceId() + " doesn't exist", return nullptr);
	return svc;
}

bool QxEventServiceWidget::saveSettings()
{
	auto *svc = service();
	if(svc) {
		QUrl url;
		auto ss = svc->qxSettings();
		bool is_localhost = ui->btLocalhost->isChecked();
		if (is_localhost) {
			auto s = ui->edServerUrl->text().trimmed();
			if (s.isEmpty()) {
				s = QxEventServiceSettings::defaultBrokerUrl(is_localhost);
			}
			url = QUrl(s);
			if (!url.isValid()) {
				return false;
			}
		} else {
			url = QUrl(QxEventServiceSettings::defaultBrokerUrl(is_localhost));
			Q_ASSERT(url.isValid());
		}
		ss.setShvBrokerUrl(url.toString());
		ss.setLocalBroker(is_localhost);
		ss.setApiToken(ui->edApiToken->text().trimmed());
		svc->setSettings(ss);
		svc->saveSettings();
	}
	return true;
}

void QxEventServiceWidget::startStopService()
{
	auto *svc = service();
	if (!svc) {
		return;
	}
	// service is started when the broker connection exists, even if it is not connected yet
	if (svc->rpcConnection()) {
		svc->setRunning(false);
	}
	else {
		if (!saveSettings()) {
			return;
		}
		svc->run();
	}
	updateServiceStatus();
}

void QxEventServiceWidget::updateServiceStatus()
{
	auto *svc = service();
	if (!svc) {
		return;
	}
	const bool is_started = svc->rpcConnection() != nullptr;
	ui->btStartStopService->setText(is_started? tr("Stop service"): tr("Start service"));
	ui->btStartStopService->setDisabled(m_dbTransferRunning);
	ui->edEventId->setValue(svc->eventId());
	ui->edEventDbMode->setText(svc->eventDbMode());
	const bool can_change_db_mode = svc->isRunning() && svc->eventId() > 0 && !m_dbTransferRunning && !m_dbModeChangeRunning;
	ui->btSetEventDbMode->setEnabled(can_change_db_mode);
	if (!can_change_db_mode) {
		setEventDbModeSelectorVisible(false);
	}

	QString status = svc->isRunning()? tr("running"): is_started? tr("connecting"): tr("stopped");
	QString text = tr("Service %1").arg(status);
	if (auto msg = svc->statusMessage(); !msg.isEmpty()) {
		text += ": " + msg;
	}
	ui->lblServiceStatus->setText(text);
	switch (svc->statusMessageLevel()) {
	case NecroLogLevel::Fatal:
	case NecroLogLevel::Error:
		ui->lblServiceStatus->setStyleSheet("background: salmon");
		break;
	case NecroLogLevel::Warning:
		ui->lblServiceStatus->setStyleSheet("background: orange");
		break;
	default:
		ui->lblServiceStatus->setStyleSheet(svc->isRunning()? "background: lightgreen": "");
		break;
	}
}

void QxEventServiceWidget::setEventDbModeSelectorVisible(bool is_visible)
{
	if (is_visible) {
		// no preselection, so that even the first item can be activated
		ui->cbxNewEventDbMode->setCurrentIndex(-1);
	}
	ui->cbxNewEventDbMode->setVisible(is_visible);
	ui->edEventDbMode->setVisible(!is_visible);
	ui->btSetEventDbMode->setText(is_visible? tr("Cancel"): tr("Set"));
	if (is_visible) {
		ui->cbxNewEventDbMode->showPopup();
	}
}

void QxEventServiceWidget::requestEventDbModeChange(int index)
{
	auto *svc = service();
	if (!svc) {
		return;
	}
	const auto new_mode = ui->cbxNewEventDbMode->itemText(index);
	const auto old_mode = svc->eventDbMode();
	setEventDbModeSelectorVisible(false);
	if (new_mode.isEmpty() || new_mode == old_mode) {
		return;
	}
	if (!qf::gui::dialogs::MessageBox::askYesNo(this, tr("Change database mode of event %1 on the server from %2 to %3?")
			.arg(svc->eventId()).arg(old_mode.isEmpty()? tr("unknown"): old_mode, new_mode), false)) {
		return;
	}
	m_dbModeChangeRunning = true;
	updateServiceStatus();
	setMessage(tr("Changing event database mode to %1").arg(new_mode), MessageType::Progress);
	svc->requestEventDbModeChange(new_mode, this, [this, new_mode](const QString &error) {
		m_dbModeChangeRunning = false;
		if (error.isEmpty()) {
			setMessage(tr("Event database mode changed to %1").arg(new_mode));
		}
		else {
			setMessage(tr("Event database mode change error: %1").arg(error), MessageType::Error);
		}
		updateServiceStatus();
	});
}

void QxEventServiceWidget::setConnectionType()
{
	bool is_localhost = ui->btLocalhost->isChecked();
	ui->frmLocalhostUrl->setVisible(is_localhost);
	if (is_localhost) {
		ui->edServerUrl->setText(QxEventServiceSettings::defaultBrokerUrl(is_localhost));
	} else {
		ui->edServerUrl->setText(QxEventServiceSettings::defaultBrokerUrl(is_localhost));
	}
}

struct QxEventServiceWidget::DbTransfer
{
	QPointer<shv::iotqt::rpc::DeviceConnection> rpc;
	std::string shvPath;
	shv::chainpack::RpcValue::Map metaData;
	int eventId = 0;
	// zlib compressed database being transferred
	QByteArray data;
	// SHA-1 of the uncompressed database to upload
	QByteArray sha1;
	qsizetype offset = 0;
	qsizetype size = 0;
	qsizetype chunkSize = 0;
	// generation of the downloaded server snapshot, read fails when it is replaced by a newer one
	int64_t generation = 0;
};

std::shared_ptr<QxEventServiceWidget::DbTransfer> QxEventServiceWidget::createDbTransfer(const char *node_name)
{
	using namespace shv::chainpack;

	auto *svc = service();
	if (!svc) {
		return {};
	}
	QPointer rpc = svc->rpcConnection();
	if (!rpc || !rpc->isBrokerConnected()) {
		setMessage(tr("Not connected to broker, start the service first"), MessageType::Error);
		return {};
	}
	auto event_id = svc->eventId();
	if (event_id == 0) {
		setMessage(tr("Event not opened on the server, start the service first"), MessageType::Error);
		return {};
	}
	auto transfer = std::make_shared<DbTransfer>();
	transfer->rpc = rpc;
	transfer->eventId = event_id;
	transfer->shvPath = QStringLiteral("%1/%2/%3").arg(QxEventService::eventctlShvPath()).arg(event_id).arg(QString::fromLatin1(node_name)).toStdString();
	transfer->metaData = RpcValue::Map{{QX_API_TOKEN_META_KEY, svc->apiToken().toStdString()}};
	return transfer;
}

void QxEventServiceWidget::setDbTransferRunning(bool is_running, bool postpone_recchng_signals)
{
	ui->btPushEventDb->setDisabled(is_running);
	ui->btPullEventDb->setDisabled(is_running);
	m_dbTransferRunning = is_running;
	ui->btStartStopService->setDisabled(is_running);
	updateServiceStatus();
	// When transfer is finished, successfully or not, the server DB can accept recchng signals again
	setRecChngSignalsPostponed(is_running && postpone_recchng_signals);
}

void QxEventServiceWidget::setRecChngSignalsPostponed(bool is_postponed)
{
	if (auto *svc = service()) {
		svc->setRecChngSignalsPostponed(is_postponed);
	}
}

void QxEventServiceWidget::pushEventDb()
{
	using namespace shv::chainpack;

	auto upload = createDbTransfer("pushDb");
	if (!upload) {
		return;
	}
	if (!qf::gui::dialogs::MessageBox::askYesNo(this, tr("Replace database of event %1 on the server with the local event data?").arg(upload->eventId), false)) {
		return;
	}

	// Changes made from now on might be missing in the exported snapshot (tables are copied one by one)
	// and in Replica mode the server would apply their recchng signals to the DB which is going to be replaced by the snapshot.
	// Postpone them until the push is finished, so the server applies them to the pushed DB.
	// In other modes the server ignores recchng signals of this QE, there is nothing to postpone.
	setDbTransferRunning(true, service()->isEventDbModeReplica());
	setMessage(tr("Exporting event database"), MessageType::Progress);
	// repaint the message before the export, it blocks in single file mode
	ui->lblStatus->repaint();
	auto *fwk = qf::gui::framework::MainWindow::frameWork();
	QString err_str;
	// Consistent snapshot is required, changes made to already copied tables would be missing in the pushed DB.
	// It is guaranteed even if the progress callback processes events.
	const QByteArray event_qbe_data = getPlugin<EventPlugin>()->eventQbeData(&err_str, [fwk](const QString &msg, int completed, int total) {
		fwk->showProgress(msg, completed, total);
	}, true);
	fwk->hideProgress();
	if (event_qbe_data.isEmpty()) {
		setMessage(tr("Event database export error: %1").arg(err_str), MessageType::Error);
		setDbTransferRunning(false, false);
		return;
	}

	// qCompress() prepends 4 bytes of uncompressed size to the zlib stream, the server expects the plain zlib stream
	upload->data = qCompress(event_qbe_data).mid(4);
	upload->sha1 = QCryptographicHash::hash(event_qbe_data, QCryptographicHash::Sha1);

	callDbFileMethod(upload, "stat", {}, [this, upload](const RpcValue &stat) {
		upload->chunkSize = stat.asIMap().value(FILE_STAT_MAX_WRITE).toInt();
		if (upload->chunkSize <= 0) {
			setMessage(tr("Event database push error, invalid max write size in stat result: %1").arg(upload->chunkSize), MessageType::Error);
			setDbTransferRunning(false, false);
			return;
		}
		// an unfinished previous upload might be left on the server
		callDbFileMethod(upload, "truncate", 0, [this, upload](const RpcValue &) {
			pushEventDbChunk(upload);
		});
	});
}

void QxEventServiceWidget::pushEventDbChunk(const std::shared_ptr<DbTransfer> &upload)
{
	using namespace shv::chainpack;

	if (upload->offset >= upload->data.size()) {
		setMessage(tr("Installing event database"), MessageType::Progress);
		RpcValue sha1(reinterpret_cast<const uint8_t*>(upload->sha1.constData()), static_cast<size_t>(upload->sha1.size()));
		callDbFileMethod(upload, "commit", sha1, [this](const RpcValue &) {
			setMessage(tr("Event database pushed OK"));
			setDbTransferRunning(false, false);
		}, PUSH_DB_COMMIT_TIMEOUT_MSEC);
		return;
	}

	setMessage(tr("Uploading event database %1 / %2 kB").arg(upload->offset / 1024).arg(upload->data.size() / 1024), MessageType::Progress);
	auto chunk_size = std::min(upload->chunkSize, upload->data.size() - upload->offset);
	RpcValue data(reinterpret_cast<const uint8_t*>(upload->data.constData() + upload->offset), static_cast<size_t>(chunk_size));
	RpcList params{RpcValue(upload->offset), data};
	upload->offset += chunk_size;
	callDbFileMethod(upload, "write", params, [this, upload](const RpcValue &) {
		pushEventDbChunk(upload);
	});
}

void QxEventServiceWidget::pullEventDb()
{
	using namespace shv::chainpack;

	auto download = createDbTransfer("pullDb");
	if (!download) {
		return;
	}
	setDbTransferRunning(true, false);
	setMessage(tr("Creating event database snapshot"), MessageType::Progress);
	callDbFileMethod(download, "snapshotNow", {}, [this, download](const RpcValue &generation) {
		download->generation = generation.toInt64();
		callDbFileMethod(download, "stat", {}, [this, download](const RpcValue &stat) {
			const auto &stat_map = stat.asIMap();
			download->size = stat_map.value(FILE_STAT_SIZE).toInt64();
			download->chunkSize = stat_map.value(FILE_STAT_MAX_READ).toInt64();
			if (download->size <= 0 || download->chunkSize <= 0) {
				setMessage(tr("Event database pull error, invalid stat result: %1").arg(QString::fromStdString(stat.toCpon())), MessageType::Error);
				setDbTransferRunning(false, false);
				return;
			}
			download->data.reserve(download->size);
			pullEventDbChunk(download);
		});
	}, PULL_DB_SNAPSHOT_TIMEOUT_MSEC);
}

void QxEventServiceWidget::pullEventDbChunk(const std::shared_ptr<DbTransfer> &download)
{
	using namespace shv::chainpack;

	if (download->offset >= download->size) {
		verifyPulledEventDb(download);
		return;
	}

	setMessage(tr("Downloading event database %1 / %2 kB").arg(download->offset / 1024).arg(download->size / 1024), MessageType::Progress);
	auto chunk_size = std::min(download->chunkSize, download->size - download->offset);
	RpcList params{RpcValue(download->offset), RpcValue(chunk_size), RpcValue(download->generation)};
	callDbFileMethod(download, "read", params, [this, download](const RpcValue &result) {
		const auto &chunk = result.asBlob();
		// the server can return less data than requested, but no data means that the file got shorter
		if (chunk.empty()) {
			setMessage(tr("Event database pull error, unexpected end of data at offset %1 of %2").arg(download->offset).arg(download->size), MessageType::Error);
			setDbTransferRunning(false, false);
			return;
		}
		download->data.append(reinterpret_cast<const char*>(chunk.data()), static_cast<qsizetype>(chunk.size()));
		download->offset = download->data.size();
		pullEventDbChunk(download);
	});
}

void QxEventServiceWidget::verifyPulledEventDb(const std::shared_ptr<DbTransfer> &download)
{
	using namespace shv::chainpack;

	setMessage(tr("Verifying event database"), MessageType::Progress);
	callDbFileMethod(download, "sha1", {}, [this, download](const RpcValue &result) {
		const auto &server_sha1 = result.asBlob();
		const auto sha1 = QCryptographicHash::hash(download->data, QCryptographicHash::Sha1);
		// the snapshot can still be replaced after the last chunk was read
		if (sha1 != QByteArray(reinterpret_cast<const char*>(server_sha1.data()), static_cast<qsizetype>(server_sha1.size()))) {
			setMessage(tr("Event database pull error, downloaded data does not match the server SHA-1"), MessageType::Error);
			setDbTransferRunning(false, false);
			return;
		}
		setDbTransferRunning(false, false);
		// qUncompress() expects 4 bytes of uncompressed size before the zlib stream, the server sends the plain zlib stream.
		// Zero size is just a hint, the output buffer grows as needed.
		download->data = qUncompress(QByteArray(4, '\0') + download->data);
		if (download->data.isEmpty()) {
			setMessage(tr("Event database pull error, cannot decompress downloaded data"), MessageType::Error);
			return;
		}
		processPulledEventDb(download);
	}, PULL_DB_SHA1_TIMEOUT_MSEC);
}

void QxEventServiceWidget::processPulledEventDb(const std::shared_ptr<DbTransfer> &download)
{
	setMessage(tr("Event database pulled OK"));
	QMessageBox mbx(QMessageBox::Question, tr("Pull DB"),
					tr("Event database %1 pulled OK.\n\n"
					   "Import pulled data to the currently open event, or save it as a file?").arg(download->eventId),
					QMessageBox::Cancel, this);
	auto *bt_import = mbx.addButton(tr("Import to open event"), QMessageBox::AcceptRole);
	auto *bt_save = mbx.addButton(tr("Save as file"), QMessageBox::AcceptRole);
	mbx.setDefaultButton(bt_save);
	mbx.exec();
	if (mbx.clickedButton() == bt_import) {
		importPulledEventDb(download);
	}
	else if (mbx.clickedButton() == bt_save) {
		savePulledEventDb(download);
	}
	else {
		setMessage();
	}
}

void QxEventServiceWidget::importPulledEventDb(const std::shared_ptr<DbTransfer> &download)
{
	auto *event_plugin = getPlugin<EventPlugin>();
	const QString event_name = event_plugin->eventDbName();
	if (!qf::gui::dialogs::MessageBox::askYesNo(this, tr("Replace all data of the open event '%1' with the data pulled from the server?\n\n"
			"Local changes not present on the server will be lost.").arg(event_name), false)) {
		setMessage();
		return;
	}
	QTemporaryDir tmp_dir;
	if (!tmp_dir.isValid()) {
		setMessage(tr("Cannot create temporary directory: %1").arg(tmp_dir.errorString()), MessageType::Error);
		return;
	}
	const QString file_name = tmp_dir.filePath(QStringLiteral("pulled-event.qbe"));
	{
		QFile f(file_name);
		if (!f.open(QFile::WriteOnly) || f.write(download->data) != download->data.size()) {
			setMessage(tr("Cannot write file %1: %2").arg(file_name, f.errorString()), MessageType::Error);
			return;
		}
	}
	setMessage(tr("Importing event database"), MessageType::Progress);
	ui->lblStatus->repaint();
	if (event_plugin->replaceOpenEventData(file_name)) {
		setMessage(tr("Event database imported to event '%1'").arg(event_name));
	}
	else {
		setMessage(tr("Event database import error, see application log for details"), MessageType::Error);
	}
}

void QxEventServiceWidget::savePulledEventDb(const std::shared_ptr<DbTransfer> &download)
{
	const QString ext = QStringLiteral(".qbe");
	QString file_name = qf::gui::dialogs::FileDialog::getSaveFileName(this, tr("Save event database as"), QStringLiteral("event-%1%2").arg(download->eventId).arg(ext), tr("Quick Event files *%1 (*%1)").arg(ext));
	if (file_name.isEmpty()) {
		setMessage();
		return;
	}
	if (!file_name.endsWith(ext, Qt::CaseInsensitive)) {
		file_name += ext;
	}
	QSaveFile f(file_name);
	if (f.open(QFile::WriteOnly) && f.write(download->data) == download->data.size() && f.commit()) {
		setMessage(tr("Event database saved to %1").arg(file_name));
	}
	else {
		setMessage(tr("Cannot write file %1: %2").arg(file_name, f.errorString()), MessageType::Error);
	}
}

void QxEventServiceWidget::callDbFileMethod(const std::shared_ptr<DbTransfer> &transfer, const char *method, const shv::chainpack::RpcValue &param, const std::function<void (const shv::chainpack::RpcValue &)> &on_success, int timeout_msec)
{
	auto *rpc_call = shv::iotqt::rpc::RpcCall::create(transfer->rpc)
			->setShvPath(transfer->shvPath)
			->setMethod(method)
			->setParams(param)
			->setTimeout(timeout_msec)
			// methods of this node are flagged UserIDRequired, the broker fills the ID in
			->setUserId(std::string{})
			->setExtraMetaData(transfer->metaData);
	connect(rpc_call, &shv::iotqt::rpc::RpcCall::maybeResult, this, [this, method, on_success](const ::shv::chainpack::RpcValue &result, const shv::chainpack::RpcError &error) {
		if (error.isValid()) {
			setMessage(tr("Event database transfer error, method %1: %2").arg(method).arg(error.toString()), MessageType::Error);
			setDbTransferRunning(false, false);
		}
		else {
			on_success(result);
		}
	});
	rpc_call->start();
}

}
