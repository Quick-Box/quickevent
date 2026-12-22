#include "chooseoriseventdialog.h"
#include "plugins/Event/src/eventconfig.h"
#include "orisimporter.h"

#include <plugins/Event/src/eventplugin.h>
#include <plugins/Classes/src/classdocument.h>
#include <plugins/Competitors/src/competitordocument.h>
#include <plugins/Relays/src/relaysplugin.h>

#include <qf/gui/framework/mainwindow.h>
#include <qf/gui/dialogs/dialog.h>
#include <qf/gui/dialogs/getiteminputdialog.h>
#include <qf/gui/dialogs/filedialog.h>
#include <qf/gui/dialogs/messagebox.h>
#include <qf/gui/framework/plugin.h>
#include <qf/gui/dialogbuttonbox.h>
#include <qf/gui/style.h>

#include <qf/core/log.h>
#include <qf/core/sql/query.h>
#include <qf/core/sql/transaction.h>
#include <qf/core/utils/fileutils.h>
#include <qf/core/utils/htmlutils.h>
#include <qf/core/assert.h>

#include <QCheckBox>
#include <QDate>
#include <QHeaderView>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QNetworkReply>
#include <QProgressDialog>
#include <QPushButton>
#include <QTime>
#include <QToolBar>
#include <QTreeWidget>
#include <QUrl>
#include <QInputDialog>
#include <QMessageBox>
#include <QNetworkAccessManager>
#include <QVBoxLayout>

#include <algorithm>
#include <set>

using qf::gui::framework::getPlugin;
using Event::EventPlugin;
using Relays::RelaysPlugin;

void OrisImporter::saveJsonBackup(const QString &fn, const QJsonDocument &jsd)
{
	QString dir = qf::core::utils::FileUtils::osTempDir() + '/' + "quickevent";
	qf::core::utils::FileUtils::ensurePath(dir);
	QFile f(dir + '/' + fn + ".json");
	if(f.open(QFile::WriteOnly)) {
		QByteArray ba = jsd.toJson();
		f.write(ba);
	}
}

namespace {
QJsonDocument load_offline_json(const QString &fn)
{
	QJsonDocument ret;
	QString dir = qf::core::utils::FileUtils::osTempDir() + '/' + "quickevent";
	QFile f(dir + '/' + fn + ".load.json");
	if(f.open(QFile::ReadOnly)) {
		ret = QJsonDocument::fromJson(f.readAll());
	}
	return ret;
}

// shared parts of the ORIS sync changes dialog (individuals and relays)
struct SyncChangesView
{
	QToolBar *toolBar = nullptr;
	QLineEdit *filter = nullptr;
	QTreeWidget *tree = nullptr;
};

SyncChangesView createSyncChangesView(qf::gui::dialogs::Dialog &dlg, const QStringList &header_labels, const QString &html)
{
	qf::gui::framework::MainWindow *fwk = qf::gui::framework::MainWindow::frameWork();
	auto *bt_export = new QPushButton(OrisImporter::tr("Export"));
	QObject::connect(bt_export, &QPushButton::clicked, fwk, [fwk, html]() {
		QString fn = qf::gui::dialogs::FileDialog::getSaveFileName(fwk, OrisImporter::tr("Export as ..."), "changes.html", OrisImporter::tr("HTML files *.html (*.html)"));
		if(fn.isEmpty())
			return;
		if(!fn.endsWith(".html", Qt::CaseInsensitive))
			fn = fn + ".html";
		QFile f(fn);
		if(!f.open(QFile::WriteOnly)) {
			qf::gui::dialogs::MessageBox::showError(fwk, OrisImporter::tr("Cannot open file '%1' for writing.").arg(f.fileName()));
			return;
		}
		f.write(html.toUtf8());
	});
	dlg.buttonBox()->addButton(bt_export, QDialogButtonBox::ActionRole);

	SyncChangesView view;
	auto *central_widget = new QWidget();
	auto *layout = new QVBoxLayout(central_widget);
	view.toolBar = new QToolBar();
	view.tree = new QTreeWidget();
	layout->addWidget(view.toolBar);
	layout->addWidget(new QLabel(OrisImporter::tr("Highlighted cells show changes in format: value in QuickEvent -> value from ORIS")));
	layout->addWidget(view.tree);
	dlg.setCentralWidget(central_widget);
	dlg.setWindowTitle(OrisImporter::tr("Changes between ORIS and QuickEvent"));
	dlg.resize(1200, 700);

	QAction *act_resize = view.toolBar->addAction(qf::gui::Style::icon("zoom_fitwidth"), OrisImporter::tr("Resize columns to contents"));
	QTreeWidget *tree = view.tree;
	QObject::connect(act_resize, &QAction::triggered, &dlg, [tree]() {
		tree->header()->resizeSections(QHeaderView::ResizeToContents);
	});
	auto *lbl_filter = new QLabel();
	lbl_filter->setPixmap(qf::gui::Style::instance()->pixmap("find"));
	view.toolBar->addWidget(lbl_filter);
	view.filter = new QLineEdit();
	view.filter->setClearButtonEnabled(true);
	view.filter->setMaximumWidth(view.filter->fontMetrics().horizontalAdvance('X') * 25);
	view.toolBar->addWidget(view.filter);
	view.toolBar->addSeparator();
	view.tree->setHeaderLabels(header_labels);
	return view;
}

QTreeWidgetItem *addSyncGroup(QTreeWidget *tree)
{
	auto *item = new QTreeWidgetItem(tree);
	item->setFlags(item->flags() | Qt::ItemIsUserCheckable | Qt::ItemIsAutoTristate);
	item->setCheckState(0, Qt::Checked);
	item->setFirstColumnSpanned(true);
	return item;
}

void setSyncCell(QTreeWidgetItem *item, int col, const QString &orig, const QString &value, bool is_dirty)
{
	item->setText(col, is_dirty? orig + " -> " + value: value);
	item->setBackground(col, is_dirty? QBrush(QColor("khaki")): QBrush());
	item->setForeground(col, is_dirty? QBrush(Qt::black): QBrush());
}

// sets group captions with count of visible items, empty groups are hidden
void updateSyncGroups(const QList<std::pair<QTreeWidgetItem*, QString>> &groups)
{
	for(const auto &[group, caption] : groups) {
		int visible_count = 0;
		for(int i = 0; i < group->childCount(); ++i) {
			if(!group->child(i)->isHidden()) {
				visible_count++;
			}
		}
		group->setText(0, QStringLiteral("%1 (%2)").arg(caption).arg(visible_count));
		group->setHidden(visible_count == 0);
	}
}

// item matches when filter is found in it or in any of its child items
bool syncItemMatches(const QTreeWidgetItem *item, const QString &filter)
{
	if(filter.isEmpty()) {
		return true;
	}
	for(int col = 0; col < item->columnCount(); ++col) {
		if(item->text(col).contains(filter, Qt::CaseInsensitive)) {
			return true;
		}
	}
	for(int i = 0; i < item->childCount(); ++i) {
		if(syncItemMatches(item->child(i), filter)) {
			return true;
		}
	}
	return false;
}

struct LegValues
{
	QString lastName;
	QString firstName;
	QString registration;
	int siId = 0;

	bool operator==(const LegValues &) const = default;
	bool isEmpty() const { return lastName.isEmpty() && firstName.isEmpty() && registration.isEmpty(); }
	bool isSamePerson(const LegValues &o) const
	{
		if(!registration.isEmpty()) {
			return registration == o.registration;
		}
		return o.registration.isEmpty() && lastName == o.lastName && firstName == o.firstName;
	}
};

struct LegChange
{
	int runId = 0; // 0 = leg does not exist in QE
	int origCompetitorId = 0;
	LegValues orig; // from QE
	LegValues oris; // from ORIS, empty when leg is not in ORIS

	LegValues value(bool keep_si) const
	{
		LegValues ret = oris;
		if(keep_si && runId > 0 && oris.isSamePerson(orig)) {
			ret.siId = orig.siId;
		}
		return ret;
	}
	bool isDirty(bool keep_si) const { return value(keep_si) != orig; }
};

enum class RelayChangeMode { Insert, Edit, Delete };

struct RelayChange
{
	RelayChangeMode mode = RelayChangeMode::Insert;
	int relayId = 0; // 0 = new relay
	int importId = 0;
	int origImportId = 0; // differs from importId when relay imported other way (e.g. IOF XML) is paired by name, it is not shown as change
	int classId = 0;
	int origClassId = 0;
	QString club;
	QString origClub;
	QString name;
	QString origName;
	QString origNote;
	QMap<int, LegChange> legs; // leg number -> leg

