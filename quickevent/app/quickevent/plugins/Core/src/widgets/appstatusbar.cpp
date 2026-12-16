#include "appstatusbar.h"

#include <qf/gui/style.h>

#include <QProgressBar>
#include <QPushButton>
#include <QLabel>

namespace Core {

AppStatusBar::AppStatusBar(QWidget *parent)
	: Super(parent)
{
	setStyleSheet("background-color: rgb(118, 118, 118);");
	setSizeGripEnabled(true);

	m_lblEvent = new QLabel("---", this);
	m_lblEvent->setFrameShape(QFrame::Panel);
	m_lblEvent->setFrameShadow(QFrame::Plain);
	addPermanentWidget(m_lblEvent);

	m_btCurrentStage = new QPushButton(this);
	m_btCurrentStage->setToolTip(tr("Set current stage"));
	m_btCurrentStage->setStyleSheet(qf::gui::isDarkTheme()? "background: darkgreen;": "background: lime;");
	connect(m_btCurrentStage, &QPushButton::clicked, this, &AppStatusBar::stageClicked);
	addPermanentWidget(m_btCurrentStage);

	m_progress = new QProgressBar(this);
	m_progress->setMinimumWidth(400);
	m_progress->setMaximumWidth(400);
	m_progress->setStyleSheet("QProgressBar { background-color: rgb(50, 50, 50); border: 1px solid black; color: white; font-weight: bold; text-align: center; }"
							  " QProgressBar::chunk { background-color: orange; }");
	addWidget(m_progress);

	m_lblMessage = new QLabel(this);
	m_lblMessage->setFrameShape(QFrame::Panel);
	m_lblMessage->setFrameShadow(QFrame::Plain);
	m_lblMessage->setStyleSheet("background-color: orange; color: black; font-weight: bold; padding: 0 6px;");
	addWidget(m_lblMessage, 1);

	showProgress(QString(), 0, 0);
}

AppStatusBar::~AppStatusBar()
= default;

QString AppStatusBar::eventDbName() const
{
	return m_lblEvent->text();
}

void AppStatusBar::setEventDbName(const QString &event_name)
{
	m_lblEvent->setText(event_name);
}

void AppStatusBar::setStageNo(int stage_no)
{
	m_stageNo = stage_no;
	m_btCurrentStage->setText(tr("E%1").arg(m_stageNo));
}

void AppStatusBar::showProgress(const QString &msg, int completed, int total)
{
	m_progress->setVisible(total > 0 && completed < total);
	m_lblMessage->setVisible(m_progress->isVisible());
	m_progress->setValue(completed);
	m_progress->setMaximum(total);
	QString message = msg;
	if(message.isEmpty() && total > 0)
		message = QString::number(100 * completed / total) + '%';
	m_lblMessage->setText(message);
}

}
