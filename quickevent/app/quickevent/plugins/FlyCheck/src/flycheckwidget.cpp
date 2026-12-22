#include "flycheckwidget.h"
#include "flychecks.h"
#include "partwidget.h"

#include <plugins/CardReader/src/cardreaderplugin.h>
#include <plugins/Event/src/eventplugin.h>
#include <plugins/Runs/src/runswidget.h>

#include <qf/core/exception.h>
#include <qf/core/utils/table.h>
#include <qf/gui/dialogs/messagebox.h>
#include <qf/gui/framework/mainwindow.h>
#include <qf/gui/model/tablemodel.h>
#include <qf/gui/tableview.h>
#include <qf/gui/tableviewtoolbar.h>

#include <QApplication>
#include <QComboBox>
#include <QHBoxLayout>
#include <QDateTime>
#include <QLabel>
#include <QLocale>
#include <QMenu>
#include <QPushButton>
#include <QStyle>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>
#include <functional>

using qf::gui::framework::getPlugin;
using Event::EventPlugin;

namespace FlyCheck {

namespace {
enum Column { ColSeverity, ColCheck, ColClass, ColName, ColSi, ColMessage };
}

/// in-memory model, reload() runs the checks again
class FindingsModel : public qf::gui::model::TableModel
{
public:
	using TableModel::TableModel;

	std::function<qf::core::utils::Table ()> loadTable;