	bool hasChanges(bool keep_si) const
	{
		if(mode != RelayChangeMode::Edit) {
			return true;
		}
		return classId != origClassId || club != origClub || name != origName
				|| std::any_of(legs.cbegin(), legs.cend(), [keep_si](const LegChange &leg) { return leg.isDirty(keep_si); });
	}
};

// columns: Class, Club, Relay, Leg, Last name, First name, Reg, SI, Import ID
QStringList relayColumns(const QMap<int, QString> &classes_map, int class_id, const QString &club, const QString &name, int import_id)
{
	return {classes_map.value(class_id), club, name, {}, {}, {}, {}, {}, QString::number(import_id)};
}

QStringList legColumns(int leg, const LegValues &v)
{
	return {{}, {}, {}, QString::number(leg), v.lastName, v.firstName, v.registration, v.siId > 0? QString::number(v.siId): QString(), {}};
}
}

OrisImporter::OrisImporter(QObject *parent)
	: QObject(parent)
{

}

QString OrisImporter::orisDomainName()
{
	static auto s = QStringLiteral("oris.ceskyorientak.cz");
	return s;
}

QNetworkAccessManager *OrisImporter::networkAccessManager()
{
	if(!m_networkAccessManager) {
		m_networkAccessManager = new QNetworkAccessManager(this);
	}
	return m_networkAccessManager;
}

void OrisImporter::getJsonAndProcess(const QUrl &url, QObject *context, std::function<void (const QJsonDocument &)> process_call_back, std::function<void ()> finished_callback)
{
	auto *manager = networkAccessManager();
	auto *reply = manager->get(QNetworkRequest(url));
	if(!m_downloadProgressDialog) {
		m_downloadProgressDialog = new QProgressDialog(tr("Downloading data from ORIS ..."), tr("Cancel"), 0, 0, qf::gui::framework::MainWindow::frameWork());
		m_downloadProgressDialog->setWindowTitle(tr("ORIS data synchronization"));
		m_downloadProgressDialog->setWindowModality(Qt::WindowModal);
		m_downloadProgressDialog->setMinimumWidth(400);
		m_downloadProgressDialog->setMinimumDuration(0);
		m_downloadProgressDialog->show();
		connect(m_downloadProgressDialog, &QProgressDialog::canceled, manager, [manager]() {
			for(auto *pending_reply : manager->findChildren<QNetworkReply*>()) {
				pending_reply->abort();
			}
			qf::gui::dialogs::MessageBox::showInfo(qf::gui::framework::MainWindow::frameWork(), tr("Download of data from ORIS was cancelled."));
		});
	}
	m_pendingDownloadCount++;
	connect(reply, &QNetworkReply::finished, this, [this]() {
		if(--m_pendingDownloadCount == 0) {
			qf::gui::framework::MainWindow::frameWork()->hideProgress();
			m_downloadProgressDialog->hide();
			m_downloadProgressDialog->deleteLater();
			m_downloadProgressDialog = nullptr;
		}
	});
	connect(reply, &QNetworkReply::downloadProgress, reply, [reply](qint64 completed, qint64 total) {
		qf::gui::framework::MainWindow *fwk = qf::gui::framework::MainWindow::frameWork();
		fwk->showProgress(QString("%1/%2 %3").arg(completed).arg(total).arg(reply->url().toString()), completed, total);
	});
	connect(reply, &QNetworkReply::finished, context, [reply, process_call_back, finished_callback]() {
		qfMessage() << "Get:" << reply->url().toString() << "OK:" << (reply->error() == QNetworkReply::NoError);
		qf::gui::framework::MainWindow *fwk = qf::gui::framework::MainWindow::frameWork();
		if(reply->error() == QNetworkReply::NoError) {
			QJsonParseError err;
			auto data = reply->readAll();
			QJsonDocument jsd = QJsonDocument::fromJson(data, &err);
			if(err.error != QJsonParseError::NoError) {
				qfError() << data;
				qf::gui::dialogs::MessageBox::showError(fwk, tr("JSON document parse error: %1 at: %2 near: %3")
															   .arg(err.errorString())
															   .arg(err.offset)
															   .arg(data.mid(err.offset, 50).constData()));
			}
			else {
				process_call_back(jsd);
			}
		}
		else if(reply->error() != QNetworkReply::OperationCanceledError) {
			qf::gui::dialogs::MessageBox::showError(fwk, "http get error on: " + reply->url().toString() + ", " + reply->errorString());
		}
		reply->deleteLater();
		if(finished_callback)
			finished_callback();
	});
}

void OrisImporter::getTextAndProcess(const QUrl &url, QObject *context, std::function<void (const QByteArray &)> process_call_back)
{
	auto *manager = networkAccessManager();
	auto *reply = manager->get(QNetworkRequest(url));
	// connect(context, &QObject::destroyed, reply, &qf::core::network::NetworkReply::deleteLater); // NOLINT(readability-suspicious-call-argument)
	connect(reply, &QNetworkReply::downloadProgress, reply, [reply](qint64 completed, qint64 total) {
		qf::gui::framework::MainWindow *fwk = qf::gui::framework::MainWindow::frameWork();
		fwk->showProgress(QString("%1/%2 %3").arg(completed).arg(total).arg(reply->url().toString()), completed, total);
	});
	connect(reply, &QNetworkReply::finished, context, [reply, process_call_back]() {
		qfInfo() << "Get:" << reply->url().toString() << "OK:" << (reply->error() == QNetworkReply::NoError);
		qf::gui::framework::MainWindow *fwk = qf::gui::framework::MainWindow::frameWork();
		if(reply->error() == QNetworkReply::NoError) {
			process_call_back(reply->readAll());
		}
		else {
			qf::gui::dialogs::MessageBox::showError(fwk, "http get error on: " + reply->url().toString() + ", " + reply->errorString());
		}
		reply->deleteLater();
	});
}

void OrisImporter::syncCurrentEventEntries(std::function<void ()> success_callback)
{
	qf::gui::framework::MainWindow *fwk = qf::gui::framework::MainWindow::frameWork();
	//if(!qf::gui::dialogs::MessageBox::askYesNo(fwk, tr("All runners entries imported from Oris will be synchronized, manual changes will be lost!")))
	int oris_id = getPlugin<EventPlugin>()->eventConfig().importId;
	if(oris_id == 0) {
		qf::gui::dialogs::MessageBox::showError(fwk, tr("Cannot find Oris import ID."));
		return;
	}
	syncEventEntries(oris_id, success_callback);
}

