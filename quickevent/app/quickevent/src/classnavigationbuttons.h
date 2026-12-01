#ifndef CLASSNAVIGATIONBUTTONS_H
#define CLASSNAVIGATIONBUTTONS_H

#include <QObject>

class QComboBox;
class QToolBar;
class QToolButton;

// Previous/next arrows stepping through a class combo box whose index 0 is the "--- all ---" pseudo-item.
class ClassNavigationButtons : public QObject
{
	Q_OBJECT
public:
	ClassNavigationButtons(QComboBox *cbx_classes, QToolBar *tool_bar);

	// Call after the combo was (re)loaded with its signals blocked.
	void updateButtons();
private:
	void stepClass(int step);
private:
	QComboBox *m_cbxClasses = nullptr;
	QToolButton *m_btPrevClass = nullptr;
	QToolButton *m_btNextClass = nullptr;
};

#endif // CLASSNAVIGATIONBUTTONS_H
