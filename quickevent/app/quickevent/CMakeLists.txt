add_executable(quickevent
	plugins/CardReader/src/cardchecker.cpp
	plugins/CardReader/src/cardcheckerclassiccpp.cpp
	plugins/CardReader/src/cardcheckerfreeordercpp.cpp
	plugins/CardReader/src/cardreaderplugin.cpp
	plugins/CardReader/src/cardreaderwidget.cpp
	plugins/CardReader/src/cardreaderwidget.ui
	plugins/CardReader/src/services/mqttpunches.cpp
	plugins/CardReader/src/services/mqttpuncheswidget.cpp
	plugins/CardReader/src/services/mqttpuncheswidget.ui
	plugins/CardReader/src/services/racomclient.cpp
	plugins/CardReader/src/services/racomclientwidget.cpp
	plugins/CardReader/src/services/racomclientwidget.ui
	plugins/CardReader/src/cardreadersettingspage.cpp
	plugins/CardReader/src/cardreadersettingspage.ui
	plugins/CardReader/src/cardreadersettings.cpp
	plugins/CardReader/src/services/qropunch.cpp
	plugins/CardReader/src/services/qropunchwidget.cpp plugins/CardReader/src/services/qropunchwidget.h plugins/CardReader/src/services/qropunchwidget.ui
	plugins/CardReader/src/services/roc/rocclient.cpp plugins/CardReader/src/services/roc/rocclient.h
	plugins/CardReader/src/services/roc/rocclientwidget.cpp plugins/CardReader/src/services/roc/rocclientwidget.h plugins/CardReader/src/services/roc/rocclientwidget.ui
	plugins/CardReader/src/services/silte/siltemodemservice.cpp plugins/CardReader/src/services/silte/siltemodemservice.h
	plugins/CardReader/src/services/silte/siltemodemwidget.cpp plugins/CardReader/src/services/silte/siltemodemwidget.h plugins/CardReader/src/services/silte/siltemodemwidget.ui
	plugins/CardReader/src/testcardreader.h plugins/CardReader/src/testcardreader.cpp

	plugins/Classes/src/classdefdocument.cpp
	plugins/Classes/src/classdefwidget.cpp
	plugins/Classes/src/classdefwidget.ui
	plugins/Classes/src/classdocument.cpp
	plugins/Classes/src/classesplugin.cpp
	plugins/Classes/src/classestableview.cpp
	plugins/Classes/src/classeswidget.cpp
	plugins/Classes/src/classeswidget.ui
	plugins/Classes/src/drawing/classitem.cpp
	plugins/Classes/src/drawing/drawingganttwidget.cpp
	plugins/Classes/src/drawing/drawingganttwidget.ui
	plugins/Classes/src/drawing/ganttitem.cpp
	plugins/Classes/src/drawing/ganttruler.cpp
	plugins/Classes/src/drawing/ganttscene.cpp
	plugins/Classes/src/drawing/ganttview.cpp
	plugins/Classes/src/drawing/iganttitem.cpp
	plugins/Classes/src/drawing/startslotheader.cpp
	plugins/Classes/src/drawing/startslotitem.cpp
	plugins/Classes/src/editcodeswidget.cpp
	plugins/Classes/src/stagecodestablemodel.cpp
	plugins/Classes/src/editcodeswidget.ui
	plugins/Classes/src/editcoursecodeswidget.cpp
	plugins/Classes/src/editcoursecodeswidget.ui
	plugins/Classes/src/editcourseswidget.cpp
	plugins/Classes/src/editcourseswidget.ui
	plugins/Classes/src/importcoursedef.cpp
	plugins/Classes/src/courseitemdelegate.h plugins/Classes/src/courseitemdelegate.cpp

	plugins/Competitors/src/competitordocument.cpp
	plugins/Competitors/src/competitorwidget.cpp
	plugins/Competitors/src/competitorwidget.ui

	plugins/Core/src/coreplugin.cpp
	plugins/Core/src/reportssettings.cpp
	plugins/Core/src/settings.cpp
	plugins/Core/src/widgets/reportssettingspage.cpp
	plugins/Core/src/widgets/reportstablemodel.cpp
	plugins/Core/src/widgets/reportstablemodel.h
	plugins/Core/src/widgets/reportssettingspage.ui
	plugins/Core/src/widgets/appstatusbar.cpp
	plugins/Core/src/widgets/settingspage.cpp
	plugins/Core/src/widgets/settingsdialog.cpp
	plugins/Core/src/widgets/settingsdialog.ui
	plugins/Core/src/widgets/shortcutsdialog.cpp

	plugins/Event/src/stageconfig.cpp plugins/Event/src/stageconfig.h
	plugins/Event/src/connectdbdialogwidget.cpp
	plugins/Event/src/connectdbdialogwidget.ui
	plugins/Event/src/connectionsettings.cpp
	plugins/Event/src/dbschema.cpp
	plugins/Event/src/appdbconfig.cpp plugins/Event/src/appdbconfig.h
	plugins/Event/src/eventconfig.cpp plugins/Event/src/eventconfig.h
	plugins/Event/src/eventdialogwidget.cpp
	plugins/Event/src/eventdialogwidget.ui
	plugins/Event/src/eventplugin.cpp
	plugins/Event/src/openeventdialog.cpp
	plugins/Event/src/openeventdialog.ui
	plugins/Event/src/findregistrationedit.cpp
	plugins/Event/src/lentcardssettingspage.cpp
	plugins/Event/src/lentcardssettingspage.ui
	plugins/Event/src/registrationswidget.cpp
	plugins/Event/src/registrationswidget.ui
	plugins/Event/src/services/emmaclient.cpp
	plugins/Event/src/services/emmaclientwidget.cpp
	plugins/Event/src/services/emmaclientwidget.ui
	plugins/Event/src/services/oresultsclient.cpp
	plugins/Event/src/services/oresultsclientwidget.cpp
	plugins/Event/src/services/oresultsclientwidget.ui
	plugins/Event/src/services/oresultsconfig.cpp plugins/Event/src/services/oresultsconfig.h

	plugins/Event/src/services/ofeed/ofeedclient.cpp
	plugins/Event/src/services/ofeed/ofeedconfig.cpp plugins/Event/src/services/ofeed/ofeedconfig.h
	plugins/Event/src/services/ofeed/ofeedclientwidget.cpp
	plugins/Event/src/services/ofeed/ofeedclientwidget.ui
	plugins/Event/src/services/ofeed/ofeedwelcomedialog.h
	plugins/Event/src/services/ofeed/ofeedwelcomedialog.cpp
	plugins/Event/src/services/ofeed/ofeedwelcomedialog.ui
	plugins/Event/src/services/ofeed/toggleswitch.h
	plugins/Event/src/services/ofeed/toggleswitch.cpp
	plugins/Event/src/services/ofeed/circulartimerwidget.h
	plugins/Event/src/services/ofeed/circulartimerwidget.cpp
	plugins/Event/src/services/service.cpp
	plugins/Event/src/services/serviceswidget.cpp
	plugins/Event/src/services/servicewidget.cpp
	plugins/Event/src/services/servicewidget.ui

	plugins/Event/src/services/qx/qxnode.cpp
	plugins/Event/src/services/qx/sqlapinode.cpp
	plugins/Event/src/services/qx/sqlapi.cpp plugins/Event/src/services/qx/sqlapi.h
	plugins/Event/src/services/qx/nodes.cpp
	plugins/Event/src/services/qx/qxeventservice.cpp plugins/Event/src/services/qx/qxeventservice.h
	plugins/Event/src/services/qx/qxeventservicewidget.cpp plugins/Event/src/services/qx/qxeventservicewidget.h plugins/Event/src/services/qx/qxeventservicewidget.ui
	plugins/Event/src/services/qx/qxlateentrieswidget.h plugins/Event/src/services/qx/qxlateentrieswidget.cpp plugins/Event/src/services/qx/qxlateentrieswidget.ui
	plugins/Event/src/services/qx/lateentrydialog.h plugins/Event/src/services/qx/lateentrydialog.cpp plugins/Event/src/services/qx/lateentrydialog.ui
	plugins/Event/src/services/qx/qxchangesfeed.h plugins/Event/src/services/qx/qxchangesfeed.cpp
	plugins/Event/src/services/qx/runchange.h plugins/Event/src/services/qx/runchange.cpp
	plugins/Event/src/services/punchingtest/punchingtestconfig.h plugins/Event/src/services/punchingtest/punchingtestconfig.cpp
	plugins/Event/src/services/punchingtest/punchingtestservice.h plugins/Event/src/services/punchingtest/punchingtestservice.cpp
	plugins/Event/src/services/punchingtest/punchingtestservicewidget.h plugins/Event/src/services/punchingtest/punchingtestservicewidget.cpp
	plugins/Event/src/services/punchingtest/punchingtestservicewidget.ui
	plugins/Event/src/services/radiosender/radiosenderconfig.cpp plugins/Event/src/services/radiosender/radiosenderconfig.h
	plugins/Event/src/services/radiosender/radiosenderservice.cpp plugins/Event/src/services/radiosender/radiosenderservice.h
	plugins/Event/src/services/radiosender/radiosenderservicewidget.cpp plugins/Event/src/services/radiosender/radiosenderservicewidget.h plugins/Event/src/services/radiosender/radiosenderservicewidget.ui

	plugins/Oris/src/chooseoriseventdialog.cpp
	plugins/Oris/src/chooseoriseventdialog.ui
	plugins/Oris/src/orisimporter.cpp
	plugins/Oris/src/orisplugin.cpp
	plugins/Oris/src/txtimporter.cpp
	plugins/Oris/src/xmlimporter.cpp

	plugins/Receipts/src/receiptsconfig.cpp plugins/Receipts/src/receiptsconfig.h
	plugins/Receipts/src/receiptsplugin.cpp
	plugins/Receipts/src/receiptsprinter.cpp
	plugins/Receipts/src/receiptsprinteroptions.cpp
	plugins/Receipts/src/receiptsprinteroptionsdialog.cpp
	plugins/Receipts/src/receiptsprinteroptionsdialog.ui
	plugins/Receipts/src/receiptssettings.cpp
	plugins/Receipts/src/receiptssettingspage.cpp
	plugins/Receipts/src/receiptssettingspage.ui

	plugins/Receipts/src/thirdparty/qrcodegen.cpp

	plugins/Relays/src/addlegdialogwidget.cpp
	plugins/Relays/src/addlegdialogwidget.ui
	plugins/Relays/src/printrelayawardsoptionsdialogwidget.h
	plugins/Relays/src/printrelayawardsoptionsdialogwidget.cpp
	plugins/Relays/src/printrelayawardsoptionsdialogwidget.ui
	plugins/Relays/src/relaydocument.cpp
	plugins/Relays/src/relaysplugin.cpp
	plugins/Relays/src/relayswidget.cpp
	plugins/Relays/src/relayswidget.ui
	plugins/Relays/src/relaywidget.cpp
	plugins/Relays/src/relaywidget.ui
	plugins/Relays/src/relaystableitemdelegate.cpp

	plugins/Runs/src/cardflagsdialog.cpp
	plugins/Runs/src/cardflagsdialog.ui
	plugins/Runs/src/eventstatisticsoptions.cpp
	plugins/Runs/src/eventstatisticsoptions.ui
	plugins/Runs/src/eventstatisticswidget.cpp
	plugins/Runs/src/eventstatisticswidget.ui
	plugins/Runs/src/findrunneredit.cpp
	plugins/Runs/src/findrunnerwidget.cpp
	plugins/Runs/src/findrunnerwidget.ui
	plugins/Runs/src/ochecklistimportdialog.cpp

	plugins/Runs/src/printawardsoptionsdialogwidget.cpp
	plugins/Runs/src/printawardsoptionsdialogwidget.ui
	plugins/Runs/src/runflagsdialog.cpp
	plugins/Runs/src/runflagsdialog.ui
	plugins/Runs/src/runsplugin.cpp
	plugins/Runs/src/runstabledialogwidget.cpp
	plugins/Runs/src/runstabledialogwidget.ui
	plugins/Runs/src/runstableitemdelegate.cpp
	plugins/Runs/src/runstablemodel.cpp
	plugins/Runs/src/runssettingspage.cpp
	plugins/Runs/src/runssettingspage.ui
	plugins/Runs/src/runstablewidget.cpp
	plugins/Runs/src/runstablewidget.ui
	plugins/Runs/src/runswidget.cpp
	plugins/Runs/src/runswidget.ui
	plugins/Runs/src/services/resultsexporter.cpp
	plugins/Runs/src/services/resultsexporterwidget.cpp
	plugins/Runs/src/services/resultsexporterwidget.ui

	plugins/Speaker/src/codeclassresultswidget.cpp
	plugins/Speaker/src/codeclassresultswidget.ui
	plugins/Speaker/src/punchestableview.cpp
	plugins/Speaker/src/speakerplugin.cpp
	plugins/Speaker/src/speakerwidget.cpp
	plugins/Speaker/src/speakerwidget.ui

	plugins/FlyCheck/src/flycheckplugin.cpp
	plugins/FlyCheck/src/flychecks.cpp
	plugins/FlyCheck/src/flycheckwidget.cpp

	plugins/shared/shared.qrc
	plugins/Receipts/Receipts.qrc
	plugins/Event/Event.qrc
	plugins/Competitors/Competitors.qrc
	plugins/Speaker/Speaker.qrc
	plugins/FlyCheck/FlyCheck.qrc
	plugins/Classes/Classes.qrc
	plugins/Relays/Relays.qrc
	plugins/Runs/Runs.qrc
	plugins/CardReader/CardReader.qrc

	src/awarddesigner/awarddesign.h
	src/awarddesigner/awarddesign.cpp
	src/awarddesigner/awarddesignerscene.h
	src/awarddesigner/awarddesignerscene.cpp
	src/awarddesigner/awarddesignerdialog.h
	src/awarddesigner/awarddesignerdialog.cpp
	src/awarddesigner/awarddesignerdialog.ui
	src/awarddesigner/awardtypstrenderer.h
	src/awarddesigner/awardtypstrenderer.cpp
	src/awarddesigner/typstexecutable.h
	src/awarddesigner/typstexecutable.cpp
	src/awarddesigner/awardreportviewwidget.h
	src/awarddesigner/awardreportviewwidget.cpp

	src/appclioptions.cpp
	src/classnavigationbuttons.cpp
	src/application.cpp
	src/reportfunctions.cpp
	src/loggerwidget.cpp
	src/main.cpp
	src/mainwindow.cpp
	src/partwidget.cpp

	style/style.qrc
	images/images.qrc

	quickevent.rc

	plugins/Relays/reports/awards/relay_awards.typ

	plugins/Runs/reports/awards/results_stage_awards.typ
	plugins/Runs/reports/awards/results_stage_awards_ceskyorientak.typ
)

