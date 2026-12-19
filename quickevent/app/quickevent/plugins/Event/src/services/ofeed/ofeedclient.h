#ifndef OFEEDCLIENT_H
#define OFEEDCLIENT_H

#pragma once

#include "../service.h"

#include <quickevent/core/exporters/iofresultsdelta.h>

#include <QMap>
#include <QHash>
#include <QSet>
#include <QVariantMap>
#include <QDateTime>

#include <functional>

class QTimer;
class QNetworkAccessManager;
class QNetworkReply;

namespace qf::core::sql { struct QxRecChng; }

namespace Event::services {

class OFeedClientSettings : public ServiceSettings
{
	using Super = ServiceSettings;

	QF_VARIANTMAP_FIELD2(int, e, setE, xportIntervalSec, 60)
	QF_VARIANTMAP_FIELD2(int, c, setC, hangesIntervalSec, 15)
	QF_VARIANTMAP_FIELD2(int, c, setC, redentialCheckIntervalMin, 60)
public:
	OFeedClientSettings(const QVariantMap &o = QVariantMap()) : Super(o) {}
};

class OFeedClient : public Service
{
	Q_OBJECT

	using Super = Service;
signals:
	void credentialsStatusChanged(bool valid);
	void exportTimerFired();
	void changesTimerFired();
	void credentialCheckFired();

public:
	OFeedClient(QObject *parent);

	void run() override;
	void stop() override;
	void setRunning(bool on) override;
	OFeedClientSettings settings() const {return OFeedClientSettings(m_settings);}

	static QString serviceName();
	QString serviceDescription() const override;

	/// uploads results changed since the last successful upload, @param full_list uploads complete results
	void exportResultsIofXml3(bool full_list = false);
	void exportStartListIofXml3(std::function<void()> on_success = nullptr);
	void processChanges(std::function<void()> on_done = nullptr);
	void loadSettings() override;
	void onQxRecChng(const qf::core::sql::QxRecChng &recchng, QObject *source);

	QString hostUrl() const;
	void setHostUrl(QString eventId);
	QString eventId() const;
	void setEventId(QString eventId);
	QString eventPassword() const;
	void setEventPassword(QString eventPassword);
	QDateTime lastChangelogCall(const QString &origin);
	void setLastChangelogCall(const QString &origin, QDateTime lastChangelogCall);
	bool runXmlValidation();
	void setRunXmlValidation(bool runXmlValidation);
	bool runStartChangesProcessing();
	void setRunStartChangesProcessing(bool runStartChangesProcessing);
	bool runOfficeChangesProcessing();
	void setRunOfficeChangesProcessing(bool runOfficeChangesProcessing);
	bool uploadStartList();
	void setUploadStartList(bool on);
	bool uploadResults();
	void setUploadResults(bool on);
	bool uploadCourses();
	void setUploadCourses(bool on);
	/// uploads the courses with a class of the current stage, OFeed deletes the courses missing in the upload
	void syncCourses();
	bool uploadRentalCards();
	void setUploadRentalCards(bool on);
	/// uploads the rental cards table (lentcards), "ignored" and deleted cards are uploaded as not active
	void syncRentalCards();
	bool printEventImageOnReceipt() const;
	void setPrintEventImageOnReceipt(bool on);
	bool printEventQrCodeOnReceipt() const;
	void setPrintEventQrCodeOnReceipt(bool on);
	int receiptImageHeightMm() const;
	void setReceiptImageHeightMm(int height_mm);
	QString receiptEventLinkUrl() const;
	QString defaultReceiptEventLinkUrl() const;
	void setReceiptEventLinkUrl(QString link_url);
	QString receiptEventQrCodeCaption() const;
	QString defaultReceiptEventQrCodeCaption() const;
	void setReceiptEventQrCodeCaption(QString caption);
	bool introTourShowed() const;
	void setIntroTourShowed(bool shown);
	bool hasCachedEventImage() const;
	QString cachedEventImageBase64() const;
	QString cachedEventImageFormat() const;
	void refreshEventImageCache(std::function<void(bool success, const QString &message)> callback = nullptr);
	void testConnection(const QString &hostUrl,
						const QString &eventId,
						const QString &eventPassword,
						std::function<void(bool success, const QString &message)> callback);
	int credentialsValid() const { return m_credentialsValid; }
	int credentialCheckRemainingMs() const;
	int credentialCheckIntervalMs() const;
	int exportTimerRemainingMs() const;
	int exportTimerIntervalMs() const;
	int changesTimerRemainingMs() const;
	int changesTimerIntervalMs() const;
	/// identity of this installation in the OFeed live status monitoring, generated once
	static QString sourceId();
	static QString instanceName();
	static void setInstanceName(const QString &name);
	/// time of the last heartbeat confirmed by OFeed
	QDateTime lastHeartbeatAt() const { return m_lastHeartbeatAt; }

private:
	/// changed fields of one runs record, collected between the flush timer shots
	struct PendingRunChange
	{
		QVariantMap runFields;
		QVariantMap competitorFields;
	};

