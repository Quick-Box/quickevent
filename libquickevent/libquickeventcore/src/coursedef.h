#ifndef QUICKEVENT_CORE_COURSEDEF_H
#define QUICKEVENT_CORE_COURSEDEF_H

#include "quickeventcoreglobal.h"
#include "codedef.h"

#include <QList>
#include <QString>
#include <QVariantMap>

namespace quickevent {
namespace core {

struct QUICKEVENTCORE_DECL_EXPORT CourseDef
{
	int id = 0;
	QString name;
	int length = 0;
	int climb = 0;
	CodeDef startCode;
	QList<CodeDef> codes = {}; // controls only, without start and finish
	CodeDef finishCode;

	bool isValid() const { return id > 0; }

	static CourseDef fromVariantMap(const QVariantMap &map);
	QVariantMap toVariantMap() const;
};

} // namespace core
} // namespace quickevent

#endif // QUICKEVENT_CORE_COURSEDEF_H