# Single source of truth for this project's translations: every quickevent-<locale>.ts
# file in this directory. CONFIGURE_DEPENDS re-runs the glob at build time, so adding
# a new language is just dropping in a .ts file - no CMake edit, no silently skipped
# language. OUTPUT_LOCATION emits the compiled .qm next to the quickevent executable
# (see QE_TRANSLATIONS_OUTPUT_DIR).
file(GLOB TS_FILES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/quickevent-*.ts")
set_source_files_properties(${TS_FILES} PROPERTIES OUTPUT_LOCATION "${QE_TRANSLATIONS_OUTPUT_DIR}")
qt6_add_translation(QM_FILES ${TS_FILES})
qt6_add_lupdate(quickevent TS_FILES ${TS_FILES})

target_sources(quickevent PRIVATE ${QM_FILES})

# Embed the default report templates. ReportFileCache extracts these resources to
# the user's writable report cache on its first use.
file(GLOB_RECURSE REPORT_RESOURCE_FILES CONFIGURE_DEPENDS
	"${CMAKE_CURRENT_SOURCE_DIR}/plugins/Runs/reports/*"
	"${CMAKE_CURRENT_SOURCE_DIR}/plugins/Relays/reports/*"
	"${CMAKE_CURRENT_SOURCE_DIR}/plugins/Receipts/reports/*"
	"${CMAKE_CURRENT_SOURCE_DIR}/plugins/shared/reports/*"
)
qt_add_resources(quickevent reports_resources
	PREFIX "/reports"
	BASE "${CMAKE_CURRENT_SOURCE_DIR}/plugins"
	FILES ${REPORT_RESOURCE_FILES}
)

# lupdate cannot read XML reports, strings translated in them ('text'|tr and trn:'text' expressions)
# are written to a generated source file, which is scanned by lupdate but never compiled.
# Translation context is the report file base name.
set(REPORT_TR_SOURCE "${CMAKE_CURRENT_BINARY_DIR}/report_translations.cpp")
set(REPORT_TR_CONTENT "// Generated from XML reports for lupdate, not compiled\nstatic const char *report_translations[] = {\n")
foreach(report_file IN LISTS REPORT_RESOURCE_FILES)
	if(NOT report_file MATCHES "\\.qrepi?$")
		continue()
	endif()
	set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${report_file}")
	get_filename_component(tr_context "${report_file}" NAME_WE)
	file(READ "${report_file}" report_xml)
	string(REGEX MATCHALL "'[^']*'\\|tr" tr_matches "${report_xml}")
	foreach(tr_match IN LISTS tr_matches)
		string(REGEX REPLACE "^'(.*)'\\|tr$" "\\1" tr_text "${tr_match}")
		string(APPEND REPORT_TR_CONTENT "\tQT_TRANSLATE_NOOP(\"${tr_context}\", \"${tr_text}\"),\n")
	endforeach()
	string(REGEX MATCHALL "trn:'[^']*'" tr_matches "${report_xml}")
	foreach(tr_match IN LISTS tr_matches)
		string(REGEX REPLACE "^trn:'(.*)'$" "\\1" tr_text "${tr_match}")
		string(APPEND REPORT_TR_CONTENT "\tQT_TRANSLATE_N_NOOP(\"${tr_context}\", \"${tr_text}\"),\n")
	endforeach()
endforeach()
string(APPEND REPORT_TR_CONTENT "};\n")
file(CONFIGURE OUTPUT "${REPORT_TR_SOURCE}" CONTENT "${REPORT_TR_CONTENT}" @ONLY)
set_source_files_properties("${REPORT_TR_SOURCE}" PROPERTIES HEADER_FILE_ONLY ON)
target_sources(quickevent PRIVATE "${REPORT_TR_SOURCE}")

target_include_directories(quickevent PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_link_libraries(quickevent PUBLIC libquickeventcore libquickeventgui libqfgui libsiut libshviotqt)

# Password of the 'qe' user on a local qxeventd broker; injected by CI from a GitHub secret, never commit it
set(QX_QE_PASSWORD "" CACHE STRING "Password of the qe user for the local qxeventd broker")
if(QX_QE_PASSWORD)
	target_compile_definitions(quickevent PRIVATE QX_QE_PASSWORD="${QX_QE_PASSWORD}")
endif()

# Extract version from appversion.h
file(READ "${CMAKE_CURRENT_SOURCE_DIR}/src/appversion.h" APP_VERSION_H)
string(REGEX MATCH "#define APP_VERSION \"([0-9.]+)\"" _ ${APP_VERSION_H})
set(APP_VERSION ${CMAKE_MATCH_1})
message(STATUS "QuickEvent version: ${APP_VERSION}")

if(APPLE)
	target_link_libraries(quickevent PRIVATE iconv)

	# Create macOS icon from PNG
	set(ICON_SOURCE "${CMAKE_CURRENT_SOURCE_DIR}/images/quickevent64.png")
	set(ICON_OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/quickevent.icns")
	add_custom_command(
		OUTPUT ${ICON_OUTPUT}
		COMMAND mkdir -p quickevent.iconset
		COMMAND sips -z 16 16 ${ICON_SOURCE} --out quickevent.iconset/icon_16x16.png
		COMMAND sips -z 32 32 ${ICON_SOURCE} --out quickevent.iconset/icon_32x32.png
		COMMAND sips -z 128 128 ${ICON_SOURCE} --out quickevent.iconset/icon_128x128.png
		COMMAND sips -z 256 256 ${ICON_SOURCE} --out quickevent.iconset/icon_256x256.png
		COMMAND sips -z 512 512 ${ICON_SOURCE} --out quickevent.iconset/icon_512x512.png
		COMMAND iconutil -c icns quickevent.iconset -o ${ICON_OUTPUT}
		DEPENDS ${ICON_SOURCE}
		WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}
		COMMENT "Generating macOS icon"
	)
	add_custom_target(quickevent_icon ALL DEPENDS ${ICON_OUTPUT})
	add_dependencies(quickevent quickevent_icon)

	set_target_properties(quickevent PROPERTIES
		MACOSX_BUNDLE TRUE
		MACOSX_BUNDLE_BUNDLE_NAME "QuickEvent"
		MACOSX_BUNDLE_GUI_IDENTIFIER "cz.quickevent.QuickEvent"
		MACOSX_BUNDLE_INFO_STRING "Quick Event - Orienteering Software"
		MACOSX_BUNDLE_SHORT_VERSION_STRING "${APP_VERSION}"
		MACOSX_BUNDLE_BUNDLE_VERSION "${APP_VERSION}"
		MACOSX_BUNDLE_ICON_FILE "quickevent.icns"
	)
	install(TARGETS quickevent BUNDLE DESTINATION .)
	install(FILES ${ICON_OUTPUT} DESTINATION quickevent.app/Contents/Resources)
	install(FILES ${QM_FILES} DESTINATION quickevent.app/Contents/MacOS/translations)

	# Post-install: copy libraries, QML plugins, translations into bundle MacOS directory
	install(CODE "
		# Copy libraries to Frameworks
		file(GLOB LIBS \"${CMAKE_INSTALL_PREFIX}/lib/*.dylib\")
		file(COPY \${LIBS} DESTINATION \"${CMAKE_INSTALL_PREFIX}/quickevent.app/Contents/Frameworks\")

		# Copy QML and translations to MacOS (same structure as Linux)
		# file(COPY \"${CMAKE_INSTALL_PREFIX}/bin/qml\" DESTINATION \"${CMAKE_INSTALL_PREFIX}/quickevent.app/Contents/MacOS\")
		file(COPY \"${CMAKE_INSTALL_PREFIX}/bin/translations\" DESTINATION \"${CMAKE_INSTALL_PREFIX}/quickevent.app/Contents/MacOS\")
	")
else()
	install(TARGETS quickevent)
	install(FILES ${QM_FILES} DESTINATION ${CMAKE_INSTALL_BINDIR}/translations)
endif()