	QTimer *m_exportTimer = nullptr;
	QTimer *m_changesTimer = nullptr;
	QTimer *m_credentialCheckTimer = nullptr;
	QTimer *m_runChangeFlushTimer = nullptr;
	QTimer *m_coursesSyncTimer = nullptr;
	QTimer *m_rentalCardsSyncTimer = nullptr;
	QMap<int, PendingRunChange> m_pendingRunChanges;
	/// runs not created in OFeed yet (start time is required, but not set, or the create request failed)
	QSet<int> m_pendingNewRuns;
	/// runs with a create request on the way, protects against duplicate creates
	QSet<int> m_createsInFlight;
	/// runs of competitors stored from OFeed, their insert DB event must not be sent back (consumed once per run)
	QSet<int> m_runsInsertedFromOFeed;
	/// failures of changelog entries by protocol id, the entry is given up after the limit (lost on restart)
	QHash<int, int> m_changeFailures;
	/// results uploaded last time, used to upload only changed results (IOF XML status="Delta")
	quickevent::core::exporters::IofResultsDelta m_resultsDelta;
	QNetworkAccessManager *m_networkManager = nullptr;
	const QString OFEED_API_URL = "https://api.orienteerfeed.com";
	bool m_eventImageStartupAttempted = false;
	int m_credentialsValid = -1;  // -1=unknown, 0=invalid, 1=valid
	bool m_credentialWarningShown = false;
	bool m_resultsExportInProgress = false;
	bool m_startListExportInProgress = false;
	bool m_changesProcessingInProgress = false;
	bool m_processingOFeedChanges = false;
	bool m_startupCheckInProgress = false;
	bool m_coursesSyncInProgress = false;
	/// courses changed while the upload was running, they are uploaded again after it
	bool m_coursesSyncPending = false;
	bool m_rentalCardsSyncInProgress = false;
	/// rental cards changed while the upload was running, they are uploaded again after it
	bool m_rentalCardsSyncPending = false;
	/// cards deleted from lentcards, OFeed does not delete cards, they are uploaded as not active
	// ponytail: lost on restart, the card stays active in OFeed then, persist it if deleting cards gets common
	QSet<int> m_deletedRentalCards;
	/// export tick that was skipped because a changes cycle was running
	bool m_exportDeferred = false;
	QTimer *m_heartbeatTimer = nullptr;
	bool m_heartbeatInFlight = false;
	/// incremented by stop(), replies of the requests sent before are ignored
	int m_serviceGeneration = 0;
	/// failed heartbeats in a row, used for the exponential backoff
	int m_heartbeatFailures = 0;
	/// host url and event id the device was registered for, registration is repeated when they change
	QString m_registeredFor;
	QDateTime m_lastHeartbeatAt;

private:
	qf::gui::framework::DialogWidget *createDetailWidget() override;
	void onExportTimerTimeOut();
	void onChangesTimerTimeOut();
	void exportStartListAndResults(bool only_enabled = false);
	void runDeferredExport();
	void init();
	void ensureEventImageCachedAtStartup();
	void startService();
	void setCredentialsInvalid();
	void showStartupCredentialError(const QString &message);
	// QString receiptConfigKey(const QString &suffix) const;
	// QVariant receiptConfigValue(const QString &suffix, const QVariant &default_value = QVariant()) const;
	// void setReceiptConfigValue(const QString &suffix, const QVariant &value);
	void setCachedEventImage(const QByteArray &raw_data, const QString &format);
	void clearCachedEventImage();
	void checkCredentials();
	/// registers the device first if not registered for the current event yet, then sends the heartbeat
	void sendHeartbeat();
	/// @param registered_for set for the registration reply, empty for the heartbeat one
	void onHeartbeatReply(QNetworkReply *reply, const QString &registered_for);
	void sendFile(QString name, QString request_path, QString file, std::function<void()> on_success = nullptr, std::function<void()> on_done = nullptr);
	void sendCompetitorUpdate(QString json_body, int competitor_id, bool usingExternalId, std::function<void(bool)> on_done);
	void sendCompetitorAdded(QString json_body, int run_id);
	void sendCompetitorDeleted(int run_id);
	void onCompetitorAdded(int competitor_id);
	bool canCreateCompetitor(int run_id) const;
	void createCompetitorOrDefer(int run_id);
	void queueRunChange(int run_id, const QString &table, const QVariantMap &fields);
	void flushRunChanges();
	void sendRentalCardReturned(int run_id, bool returned);
	QJsonObject coursesImportData() const;
	void finishCoursesSync();
	void finishRentalCardsSync();
	void onRunChanged(int run_id, const QVariantMap &run_fields, const QVariantMap &competitor_fields);
	void sendGraphQLRequest(const QString &query, const QJsonObject &variables, std::function<void(QJsonObject)> callback, bool withAuthorization);
	void getChangesByOrigin(const QString &origin, std::function<void()> on_done = nullptr);
	QDateTime processCompetitorsChanges(QJsonArray data_array);
	void markChangelogEntryAsProcessed(int protocolId);
	void processCardChange(int runs_id, const QString &new_value, bool office);
	void processStatusChange(int runs_id, const QString &new_value);
	void processNoteChange(int runs_id, const QString &new_value);
	void processCorridorTimeUpdate(int runs_id, const QDateTime &created_at);
	int processNewRunner(const QJsonObject &change);
	bool processCompetitorChange(const QString &type, int runs_id, const QJsonObject &competitor);
	bool retryChange(int protocol_id);
	void storeChange(const QJsonObject &change, int runs_id = 0);
	void syncEntryPayments(std::function<void()> on_done);
	void processEntryPayments(const QJsonArray &entries);
	QByteArray zlibCompress(QByteArray data);
};

}

#endif // OFEEDCLIENT_H