void OrisImporter::syncRelaysEntries(int event_id, std::function<void ()> success_callback)
{
	// import relays entries from ORIS API

	QUrl url(QString("https://" + OrisImporter::orisDomainName() + "/API/?format=json&method=getEventEntries&eventid=%1").arg(event_id));
	getJsonAndProcess(url, this, [=](const QJsonDocument &jsd) {
		static const QString json_fn = "EventRelaysEntries";
		saveJsonBackup(json_fn, jsd);
		qf::gui::framework::MainWindow *fwk = qf::gui::framework::MainWindow::frameWork();
		try {
			qf::core::sql::Query q;
			QMap<int, QString> classes_map; // classes.id->classes.name
			q.execThrow("SELECT id, name FROM classes");
			while(q.next()) {
				classes_map[q.value(0).toInt()] = q.value(1).toString();
			}

			// imported relays with their legs, relays.id->relay
			QMap<int, RelayChange> imported_relays;
			QHash<int, int> import_relay_ids; // relays.importId->relays.id
			QSet<int> manual_run_ids; // legs added in QE, not imported from ORIS
			q.execThrow("SELECT relays.id, relays.importId, relays.classId, relays.club, relays.name, relays.note,"
						" runs.id, runs.leg, runs.competitorId, runs.siId, runs.importId,"
						" competitors.lastName, competitors.firstName, competitors.registration"
						" FROM relays"
						" LEFT JOIN runs ON runs.relayId=relays.id"
						" LEFT JOIN competitors ON competitors.id=runs.competitorId"
						" WHERE relays.importId IS NOT NULL"
						" ORDER BY relays.id, runs.leg");
			while(q.next()) {
				int relay_id = q.value(0).toInt();
				RelayChange &relay = imported_relays[relay_id];
				if(relay.relayId == 0) {
					// relay not found in ORIS is deleted, it shows values from QE
					relay.mode = RelayChangeMode::Delete;
					relay.relayId = relay_id;
					relay.origImportId = relay.importId = q.value(1).toInt();
					import_relay_ids[relay.importId] = relay_id;
					relay.origClassId = relay.classId = q.value(2).toInt();
					relay.origClub = relay.club = q.value(3).toString();
					relay.origName = relay.name = q.value(4).toString();
					relay.origNote = q.value(5).toString();
				}
				int run_id = q.value(6).toInt();
				if(run_id > 0) {
					LegChange &leg = relay.legs[q.value(7).toInt()];
					leg.runId = run_id;
					leg.origCompetitorId = q.value(8).toInt();
					leg.orig = {q.value(11).toString(), q.value(12).toString(), q.value(13).toString(), q.value(9).toInt()};
					if(q.value(10).isNull()) {
						manual_run_ids << run_id;
					}
				}
			}

			QJsonDocument jsd2 = load_offline_json(json_fn);
			if(jsd2.isNull()) {
				jsd2 = jsd;
			}
			QJsonObject data = jsd2.object().value(QStringLiteral("Data")).toObject();
			QSet<int> oris_import_ids;
			for(auto it = data.constBegin(); it != data.constEnd(); ++it) {
				oris_import_ids << it.value().toObject().value(QStringLiteral("ID")).toString().toInt();
			}
			QList<RelayChange> changes;
			for(auto it = data.constBegin(); it != data.constEnd(); ++it) {
				QJsonObject relay_o = it.value().toObject();
				int import_id = relay_o.value(QStringLiteral("ID")).toString().toInt();
				int class_id = relay_o.value(QStringLiteral("ClassID")).toString().toInt();
				if(!classes_map.contains(class_id)) {
					qfWarning() << "class id:" << class_id << "not found in the class definitions";
					class_id = 0;
				}
				// now unused, prepare for future - to replace club_abbr with club_id
				// auto club_import_id = relay_o["ClubID"].toString().toInt();
				QString name = relay_o.value(QStringLiteral("Name")).toString();
				QString club = name.left(3).trimmed();
				QString relay_name = name.mid(3).trimmed();
				int relay_id = import_relay_ids.value(import_id);
				if(relay_id == 0) {
					// relay imported other way (e.g. IOF XML) has no ORIS ID, pair it by class, club and name like XmlImporter does
					auto found = std::find_if(imported_relays.cbegin(), imported_relays.cend(), [&](const RelayChange &r) {
						return !oris_import_ids.contains(r.origImportId) && r.origClassId == class_id && r.origClub == club && r.origName == relay_name;
					});
					if(found != imported_relays.cend()) {
						relay_id = found->relayId;
					}
				}
				RelayChange relay = imported_relays.take(relay_id);
				relay.mode = relay.relayId > 0? RelayChangeMode::Edit: RelayChangeMode::Insert;
				relay.importId = import_id;
				relay.classId = class_id;
				relay.club = club;
				relay.name = relay_name;
				QJsonObject legs_o = relay_o.value(QStringLiteral("Legs")).toObject();
				for(auto leg_it = legs_o.constBegin(); leg_it != legs_o.constEnd(); ++leg_it) {
					QJsonObject leg_o = leg_it.value().toObject();
					QString reg = leg_o.value(QStringLiteral("RegNo")).toString();
					QString leg_name = leg_o.value(QStringLiteral("Name")).toString();
					if(reg.isEmpty() && leg_name.isEmpty()) {
						continue;
					}
					LegChange &leg = relay.legs[leg_o.value(QStringLiteral("Number")).toString().toInt()];
					leg.oris = {leg_name.section(' ', 0, 0), leg_name.section(' ', 1), reg, leg_o.value(QStringLiteral("SI")).toString().toInt()};
				}
				// legs added manually in QE, which are not in ORIS, are left untouched
				for(auto leg_it = relay.legs.begin(); leg_it != relay.legs.end();) {
					if(leg_it->oris.isEmpty() && manual_run_ids.contains(leg_it->runId)) {
						leg_it = relay.legs.erase(leg_it);
					}
					else {
						++leg_it;
					}
				}
				changes << relay;
			}
			for(const auto &relay : std::as_const(imported_relays)) {
				changes << relay;
			}

			// relay row and its leg rows, each as pair (columns in QE, columns from ORIS)
			auto relay_rows = [&classes_map](const RelayChange &relay, bool keep_si) {
				QList<std::pair<QStringList, QStringList>> rows;
				rows.append({relayColumns(classes_map, relay.origClassId, relay.origClub, relay.origName, relay.importId),
							 relayColumns(classes_map, relay.classId, relay.club, relay.name, relay.importId)});
				for(const auto &[leg_no, leg] : relay.legs.asKeyValueRange()) {
					rows.append({legColumns(leg_no, leg.orig), legColumns(leg_no, relay.mode == RelayChangeMode::Delete? leg.orig: leg.value(keep_si))});
				}
				return rows;
			};
			const QStringList header_labels {
				tr("Class"),
				tr("Club"),
				tr("Relay"),
				tr("Leg"),
				tr("Last name"),
				tr("First name"),
				tr("Reg"),
				tr("SI"),
				tr("Import ID"),
			};

			QList<QVariantList> html_rows(3); // indexed by RelayChangeMode
			static const QVariantMap khaki_attrs{{QStringLiteral("bgcolor"), QStringLiteral("khaki")}};
			for(const auto &relay : changes) {
				if(!relay.hasChanges(false)) {
					continue;
				}
				for(const auto &[orig, value] : relay_rows(relay, false)) {
					QVariantList html_tr{QStringLiteral("tr")};
					for(int col = 0; col < header_labels.size(); ++col) {
						QVariantList td{QStringLiteral("td")};
						if(relay.mode == RelayChangeMode::Edit && orig[col] != value[col]) {
							td << khaki_attrs << orig[col] + " -> " + value[col];
						}
						else {
							td << value[col];
						}
						html_tr.insert(html_tr.length(), td);
					}
					QVariantList &rows = html_rows[static_cast<int>(relay.mode)];
					rows.insert(rows.length(), html_tr);
				}
			}
			QVariantList html_body{QStringLiteral("body")};
			html_body.insert(html_body.length(), qf::core::utils::HtmlUtils::createHtmlTable(tr("New relays"), header_labels, html_rows[0]));
			html_body.insert(html_body.length(), qf::core::utils::HtmlUtils::createHtmlTable(tr("Edited relays"), header_labels, html_rows[1]));
			html_body.insert(html_body.length(), qf::core::utils::HtmlUtils::createHtmlTable(tr("Deleted relays"), header_labels, html_rows[2]));
			qf::core::utils::HtmlUtils::FromHtmlListOptions opts;
			opts.setDocumentTitle(tr("Oris import report"));
			const QString html = qf::core::utils::HtmlUtils::fromHtmlList(html_body, opts);

			qf::gui::dialogs::Dialog dlg(QDialogButtonBox::Save | QDialogButtonBox::Cancel, fwk);
			const SyncChangesView view = createSyncChangesView(dlg, header_labels, html);
			auto *cbx_keep_si = new QCheckBox(tr("Keep SI card from QuickEvent"));
			cbx_keep_si->setChecked(true);
			auto *cbx_deleted_not_running = new QCheckBox(tr("Set deleted entries as not running"));
			cbx_deleted_not_running->setToolTip(tr("Deleted relays are kept in QuickEvent, set as not running and marked in the note."));
			view.toolBar->addWidget(cbx_keep_si);
			view.toolBar->addWidget(cbx_deleted_not_running);
			QTreeWidget *tree = view.tree;
			const QList<std::pair<QTreeWidgetItem*, QString>> groups {
				{addSyncGroup(tree), tr("New relays")},
				{addSyncGroup(tree), tr("Edited relays")},
				{addSyncGroup(tree), tr("Deleted relays")},
			};
			// whole relay is saved or skipped, legs are shown as child rows without check box
			QList<QTreeWidgetItem*> relay_items; // same index as changes
			for(const auto &relay : changes) {
				auto *item = new QTreeWidgetItem(groups[static_cast<int>(relay.mode)].first);
				item->setFlags(item->flags() | Qt::ItemIsUserCheckable);
				item->setCheckState(0, Qt::Checked);
				for(int i = 0; i < relay.legs.size(); ++i) {
					new QTreeWidgetItem(item);
				}
				relay_items << item;
			}
			auto update_items = [&]() {
				const bool keep_si = cbx_keep_si->isChecked();
				const QString filter = view.filter->text().trimmed();
				for(int i = 0; i < changes.size(); ++i) {
					const RelayChange &relay = changes[i];
					QTreeWidgetItem *item = relay_items[i];
					const auto rows = relay_rows(relay, keep_si);
					for(int row = 0; row < rows.size(); ++row) {
						QTreeWidgetItem *row_item = (row == 0)? item: item->child(row - 1);
						const auto &[orig, value] = rows[row];
						for(int col = 0; col < header_labels.size(); ++col) {
							setSyncCell(row_item, col, orig[col], value[col], relay.mode == RelayChangeMode::Edit && orig[col] != value[col]);
						}
					}
					item->setHidden(!relay.hasChanges(keep_si) || !syncItemMatches(item, filter));
				}
				updateSyncGroups(groups);
			};
			connect(cbx_keep_si, &QCheckBox::toggled, &dlg, update_items);
			connect(view.filter, &QLineEdit::textChanged, &dlg, update_items);
			update_items();
			tree->expandAll();
			tree->header()->resizeSections(QHeaderView::ResizeToContents);

			if(dlg.exec()) {
				qfLogScope("syncRelaysEntries");
				qf::core::sql::Transaction transaction;
				const bool keep_si = cbx_keep_si->isChecked();
				QSet<int> touched_competitor_ids; // deleted when they have no run after sync
				for(int i = 0; i < changes.size(); ++i) {
					const RelayChange &relay = changes[i];
					if(relay_items[i]->checkState(0) != Qt::Checked || !relay.hasChanges(keep_si)) {
						continue;
					}
					if(relay.mode == RelayChangeMode::Delete) {
						if(cbx_deleted_not_running->isChecked()) {
							// keep relay, unlink from ORIS so that next sync does not offer it again
							const QString deleted_note = tr("Unregistered in ORIS");
							q.prepare("UPDATE relays SET isRunning=:isRunning, note=:note, importId=NULL WHERE id=:relayId", qf::core::Exception::Throw);
							q.bindValue(QStringLiteral(":isRunning"), false);
							q.bindValue(QStringLiteral(":note"), relay.origNote.isEmpty()? deleted_note: relay.origNote + ' ' + deleted_note);
							q.bindValue(QStringLiteral(":relayId"), relay.relayId);
							q.exec(qf::core::Exception::Throw);
						}
						else {
							q.prepare("SELECT competitorId FROM runs WHERE relayId=:relayId", qf::core::Exception::Throw);
							q.bindValue(QStringLiteral(":relayId"), relay.relayId);
							q.exec(qf::core::Exception::Throw);
							while(q.next()) {
								touched_competitor_ids << q.value(0).toInt();
							}
							q.prepare("DELETE FROM runs WHERE relayId=:relayId", qf::core::Exception::Throw);
							q.bindValue(QStringLiteral(":relayId"), relay.relayId);
							q.exec(qf::core::Exception::Throw);
							q.prepare("DELETE FROM relays WHERE id=:relayId", qf::core::Exception::Throw);
							q.bindValue(QStringLiteral(":relayId"), relay.relayId);
							q.exec(qf::core::Exception::Throw);
						}
						continue;
					}
					int relay_id = relay.relayId;
					if(relay.mode == RelayChangeMode::Insert) {
						q.prepare("INSERT INTO relays (classId, club, name, importId) VALUES (:classId, :club, :name, :importId)", qf::core::Exception::Throw);
					}
					else {
						q.prepare("UPDATE relays SET classId=:classId, club=:club, name=:name, importId=:importId WHERE id=:relayId", qf::core::Exception::Throw);
						q.bindValue(QStringLiteral(":relayId"), relay_id);
					}
					q.bindValue(QStringLiteral(":classId"), relay.classId > 0? QVariant(relay.classId): QVariant(QMetaType(QMetaType::Type::Int)));
					q.bindValue(QStringLiteral(":club"), relay.club);
					q.bindValue(QStringLiteral(":name"), relay.name);
					q.bindValue(QStringLiteral(":importId"), relay.importId);
					q.exec(qf::core::Exception::Throw);
					if(relay.mode == RelayChangeMode::Insert) {
						relay_id = q.lastInsertId().toInt();
					}
					for(const auto &[leg_no, leg] : relay.legs.asKeyValueRange()) {
						if(!leg.isDirty(keep_si)) {
							continue;
						}
						const LegValues v = leg.value(keep_si);
						if(leg.origCompetitorId > 0) {
							touched_competitor_ids << leg.origCompetitorId;
						}
						if(v.isEmpty()) {
							// leg is not in ORIS anymore
							q.prepare("DELETE FROM runs WHERE id=:runId", qf::core::Exception::Throw);
							q.bindValue(QStringLiteral(":runId"), leg.runId);
							q.exec(qf::core::Exception::Throw);
							continue;
						}
						int competitor_id = 0;
						q.prepare("SELECT id FROM competitors WHERE firstName=:firstName AND lastName=:lastName AND registration=:registration", qf::core::Exception::Throw);
						q.bindValue(QStringLiteral(":firstName"), v.firstName);
						q.bindValue(QStringLiteral(":lastName"), v.lastName);
						q.bindValue(QStringLiteral(":registration"), v.registration);
						q.exec(qf::core::Exception::Throw);
						if(q.next()) {
							competitor_id = q.value(0).toInt();
						}
						if(competitor_id == 0 && !v.registration.isEmpty()) {
							q.prepare("SELECT id FROM competitors WHERE registration=:registration", qf::core::Exception::Throw);
							q.bindValue(QStringLiteral(":registration"), v.registration);
							q.exec(qf::core::Exception::Throw);
							if(q.next()) {
								competitor_id = q.value(0).toInt();
							}
						}
						// SI card kept in QE is not overwritten
						bool set_si = competitor_id == 0 || leg.runId == 0 || competitor_id != leg.origCompetitorId || v.siId != leg.orig.siId;
						// importId=2 marks competitors imported by relays sync, kept for compatibility with existing events
						if(competitor_id == 0) {
							q.prepare("INSERT INTO competitors (firstName, lastName, registration, siId, importId) VALUES (:firstName, :lastName, :registration, :siId, 2)", qf::core::Exception::Throw);
						}
						else {
							q.prepare(QStringLiteral("UPDATE competitors SET firstName=:firstName, lastName=:lastName, registration=:registration, importId=2")
									  + (set_si? QStringLiteral(", siId=:siId"): QString())
									  + QStringLiteral(" WHERE id=:competitorId"), qf::core::Exception::Throw);
							q.bindValue(QStringLiteral(":competitorId"), competitor_id);
						}
						q.bindValue(QStringLiteral(":firstName"), v.firstName);
						q.bindValue(QStringLiteral(":lastName"), v.lastName);
						q.bindValue(QStringLiteral(":registration"), v.registration);
						if(set_si) {
							q.bindValue(QStringLiteral(":siId"), v.siId);
						}
						q.exec(qf::core::Exception::Throw);
						if(competitor_id == 0) {
							competitor_id = q.lastInsertId().toInt();
						}
						if(leg.runId > 0) {
							q.prepare("UPDATE runs SET competitorId=:competitorId, siId=:siId, importId=2 WHERE id=:runId", qf::core::Exception::Throw);
							q.bindValue(QStringLiteral(":runId"), leg.runId);
						}
						else {
							q.prepare("INSERT INTO runs (competitorId, stageId, relayId, leg, siId, importId) VALUES (:competitorId, 1, :relayId, :leg, :siId, 2)", qf::core::Exception::Throw);
							q.bindValue(QStringLiteral(":relayId"), relay_id);
							q.bindValue(QStringLiteral(":leg"), leg_no);
						}
						q.bindValue(QStringLiteral(":competitorId"), competitor_id);
						q.bindValue(QStringLiteral(":siId"), v.siId);
						q.exec(qf::core::Exception::Throw);
					}
					getPlugin<RelaysPlugin>()->assignFirstLegStartTime(relay_id);
				}
				// remove imported competitors which were removed from all relays by this sync
				for(int competitor_id : std::as_const(touched_competitor_ids)) {
					q.execThrow("DELETE FROM competitors WHERE id=" + QString::number(competitor_id)
								+ " AND importId IS NOT NULL"
								+ " AND NOT EXISTS (SELECT 1 FROM runs WHERE competitorId=" + QString::number(competitor_id) + ")");
				}
				transaction.commit();
			}
			getPlugin<EventPlugin>()->emitReloadDataRequest();
			getPlugin<EventPlugin>()->emitDbEvent(Event::EventPlugin::DBEVENT_COMPETITOR_COUNTS_CHANGED);
			if(success_callback) {
				success_callback();
			}
		}
		catch (qf::core::Exception &e) {
			qf::gui::dialogs::MessageBox::showException(fwk, e);
		}
	});
}

