#pragma once

#include <QVariantMap>
#include <QString>

namespace Event::services {

struct OResultsConfig
{
	static OResultsConfig fromVariantMap(const QVariantMap &map);
	QVariantMap toVariantMap() const;

	QString eventName;
	int eventId = 0;
};

} // namespace Event::services
