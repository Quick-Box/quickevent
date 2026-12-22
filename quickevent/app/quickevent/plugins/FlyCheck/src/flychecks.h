#pragma once

#include <QCoreApplication>
#include <QList>
#include <QString>

namespace FlyCheck {

enum class Severity { Error, Warning };

enum class CheckType {
	DuplicateSi,
	MissingSi,
	LentCardNotReturned,
	MultipleReadouts,
	FinishedNotReadOut,
	RelayLegCountMissing,
	RelayLegMissing,
	RelayLegDuplicate,
	RelayLegOverCount,
	SameStartFirstControl,
	SameCourseInterleaved,
	SameCourseGap,
	BadCheck,
	CheckMissing,
	FastFirstControl,
	StartPunchOutsideBlock,
	ReserveTimeMismatch,
};

struct Finding
{
	Severity severity;
	CheckType type;
	int competitorId = 0;
	int siId = 0;
	QString className;
	QString name;
	QString message;
};

class FlyChecks
{
	Q_DECLARE_TR_FUNCTIONS(FlyCheck::FlyChecks)
public:
	static QList<Finding> run(int stage_id, bool is_relays);
	static QString severityName(Severity severity);
	static QString checkName(CheckType type);
	/// event types the check is run for
	enum class Scope { All, Individual, Relays };
	/// legend: checks in display order with severity and short description
	struct CheckInfo { CheckType type; Severity severity; Scope scope; QString description; };
	static QList<CheckInfo> checkInfos();
};

}