void OrisImporter::chooseAndImport()
{
	qfLogFuncFrame();
	qf::gui::framework::MainWindow *fwk = qf::gui::framework::MainWindow::frameWork();
	ChooseOrisEventDialog dlg(this, fwk);
	if(!dlg.exec())
		return;
	int event_id = dlg.eventId();
	if(event_id > 0) {
		importEvent(event_id, [this]() {
			importRegistrations([this]() {
				importClubs([this]() {
					importMissingOneTimeClubs();
				});
			});
		});
	}
}

namespace {
QString jsonObjectToFullName(const QJsonObject &data, const QString &field_name)
{
	QJsonObject jso = data.value(field_name).toObject();
	return jso.value(QStringLiteral("FirstName")).toString() + ' ' + jso.value(QStringLiteral("LastName")).toString();
}
}

void OrisImporter::importEvent(int event_id, std::function<void ()> success_callback)
{
	QUrl url(QString("https://" + OrisImporter::orisDomainName() + "/API/?format=json&method=getEvent&id=%1").arg(event_id));
	getJsonAndProcess(url, this, [this, event_id, success_callback](const QJsonDocument &jsd) {
		qf::gui::framework::MainWindow *fwk = qf::gui::framework::MainWindow::frameWork();
		try {
			saveJsonBackup("Event", jsd);
			QJsonObject data = jsd.object().value(QStringLiteral("Data")).toObject();
			int stage_count = data.value(QStringLiteral("Stages")).toString().toInt();
			if(!stage_count)
				stage_count = 1;
			int sport_id = data.value(QStringLiteral("Sport")).toObject().value(QStringLiteral("ID")).toString().toInt();
			int di = data.value(QStringLiteral("Discipline")).toObject().value(QStringLiteral("ID")).toString().toInt();
			auto discipline_id_opt = Event::EventConfig::disciplineFromInt(di);//.value_or(Event::EventConfig::Discipline::Classic);
			if (!discipline_id_opt.has_value()) {
				qfError() << "OrisImporter: Unknown discipline ID:" << di;
			}
			auto discipline = discipline_id_opt.value_or(Event::EventConfig::Discipline::LongDistance);
			qfInfo() << "pocet etap:" << stage_count << "sport id:" << sport_id << "discipline id:" << di;
			Event::EventConfig ecfg;
			ecfg.stageCount = stage_count;
			ecfg.name = data.value(QStringLiteral("Name")).toString();
			ecfg.description = QString();
			ecfg.date = QDate::fromString(data.value(QStringLiteral("Date")).toString(), Qt::ISODate);
			ecfg.place = data.value(QStringLiteral("Place")).toString();
			ecfg.mainReferee = jsonObjectToFullName(data, QStringLiteral("MainReferee"));
			ecfg.director = jsonObjectToFullName(data, QStringLiteral("Director"));
			ecfg.sportId = sport_id;
			ecfg.disciplineId = static_cast<int>(discipline);
			ecfg.importId = event_id;
			ecfg.time = QTime::fromString(data.value(QStringLiteral("StartTime")).toString(), QStringLiteral("hh:mm"));
			if(!getPlugin<EventPlugin>()->createEvent(QString(), ecfg))
				return;

			bool is_relay = getPlugin<EventPlugin>()->eventConfig().isRelays();
			//QString event_name = getPlugin<EventPlugin>()->eventName();
			qfLogScope("importEvent");
			qf::core::sql::Transaction transaction;

			int items_processed = 0;
			QJsonObject classes_o = data.value(QStringLiteral("Classes")).toObject();
			int items_count = classes_o.size();

			Classes::ClassDocument doc;
			for(auto it = classes_o.constBegin(); it != classes_o.constEnd(); ++it) {
				QJsonObject class_o = it.value().toObject();
				int class_id = class_o.value(QStringLiteral("ID")).toString().toInt();
				QString class_name = class_o.value(QStringLiteral("Name")).toString();
				fwk->showProgress("Importing class: " + class_name, items_processed++, items_count);
				qfInfo() << "adding class id:" << class_id << "name:" << class_name;
				doc.loadForInsert();
				doc.setValue("id", class_id);
				doc.setValue("name", class_name);
				doc.save();
				if (is_relay) {
					int legs = class_o.value(QStringLiteral("Legs")).toString().toInt();
					qf::core::sql::Query q;
					q.execThrow("UPDATE classdefs SET"
								" relayLegCount=" + QString::number(legs) +
								" WHERE classId=" + QString::number(class_id) +
								" AND stageId=1"
								);
				}
			}
			transaction.commit();
			fwk->hideProgress();
		}
		catch (qf::core::Exception &e) {
			qf::gui::dialogs::MessageBox::showException(fwk, e);
		}
		syncEventEntries(event_id, success_callback);
	});
}

