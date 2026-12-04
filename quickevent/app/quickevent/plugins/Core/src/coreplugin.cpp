#include "coreplugin.h"
#include "widgets/appstatusbar.h"
#include "widgets/settingsdialog.h"
#include "widgets/reportssettingspage.h"

#include <plugins/Event/src/eventplugin.h>

#include <qf/gui/framework/mainwindow.h>
#include <qf/gui/action.h>
#include <qf/gui/menubar.h>
#include <qf/gui/style.h>

#include <qf/core/sql/connection.h>
#include <qf/core/log.h>
#include <qf/core/collator.h>
#include <qf/core/utils/crypt.h>

#include <QCoreApplication>
#include <QProcess>
#include <QMessageBox>
#include <QSettings>
#include <QSslSocket>
#include <QActionGroup>
#include <QDesktopServices>
#include <QUrl>
#include <QDialog>
#include <QDialogButtonBox>
#include <QTextBrowser>
#include <QVBoxLayout>
#include <QScreen>
#include <QLineEdit>
#include <QTextDocument>

namespace qfw = qf::gui;
namespace qff = qf::gui::framework;

namespace Core {

CorePlugin::CorePlugin(QObject *parent)
	: Super("Core", parent)
{
	connect(this, &Plugin::installed, this, &CorePlugin::onInstalled);//, Qt::QueuedConnection);
}

SettingsDialog *CorePlugin::settingsDialog()
{
	if(!m_settingsDialog) {
		m_settingsDialog = new SettingsDialog(nullptr);
	}
	return m_settingsDialog;
}

QString CorePlugin::SETTINGS_PREFIX_APPLICATION_LOCALE_LANGUAGE()
{
	static const auto s = QStringLiteral("application/locale/language");
	return s;
}

namespace {
qf::core::utils::Crypt s_crypt(qf::core::utils::Crypt::createGenerator(16808, 11, 2147483647));
}

QByteArray CorePlugin::encrypt(const QByteArray &data, int min_length)
{
	return s_crypt.encrypt(data, min_length);
}

QByteArray CorePlugin::decrypt(const QByteArray &data)
{
	return s_crypt.decrypt(data);
}

void CorePlugin::onInstalled()
{
	qff::MainWindow *fwk = qff::MainWindow::frameWork();
	fwk->setStatusBar(new AppStatusBar());

	{
		auto *page = new ReportsSettingsPage();
		settingsDialog()->addPage(page);
	}

	auto *a_file = fwk->menuBar()->actionForPath("file", true);
	a_file->setText(tr("&File"));

	auto *a_file_import = a_file->addMenuInto("import", tr("&Import"));
	a_file->addActionInto(a_file_import);

	auto *a_file_export = a_file->addMenuInto("export", tr("&Export"));
	a_file->addActionInto(a_file_export);

	a_file->addSeparatorInto();
	{
		auto *a = new qfw::Action(tr("&Settings"));
		connect(a, &qfw::Action::triggered, this, [this]() {
			settingsDialog()->exec();
		});
		a_file->addActionInto(a);
	}
	{
		auto *m = a_file->addMenuInto("language", tr("&Language"));
		QPair<QString, QString> langs[] = {
			{tr("System"), "system"},
			{tr("Czech"), "cs_CZ"},
			{tr("English"), "en_US"},
			{tr("Flemish"), "nl_BE"},
			{tr("French"), "fr_FR"},
			{tr("Norwegian"), "nb_NO"},
			{tr("Polish"), "pl_PL"},
			{tr("Russian"), "ru_RU"},
			{tr("Spanish"), "es"},
			{tr("Ukrainian"), "uk_UA"},
		};
		auto *ag = new QActionGroup(m);
		QSettings settings;
		QString curr_lang = settings.value(SETTINGS_PREFIX_APPLICATION_LOCALE_LANGUAGE(), "system").toString();
		for(auto i : langs) {
			auto *a = new qfw::Action(i.first);
			ag->addAction(a);
			a->setOid(i.second);
			a->setCheckable(true);
			if(a->oid() == curr_lang) {
				a->setChecked(true);
			}
			m->addActionInto(a);
			connect(a, &QAction::triggered, a, [a](bool checked) {
				if(checked) {
					QSettings settings;
					settings.setValue(SETTINGS_PREFIX_APPLICATION_LOCALE_LANGUAGE(), a->oid());
					QMessageBox::information(qff::MainWindow::frameWork()
											 , tr("Information")
											 , tr("Language change to '%1' will be applied after application restart.").arg(a->text()));
				}
			});
		}
	}
	a_file->addSeparatorInto();
	{
		auto *a_quit = new qfw::Action(tr("&Quit"));
		//a->setShortcut("ctrl+L");
		connect(a_quit, &qfw::Action::triggered, QCoreApplication::instance(), &QCoreApplication::quit);
		a_file->addActionInto(a_quit);
	}

	auto *a_tools = fwk->menuBar()->actionForPath("tools", true);
	a_tools->setText(tr("&Tools"));
	{
		auto *a = new qfw::Action(tr("&SQL tool"));
		//a->setShortcut("ctrl+L");
		connect(a, &qfw::Action::triggered, this, &CorePlugin::launchSqlTool);
		a_tools->addActionInto(a);
	}
	{
		auto *a = fwk->menuBar()->actionForPath("view", true);
		a->setText(tr("&View"));
	}
	{
		auto *a = fwk->menuBar()->actionForPath("view/toolbar", true);
		a->setText(tr("&Toolbar"));
	}
	{
		auto *a_help = fwk->menuBar()->actionForPath("help", true);
		a_help->setText(tr("&Help"));
		{
			auto *a = new qfw::Action(tr("&Documentation"));
			a->setShortcut(QKeySequence::HelpContents);
			connect(a, &qfw::Action::triggered, this, []() {
				QDesktopServices::openUrl(QUrl("https://github.com/Quick-Box/quickevent/wiki"));
			});
			a_help->addActionInto(a);
		}
		{
			auto *a = new qfw::Action(tr("&Keyboard shortcuts"));
			connect(a, &qfw::Action::triggered, this, &CorePlugin::showShortcuts);
			a_help->addActionInto(a);
			a_help->addSeparatorInto();
		}
		{
			auto *a = new qfw::Action(tr("&About Quick Event"));
			connect(a, &qfw::Action::triggered, this, &CorePlugin::aboutQuickEvent);
			a_help->addActionInto(a);
		}
		{
			auto *a = new qfw::Action(tr("About &Qt"));
			connect(a, &qfw::Action::triggered, this, &CorePlugin::aboutQt);
			a_help->addActionInto(a);
		}
	}
}

void CorePlugin::launchSqlTool()
{
	qfLogFuncFrame();
	QString program = QCoreApplication::applicationDirPath() + "/qsqlmon";
#ifdef Q_OS_WIN
	program += ".exe";
#endif
	qfDebug() << "launchnig" << program;
	QStringList otcs;
	{
		auto conn = qf::core::sql::Connection::forName();
		otcs << "description=QuickEvent";
		otcs << "driver=" + conn.driverName();
		otcs << "host=" + conn.hostName();
		otcs << "port=" + QString::number(conn.port());
		otcs << "user=" + conn.userName();
		otcs << "password=" + conn.password();
		otcs << "database=" + conn.databaseName();
	}

	QStringList arguments;
	arguments << "--one-time-connection-settings" << otcs.join('&');
	auto *process = new QProcess(this);
	process->start(program, arguments);
}

void CorePlugin::aboutQuickEvent()
{
	qff::MainWindow *fwk = qff::MainWindow::frameWork();
	QString version_string = QCoreApplication::applicationVersion();
	QString db_version_string = Event::EventPlugin::dbVersionString();
	auto commit_sha = QStringLiteral(COMMIT_SHA);
	if (commit_sha.isEmpty()) {
		commit_sha = "N/A";
	}

	QMessageBox::about(fwk
					   , tr("About Quick Event")
					   , tr("The <b>Quick Event</b> is an application which helps you to organize the orienteering events."
							"<br/><br/>"
							"version: %1<br/>"
							"commit: %7<br/>"
							"min. db version: %2<br/>"
							"build: %3 %4<br/>"
							"SSL build: %5<br/>"
							"SSL run: %6"
							)
					   .arg(version_string)
					   .arg(db_version_string)
					   .arg(__DATE__).arg(__TIME__)
					   .arg(QSslSocket::sslLibraryBuildVersionString())
					   .arg(QSslSocket::sslLibraryVersionString())
					   .arg(commit_sha)
					   );
}

void CorePlugin::aboutQt()
{
	qff::MainWindow *fwk = qff::MainWindow::frameWork();
	QMessageBox::aboutQt(fwk , tr("About Qt"));
}

void CorePlugin::showShortcuts()
{
	auto key = [](const QString &portable_text) {
		return QKeySequence(portable_text).toString(QKeySequence::NativeText);
	};
	// "Ctrl+" on Windows/Linux, Cmd symbol on macOS
	QString ctrl = key("Ctrl+A");
	ctrl.chop(1);
	const QString ctrl_enter = ctrl + tr("Enter");

	const QString runs = tr("Runs");
	const QString card_reader = tr("Card reader");
	const QString classes = tr("Classes");
	const QString relay_editor = tr("Relay editor");
	const QString all_tables = tr("All tables");
	const QString whole_app = tr("Whole application");

	struct Row
	{
		QString module;
		QString keys;
		QString action;
	};
	// ponytail: hand-maintained list, add new shortcuts here too
	const QList<Row> rows {
		{whole_app, QKeySequence(QKeySequence::HelpContents).toString(QKeySequence::NativeText), tr("Documentation")},
		{whole_app, key("F2") + " / " + key("F3") + " / " + key("F4") + " / " + key("F6") + " / " + key("F7"), tr("Switch to Classes / Runs / Card reader / Relays / Speaker")},
		{whole_app, key("Ctrl+Shift+S"), tr("Services panel")},
		{whole_app, key("Ctrl+Shift+R"), tr("Registrations panel")},
		{whole_app, key("Ctrl+Shift+A"), tr("Event statistics panel")},
		{whole_app, key("Ctrl+Shift+D"), tr("Late entries panel")},
		{whole_app, key("Ctrl+Shift+L"), tr("Application log panel")},
		{runs, key("Ctrl+P"), tr("Print results of current stage (Print > Results > Current stage)")},
		{card_reader, ctrl_enter, tr("Assign card to runner")},
		{classes, key("Ctrl+L"), tr("Classes layout (Edit > Classes layout)")},
		{relay_editor, key("Ctrl+Ins") + " / " + key("Ctrl+Del"), tr("Add / remove leg")},
		{relay_editor, key("Ctrl+U") + " / " + key("Ctrl+D"), tr("Move leg up / down")},
		{relay_editor, key("Ctrl+R"), tr("Reload legs")},
		{all_tables, key("Ctrl+F"), tr("Filter table")},
		{all_tables, key("Ctrl+C") + " / " + key("Ctrl+V"), tr("Copy / paste selected cells")},
		{all_tables, key("Ctrl+R"), tr("Reload table data")},
		{all_tables, key("Ctrl+Ins") + " / " + key("Ctrl+Del"), tr("Insert row / delete selected rows")},
		{all_tables, key("Ctrl+D"), tr("Clone row")},
		{all_tables, ctrl_enter + " / " + key("Ctrl+Z"), tr("Save / revert row changes")},
		{all_tables, key("Ctrl+Shift+W"), tr("Resize columns to contents (also in Application log)")},
		{all_tables, key("Ctrl+Shift+T"), tr("Edit cell content")},
		{all_tables, key("Ctrl+Shift+L") + " / " + key("Ctrl+Shift+E"), tr("Set NULL / value in selection")},
		{all_tables, tr("Enter"), tr("Edit cell or open row editor")},
		{all_tables, tr("Typing") + " / " + key("Esc"), tr("Search in current column / cancel search")},
		{tr("Print preview, classes drawing, award designer"), ctrl + tr("wheel") + " / " + ctrl + tr("drag"), tr("Zoom / move view")},
	};

	auto rows_html = [&rows](const QString &filter) {
		// match and highlight the same way as the table filter (TableViewProxyModel)
		const QByteArray filter_ascii = qf::core::Collator::toAscii7(QLocale::Czech, filter, true);
		auto is_match = [&filter_ascii](const QString &s) {
			return !filter_ascii.isEmpty() && qf::core::Collator::toAscii7(QLocale::Czech, s, true).contains(filter_ascii);
		};
		const QString match_color = qf::gui::isDarkTheme() ? "olive" : "yellow";
		auto cell = [&is_match, &match_color](const QString &text, bool bold) {
			QString ret = is_match(text)
					? "<td style=\"white-space: nowrap;\" bgcolor=\"" + match_color + "\">"
					: QString("<td style=\"white-space: nowrap;\">");
			ret += bold ? "<b>" + text.toHtmlEscaped() + "</b>" : text.toHtmlEscaped();
			return ret + "</td>";
		};
		QString html = "<table border=\"1\" cellspacing=\"0\" cellpadding=\"4\" style=\"border-collapse: collapse;\"><tr><th align=\"left\">"
				+ tr("Module").toHtmlEscaped() + "</th><th align=\"left\">"
				+ tr("Shortcut").toHtmlEscaped() + "</th><th align=\"left\">"
				+ tr("Action").toHtmlEscaped() + "</th></tr>";
		for(const auto &row : rows) {
			if(!filter_ascii.isEmpty() && !is_match(row.module) && !is_match(row.keys) && !is_match(row.action)) {
				continue;
			}
			html += "<tr>" + cell(row.module, false) + cell(row.keys, true) + cell(row.action, false) + "</tr>";
		}
		html += "</table>";
		return html;
	};

	QDialog dlg(qff::MainWindow::frameWork());
	dlg.setWindowTitle(tr("Keyboard shortcuts"));
	auto *ly = new QVBoxLayout(&dlg);
	auto *ed_search = new QLineEdit();
	ed_search->setPlaceholderText(tr("Search"));
	ed_search->setClearButtonEnabled(true);
	ly->addWidget(ed_search);
	auto *browser = new QTextBrowser();
	browser->setHtml(rows_html(QString()));
	connect(ed_search, &QLineEdit::textChanged, browser, [browser, rows_html](const QString &text) {
		browser->setHtml(rows_html(text.trimmed()));
	});
	ly->addWidget(browser);
	auto *button_box = new QDialogButtonBox(QDialogButtonBox::Close);
	connect(button_box, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
	ly->addWidget(button_box);
	{
		// fit the whole table without scrolling, up to 90 % of the screen
		auto *doc = browser->document();
		doc->setTextWidth(-1);
		const int frame = 2 * browser->frameWidth() + 4;
		const QSize content_size = doc->size().toSize() + QSize(frame, frame);
		const QSize max_size = dlg.screen()->availableGeometry().size() * 0.9;
		browser->setMinimumSize(content_size.boundedTo(max_size));
	}
	dlg.exec();
}

}
