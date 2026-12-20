#include "printrelayawardsoptionsdialogwidget.h"
#include "ui_printrelayawardsoptionsdialogwidget.h"

#include <awarddesigner/awarddesign.h>
#include <awarddesigner/awarddesignerdialog.h>

#include <quickevent/gui/reportoptionsdialog.h>

#include <qf/gui/framework/mainwindow.h>
#include <qf/core/log.h>

namespace {
auto constexpr AWARDS_PATH = "Runs/reports/awards";
}

PrintRelayAwardsOptionsDialogWidget::PrintRelayAwardsOptionsDialogWidget(QWidget *parent)
	: Super(parent)
	, ui(new Ui::PrintRelayAwardsOptionsDialogWidget)
{
	setPersistentSettingsId(objectName());
	ui->setupUi(this);

	refreshTemplateList();
	quickevent::gui::ReportOptionsDialog::fillRegionComboBox(ui->cbxRegion);

	connect(ui->btnDesigner, &QPushButton::clicked, this, &PrintRelayAwardsOptionsDialogWidget::onDesignerClicked);
}

PrintRelayAwardsOptionsDialogWidget::~PrintRelayAwardsOptionsDialogWidget()
{
	delete ui;
}

void PrintRelayAwardsOptionsDialogWidget::refreshTemplateList()
{
	QString currentData = ui->edReportPath->currentData().toString();
	ui->edReportPath->clear();

	// DB-stored designer templates (user-defined) are listed first
	for (const auto &[name, path] : AwardDesigner::Design::listAwards(AWARDS_PATH).asKeyValueRange()) {
		ui->edReportPath->addItem(name, path);
	}

	// Restore previous selection
	if (!currentData.isEmpty()) {
		int ix = ui->edReportPath->findData(currentData);
		if (ix >= 0)
			ui->edReportPath->setCurrentIndex(ix);
	}
}

QVariantMap PrintRelayAwardsOptionsDialogWidget::printOptions() const
{
	QVariantMap ret;
	if (ui->edReportPath->currentIndex() >= 0) {
		ret["numPlaces"] = ui->edNumPlaces->value();
		ret["reportPath"] = ui->edReportPath->currentData().toString();
	}

	quickevent::gui::ReportOptionsDialog::Options filterOpts;
	filterOpts.setUseClassFilter(ui->grpClassFilter->isChecked());
	filterOpts.setClassFilter(ui->edFilter->text().trimmed());
	filterOpts.setInvertClassFilter(ui->chkClassFilterDoesntMatch->isChecked());
	int ft = ui->btWildCard->isChecked()  ? 0
	       : ui->btRegExp->isChecked()    ? 1
	       : 2;
	filterOpts.setClassFilterType(ft);
	ret["classFilter"]       = quickevent::gui::ReportOptionsDialog::sqlWhereExpression(filterOpts, 0);
	ret["classFilterText"]   = filterOpts.classFilter();
	ret["classFilterType"]   = filterOpts.classFilterType();
	ret["useClassFilter"]    = filterOpts.isUseClassFilter();
	ret["invertClassFilter"] = filterOpts.isInvertClassFilter();
	ret["regionFilterText"] = ui->cbxRegion->currentData().toString();
	ret["regionFilter"] = quickevent::gui::ReportOptionsDialog::sqlRegionWhereExpression(ui->cbxRegion->currentData().toString());

	return ret;
}

void PrintRelayAwardsOptionsDialogWidget::setPrintOptions(const QVariantMap &opts)
{
	ui->edNumPlaces->setValue(opts.value("numPlaces", 3).toInt());
	QString report_path = opts.value("reportPath").toString();
	if (!report_path.isEmpty()) {
		int ix = ui->edReportPath->findData(report_path);
		if (ix >= 0)
			ui->edReportPath->setCurrentIndex(ix);
	}

	ui->grpClassFilter->setChecked(opts.value("useClassFilter", false).toBool());
	ui->edFilter->setText(opts.value("classFilterText").toString());
	ui->chkClassFilterDoesntMatch->setChecked(opts.value("invertClassFilter", false).toBool());
	ui->cbxRegion->setCurrentIndex(std::max(ui->cbxRegion->findData(opts.value("regionFilterText").toString()), 0));
	int ft = opts.value("classFilterType", 0).toInt();
	if (ft == 1)      ui->btRegExp->setChecked(true);
	else if (ft == 2) ui->btClassNames->setChecked(true);
	else              ui->btWildCard->setChecked(true);
}

void PrintRelayAwardsOptionsDialogWidget::onDesignerClicked()
{
	AwardDesignerDialog dlg(AwardDesigner::Design::relayFields(), AwardDesigner::Design::defaultRelayDesign(), AWARDS_PATH, this);
	QString file_name = ui->edReportPath->currentText();
	dlg.loadDesign(file_name);
	dlg.exec();

	// Refresh dropdown so any newly saved designs appear
	refreshTemplateList();

	// Try to select the design that was just edited/created
	QString savedName = dlg.designName();
	if (!savedName.isEmpty()) {
		int ix = ui->edReportPath->findText(savedName);
		if (ix >= 0) {
			ui->edReportPath->setCurrentIndex(ix);
		}
	}
}
