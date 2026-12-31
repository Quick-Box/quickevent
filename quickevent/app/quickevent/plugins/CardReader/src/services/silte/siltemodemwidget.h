#pragma once

#include <qf/gui/framework/dialogwidget.h>

namespace CardReader::services {

namespace Ui {
class SiLteModemWidget;
}

class SiLteModemService;
class SiLteModemSettings;

class SiLteModemWidget : public qf::gui::framework::DialogWidget
{
	Q_OBJECT

	using Super = qf::gui::framework::DialogWidget;
public:
	explicit SiLteModemWidget(QWidget *parent = nullptr);
	~SiLteModemWidget() override;
private:
	bool acceptDialogDone(int result) override;
	SiLteModemService* service();
	void saveSettings();
	void updateCenterLinks();
private:
	Ui::SiLteModemWidget *ui;
};

}
