#include "iofresultsdelta.h"

#include <QCryptographicHash>
#include <QDataStream>
#include <QIODevice>

namespace quickevent::core::exporters {

bool IofResultsDelta::begin(int stage_id, const QString &full_status)
{
	if (stage_id != m_stageId) {
		reset();
		m_stageId = stage_id;
	}
	m_pending.clear();
	m_pendingStatus = full_status;
	const auto complete = QStringLiteral("Complete");
	m_isDelta = !m_sent.isEmpty() && !(full_status == complete && m_sentStatus != complete);
	return m_isDelta;
}

bool IofResultsDelta::isChanged(int id, const QVariantList &class_info, const QVariantList &result)
{
	QByteArray data;
	{
		QDataStream ds(&data, QIODevice::WriteOnly);
		ds << class_info << result;
	}
	QByteArray fingerprint = QCryptographicHash::hash(data, QCryptographicHash::Md5);
	bool changed = !m_isDelta || m_sent.value(id) != fingerprint;
	m_pending.insert(id, fingerprint);
	return changed;
}

void IofResultsDelta::commit()
{
	m_sent.swap(m_pending);
	m_pending.clear();
	m_sentStatus = m_pendingStatus;
}

void IofResultsDelta::reset()
{
	m_sent.clear();
	m_pending.clear();
	m_sentStatus.clear();
	m_pendingStatus.clear();
	m_isDelta = false;
}

}