namespace {
class Run : public QVariantMap
{
	QF_VARIANTMAP_FIELD(int, s, setS, tageId)
	QF_VARIANTMAP_FIELD(int, s, setS, iId)
	QF_VARIANTMAP_FIELD(bool, is, set, Running)
	QF_VARIANTMAP_FIELD(bool, c, setC, ardLent)

public:
	Run(const QVariant &v = QVariant()) : QVariantMap(v.toMap()) {}
};
class Runs : public QVariantList
{
public:
	Runs(const QVariant &v = QVariant()) : QVariantList(v.toList()) {}

	Run runAtStage(int stage_no) const
	{
		return Run(value(stage_no - 1));
	}
	void setRunAtStage(int stage_no, const Run &run)
	{
		//stage_no--;
		while (count() < stage_no)
			append(Run());
		(*this)[stage_no-1] = run;
	}
	QString toString() const
	{
		QJsonDocument doc = QJsonDocument::fromVariant(*this);
		QByteArray ba = doc.toJson(QJsonDocument::Compact);
		return QString::fromUtf8(ba);
	}
	static Runs load(int competitor_id)
	{
		Runs ret;
		qf::core::sql::Query q;
		QStringList fields{QStringLiteral("stageId"), QStringLiteral("isRunning"), QStringLiteral("siId"), QStringLiteral("cardLent")};
		q.execThrow("SELECT " + fields.join(',') + " FROM runs"
					" WHERE competitorId=" QF_IARG(competitor_id)
					" ORDER BY stageId");
		while (q.next()) {
			Run run;
			for(const auto &fldname : fields)
				run[fldname] = q.value(fldname);
			ret << run;
		}
		return ret;
	}
};

const char KEY_IS_DATA_DIRTY[] = "isDataDirty";
const char KEY_RUNS[] = "runs";
const char KEY_ORIG_RUNS[] = "origRuns";
const char KEY_ORIS_RUNS[] = "orisRuns";
const char KEY_ORIS_NOTE[] = "orisNote";
const char KEY_ORIS_SIID[] = "orisSiid";
}