	bool reload() override
	{
		if (loadTable) {
			setTable(loadTable());
		}
		return TableModel::reload();
	}
	QVariant data(const QModelIndex &index, int role) const override
	{
		if (role == Qt::DecorationRole && index.column() == ColSeverity) {
			const auto severity = static_cast<Severity>(tableRow(index.row()).value(QStringLiteral("severityId")).toInt());
			return QApplication::style()->standardIcon(severity == Severity::Error ? QStyle::SP_MessageBoxCritical : QStyle::SP_MessageBoxWarning);
		}
		return TableModel::data(index, role);
	}
};

FlyCheckWidget::FlyCheckWidget(QWidget *parent)
	: Super(parent)
{
	m_model = new FindingsModel(this);
	m_model->addColumn("severity", tr("Severity"));
	m_model->addColumn("check", tr("Check"));
	m_model->addColumn("className", tr("Class"));
	m_model->addColumn("name", tr("Competitor"));
	m_model->addColumn("siId", tr("SI"));
	m_model->addColumn("message", tr("Description"));
	m_model->loadTable = [this]() {
		qf::core::utils::Table::FieldList fields;
		for (const auto *name : {"severityId", "competitorId", "siId"}) {
			fields << qf::core::utils::Table::Field(QString::fromLatin1(name), QMetaType::Int);
		}
		for (const auto *name : {"severity", "check", "className", "name", "message"}) {
			fields << qf::core::utils::Table::Field(QString::fromLatin1(name), QMetaType::QString);
		}
		qf::core::utils::Table table(fields);
		const int severity_threshold = m_cbxSeverity->currentData().toInt();
		for (const auto &f : m_findings) {
			if (static_cast<int>(f.severity) > severity_threshold) {
				continue;
			}
			auto &row = table.appendRow();
			row.setValue("severityId", static_cast<int>(f.severity));
			row.setValue("competitorId", f.competitorId);
			if (f.siId > 0) {
				row.setValue("siId", f.siId);
			}
			row.setValue("severity", FlyChecks::severityName(f.severity));
			row.setValue("check", FlyChecks::checkName(f.type));
			row.setValue("className", f.className);
			row.setValue("name", f.name);
			row.setValue("message", f.message);
			row.clearEditFlags();
		}
		return table;
	};

	m_tableView = new qf::gui::TableView();
	m_tableView->setReadOnly(true);
	m_tableView->setInsertRowEnabled(false);
	m_tableView->setRemoveRowEnabled(false);
	m_tableView->setCloneRowEnabled(false);
	m_tableView->setDirtyRowsMenuSectionEnabled(false);
	m_tableView->setTableModel(m_model);
	m_tableView->setToolTip(tr("Double click to edit the competitor, right click to show readouts"));
	connect(m_tableView, &qf::gui::TableView::doubleClicked, this, &FlyCheckWidget::onDoubleClicked);
	m_tableView->setContextMenuPolicy(Qt::CustomContextMenu);
	connect(m_tableView, &qf::gui::TableView::customContextMenuRequested, this, &FlyCheckWidget::onCustomContextMenuRequest);

	// severity threshold, like in the Application log
	m_cbxSeverity = new QComboBox();
	for (const auto severity : {Severity::Error, Severity::Warning}) {
		m_cbxSeverity->addItem(FlyChecks::severityName(severity), static_cast<int>(severity));
	}
	m_cbxSeverity->setCurrentIndex(m_cbxSeverity->count() - 1);
	connect(m_cbxSeverity, &QComboBox::currentIndexChanged, this, [this]() { m_tableView->reload(true); });

	auto *tool_bar = new qf::gui::TableViewToolBar();
	tool_bar->setTableView(m_tableView);
	// Run check reloads the table and resizes the columns, only the filter is needed
	for (auto *a : tool_bar->actions()) {
		if (a->objectName() == QLatin1String("reload") || a->objectName() == QLatin1String("resizeColumnsToContents")) {
			tool_bar->removeAction(a);
		}
	}
	auto *bt_run = new QPushButton(tr("&Run check"));
	connect(bt_run, &QPushButton::clicked, this, [this]() {
		m_findings.clear();
		auto *event_plugin = getPlugin<EventPlugin>();
		if (event_plugin->isEventOpen()) {
			const bool is_relays = event_plugin->eventConfig().isRelays();
			m_model->setColumn(ColName, m_model->columnDefinition(ColName).setCaption(is_relays ? tr("Competitor / relay") : tr("Competitor")));
			try {
				m_findings = FlyChecks::run(event_plugin->currentStageId(), is_relays);
			}
			catch (const qf::core::Exception &e) {
				qf::gui::dialogs::MessageBox::showException(this, e);
			}
			const auto error_cnt = std::count_if(m_findings.cbegin(), m_findings.cend(), [](const Finding &f) { return f.severity == Severity::Error; });
			setSummary(QString::number(error_cnt), QString::number(m_findings.size() - error_cnt));
		}
		else {
			setSummary({}, {});
		}
		m_tableView->reload();
		m_tableView->resizeColumnsToContents();
		m_lastCheck = QDateTime::currentDateTime();
		updateLastCheckLabel();
	});
	// hint in the empty table until the first check is run
	m_lblRunHint = new QLabel(tr("Click the Run check button to run the checks."));
	m_lblRunHint->setAlignment(Qt::AlignCenter);
	m_lblRunHint->setEnabled(false);
	m_lblRunHint->setAttribute(Qt::WA_TransparentForMouseEvents);
	auto *lyt_hint = new QVBoxLayout(m_tableView->viewport());
	lyt_hint->addWidget(m_lblRunHint);
	m_lblLastCheck = new QLabel();
	updateLastCheckLabel();
	auto *last_check_timer = new QTimer(this);
	connect(last_check_timer, &QTimer::timeout, this, &FlyCheckWidget::updateLastCheckLabel);
	last_check_timer->start(30 * 1000);

	m_lblSummary = new QLabel();
	auto *lyt_summary = new QHBoxLayout();
	lyt_summary->addWidget(m_lblSummary);
	setSummary({}, {});
	lyt_summary->addSpacing(20);
	auto *lbl_legend = new QLabel(QStringLiteral("<u>%1</u>").arg(tr("What is checked?")));
	lbl_legend->setToolTip(legendHtml());
	lbl_legend->setCursor(Qt::WhatsThisCursor);
	lyt_summary->addWidget(lbl_legend);
	lyt_summary->addStretch();

	auto *lyt_tools = new QHBoxLayout();
	lyt_tools->addWidget(tool_bar);
	lyt_tools->addWidget(new QLabel(tr("Show:")));
	lyt_tools->addWidget(m_cbxSeverity);
	lyt_tools->addWidget(bt_run);
	lyt_tools->addWidget(m_lblLastCheck);
	lyt_tools->addStretch();

	auto *layout = new QVBoxLayout(this);
	layout->addLayout(lyt_summary);
	layout->addLayout(lyt_tools);
	layout->addWidget(m_tableView, 1);
}

void FlyCheckWidget::settleDownInPartWidget(::PartWidget *part_widget) const
{
	connect(part_widget, &::PartWidget::resetPartRequest, this, &FlyCheckWidget::clear);
	connect(getPlugin<EventPlugin>(), &EventPlugin::currentStageIdChanged, this, &FlyCheckWidget::clear);
}

void FlyCheckWidget::clear()
{
	m_findings.clear();
	m_model->clearRows();
	setSummary({}, {});
	m_lastCheck = {};
	updateLastCheckLabel();
}

void FlyCheckWidget::updateLastCheckLabel()
{
	m_lblRunHint->setVisible(!m_lastCheck.isValid());
	if (!m_lastCheck.isValid()) {
		m_lblLastCheck->setText(tr("Not checked yet"));
		m_lblLastCheck->setToolTip({});
		return;
	}
	const auto min = m_lastCheck.secsTo(QDateTime::currentDateTime()) / 60;
	QString ago;
	if (min < 1) {
		ago = tr("just now");
	}
	else if (min < 60) {
		ago = tr("%1 min ago").arg(min);
	}
	else {
		ago = tr("%1 h %2 min ago").arg(min / 60).arg(min % 60);
	}
	m_lblLastCheck->setText(tr("Last check: %1").arg(ago));
	m_lblLastCheck->setToolTip(QLocale().toString(m_lastCheck, QLocale::ShortFormat));
}

void FlyCheckWidget::setSummary(const QString &errors, const QString &warnings)
{
	// "??" until the checks are run
	m_lblSummary->setText(QStringLiteral("<b>%1:</b> %2&nbsp;&nbsp;&nbsp;<b>%3:</b> %4")
			.arg(tr("Errors"), errors.isEmpty() ? QStringLiteral("??") : errors, tr("Warnings"), warnings.isEmpty() ? QStringLiteral("??") : warnings));
}

QString FlyCheckWidget::legendHtml()
{
	const QList<std::pair<FlyChecks::Scope, QString>> scopes {
		{FlyChecks::Scope::All, tr("All events")},
		{FlyChecks::Scope::Individual, tr("Individual events")},
		{FlyChecks::Scope::Relays, tr("Relays")},
	};
	const auto infos = FlyChecks::checkInfos();
	QString html = QStringLiteral("<table cellspacing=\"0\" cellpadding=\"3\">");
	for (const auto &[scope, scope_name] : scopes) {
		html += QStringLiteral("<tr><td colspan=\"3\"><b>%1</b></td></tr>").arg(scope_name.toHtmlEscaped());
		for (const auto &info : infos) {
			if (info.scope == scope) {
				html += QStringLiteral("<tr><td><nobr>%1</nobr></td><td><nobr>%2</nobr></td><td>%3</td></tr>")
						.arg(FlyChecks::checkName(info.type).toHtmlEscaped(), FlyChecks::severityName(info.severity).toHtmlEscaped(), info.description.toHtmlEscaped());
			}
		}
	}
	html += QStringLiteral("</table>");
	return html;
}

void FlyCheckWidget::onDoubleClicked(const QModelIndex &index)
{
	const int row = m_tableView->toTableModelIndex(index).row();
	const int competitor_id = m_model->tableRow(row).value(QStringLiteral("competitorId")).toInt();
	if (competitor_id > 0) {
		RunsWidget::showEditCompetitorDialog(competitor_id, this);
	}
}

void FlyCheckWidget::onCustomContextMenuRequest(const QPoint &pos)
{
	const QModelIndex index = m_tableView->indexAt(pos);
	if (!index.isValid()) {
		return;
	}
	const auto &row = m_model->tableRow(m_tableView->toTableModelIndex(index).row());
	const int competitor_id = row.value(QStringLiteral("competitorId")).toInt();
	const int si_id = row.value(QStringLiteral("siId")).toInt();
	QAction a_edit_competitor(tr("Edit competitor"), nullptr);
	a_edit_competitor.setEnabled(competitor_id > 0);
	// filter by SI shows all readouts of the card, also unassigned ones and other runners with the same card;
	// it is a substring match over all columns, so other rows containing the number may show up too
	QAction a_show_cards(tr("Show readouts in Card reader"), nullptr);
	a_show_cards.setEnabled(si_id > 0);
	QAction *a = QMenu::exec({&a_edit_competitor, &a_show_cards}, m_tableView->viewport()->mapToGlobal(pos));
	if (a == &a_edit_competitor) {
		RunsWidget::showEditCompetitorDialog(competitor_id, this);
	}
	else if (a == &a_show_cards) {
		getPlugin<CardReader::CardReaderPlugin>()->showCards(QString::number(si_id));
	}
}

}
