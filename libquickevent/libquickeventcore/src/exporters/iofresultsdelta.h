#pragma once

#include "../quickeventcoreglobal.h"

#include <QByteArray>
#include <QHash>
#include <QString>
#include <QVariantList>

namespace quickevent::core::exporters {

/// Remembers fingerprints of uploaded IOF XML 3.0 results to export ResultList with status="Delta",
/// it contains only changes since the last successfully uploaded list
class QUICKEVENTCORE_DECL_EXPORT IofResultsDelta
{
public:
	/// starts a new export, full list is exported when nothing was uploaded yet, stage changed or the list became Complete
	/// @return true when only changed results are exported
	bool begin(int stage_id, const QString &full_status);
	/// remembers the fingerprint of the result
	/// @param id runs.id for PersonResult, relays.id for TeamResult
	/// @return true when the result has to be exported
	bool isChanged(int id, const QVariantList &class_info, const QVariantList &result);
	/// to be called when the exported list was uploaded successfully
	void commit();
	void reset();
private:
	QHash<int, QByteArray> m_sent;
	QHash<int, QByteArray> m_pending;
	QString m_sentStatus;
	QString m_pendingStatus;
	int m_stageId = 0;
	bool m_isDelta = false;
};

}