void OrisImporter::syncEventEntries(int event_id, std::function<void ()> success_callback)
{
	if(getPlugin<EventPlugin>()->eventConfig().isRelays()) {
		syncRelaysEntries(event_id, success_callback);
		return;
	}
	QUrl url(QString("https://" + OrisImporter::orisDomainName() + "/API/?format=json&method=getEventEntries&eventid=%1").arg(event_id));
	getJsonAndProcess(url, this, [=](const QJsonDocument &jsd) {
		static const QString json_fn = "EventEntries";
		saveJsonBackup(json_fn, jsd);
		qf::gui::framework::MainWindow *fwk = qf::gui::framework::MainWindow::frameWork();
		QList<Competitors::CompetitorDocument*> doc_lst;
		try {
			int stage_cnt = getPlugin<EventPlugin>()->stageCount();
			qf::core::sql::Query q;
			QMap<int, QString> classes_map; // classes.id->classes.name
			q.exec("SELECT id, name FROM classes", qf::core::Exception::Throw);
			while(q.next()) {
				classes_map[q.value(0).toInt()] = q.value(1).toString();
			}
			QMap<int, int> imported_competitors; // importId->id
			q.exec("SELECT id, importId FROM competitors WHERE importId>0 ORDER BY importId", qf::core::Exception::Throw);
			while(q.next()) {
				imported_competitors[q.value(1).toInt()] = q.value(0).toInt();
			}
			QJsonDocument jsd2 = load_offline_json(json_fn);
			if(jsd2.isNull())
				jsd2 = jsd;
			QJsonObject data = jsd2.object().value(QStringLiteral("Data")).toObject();
			int items_processed = 0;
			int items_count = data.size();

			doc_lst.reserve(items_count);
			//QSet<int> used_idsi;
			for(auto it = data.constBegin(); it != data.constEnd(); ++it) {
				QJsonObject competitor_o = it.value().toObject();
				auto *doc = new Competitors::CompetitorDocument();
				doc_lst << doc;
				Runs runs;
				Runs orig_runs;
				int import_id = competitor_o.value(QStringLiteral("ID")).toString().toInt();
				int competitor_id = imported_competitors.value(import_id);
				if(competitor_id > 0) {
					doc->load(competitor_id);
					orig_runs = Runs::load(competitor_id);
					runs = orig_runs;
					imported_competitors.remove(import_id);
				}
				else {
					doc->loadForInsert();
				}
				{
					QJsonObject stages = competitor_o.value(QStringLiteral("Stages")).toObject();
					if(stages.isEmpty()) {
						for (int i = 0; i < stage_cnt; ++i) {
							Run run = runs.runAtStage(i+1);
							run.setRunning(true);
							runs.setRunAtStage(i+1, run);
						}
					}
					else {
						for (int i = 0; i < stage_cnt; ++i) {
							Run run = runs.runAtStage(i+1);
							QString key = QString("Stage%1").arg(i+1);
							run.setRunning(stages.value(key).toInt() == 1);
							runs.setRunAtStage(i+1, run);
						}
					}
				}
				QString siid_str = competitor_o.value(QStringLiteral("SI")).toString();
				bool ok;
				int siid = siid_str.toInt(&ok);
				//qfInfo() << "SI:" << siid, competitor_obj.ClassDesc, ' ', competitor_obj.LastName, ' ', competitor_obj.FirstName, "classId:", parseInt(competitor_obj.ClassID));
				QString note = competitor_o.value(QStringLiteral("Note")).toString();
				if(!ok && !siid_str.isEmpty()) {
					note += " SI:" + siid_str;
				}
				QString s = competitor_o.value(QStringLiteral("RentSI")).toString();
				bool rent_si = s.toInt() == 1;
				int orig_siid = doc->value("siId").toInt();
				for (int i = 0; i < stage_cnt; ++i) {
					Run run = runs.runAtStage(i+1);
					Run orig_run = orig_runs.runAtStage(i+1);
					if(orig_run.siId() == orig_siid || orig_run.siId() == 0)
						run.setSiId(siid);
					run.setCardLent(rent_si);
					runs.setRunAtStage(i+1, run);
				}
				QString requested_start = competitor_o.value(QStringLiteral("RequestedStart")).toString();
				if(!requested_start.isEmpty()) {
					note += " req. start: " + requested_start;
				}
				QString first_name = competitor_o.value(QStringLiteral("FirstName")).toString();
				QString last_name = competitor_o.value(QStringLiteral("LastName")).toString();
				if(first_name.isEmpty() && last_name.isEmpty()) {
					QString name = competitor_o.value(QStringLiteral("Name")).toString();
					if(!name.isEmpty()) {
						last_name = name.section(' ', 0, 0);
						first_name = name.section(' ', 1);
					}
				}
				QString reg_no = competitor_o.value(QStringLiteral("RegNo")).toString();
				QString iof_id = competitor_o.value(QStringLiteral("IOFID")).toString();
				fwk->showProgress("Importing: " + reg_no + ' ' + last_name + ' ' + first_name, items_processed, items_count);
				int class_id = competitor_o.value(QStringLiteral("ClassID")).toString().toInt();
				if(!classes_map.contains(class_id)) {
					qfWarning() << "class id:" << class_id << "not found in the class definitions";
					class_id = 0;
				}
				doc->setValue("classId", (class_id == 0)? QVariant(QMetaType(QMetaType::Type::Int)): QVariant(class_id));
				doc->setSiid(siid);
				doc->setValue("firstName", first_name);
				doc->setValue("lastName", last_name);
				doc->setValue("registration", reg_no);
				doc->setValue("iofId", !iof_id.isEmpty() ? iof_id : QVariant(QMetaType(QMetaType::Type::Int)));
				doc->setValue("licence", competitor_o.value(QStringLiteral("Licence")).toString());
				doc->setValue("note", note);
				doc->setValue("importId", import_id);
				doc->setProperty(KEY_RUNS, runs);
				doc->setProperty(KEY_ORIG_RUNS, orig_runs);
				doc->setProperty(KEY_ORIS_RUNS, runs);
				doc->setProperty(KEY_ORIS_NOTE, note);
				doc->setProperty(KEY_ORIS_SIID, siid);
				items_processed++;
			}
			for(const auto &[import_id, id] : imported_competitors.asKeyValueRange()) {
				auto *doc = new Competitors::CompetitorDocument();
				doc_lst << doc;
				doc->load(id, Competitors::CompetitorDocument::ModeDelete);
			}
			static const QStringList fields = QStringList()
											  << QStringLiteral("classId")
											  << QStringLiteral("className")
											  << QStringLiteral("lastName")
											  << QStringLiteral("firstName")
											  << QStringLiteral("registration")
											  << QStringLiteral("iofId")
											  << QStringLiteral("siId")
											  << QStringLiteral("licence")
											  << KEY_RUNS
											  << QStringLiteral("note")
											  << QStringLiteral("importId");
			QVariantList new_entries_rows;
			QVariantList edited_entries_rows;
			QVariantList deleted_entries_rows;
			auto variant_to_string = [](const QVariant &v) {
				if(!v.isValid())
					return QStringLiteral("invalid");
				if(v.isNull())
					return QStringLiteral("null");
				return v.toString();
			};
			auto field_string = [classes_map, variant_to_string](Competitors::CompetitorDocument *doc, const QString fldn) {
				QString s;
				if(fldn == QLatin1String("className"))
					s = classes_map.value(doc->value(QStringLiteral("classId")).toInt());
				else if(fldn == QLatin1String(KEY_RUNS))
					s = Runs(doc->property(KEY_RUNS)).toString();
				else
					s = variant_to_string(doc->value(fldn));
				return s;
			};
			auto orig_field_string = [classes_map, variant_to_string](Competitors::CompetitorDocument *doc, const QString fldn) {
				QString s;
				if(fldn == QLatin1String("className"))
					s = classes_map.value(doc->origValue(QStringLiteral("classId")).toInt());
				else if(fldn == QLatin1String(KEY_RUNS))
					s = Runs(doc->property(KEY_ORIG_RUNS)).toString();
				else
					s = variant_to_string(doc->origValue(fldn));// + ":" + doc->origValue(fldn).typeName() + ":" + (doc->origValue(fldn).isNull()? "null": "");
				return s;
			};
			auto is_field_dirty = [](Competitors::CompetitorDocument *doc, const QString &fldn) {
				if(fldn == QLatin1String(KEY_RUNS)) {
					return doc->property(KEY_RUNS).toList() != doc->property(KEY_ORIG_RUNS).toList();
				}
				if(fldn == QLatin1String("className")) {
					return doc->isDirty(QLatin1String("classId"));
				}
				return doc->isDirty(fldn);
			};
			for(auto &doc : doc_lst) {
				QVariantList tr = QVariantList() << QStringLiteral("tr");
				if(doc->mode() == Competitors::CompetitorDocument::ModeInsert) {
					doc->setProperty(KEY_IS_DATA_DIRTY, true);
					for(const auto &fldn : fields) {
						auto td = QVariantList() << QStringLiteral("td") << field_string(doc, fldn);
						tr.insert(tr.length(), td);
					}
					new_entries_rows.insert(new_entries_rows.length(), tr);
				}
				else if(doc->mode() == Competitors::CompetitorDocument::ModeEdit) {
					static QVariantMap green_attrs{{QStringLiteral("bgcolor"), QStringLiteral("khaki")}};
					for(const auto &fldn : fields) {
						bool is_dirty = is_field_dirty(doc, fldn);
						auto td = QVariantList() << QStringLiteral("td");
						if(is_dirty) {
							td << green_attrs;
							doc->setProperty(KEY_IS_DATA_DIRTY, true);
							td << orig_field_string(doc, fldn) + " -> " + field_string(doc, fldn);
						}
						else {
							td << field_string(doc, fldn);
						}
						tr.insert(tr.length(), td);
					}
					if(doc->property(KEY_IS_DATA_DIRTY).toBool())
						edited_entries_rows.insert(edited_entries_rows.length(), tr);
				}
				else if(doc->mode() == Competitors::CompetitorDocument::ModeDelete) {
					for(const auto &fldn : fields) {
						auto td = QVariantList() << QStringLiteral("td") << field_string(doc, fldn);
						tr.insert(tr.length(), td);
					}
					deleted_entries_rows.insert(deleted_entries_rows.length(), tr);
				}
			}
			QVariantList html_body = QVariantList() << QStringLiteral("body");
			html_body.insert(html_body.length(), QVariantList() << QStringLiteral("body"));
			html_body.insert(html_body.length(), qf::core::utils::HtmlUtils::createHtmlTable(tr("New entries"), fields, new_entries_rows));
			html_body.insert(html_body.length(), qf::core::utils::HtmlUtils::createHtmlTable(tr("Edited entries"), fields, edited_entries_rows));
			html_body.insert(html_body.length(), qf::core::utils::HtmlUtils::createHtmlTable(tr("Deleted entries"), fields, deleted_entries_rows));
			fwk->hideProgress();
			qf::core::utils::HtmlUtils::FromHtmlListOptions opts;
			opts.setDocumentTitle(tr("Oris import report"));
			const QString html = qf::core::utils::HtmlUtils::fromHtmlList(html_body, opts);
#ifdef Q_OS_LINUX_NNNNN
			QFile f("/tmp/1.html");
			if(f.open(QFile::WriteOnly)) {
				f.write(html.toUtf8());
			}
#endif
			qf::gui::dialogs::Dialog dlg(QDialogButtonBox::Save | QDialogButtonBox::Cancel, fwk);
			const SyncChangesView view = createSyncChangesView(dlg, {
				tr("Class ID"),
				tr("Class"),
				tr("Last name"),
				tr("First name"),
				tr("Reg"),
				tr("IOF ID"),
				tr("SI reg"),
				tr("Lic"),
				tr("Runs"),
				tr("Note"),
				tr("Import ID"),
			}, html);
			auto *cbx_keep_note = new QCheckBox(tr("Keep note from QuickEvent"));
			auto *cbx_keep_si = new QCheckBox(tr("Keep SI card from QuickEvent"));
			auto *cbx_deleted_not_running = new QCheckBox(tr("Set deleted entries as not running"));
			cbx_deleted_not_running->setToolTip(tr("Deleted entries are kept in QuickEvent, set as not running in all stages and marked in the note."));
			view.toolBar->addWidget(cbx_keep_note);
			view.toolBar->addWidget(cbx_keep_si);
			view.toolBar->addWidget(cbx_deleted_not_running);
			QTreeWidget *tree = view.tree;
			const QList<std::pair<QTreeWidgetItem*, QString>> groups {
				{addSyncGroup(tree), tr("New entries")},
				{addSyncGroup(tree), tr("Edited entries")},
				{addSyncGroup(tree), tr("Deleted entries")},
			};
			QHash<Competitors::CompetitorDocument*, QTreeWidgetItem*> doc_items;
			for(auto *doc : doc_lst) {
				QTreeWidgetItem *group = nullptr;
				if(doc->mode() == Competitors::CompetitorDocument::ModeInsert) {
					group = groups[0].first;
				}
				else if(doc->mode() == Competitors::CompetitorDocument::ModeEdit && doc->property(KEY_IS_DATA_DIRTY).toBool()) {
					group = groups[1].first;
				}
				else if(doc->mode() == Competitors::CompetitorDocument::ModeDelete) {
					group = groups[2].first;
				}
				if(!group) {
					continue;
				}
				auto *item = new QTreeWidgetItem(group);
				item->setFlags(item->flags() | Qt::ItemIsUserCheckable);
				item->setCheckState(0, Qt::Checked);
				doc_items[doc] = item;
			}
			// edited entry without remaining changes is hidden and not saved
			auto has_changes = [&](Competitors::CompetitorDocument *doc) {
				if(doc->mode() != Competitors::CompetitorDocument::ModeEdit) {
					return true;
				}
				return std::ranges::any_of(fields, [&](const QString &fldn) {
					return is_field_dirty(doc, fldn);
				});
			};
			auto update_items = [&]() {
				const QString filter = view.filter->text().trimmed();
				for(const auto &[doc, item] : doc_items.asKeyValueRange()) {
					bool is_edit = doc->mode() == Competitors::CompetitorDocument::ModeEdit;
					for(int col = 0; col < fields.size(); ++col) {
						bool is_dirty = is_edit && is_field_dirty(doc, fields[col]);
						setSyncCell(item, col, is_dirty? orig_field_string(doc, fields[col]): QString(), field_string(doc, fields[col]), is_dirty);
					}
					item->setHidden(!syncItemMatches(item, filter) || !has_changes(doc));
				}
				updateSyncGroups(groups);
			};
			auto apply_keep_options = [&]() {
				for(auto *doc : doc_lst) {
					if(doc->mode() != Competitors::CompetitorDocument::ModeEdit) {
						continue;
					}
					doc->setValue("note", cbx_keep_note->isChecked()? doc->origValue("note"): doc->property(KEY_ORIS_NOTE));
					Runs runs(doc->property(KEY_ORIS_RUNS));
					if(cbx_keep_si->isChecked()) {
						doc->setSiid(doc->origValue("siId"));
						Runs orig_runs(doc->property(KEY_ORIG_RUNS));
						for(int i = 0; i < stage_cnt; ++i) {
							Run run = runs.runAtStage(i+1);
							Run orig_run = orig_runs.runAtStage(i+1);
							run[QStringLiteral("siId")] = orig_run.value(QStringLiteral("siId"));
							run[QStringLiteral("cardLent")] = orig_run.value(QStringLiteral("cardLent"));
							runs.setRunAtStage(i+1, run);
						}
					}
					else {
						doc->setSiid(doc->property(KEY_ORIS_SIID));
					}
					doc->setProperty(KEY_RUNS, runs);
				}
				update_items();
			};
			connect(cbx_keep_note, &QCheckBox::toggled, &dlg, apply_keep_options);
			connect(cbx_keep_si, &QCheckBox::toggled, &dlg, apply_keep_options);
			connect(view.filter, &QLineEdit::textChanged, &dlg, update_items);
			cbx_keep_note->setChecked(true);
			cbx_keep_si->setChecked(true);
			tree->expandAll();
			tree->header()->resizeSections(QHeaderView::ResizeToContents);

			if(dlg.exec()) {
				qfLogScope("importEventEntries");
				qf::core::sql::Transaction transaction;
				for(auto &doc : doc_lst) {
					doc->setEmitDbEventsOnSave(false);
					QTreeWidgetItem *item = doc_items.value(doc);
					if(!item || item->checkState(0) != Qt::Checked || !has_changes(doc)) {
						continue;
					}
					if(doc->mode() == Competitors::CompetitorDocument::ModeInsert || doc->mode() == Competitors::CompetitorDocument::ModeEdit) {
						doc->save();
						Runs runs(doc->property(KEY_RUNS));
						q.prepare("UPDATE runs"
								  " SET siId=:siId, isRunning=:isRunning, cardLent=:cardLent"
								  " WHERE competitorId=:competitorId AND stageId=:stageId", qf::core::Exception::Throw);
						for (int i = 0; i < stage_cnt; ++i) {
							int stage_id = i+1;
							Run run = runs.runAtStage(stage_id);
							q.bindValue(QStringLiteral(":siId"), run.siId());
							q.bindValue(QStringLiteral(":isRunning"), run.isRunning());
							q.bindValue(QStringLiteral(":cardLent"), run.cardLent());
							q.bindValue(QStringLiteral(":competitorId"), doc->dataId());
							q.bindValue(QStringLiteral(":stageId"), stage_id);
							q.exec(qf::core::Exception::Throw);
						}
					}
					else if(doc->mode() == Competitors::CompetitorDocument::ModeDelete) {
						if(cbx_deleted_not_running->isChecked()) {
							// keep competitor, unlink from ORIS so that next sync does not offer it again
							const QString deleted_note = tr("Unregistered in ORIS");
							QString note = doc->value("note").toString();
							q.prepare("UPDATE competitors SET note=:note, importId=NULL WHERE id=:competitorId", qf::core::Exception::Throw);
							q.bindValue(QStringLiteral(":note"), note.isEmpty()? deleted_note: note + ' ' + deleted_note);
							q.bindValue(QStringLiteral(":competitorId"), doc->dataId());
							q.exec(qf::core::Exception::Throw);
							q.prepare("UPDATE runs SET isRunning=:isRunning WHERE competitorId=:competitorId", qf::core::Exception::Throw);
							q.bindValue(QStringLiteral(":isRunning"), false);
							q.bindValue(QStringLiteral(":competitorId"), doc->dataId());
							q.exec(qf::core::Exception::Throw);
						}
						else {
							doc->drop();
						}
					}
				}
				transaction.commit();
			}
			qDeleteAll(doc_lst);
			doc_lst.clear();
			getPlugin<EventPlugin>()->emitReloadDataRequest();
			getPlugin<EventPlugin>()->emitDbEvent(Event::EventPlugin::DBEVENT_COMPETITOR_COUNTS_CHANGED);
			if(success_callback)
				success_callback();
		}
		catch (qf::core::Exception &e) {
			qDeleteAll(doc_lst);
			qf::gui::dialogs::MessageBox::showException(fwk, e);
		}
	});
}

