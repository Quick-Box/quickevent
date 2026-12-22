#pragma once

#include <qf/gui/framework/plugin.h>

#include <qf/core/utils.h>

namespace qf {

namespace core {  namespace model { class SqlTableModel; }}
namespace core {  namespace utils { class TreeTable; }}

namespace gui {
class Action;
namespace framework {
class PartWidget;
class DockWidget;
}}

}

namespace quickevent {  namespace core {  namespace si { class CheckedCard; }}}
namespace quickevent::core::exporters { class IofResultsDelta; }

namespace Relays {

class RelaysPlugin : public qf::gui::framework::Plugin
{
	Q_OBJECT
	Q_PROPERTY(qf::gui::framework::PartWidget* partWidget READ partWidget FINAL)
private:
	using Super = qf::gui::framework::Plugin;
public:
	RelaysPlugin(QObject *parent = nullptr);
	~RelaysPlugin() override = default;

	qf::gui::framework::PartWidget *partWidget() {return m_partWidget;}

	Q_INVOKABLE QObject* createRelayDocument(QObject *parent);
	Q_INVOKABLE int editRelay(int id, int mode);

	/// assign class start time, if it is set, to the first leg of relay, if the leg has no start time yet
	void assignFirstLegStartTime(int relay_id);

	Q_SIGNAL void dbEventNotify(const QString &domain, int connection_id, const QVariant &payload);
	Q_SIGNAL void competitorEdited(); // used to clear caches with competitors

	Q_SIGNAL void nativeInstalled();

	qf::core::utils::TreeTable nLegsResultsTable(const QString &where_option, int leg_count, int places, bool exclude_not_finish, const QString &relay_filter = QString());
	qf::core::utils::TreeTable nLegsClassResultsTable(int class_id, int leg_count, int places, bool exclude_not_finish, const QString &relay_filter = QString());
	QString startListIofXml30();
	/// @param delta when set, only teams changed since the last committed export are exported (status="Delta"),
	/// empty string is returned when nothing changed
	QString resultsIofXml30(quickevent::core::exporters::IofResultsDelta *delta = nullptr);
	QVariant startListByClassesTableData(const QString &class_filter, bool with_vacants);
private:
	Q_SLOT void onInstalled();
	void onDbEventNotify(const QString &domain, int connection_id, const QVariant &data);
	void processRunnerFinished(const quickevent::core::si::CheckedCard &checked_card);
private:
	qf::gui::framework::PartWidget *m_partWidget = nullptr;
};

}

