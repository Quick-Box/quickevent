#include "shortcutsdialog.h"
#include "shortcuts.h"

#include <qf/core/collator.h>
#include <qf/gui/style.h>

#include <QDialogButtonBox>
#include <QLineEdit>
#include <QScreen>
#include <QTextBrowser>
#include <QTextDocument>
#include <QVBoxLayout>

namespace Core {

namespace {

QString keyText(const QKeySequence &key_sequence)
{
	// Qt names the main enter key "Return", the application calls it "Enter"
	return key_sequence.toString(QKeySequence::NativeText)
			.replace(QKeySequence(Qt::Key_Return).toString(QKeySequence::NativeText), ShortcutsDialog::tr("Enter"));
}

QString keyTexts(std::initializer_list<QKeySequence> key_sequences)
{
	QStringList ret;
	for(const auto &key_sequence : key_sequences) {
		ret << keyText(key_sequence);
	}
	return ret.join(" / ");
}

}

ShortcutsDialog::ShortcutsDialog(QWidget *parent)
	: Super(parent)
{
	// "Ctrl+" on Windows/Linux, Cmd symbol on macOS
	QString ctrl = keyText(Qt::CTRL | Qt::Key_A);
	ctrl.chop(1);

	const QString runs = tr("Runs");
	const QString card_reader = tr("Card reader");
	const QString classes = tr("Classes");
	const QString relay_editor = tr("Relay editor");
	const QString all_tables = tr("All tables");
	const QString whole_app = tr("Whole application");

	// application shortcuts come from shortcuts.h, table, log and relay editor ones are only listed here
	m_rows = {
		{whole_app, keyText(Shortcuts::Documentation), tr("Documentation")},
		{whole_app, keyText(Shortcuts::CreateEvent), tr("Create event")},
		{whole_app, keyText(Shortcuts::OpenEvent), tr("Open event")},
		{whole_app, keyText(Shortcuts::EditEvent), tr("Edit event")},
		{whole_app, keyTexts({Shortcuts::ModuleClasses, Shortcuts::ModuleRuns, Shortcuts::ModuleCardReader, Shortcuts::ModuleRelays, Shortcuts::ModuleSpeaker, Shortcuts::ModuleFlyCheck}), tr("Switch to Classes / Runs / Card reader / Relays / Speaker / Fly check")},
		{whole_app, keyText(Shortcuts::Services), tr("Services panel")},
		{whole_app, keyText(Shortcuts::Registrations), tr("Registrations panel")},
		{whole_app, keyText(Shortcuts::EventStatistics), tr("Event statistics panel")},
		{whole_app, keyText(Shortcuts::LateEntries), tr("Late entries panel")},
		{whole_app, keyText(Shortcuts::ApplicationLog), tr("Application log panel")},
		{runs, keyText(Shortcuts::PrintCurrentStageResults), tr("Print results of current stage (Print > Results > Current stage)")},
		{card_reader, keyText(Shortcuts::AssignCardToRunner), tr("Assign card to runner")},
		{classes, keyText(Shortcuts::ClassesLayout), tr("Classes layout (Edit > Classes layout)")},
		{relay_editor, keyTexts({QKeySequence("Ctrl+Ins"), QKeySequence("Ctrl+Del")}), tr("Add / remove leg")},
		{relay_editor, keyTexts({QKeySequence("Ctrl+U"), QKeySequence("Ctrl+D")}), tr("Move leg up / down")},
		{relay_editor, keyText(QKeySequence("Ctrl+R")), tr("Reload legs")},
		{all_tables, keyText(QKeySequence("Ctrl+F")), tr("Filter table")},
		{all_tables, keyTexts({QKeySequence("Ctrl+C"), QKeySequence("Ctrl+V")}), tr("Copy / paste selected cells")},
		{all_tables, keyText(QKeySequence("Ctrl+R")), tr("Reload table data")},
		{all_tables, keyTexts({QKeySequence("Ctrl+Ins"), QKeySequence("Ctrl+Del")}), tr("Insert row / delete selected rows")},
		{all_tables, keyText(QKeySequence("Ctrl+D")), tr("Clone row")},
		{all_tables, keyTexts({QKeySequence("Ctrl+Return"), QKeySequence("Ctrl+Z")}), tr("Save / revert row changes")},
		{all_tables, keyText(QKeySequence("Ctrl+Shift+W")), tr("Resize columns to contents (also in Application log)")},
		{all_tables, keyText(QKeySequence("Ctrl+Shift+T")), tr("Edit cell content")},
		{all_tables, keyTexts({QKeySequence("Ctrl+Shift+L"), QKeySequence("Ctrl+Shift+E")}), tr("Set NULL / value in selection")},
		{all_tables, keyText(Qt::Key_Return), tr("Edit cell or open row editor")},
		{all_tables, tr("Typing") + " / " + keyText(Qt::Key_Escape), tr("Search in current column / cancel search")},
		{tr("Print preview, classes drawing, award designer"), ctrl + tr("wheel") + " / " + ctrl + tr("drag"), tr("Zoom / move view")},
	};

	setWindowTitle(tr("Keyboard shortcuts"));
	auto *ly = new QVBoxLayout(this);
	auto *ed_search = new QLineEdit();
	ed_search->setPlaceholderText(tr("Search"));
	ed_search->setClearButtonEnabled(true);
	ly->addWidget(ed_search);
	m_browser = new QTextBrowser();
	m_browser->setHtml(rowsHtml(QString()));
	connect(ed_search, &QLineEdit::textChanged, this, [this](const QString &text) {
		m_browser->setHtml(rowsHtml(text.trimmed()));
	});
	ly->addWidget(m_browser);
	auto *button_box = new QDialogButtonBox(QDialogButtonBox::Close);
	connect(button_box, &QDialogButtonBox::rejected, this, &QDialog::reject);
	ly->addWidget(button_box);
	{
		// fit the whole table without scrolling, up to 90 % of the screen
		auto *doc = m_browser->document();
		doc->setTextWidth(-1);
		const int frame = 2 * m_browser->frameWidth() + 4;
		const QSize content_size = doc->size().toSize() + QSize(frame, frame);
		const QSize max_size = screen()->availableGeometry().size() * 0.9;
		m_browser->setMinimumSize(content_size.boundedTo(max_size));
	}
}

QString ShortcutsDialog::rowsHtml(const QString &filter) const
{
	// match and highlight the same way as the table filter (TableViewProxyModel)
	const QByteArray filter_ascii = qf::core::Collator::toAscii7(QLocale::Czech, filter, true);
	auto is_match = [&filter_ascii](const QString &s) {
		return !filter_ascii.isEmpty() && qf::core::Collator::toAscii7(QLocale::Czech, s, true).contains(filter_ascii);
	};
	const QString match_color = qf::gui::isDarkTheme() ? "olive" : "yellow";
	auto cell = [&is_match, &match_color](const QString &text, bool bold) {
		QString ret = is_match(text)
				? R"(<td style="white-space: nowrap;" bgcolor=")" + match_color + R"(">)"
				: QString(R"(<td style="white-space: nowrap;">)");
		ret += bold ? "<b>" + text.toHtmlEscaped() + "</b>" : text.toHtmlEscaped();
		return ret + "</td>";
	};
	QString html = R"(<table border="1" cellspacing="0" cellpadding="4" style="border-collapse: collapse;"><tr><th align="left">)"
			+ tr("Module").toHtmlEscaped() + R"(</th><th align="left">)"
			+ tr("Shortcut").toHtmlEscaped() + R"(</th><th align="left">)"
			+ tr("Action").toHtmlEscaped() + "</th></tr>";
	for(const auto &row : m_rows) {
		if(!filter_ascii.isEmpty() && !is_match(row.module) && !is_match(row.keys) && !is_match(row.action)) {
			continue;
		}
		html += "<tr>" + cell(row.module, false) + cell(row.keys, true) + cell(row.action, false) + "</tr>";
	}
	html += "</table>";
	return html;
}

}
