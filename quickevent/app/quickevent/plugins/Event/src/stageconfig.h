#pragma once

#include <siut/sipunch.h>

#include <QDateTime>
#include <QList>
#include <QMap>
#include <QString>
#include <QVariantMap>
#include <vector>

namespace Event {

struct StartSlotConfig
{
	static StartSlotConfig fromVariantMap(const QVariantMap &map);
	QVariantMap toVariantMap() const;

	int startOffset = 0;
	bool ignoreClassClashCheck = false;
	bool locked = false;
};

struct DrawingConfig
{
	static DrawingConfig fromString(const QString& str);
	static DrawingConfig fromVariantMap(const QVariantMap &map);
	QVariantMap toVariantMap() const;
	const StartSlotConfig &startSlotConfig(int index) const;
	StartSlotConfig startSlotConfig(int index, const QString &start_code) const;
	void setStartSlots(const QString &start_code, const std::vector<StartSlotConfig> &slots_vec);
	std::vector<StartSlotConfig> startSlots;
	QVariantMap startLayouts;
};

// Codes with a special role in the stage, saved as one JSON value
// {"start": [...], "finish": [...], "check": [...], "radio": [...], "outOfOrder": [...], "alt": {"131": 31}}
// They are not in the codes table, because its records can be shared by courses of more stages.
struct StationCodes
{
	static StationCodes fromVariant(const QVariant &v);
	QVariantMap toVariantMap() const;

	// codes separated by comma or space, invalid items are ignored
	static QList<int> parseCodes(const QString &codes);
	static QString codesToString(const QList<int> &codes);
	// station type of the code, Unknown if the code is not in any of the lists
	siut::SIPunch::StationType stationType(int code) const;

	// course code replaced by the station code, the same code if it is not an alt code
	int resolveAltCode(int code) const { return alt.value(code, code); }
	QList<int> altCodes(int course_code) const { return alt.keys(course_code); }
	// alt code used by another course code already is moved to this one
	void setAltCodes(int course_code, const QList<int> &alt_codes);
	static void setListed(QList<int> &codes, int code, bool is_listed);

	bool operator==(const StationCodes &) const = default;

	// codes of radio stations, the SI radio punch does not tell the station mode
	QList<int> start;
	QList<int> finish;
	QList<int> check;
	// course codes
	QList<int> radio;
	QList<int> outOfOrder; // missing punch is not an error
	QMap<int, int> alt; // station code -> course code
};

struct StageConfig
{
	static StageConfig fromVariantMap(const QVariantMap &map);
	QVariantMap toVariantMap() const;

	QDateTime startDateTime;
	bool useAllMaps = false;
	DrawingConfig drawingConfig;
	StationCodes stationCodes;
};

} // namespace Event
