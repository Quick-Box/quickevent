#pragma once

#include <QDateTime>
#include <QString>

namespace Event::services {

struct OFeedConfig
{
    OFeedConfig();
    static OFeedConfig fromVariantMap(const QVariantMap& map);
    QVariantMap toVariantMap() const;

	QString hostUrl;
	QString eventId;
	QDateTime lastStartChangelogCall;
	QDateTime lastOfficeChangelogCall;
	bool runXmlValidation = true;
	bool runStartChangesProcessing = false;
	bool runOfficeChangesProcessing = false;
	bool uploadStartList = true;
	bool uploadResults = true;
	bool uploadCourses = true;
	bool uploadRentalCards = true;
	// Non-stage-specific field, stored as ofeed.introTourShowed
	bool introTourShowed = false;
};

}
