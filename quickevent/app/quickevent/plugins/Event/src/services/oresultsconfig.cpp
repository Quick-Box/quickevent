#include "oresultsconfig.h"

namespace Event::services {

OResultsConfig OResultsConfig::fromVariantMap(const QVariantMap &map)
{
	OResultsConfig ret;
	ret.eventName = map.value("eventName").toString();
	ret.eventId = map.value("eventId").toInt();
	return ret;
}

QVariantMap OResultsConfig::toVariantMap() const
{
	QVariantMap ret;
	ret["eventName"] = eventName;
	ret["eventId"] = eventId;
	return ret;
}

}
