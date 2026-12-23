#include "settingsdialog.h"
#include "ui_settingsdialog.h"

#include "settingspage.h"

#include <plugins/Event/src/eventplugin.h>

#include <qf/core/log.h>
#include <qf/gui/framework/mainwindow.h>
#include <qf/gui/framework/plugin.h>

#include <QButtonGroup>
#include <QFile>
#include <QLabel>
#include <QPushButton>
#include <QTimer>

namespace Core {

SettingsDialog::SettingsDialog(QWidget *parent)
	: QDialog(parent)
	, ui(new Ui::SettingsDialog)
{
	ui->setupUi(this);

	connect(ui->buttonBox, &QDialogButtonBox::rejected, this, &SettingsDialog::onButtonBoxRejected);

	m_buttonGroup = new QButtonGroup(this);
	connect(m_buttonGroup, &QButtonGroup::idToggled, this, [this](int page_index, bool checked) {
		qfDebug() << "id toggled:" << page_index << checked;
		if(checked) {
			ui->stackedWidget->setCurrentIndex(page_index);
			loadPage(page_index);
		}
		else {
			savePage(page_index);
		}
	});
}

SettingsDialog::~SettingsDialog()
{
	delete ui;
}

void SettingsDialog::showEvent(QShowEvent *event)
{
	QDialog::showEvent(event);
	if(int page_index = m_buttonGroup->checkedId(); page_index >= 0) {
		loadPage(page_index);
	}
}

void SettingsDialog::onButtonBoxRejected()
{
	if(int page_index = m_buttonGroup->checkedId(); page_index >= 0) {
		savePage(page_index);
	}
	accept();
}

SettingsPage *SettingsDialog::page(int page_index)
{
	auto *page = ui->stackedWidget->widget(page_index)->findChild<SettingsPage*>(QString(), Qt::FindDirectChildrenOnly);
	Q_ASSERT(page);
	return page;
}

bool SettingsDialog::isPageAvailable(int page_index)
{
	return !page(page_index)->requiresOpenEvent() || qf::gui::framework::getPlugin<Event::EventPlugin>()->isEventOpen();
}

void SettingsDialog::loadPage(int page_index)
{
	if(!isVisible()) {
		// first page is selected in addPage() while plugins are still installing, showEvent() loads it later
		return;
	}
	auto *p = page(page_index);
	const bool available = isPageAvailable(page_index);
	p->setEnabled(available);
	if(auto *label = ui->stackedWidget->widget(page_index)->findChild<QLabel*>("CaptionFrame", Qt::FindDirectChildrenOnly)) {
		label->setText("  " + (available? p->caption(): tr("%1 - open an event to change these settings").arg(p->caption())));
	}
	if(available) {
		p->load();
	}
}

void SettingsDialog::savePage(int page_index)
{
	if(isPageAvailable(page_index)) {
		page(page_index)->save();
	}
}

void SettingsDialog::addPage(SettingsPage *page)
{
	auto caption = page->caption();
	Q_ASSERT(!caption.isEmpty());
	auto *layout = qobject_cast<QBoxLayout*>(ui->buttonsWidget->layout());
	Q_ASSERT(layout);
	int page_index = m_buttonGroup->buttons().count();
	auto *btn = new QPushButton(caption);
	// set widget minimum width to show all buttons, default behavior is to srt width of widget
	// according to width of first button added
#if QT_VERSION_MAJOR >= 6
	ui->buttonsWidget->setMinimumWidth(std::max(ui->buttonsWidget->minimumWidth(), btn->sizeHint().width() + (layout->contentsMargins().left() * 5)));
#else
	ui->buttonsWidget->setMinimumWidth(std::max(ui->buttonsWidget->minimumWidth(), btn->sizeHint().width() + layout->margin() * 5));
#endif
	btn->setCheckable(true);
	layout->insertWidget(page_index, btn);
	m_buttonGroup->addButton(btn, page_index);
	auto *frame = new QFrame();
	frame->setFrameStyle(QFrame::Box);
	auto *label = new QLabel("  " + caption);
	label->setObjectName("CaptionFrame"); // important for CSS
	auto *ly = new QVBoxLayout(frame);
#if QT_VERSION_MAJOR >= 6
	ly->setContentsMargins({0, 0, 0, 0});
#else
	ly->setMargin(0);
#endif
	ly->addWidget(label);
	ly->addWidget(page);
	ui->stackedWidget->addWidget(frame);
	adjustSize();
	if(page_index == 0) {
		btn->click();
	}
}

void SettingsDialog::setCurrentPage(SettingsPage *page)
{
	for(int i = 0; i < ui->stackedWidget->count(); ++i) {
		if(this->page(i) == page) {
			m_buttonGroup->button(i)->click();
			return;
		}
	}
}
/*
ReportsSettingsPage *SettingsDialog::reportsSettingsPage() const
{
	auto *page = findChild<ReportsSettingsPage*>();
	Q_ASSERT(page);
	return page;
}
*/
} // namespace Core
