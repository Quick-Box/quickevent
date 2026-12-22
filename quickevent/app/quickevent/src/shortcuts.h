#pragma once

#include <QKeySequence>

// Keyboard shortcuts of the QuickEvent application.
// Used by the actions and listed in Help > Keyboard shortcuts (Core::ShortcutsDialog).
// Table and log shortcuts are defined in libqf (TableView, LogWidget) and relay editor
// shortcuts in relaywidget.ui, ShortcutsDialog only lists them, keep them in sync by hand.
namespace Shortcuts {

inline constexpr QKeySequence::StandardKey Documentation = QKeySequence::HelpContents;
inline constexpr QKeySequence::StandardKey OpenEvent = QKeySequence::Open;
inline constexpr QKeySequence::StandardKey CreateEvent = QKeySequence::New;
inline constexpr QKeyCombination EditEvent = Qt::CTRL | Qt::Key_E;

inline constexpr QKeyCombination ModuleClasses = Qt::Key_F2;
inline constexpr QKeyCombination ModuleRuns = Qt::Key_F3;
inline constexpr QKeyCombination ModuleCardReader = Qt::Key_F4;
inline constexpr QKeyCombination ModuleRelays = Qt::Key_F6;
inline constexpr QKeyCombination ModuleSpeaker = Qt::Key_F7;
inline constexpr QKeyCombination ModuleFlyCheck = Qt::Key_F8;

inline constexpr QKeyCombination Services = Qt::CTRL | Qt::SHIFT | Qt::Key_S;
inline constexpr QKeyCombination Registrations = Qt::CTRL | Qt::SHIFT | Qt::Key_R;
inline constexpr QKeyCombination EventStatistics = Qt::CTRL | Qt::SHIFT | Qt::Key_A;
inline constexpr QKeyCombination LateEntries = Qt::CTRL | Qt::SHIFT | Qt::Key_D;
inline constexpr QKeyCombination ApplicationLog = Qt::CTRL | Qt::SHIFT | Qt::Key_L;

inline constexpr QKeyCombination ClassesLayout = Qt::CTRL | Qt::Key_L;
inline constexpr QKeyCombination PrintCurrentStageResults = Qt::CTRL | Qt::Key_P;
// Qt::Key_Return is the main enter key, Qt::Key_Enter is on the numeric keyboard
inline constexpr QKeyCombination AssignCardToRunner = Qt::CTRL | Qt::Key_Return;

}
