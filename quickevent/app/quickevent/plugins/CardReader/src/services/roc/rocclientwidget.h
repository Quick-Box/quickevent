#pragma once

#include <qf/gui/framework/dialogwidget.h>

namespace CardReader::services {

namespace Ui {
class RocClientWidget;
}

class RocClient;
class RocClientSettings;

class RocClientWidget : public qf::gui::framework::DialogWidget
{
	Q_OBJECT

	using Super = qf::gui::framework::DialogWidget;
public:
	explicit RocClientWidget(QWidget *parent = nullptr);
	~RocClientWidget() override;
private:
	bool acceptDialogDone(int result) override;
	RocClient* service();
	RocClientSettings settingsFromUi(RocClientSettings ss) const;
	void saveSettings();
	void updateSourceControls();
private:
	Ui::RocClientWidget *ui;
};

}