void OrisImporter::importRegistrations(std::function<void ()> success_callback)
{
	int sport_id = getPlugin<EventPlugin>()->eventConfig().sportId;
	int year = QDate::currentDate().addMonths(-2).year();

	bool ok;
	year = QInputDialog::getInt(nullptr, tr("Import ORIS Registrations"), tr("Year of registration:"), year, year-2, year+2, 1, &ok);
	if (!ok) return;

	QUrl url(QString("https://" + OrisImporter::orisDomainName() + "/API/?format=json&method=getRegistration&sport=%1&year=%2").arg(sport_id).arg(year));
	getJsonAndProcess(url, this, [=](const QJsonDocument &jsd) {
		saveJsonBackup("Registrations", jsd);
		qf::gui::framework::MainWindow *fwk = qf::gui::framework::MainWindow::frameWork();
		QJsonObject data = jsd.object().value(QStringLiteral("Data")).toObject();
		// import clubs
		int items_processed = 0;
		int items_count = data.size();
		fwk->showProgress(tr("Importing registrations"), items_processed, items_count);
		try {
			qfLogScope("importRegistrations");
			qf::core::sql::Transaction transaction;
			qf::core::sql::Query q;
			q.exec("DELETE FROM registrations", qf::core::Exception::Throw);
			q.prepare("INSERT INTO registrations (firstName, lastName, registration, licence, clubAbbr, siId, importId) VALUES (:firstName, :lastName, :registration, :licence, :clubAbbr, :siId, :importId)", qf::core::Exception::Throw);
			for(auto it = data.constBegin(); it != data.constEnd(); ++it) {
				QJsonObject obj = it.value().toObject();
				//qfInfo() << obj.value("LastName") << obj.value("SI") << obj.value("UserID");
 				QString reg = obj.value(QStringLiteral("RegNo")).toString();
				if(items_processed % 100 == 0) {
					//Log.info(items_count, obj.RegNo);
					fwk->showProgress(reg, items_processed, items_count);
				}

				q.bindValue(":firstName", obj.value(QStringLiteral("FirstName")).toString());
				q.bindValue(":lastName", obj.value(QStringLiteral("LastName")).toString());
				//var name_search_key = File.toAscii7(obj.LastName + " " + obj.FirstName, true);
				//q.bindValue(":nameSearchKey", name_search_key);
				if(!reg.isEmpty()) {
					q.bindValue(":registration", reg);
					q.bindValue(":clubAbbr", reg.mid(0, 3));
				}
				q.bindValue(":licence", obj.value(QStringLiteral("Lic")).toString());
				q.bindValue(":siId", obj.value(QStringLiteral("SI")).toString().toInt());
				q.bindValue(":importId", obj.value(QStringLiteral("UserID")).toString().toInt());

				//q.bindValue(":abbr", obj.Abbr);
				//q.bindValue(":name", obj.Name);
				//q.bindValue(":importId", obj.ID);
				q.exec(qf::core::Exception::Throw);

				items_processed++;
			}
			transaction.commit();
			fwk->hideProgress();
			getPlugin<EventPlugin>()->emitDbEvent(EventPlugin::DBEVENT_REGISTRATIONS_IMPORTED, QVariant(), true);
			if(success_callback)
				success_callback();
		}
		catch (qf::core::Exception &e) {
			qf::gui::dialogs::MessageBox::showException(fwk, e);
		}
	});
}

