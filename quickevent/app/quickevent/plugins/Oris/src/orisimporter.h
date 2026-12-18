#ifndef ORISIMPORTER_H
#define ORISIMPORTER_H

#include <QObject>

#include <functional>

class QUrl;
class QJsonDocument;
class QNetworkAccessManager;
class QProgressDialog;

class OrisImporter : public QObject
{
	Q_OBJECT
public:
	explicit OrisImporter(QObject *parent = nullptr);

	static QString orisDomainName();

	void chooseAndImport();
	void importEvent(int event_id, std::function<void()> success_callback = nullptr);
	void syncCurrentEventEntries(std::function<void()> success_callback = nullptr);
	void importRegistrations(std::function<void()> success_callback = nullptr);
	void importClubs(std::function<void()> success_callback = nullptr);
	void importMissingOneTimeClubs();

	static void saveJsonBackup(const QString &fn, const QJsonDocument &jsd);
	void getJsonAndProcess(const QUrl &url, QObject *context, std::function<void (const QJsonDocument &data)> process_call_back, std::function<void ()> finished_callback = nullptr);
	void getTextAndProcess(const QUrl &url, QObject *context, std::function<void (const QByteArray &)> process_call_back);
protected:
	void syncEventEntries(int event_id, std::function<void()> success_callback);
	void syncRelaysEntries(int event_id, std::function<void()> success_callback);

	void getAndImportClub(const QString &club, const QString &key, std::function<void (bool imported)> finished_callback = nullptr);

private:
	QNetworkAccessManager *networkAccessManager();
private:
	QNetworkAccessManager *m_networkAccessManager = nullptr;
	QProgressDialog *m_downloadProgressDialog = nullptr;
	int m_pendingDownloadCount = 0;
};

#endif // ORISIMPORTER_H
