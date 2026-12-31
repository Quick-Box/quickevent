#pragma once

#include "quickeventcoreglobal.h"

#include <qf/core/utils.h>

#include <QList>
#include <QString>
#include <QVariantMap>

#include <optional>

namespace quickevent {
namespace core {
	
struct QUICKEVENTCORE_DECL_EXPORT CodeDef
{
	enum class Type {Invalid, Start, Finish, Control};

	static constexpr int START_PUNCH_CODE = 10;
	static constexpr int FINISH_PUNCH_CODE = 900;
	static constexpr int PUNCH_CODE_MIN = 30;
	static constexpr int PUNCH_CODE_MAX = FINISH_PUNCH_CODE - 1;

	int code = 0;
	double latitude = 0;
	double longitude = 0;
	int distance = 0; // from the previous control in meters
	QList<int> altCodes = {}; // station codes accepted instead of the code
	bool outOfOrder = false; // missing punch is not an error

	static CodeDef fromVariantMap(const QVariantMap &map);
	QVariantMap toVariantMap() const;

	Type type() const { return codeToType(code); }
	static const char* typeToString(Type t);

	static int codeFromString(const QString &code_str);
	static QString codeToString(int code);
	static Type codeToType(int code);
	static std::optional<int> codeToStartNumber(int code);
	static std::optional<int> codeToFinishNumber(int code);
	static int startNumberToCode(int start);

	QString toString() const;
};

}}