void OrisImporter::importClubs(std::function<void ()> success_callback)
{
	QUrl url("https://" + OrisImporter::orisDomainName() + "/API/?format=json&method=getCSOSClubList");
	getJsonAndProcess(url, this, [=](const QJsonDocument &jsd) {
		saveJsonBackup("Clubs", jsd);
		qf::gui::framework::MainWindow *fwk = qf::gui::framework::MainWindow::frameWork();
		QJsonObject data = jsd.object().value(QStringLiteral("Data")).toObject();
		// import clubs
		int items_processed = 0;
		int items_count = data.size();
		fwk->showProgress(tr("Importing clubs"), items_processed, items_count);
		try {
			qfLogScope("importClubs");
			qf::core::sql::Transaction transaction;
			qf::core::sql::Query q;
			q.exec("DELETE FROM clubs WHERE importId IS NOT NULL", qf::core::Exception::Throw);
			q.prepare("INSERT INTO clubs (name, abbr, importId, region) VALUES (:name, :abbr, :importId, :region)", qf::core::Exception::Throw);
			for(auto it = data.constBegin(); it != data.constEnd(); ++it) {
				QJsonObject obj = it.value().toObject();
				//Log.debug(JSON.stringify(obj, null, 2));
				QString abbr = obj.value(QStringLiteral("Abbr")).toString();
				QString name = obj.value(QStringLiteral("Name")).toString();
				fwk->showProgress(abbr + ' ' + name, items_processed, items_count);
				q.bindValue(":abbr", abbr);
				q.bindValue(":name", name);
				q.bindValue(":importId", obj.value(QStringLiteral("ID")).toString().toInt());
				q.bindValue(":region", obj.value(QStringLiteral("Region")).toString());
				q.exec(qf::core::Exception::Throw);

				items_processed++;
			}
			transaction.commit();
			fwk->hideProgress();
			if(success_callback)
				success_callback();
		}
		catch (qf::core::Exception &e) {
			qf::gui::dialogs::MessageBox::showException(fwk, e);
		}
	});
}

void OrisImporter::getAndImportClub(const QString &club, const QString &key, std::function<void (bool)> finished_callback)
{
	QUrl url(QString("https://" + OrisImporter::orisDomainName() + "/API/?format=json&method=getClub&abbr=%1&eventkey=%2").arg(club).arg(key));
	auto imported = std::make_shared<bool>(false);
	getJsonAndProcess(url, this, [club, imported](const QJsonDocument &jsd) {
		saveJsonBackup(QString("Club_%1").arg(club), jsd);
		QJsonObject data = jsd.object().value(QStringLiteral("Data")).toObject();
		auto *fwk = qf::gui::framework::MainWindow::frameWork();
		try {
			qf::core::sql::Query q;
			QString abbr = data.value(QStringLiteral("Abbr")).toString();
			QString name = data.value(QStringLiteral("Name")).toString();
			if(abbr.isEmpty()) {
				qfWarning() << "Club" << club << "not found in ORIS";
				return;
			}
			q.prepare("INSERT INTO clubs (name, abbr, importId) VALUES (:name, :abbr, :importId)", qf::core::Exception::Throw);
			q.bindValue(":abbr", abbr);
			q.bindValue(":name", name);
			q.bindValue(":importId", data.value(QStringLiteral("ID")).toString().toInt());
			q.exec(qf::core::Exception::Throw);
			*imported = true;
		}
		catch (qf::core::Exception &e) {
			qf::gui::dialogs::MessageBox::showException(fwk, e);
		}
	}, [imported, finished_callback]() {
		if(finished_callback)
			finished_callback(*imported);
	});
}

void OrisImporter::importMissingOneTimeClubs()
{
	auto *fwk = qf::gui::framework::MainWindow::frameWork();
	auto event_key = getPlugin<EventPlugin>()->eventConfig().orisEventKey;
	if (event_key.isEmpty()) {
		QMessageBox::warning(fwk,tr("Warning"),tr("For import one-time clubs, you need to fill ORIS Event Key in File->Event->Edit event"));
		return;
	}

	qf::core::sql::Query q;
	// list all entries, find missing clubs by registration and try to ask ORIS for names of this clubs
	std::map <QString, int> clubs; // map of existing clubs
	std::set <QString> missing_clubs;
	try {
		q.exec("SELECT id, abbr FROM clubs ORDER BY id", qf::core::Exception::Throw);
		while(q.next()) {
			clubs[q.value(1).toString()] = q.value(0).toInt();
		}

		// from competitors table
		q.exec("SELECT id, registration FROM competitors WHERE registration != '' ORDER BY id", qf::core::Exception::Throw);
		while(q.next()) {
			auto club = q.value(1).toString().mid(0,3);
			if (!club.isEmpty()) {
				auto it = clubs.find(club);
				if (it == clubs.end()) // club not found
					missing_clubs.insert(club);
			}
		}

		if (getPlugin<EventPlugin>()->eventConfig().isRelays()) {
			// also from relays table
			q.exec("SELECT id, club FROM relays ORDER BY id", qf::core::Exception::Throw);
			while(q.next()) {
				auto club = q.value(1).toString();
				if (!club.isEmpty()) {
					auto it = clubs.find(club);
					if (it == clubs.end()) // club not found
						missing_clubs.insert(club);
				}
			}
		}

		if (missing_clubs.empty()) {
			QMessageBox::information(fwk,tr("Information"),tr("No missing one-time clubs found."));
			return;
		}

		int items_count = missing_clubs.size();
		fwk->showProgress(tr("Importing one-time clubs"), 0, items_count);
		qfLogScope("importClubs");
		auto items_processed = std::make_shared<int>(0);
		auto items_imported = std::make_shared<int>(0);
		for (auto &abbr : missing_clubs) {
			getAndImportClub(abbr, event_key, [fwk, items_count, items_processed, items_imported](bool imported) {
				if(imported)
					(*items_imported)++;
				(*items_processed)++;
				if(*items_processed < items_count)
					return;
				fwk->hideProgress();
				qfInfo() << "Import of one-time clubs finished, imported:" << *items_imported << "of" << items_count;
				qf::gui::dialogs::MessageBox::showInfo(fwk, tr("Import of one-time clubs finished.\n\nImported: %1 of %2 clubs.")
															   .arg(*items_imported).arg(items_count));
			});
		}

		qfInfo() << "Import of" << items_count << "new one-time clubs started...";
	}
	catch (qf::core::Exception &e) {
		qf::gui::dialogs::MessageBox::showException(fwk, e);
	}
}
