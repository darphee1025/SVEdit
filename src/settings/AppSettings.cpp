#include "compat/StateDirectory.h"
#include "settings/AppSettings.h"

#include "editor/Language.h"

#include <QColor>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSet>
#include <QStandardPaths>

#include <algorithm>

namespace svedit {

namespace {

constexpr int kMinPointSize = 6;
constexpr int kMaxPointSize = 48;
constexpr qreal kMinLineSpacing = 0.8;
constexpr qreal kMaxLineSpacing = 3.0;
constexpr int kMinWidth = 1;
constexpr int kMaxWidth = 16;
constexpr int kMinUiPointSize = 6;
constexpr int kMaxUiPointSize = 32;
constexpr int kMinPanelPointSize = 6;
constexpr int kMaxPanelPointSize = 36;
constexpr int kMinSignalCycleTimeout = 0;
constexpr int kMaxSignalCycleTimeout = 60;

namespace {
TaskPriority priorityFromKey(const QString &key) {
	const QString lower = key.trimmed().toLower();
	if (lower == QLatin1String("high"))
		return TaskPriority::High;
	if (lower == QLatin1String("low"))
		return TaskPriority::Low;
	return TaskPriority::Medium;
}
} // namespace

QJsonObject toJson(const AppSettings &settings) {
	QJsonObject shortcuts;
	for (auto it = settings.shortcuts.constBegin(); it != settings.shortcuts.constEnd(); ++it)
		shortcuts.insert(it.key(), it.value());

	QJsonObject languageSuffixes;
	for (auto it = settings.languageSuffixes.constBegin(); it != settings.languageSuffixes.constEnd(); ++it)
		languageSuffixes.insert(it.key(), it.value());

	QJsonObject dumpCmdBranchMap;
	for (auto it = settings.dumpCmdBranchMap.constBegin();
		it != settings.dumpCmdBranchMap.constEnd(); ++it) {
		dumpCmdBranchMap.insert(it.key(), it.value());
	}

	QJsonArray p4Clients;
	for (const P4Client &client : settings.p4Clients) {
		QJsonObject item;
		item.insert(QStringLiteral("pathPrefix"), client.pathPrefix);
		item.insert(QStringLiteral("client"), client.client);
		item.insert(QStringLiteral("port"), client.port);
		item.insert(QStringLiteral("user"), client.user);
		p4Clients.append(item);
	}

	QJsonArray taskTags;
	for (const TaskTag &tag : settings.taskTags) {
		QJsonObject item;
		item.insert(QStringLiteral("tag"), tag.name);
		item.insert(QStringLiteral("priority"), taskPriorityKey(tag.priority));
		taskTags.append(item);
	}

	QJsonArray lintTools;
	for (const lint::ToolConfig &tool : settings.lintTools)
		lintTools.append(lint::toolToJson(tool));

	QJsonArray directoryBookmarks;
	for (const DirectoryBookmark &bookmark : settings.directoryBookmarks) {
		QJsonObject item;
		item.insert(QStringLiteral("name"), bookmark.name);
		item.insert(QStringLiteral("path"), bookmark.path);
		directoryBookmarks.append(item);
	}

	QJsonArray fileTreeHiddenColumns;
	for (const QString &column : settings.fileTreeHiddenColumns)
		fileTreeHiddenColumns.append(column);

	QJsonArray issueHiddenColumns;
	QJsonArray uvmMemberColumnWidths;
	for (int width : settings.uvmMemberColumnWidths)
		uvmMemberColumnWidths.append(width);
	QJsonArray uvmMemberHiddenColumns;
	for (const QString &column : settings.uvmMemberHiddenColumns)
		uvmMemberHiddenColumns.append(column);
	for (const QString &column : settings.issueHiddenColumns)
		issueHiddenColumns.append(column);

	QJsonArray recentProjects;
	for (const ProjectHistoryEntry &entry : settings.recentProjects) {
		QJsonObject item;
		item.insert(QStringLiteral("path"), entry.path);
		item.insert(QStringLiteral("kind"), entry.kind);
		item.insert(QStringLiteral("lastOpenedMs"), entry.lastOpenedMs);
		recentProjects.append(item);
	}

	QJsonArray recentFiles;
	for (const RecentFileEntry &entry : settings.recentFiles) {
		QJsonObject item;
		item.insert(QStringLiteral("path"), entry.path);
		item.insert(QStringLiteral("lastOpenedMs"), entry.lastOpenedMs);
		recentFiles.append(item);
	}

	QJsonArray projectFiles;
	for (const ProjectFilesState &state : settings.projectFiles) {
		QJsonObject item;
		item.insert(QStringLiteral("projectPath"), state.projectPath);
		item.insert(QStringLiteral("activeFile"), state.activeFile);
		item.insert(QStringLiteral("activeCaret"), state.activeCaret);
		item.insert(QStringLiteral("activeScrollLine"), state.activeScrollLine);
		item.insert(QStringLiteral("savedMs"), static_cast<double>(state.savedMs));
		item.insert(QStringLiteral("hierarchyFocusModule"), state.hierarchyFocusModule);
		item.insert(QStringLiteral("hierarchyFilesMode"), state.hierarchyFilesMode);
		item.insert(QStringLiteral("issueProjectScope"), state.issueProjectScope);
		item.insert(QStringLiteral("issueSource"), state.issueSource);
		item.insert(QStringLiteral("issueSeverity"), state.issueSeverity);
		item.insert(QStringLiteral("issueGroup"), state.issueGroup);
		item.insert(QStringLiteral("issueText"), state.issueText);
		QJsonArray files;
		for (const RecentFileEntry &entry : state.files) {
			QJsonObject file;
			file.insert(QStringLiteral("path"), entry.path);
			file.insert(QStringLiteral("lastOpenedMs"), entry.lastOpenedMs);
			files.append(file);
		}
		item.insert(QStringLiteral("files"), files);
		projectFiles.append(item);
	}

	QJsonObject root;
	root.insert(QStringLiteral("version"), 1);
	root.insert(QStringLiteral("fontFamily"), settings.fontFamily);
	QJsonObject fonts;
	for (auto it = settings.fonts.cbegin(); it != settings.fonts.cend(); ++it) {
		const auto &choice = it.value();
		if (!choice.empty())
			fonts.insert(it.key(), QJsonObject{{"latin", choice.latin}, {"chinese", choice.chinese}, {"size", choice.size}});
	}
	if (!fonts.isEmpty())
		root.insert("fonts", fonts);
	if (settings.useWorkbookFonts)
		root.insert("useWorkbookFonts", true);
	root.insert(QStringLiteral("workspaceRoot"), settings.workspaceRoot);
	QJsonObject driveOverrides;
	for (auto it = settings.doubleClickDriveOverrides.cbegin(); it != settings.doubleClickDriveOverrides.cend(); ++it)
		driveOverrides.insert(it.key(), it.value());
	root.insert(QStringLiteral("doubleClickDriveOverrides"), driveOverrides);
	root.insert(QStringLiteral("projectFile"), settings.projectFile);
	root.insert(QStringLiteral("fileTreeHistoryLimit"), settings.fileTreeHistoryLimit);
	root.insert(QStringLiteral("fileTreeIconMode"), settings.fileTreeIconMode);
	root.insert(QStringLiteral("directoryBookmarks"), directoryBookmarks);
	root.insert(QStringLiteral("fileTreeBookmarkStripPreferred"),
		settings.fileTreeBookmarkStripPreferred);
	root.insert(QStringLiteral("fileTreeBookmarkStripRows"), settings.fileTreeBookmarkStripRows);
	root.insert(QStringLiteral("fileTreeHiddenColumns"), fileTreeHiddenColumns);
	root.insert(QStringLiteral("issueHiddenColumns"), issueHiddenColumns);
	root.insert(QStringLiteral("uvmMemberColumnWidths"), uvmMemberColumnWidths);
	root.insert(QStringLiteral("uvmMemberHiddenColumns"), uvmMemberHiddenColumns);
	root.insert(QStringLiteral("outlineEmbeddedInHierarchy"), settings.outlineEmbeddedInHierarchy);
	root.insert(QStringLiteral("tracePopupLayout"), settings.tracePopupLayout);
	root.insert(QStringLiteral("diagramScheme"), settings.diagramScheme);
	root.insert(QStringLiteral("diagramTitleInside"), settings.diagramTitleInside);
	root.insert(QStringLiteral("diagramAdaptiveHeight"), settings.diagramAdaptiveHeight);
	root.insert(QStringLiteral("diagramRememberOptions"), settings.diagramRememberOptions);
	root.insert(QStringLiteral("diagramBlockFill"), settings.diagramBlockFill);
	root.insert(QStringLiteral("diagramBlockFillCustom"), settings.diagramBlockFillCustom);
	root.insert(QStringLiteral("diagramInputBusColor"), settings.diagramInputBusColor);
	root.insert(QStringLiteral("diagramInputLineColor"), settings.diagramInputLineColor);
	root.insert(QStringLiteral("diagramOutputBusColor"), settings.diagramOutputBusColor);
	root.insert(QStringLiteral("diagramOutputLineColor"), settings.diagramOutputLineColor);
	root.insert(QStringLiteral("diagramTitlePosition"), settings.diagramTitlePosition);
	root.insert(QStringLiteral("traceNumbering"), settings.traceNumbering);
	root.insert(QStringLiteral("traceTreeExpandAll"), settings.traceTreeExpandAll);
	root.insert(QStringLiteral("tracePopupWidth"), settings.tracePopupWidth);
	root.insert(QStringLiteral("recentProjects"), recentProjects);
	root.insert(QStringLiteral("recentFiles"), recentFiles);
	root.insert(QStringLiteral("projectFiles"), projectFiles);
	root.insert(QStringLiteral("searchWindowGeometry"), settings.searchWindowGeometry);
	QJsonArray searchHistory;
	for (const QString &entry : settings.searchHistory)
		searchHistory.append(entry);
	QJsonArray replaceHistory;
	for (const QString &entry : settings.replaceHistory)
		replaceHistory.append(entry);
	root.insert(QStringLiteral("searchHistory"), searchHistory);
	root.insert(QStringLiteral("replaceHistory"), replaceHistory);
	root.insert(QStringLiteral("theme"), settings.theme);
	root.insert(QStringLiteral("autoCheckUpdates"), settings.autoCheckUpdates);
	root.insert(QStringLiteral("candidateTheme"), settings.candidateTheme);
	root.insert(QStringLiteral("windowState"), settings.windowState);
	root.insert(QStringLiteral("layoutHasFlowBar"), settings.layoutHasFlowBar);
	root.insert(QStringLiteral("windowGeometry"), settings.windowGeometry);
	root.insert(QStringLiteral("pointSize"), settings.pointSize);
	root.insert(QStringLiteral("uiPointSize"), settings.uiPointSize);
	root.insert(QStringLiteral("panelPointSize"), settings.panelPointSize);
	root.insert(QStringLiteral("signalCycleTimeoutSeconds"), settings.signalCycleTimeoutSeconds);
	root.insert(QStringLiteral("notificationMaxCount"), settings.notificationMaxCount);
	root.insert(QStringLiteral("notificationMaxAgeDays"), settings.notificationMaxAgeDays);
	root.insert(QStringLiteral("lineSpacing"), settings.lineSpacing);
	root.insert(QStringLiteral("useTabs"), settings.useTabs);
	root.insert(QStringLiteral("tabConversion"), settings.tabConversion);
	root.insert(QStringLiteral("tabWidth"), settings.tabWidth);
	root.insert(QStringLiteral("indentWidth"), settings.indentWidth);
	root.insert(QStringLiteral("detachedCloseBehavior"), settings.detachedCloseBehavior);
	root.insert(QStringLiteral("showLineNumbers"), settings.showLineNumbers);
	root.insert(QStringLiteral("highlightCurrentLine"), settings.highlightCurrentLine);
	root.insert(QStringLiteral("showWhitespace"), settings.showWhitespace);
	root.insert(QStringLiteral("showIndentGuides"), settings.showIndentGuides);
	root.insert(QStringLiteral("minimapMode"), settings.minimapMode);
	root.insert(QStringLiteral("minimapTheme"), settings.minimapTheme);
	root.insert(QStringLiteral("builtinPinyin"), settings.builtinPinyin);
	root.insert(QStringLiteral("pinyinLearning"), settings.pinyinLearning);
	root.insert(QStringLiteral("pinyinFuzzy"), settings.pinyinFuzzy);
	root.insert(QStringLiteral("fileListConditionals"), settings.fileListConditionals);
	root.insert(QStringLiteral("conditionalCompilation"), settings.conditionalCompilation);
	root.insert(QStringLiteral("fastProjectAnalysis"), settings.fastProjectAnalysis);
	root.insert(QStringLiteral("reusePreprocessShadow"), settings.reusePreprocessShadow);
	root.insert(QStringLiteral("sharedAnalysisCache"), settings.sharedAnalysisCache);
	root.insert(QStringLiteral("dimInactiveBranches"), settings.dimInactiveBranches);
	root.insert(QStringLiteral("changeHistoryMargin"), settings.changeHistoryMargin);
	root.insert(QStringLiteral("languageSuffixes"), languageSuffixes);
	root.insert(QStringLiteral("dumpCmdBranchMap"), dumpCmdBranchMap);
	root.insert(QStringLiteral("dumpColumnBase"), settings.dumpColumnBase);
	root.insert(QStringLiteral("p4Clients"), p4Clients);
	root.insert(QStringLiteral("p4ShowBadges"), settings.p4ShowBadges);
	root.insert(QStringLiteral("externalGvim"), settings.externalGvim);
	root.insert(QStringLiteral("externalTerminal"), settings.externalTerminal);
	root.insert(QStringLiteral("terminalShell"), settings.terminalShell);
	root.insert(QStringLiteral("terminalOpenMode"), settings.terminalOpenMode);
	root.insert(QStringLiteral("terminalBackend"), settings.terminalBackend);
	root.insert(QStringLiteral("terminalTabsMode"), settings.terminalTabsMode);
	root.insert(QStringLiteral("projectRestoreFileLimit"), settings.projectRestoreFileLimit);
	root.insert(QStringLiteral("terminalFontFamily"), settings.terminalFontFamily);
	root.insert(QStringLiteral("terminalFontSize"), settings.terminalFontSize);
	root.insert(QStringLiteral("logAutoScroll"), settings.logAutoScroll);
	root.insert(QStringLiteral("logAppendSameSource"), settings.logAppendSameSource);
	root.insert(QStringLiteral("logHighlightColor"), settings.logHighlightColor);
	root.insert(QStringLiteral("p4Program"), settings.p4Program);
	root.insert(QStringLiteral("fallbackToTerminalVim"), settings.fallbackToTerminalVim);
	root.insert(QStringLiteral("taskTags"), taskTags);
	root.insert(QStringLiteral("lintTools"), lintTools);
	root.insert(QStringLiteral("lintSelectedTool"), settings.lintSelectedTool);
	root.insert(QStringLiteral("lintAutoDiscoveryDone"), settings.lintAutoDiscoveryDone);
	root.insert(QStringLiteral("hideBuiltinTemplatesOnDuplicate"),
		settings.hideBuiltinTemplatesOnDuplicate);
	root.insert(QStringLiteral("shortcuts"), shortcuts);
	return root;
}

AppSettings fromJson(const QJsonObject &root) {
	AppSettings settings;
	const auto fonts = root.value("fonts").toObject();
	for (auto it = fonts.begin(); it != fonts.end(); ++it) {
		const auto row = it.value().toObject();
		settings.fonts.insert(it.key(), FontChoice{row.value("latin").toString(),
			row.value("chinese").toString(), row.value("size").toInt()});
	}
	settings.useWorkbookFonts = root.value("useWorkbookFonts").toBool();
	if (root.contains(QStringLiteral("fontFamily")))
		settings.fontFamily = root.value(QStringLiteral("fontFamily")).toString();
	if (root.contains(QStringLiteral("workspaceRoot")))
		settings.workspaceRoot = root.value(QStringLiteral("workspaceRoot")).toString();
	const auto driveOverrides = root.value(QStringLiteral("doubleClickDriveOverrides")).toObject();
	for (auto it = driveOverrides.constBegin(); it != driveOverrides.constEnd(); ++it) {
		if (it.value().isBool())
			settings.doubleClickDriveOverrides.insert(it.key(), it.value().toBool());
	}
	if (root.contains(QStringLiteral("projectFile")))
		settings.projectFile = root.value(QStringLiteral("projectFile")).toString();
	if (root.contains(QStringLiteral("fileTreeHistoryLimit")))
		settings.fileTreeHistoryLimit = root.value(QStringLiteral("fileTreeHistoryLimit"))
			.toInt(settings.fileTreeHistoryLimit);
	if (root.contains(QStringLiteral("fileTreeIconMode")))
		settings.fileTreeIconMode = root.value(QStringLiteral("fileTreeIconMode"))
			.toBool(settings.fileTreeIconMode);
	if (root.contains(QStringLiteral("fileTreeBookmarkStripPreferred")))
		settings.fileTreeBookmarkStripPreferred =
			root.value(QStringLiteral("fileTreeBookmarkStripPreferred"))
				.toBool(settings.fileTreeBookmarkStripPreferred);
	if (root.contains(QStringLiteral("fileTreeBookmarkStripRows")))
		settings.fileTreeBookmarkStripRows = root.value(QStringLiteral("fileTreeBookmarkStripRows"))
			.toInt(settings.fileTreeBookmarkStripRows);
	if (root.contains(QStringLiteral("fileTreeHiddenColumns"))) {
		settings.fileTreeHiddenColumns.clear();
		for (const QJsonValue &value : root.value(QStringLiteral("fileTreeHiddenColumns")).toArray())
			settings.fileTreeHiddenColumns.append(value.toString());
	}
	if (root.contains(QStringLiteral("issueHiddenColumns"))) {
		settings.issueHiddenColumns.clear();
		for (const QJsonValue &value : root.value(QStringLiteral("issueHiddenColumns")).toArray())
			settings.issueHiddenColumns.append(value.toString());
	}
	if (root.contains(QStringLiteral("uvmMemberColumnWidths"))) {
		settings.uvmMemberColumnWidths.clear();
		for (const QJsonValue &value : root.value(QStringLiteral("uvmMemberColumnWidths")).toArray())
			settings.uvmMemberColumnWidths.append(value.toInt());
	}
	if (root.contains(QStringLiteral("uvmMemberHiddenColumns"))) {
		settings.uvmMemberHiddenColumns.clear();
		for (const QJsonValue &value : root.value(QStringLiteral("uvmMemberHiddenColumns")).toArray())
			settings.uvmMemberHiddenColumns.append(value.toString());
	}
	if (root.contains(QStringLiteral("directoryBookmarks"))) {
		settings.directoryBookmarks.clear();
		for (const QJsonValue &value : root.value(QStringLiteral("directoryBookmarks")).toArray()) {
			const QJsonObject item = value.toObject();
			DirectoryBookmark bookmark;
			bookmark.name = item.value(QStringLiteral("name")).toString();
			bookmark.path = item.value(QStringLiteral("path")).toString();
			if (!bookmark.path.isEmpty())
				settings.directoryBookmarks.append(bookmark);
		}
	}
	{
		const QJsonArray entries = root.value(QStringLiteral("recentProjects")).toArray();
		for (const QJsonValue &value : entries) {
			const QJsonObject item = value.toObject();
			ProjectHistoryEntry entry;
			entry.path = item.value(QStringLiteral("path")).toString();
			entry.kind = item.value(QStringLiteral("kind")).toString();
			entry.lastOpenedMs = static_cast<qint64>(
				item.value(QStringLiteral("lastOpenedMs")).toDouble());
			if (!entry.path.isEmpty())
				settings.recentProjects.append(entry);
		}
	}
	{
		const QJsonArray entries = root.value(QStringLiteral("recentFiles")).toArray();
		for (const QJsonValue &value : entries) {
			const QJsonObject item = value.toObject();
			RecentFileEntry entry;
			entry.path = item.value(QStringLiteral("path")).toString();
			entry.lastOpenedMs = static_cast<qint64>(
				item.value(QStringLiteral("lastOpenedMs")).toDouble());
			if (!entry.path.isEmpty())
				settings.recentFiles.append(entry);
		}
	}
	{
		const QJsonArray entries = root.value(QStringLiteral("projectFiles")).toArray();
		for (const QJsonValue &value : entries) {
			const QJsonObject item = value.toObject();
			ProjectFilesState state;
			state.projectPath = item.value(QStringLiteral("projectPath")).toString();
			state.activeFile = item.value(QStringLiteral("activeFile")).toString();
			state.activeCaret = item.value(QStringLiteral("activeCaret")).toInt();
			state.activeScrollLine = item.value(QStringLiteral("activeScrollLine")).toInt();
			state.savedMs = static_cast<qint64>(item.value(QStringLiteral("savedMs")).toDouble());
			state.hierarchyFocusModule = item.value(
				QStringLiteral("hierarchyFocusModule")).toString();
			state.hierarchyFilesMode = item.value(
				QStringLiteral("hierarchyFilesMode")).toBool();
			state.issueProjectScope = item.contains(QStringLiteral("issueProjectScope"))
				? item.value(QStringLiteral("issueProjectScope")).toBool() : true;
			state.issueSource = item.value(QStringLiteral("issueSource")).toString();
			state.issueSeverity = item.value(QStringLiteral("issueSeverity")).toInt();
			state.issueGroup = item.value(QStringLiteral("issueGroup")).toInt();
			state.issueText = item.value(QStringLiteral("issueText")).toString();
			const QJsonArray files = item.value(QStringLiteral("files")).toArray();
			for (const QJsonValue &fileValue : files) {
				const QJsonObject file = fileValue.toObject();
				RecentFileEntry entry;
				entry.path = file.value(QStringLiteral("path")).toString();
				entry.lastOpenedMs = static_cast<qint64>(
					file.value(QStringLiteral("lastOpenedMs")).toDouble());
				if (!entry.path.isEmpty())
					state.files.append(entry);
			}
			if (!state.projectPath.isEmpty())
				settings.projectFiles.append(state);
		}
	}
	if (root.contains(QStringLiteral("tracePopupLayout")))
		settings.tracePopupLayout = root.value(QStringLiteral("tracePopupLayout"))
			.toString(settings.tracePopupLayout);
	if (root.contains(QStringLiteral("diagramScheme"))) {
		settings.diagramScheme = root.value(QStringLiteral("diagramScheme"))
			.toString(settings.diagramScheme);
	} else {
		// 旧版 engine + fineness 迁移。
		const QString engine = root.value(QStringLiteral("diagramLayoutEngine"))
			.toString(QStringLiteral("elk"));
		const QString fineness = root.value(QStringLiteral("diagramFineness"))
			.toString(QStringLiteral("fast"));
		if (engine == QLatin1String("grid"))
			settings.diagramScheme = QStringLiteral("grid");
		else if (fineness == QLatin1String("refine"))
			settings.diagramScheme = QStringLiteral("refine");
		else
			settings.diagramScheme = QStringLiteral("fast");
	}
	if (root.contains(QStringLiteral("diagramTitleInside")))
		settings.diagramTitleInside = root.value(QStringLiteral("diagramTitleInside"))
			.toBool(settings.diagramTitleInside);
	if (root.contains(QStringLiteral("diagramAdaptiveHeight")))
		settings.diagramAdaptiveHeight = root.value(QStringLiteral("diagramAdaptiveHeight"))
			.toBool(settings.diagramAdaptiveHeight);
	if (root.contains(QStringLiteral("diagramRememberOptions")))
		settings.diagramRememberOptions = root.value(QStringLiteral("diagramRememberOptions"))
			.toBool(settings.diagramRememberOptions);
	if (root.contains(QStringLiteral("diagramBlockFill")))
		settings.diagramBlockFill = root.value(QStringLiteral("diagramBlockFill"))
			.toString(settings.diagramBlockFill);
	if (root.contains(QStringLiteral("diagramBlockFillCustom")))
		settings.diagramBlockFillCustom = root.value(QStringLiteral("diagramBlockFillCustom"))
			.toString(settings.diagramBlockFillCustom);
	if (root.contains(QStringLiteral("diagramInputBusColor")))
		settings.diagramInputBusColor = root.value(QStringLiteral("diagramInputBusColor"))
			.toString(settings.diagramInputBusColor);
	if (root.contains(QStringLiteral("diagramInputLineColor")))
		settings.diagramInputLineColor = root.value(QStringLiteral("diagramInputLineColor"))
			.toString(settings.diagramInputLineColor);
	if (root.contains(QStringLiteral("diagramOutputBusColor")))
		settings.diagramOutputBusColor = root.value(QStringLiteral("diagramOutputBusColor"))
			.toString(settings.diagramOutputBusColor);
	if (root.contains(QStringLiteral("diagramOutputLineColor")))
		settings.diagramOutputLineColor = root.value(QStringLiteral("diagramOutputLineColor"))
			.toString(settings.diagramOutputLineColor);
	if (root.contains(QStringLiteral("diagramTitlePosition")))
		settings.diagramTitlePosition = root.value(QStringLiteral("diagramTitlePosition"))
			.toString(settings.diagramTitlePosition);
	if (root.contains(QStringLiteral("traceNumbering")))
		settings.traceNumbering = root.value(QStringLiteral("traceNumbering"))
			.toString(settings.traceNumbering);
	if (root.contains(QStringLiteral("traceTreeExpandAll")))
		settings.traceTreeExpandAll = root.value(QStringLiteral("traceTreeExpandAll"))
			.toBool(settings.traceTreeExpandAll);
	if (root.contains(QStringLiteral("tracePopupWidth")))
		settings.tracePopupWidth = root.value(QStringLiteral("tracePopupWidth"))
			.toInt(settings.tracePopupWidth);
	if (root.contains(QStringLiteral("outlineEmbeddedInHierarchy")))
		settings.outlineEmbeddedInHierarchy = root.value(
			QStringLiteral("outlineEmbeddedInHierarchy")).toBool(
				settings.outlineEmbeddedInHierarchy);
	if (root.contains(QStringLiteral("searchWindowGeometry")))
		settings.searchWindowGeometry = root.value(QStringLiteral("searchWindowGeometry")).toString();
	auto stringArray = [](const QJsonArray &array) {
		QStringList out;
		for (const QJsonValue &value : array) {
			if (value.isString())
				out << value.toString();
		}
		return out;
	};
	if (root.contains(QStringLiteral("searchHistory")))
		settings.searchHistory = stringArray(root.value(QStringLiteral("searchHistory")).toArray());
	if (root.contains(QStringLiteral("replaceHistory")))
		settings.replaceHistory = stringArray(root.value(QStringLiteral("replaceHistory")).toArray());
	if (root.contains(QStringLiteral("theme")))
		settings.theme = root.value(QStringLiteral("theme")).toString();
	if (root.contains(QStringLiteral("candidateTheme")))
		settings.candidateTheme = root.value(QStringLiteral("candidateTheme")).toString();
	settings.autoCheckUpdates = root.value(QStringLiteral("autoCheckUpdates")).toBool();
	if (root.contains(QStringLiteral("windowState")))
		settings.windowState = root.value(QStringLiteral("windowState")).toString();
	settings.layoutHasFlowBar = root.value(QStringLiteral("layoutHasFlowBar")).toBool();
	if (root.contains(QStringLiteral("windowGeometry")))
		settings.windowGeometry = root.value(QStringLiteral("windowGeometry")).toString();
	if (root.contains(QStringLiteral("pointSize")))
		settings.pointSize = root.value(QStringLiteral("pointSize")).toInt(settings.pointSize);
	if (root.contains(QStringLiteral("uiPointSize")))
		settings.uiPointSize = root.value(QStringLiteral("uiPointSize")).toInt(settings.uiPointSize);
	if (root.contains(QStringLiteral("panelPointSize")))
		settings.panelPointSize = root.value(QStringLiteral("panelPointSize")).toInt(settings.panelPointSize);
	if (root.contains(QStringLiteral("signalCycleTimeoutSeconds")))
		settings.signalCycleTimeoutSeconds = root.value(QStringLiteral("signalCycleTimeoutSeconds"))
			.toInt(settings.signalCycleTimeoutSeconds);
	if (root.contains(QStringLiteral("notificationMaxCount")))
		settings.notificationMaxCount = root.value(QStringLiteral("notificationMaxCount"))
			.toInt(settings.notificationMaxCount);
	if (root.contains(QStringLiteral("notificationMaxAgeDays")))
		settings.notificationMaxAgeDays = root.value(QStringLiteral("notificationMaxAgeDays"))
			.toInt(settings.notificationMaxAgeDays);
	if (root.contains(QStringLiteral("lineSpacing")))
		settings.lineSpacing = root.value(QStringLiteral("lineSpacing")).toDouble(settings.lineSpacing);
	if (root.contains(QStringLiteral("useTabs")))
		settings.useTabs = root.value(QStringLiteral("useTabs")).toBool(settings.useTabs);
	if (root.contains(QStringLiteral("tabConversion")))
		settings.tabConversion = root.value(QStringLiteral("tabConversion")).toString(settings.tabConversion);
	if (root.contains(QStringLiteral("tabWidth")))
		settings.tabWidth = root.value(QStringLiteral("tabWidth")).toInt(settings.tabWidth);
	if (root.contains(QStringLiteral("indentWidth")))
		settings.indentWidth = root.value(QStringLiteral("indentWidth")).toInt(settings.indentWidth);
	if (root.contains(QStringLiteral("detachedCloseBehavior"))) {
		const QString value = root.value(QStringLiteral("detachedCloseBehavior")).toString();
		if (value == QLatin1String("ask") || value == QLatin1String("dock")
			|| value == QLatin1String("close"))
			settings.detachedCloseBehavior = value;
	}
	if (root.contains(QStringLiteral("showLineNumbers")))
		settings.showLineNumbers = root.value(QStringLiteral("showLineNumbers")).toBool(settings.showLineNumbers);
	if (root.contains(QStringLiteral("highlightCurrentLine")))
		settings.highlightCurrentLine = root.value(QStringLiteral("highlightCurrentLine")).toBool(settings.highlightCurrentLine);
	if (root.contains(QStringLiteral("showWhitespace")))
		settings.showWhitespace = root.value(QStringLiteral("showWhitespace")).toBool(settings.showWhitespace);
	if (root.contains(QStringLiteral("showIndentGuides")))
		settings.showIndentGuides = root.value(QStringLiteral("showIndentGuides")).toBool(settings.showIndentGuides);
	if (root.contains(QStringLiteral("minimapMode")))
		settings.minimapMode = root.value(QStringLiteral("minimapMode")).toString(settings.minimapMode);
	if (root.contains(QStringLiteral("minimapTheme")))
		settings.minimapTheme = root.value(QStringLiteral("minimapTheme")).toString(settings.minimapTheme);
	if (root.contains(QStringLiteral("builtinPinyin")))
		settings.builtinPinyin = root.value(QStringLiteral("builtinPinyin")).toBool(settings.builtinPinyin);
	if (root.contains(QStringLiteral("pinyinLearning")))
		settings.pinyinLearning = root.value(QStringLiteral("pinyinLearning")).toBool(settings.pinyinLearning);
	if (root.contains(QStringLiteral("pinyinFuzzy")))
		settings.pinyinFuzzy = root.value(QStringLiteral("pinyinFuzzy")).toBool(settings.pinyinFuzzy);
	if (root.contains(QStringLiteral("fileListConditionals")))
		settings.fileListConditionals = root.value(QStringLiteral("fileListConditionals"))
			.toBool(settings.fileListConditionals);
	if (root.contains(QStringLiteral("conditionalCompilation")))
		settings.conditionalCompilation = root.value(QStringLiteral("conditionalCompilation"))
			.toBool(settings.conditionalCompilation);
	if (root.contains(QStringLiteral("dimInactiveBranches")))
		settings.dimInactiveBranches = root.value(QStringLiteral("dimInactiveBranches"))
			.toBool(settings.dimInactiveBranches);
	if (root.contains(QStringLiteral("fastProjectAnalysis")))
		settings.fastProjectAnalysis = root.value(QStringLiteral("fastProjectAnalysis"))
			.toBool(settings.fastProjectAnalysis);
	if (root.contains(QStringLiteral("reusePreprocessShadow")))
		settings.reusePreprocessShadow = root.value(QStringLiteral("reusePreprocessShadow"))
			.toBool(settings.reusePreprocessShadow);
	if (root.contains(QStringLiteral("sharedAnalysisCache")))
		settings.sharedAnalysisCache = root.value(QStringLiteral("sharedAnalysisCache"))
			.toBool(settings.sharedAnalysisCache);
	if (root.contains(QStringLiteral("changeHistoryMargin")))
		settings.changeHistoryMargin = root.value(QStringLiteral("changeHistoryMargin"))
			.toBool(settings.changeHistoryMargin);

	const QJsonObject suffixes = root.value(QStringLiteral("languageSuffixes")).toObject();
	for (auto it = suffixes.constBegin(); it != suffixes.constEnd(); ++it)
		settings.languageSuffixes.insert(it.key(), it.value().toString());

	const QJsonObject dumpBranches = root.value(QStringLiteral("dumpCmdBranchMap")).toObject();
	for (auto it = dumpBranches.constBegin(); it != dumpBranches.constEnd(); ++it)
		settings.dumpCmdBranchMap.insert(it.key(), it.value().toString());
	settings.dumpColumnBase = root.value(QStringLiteral("dumpColumnBase")).toInt(1);

	const QJsonArray p4Clients = root.value(QStringLiteral("p4Clients")).toArray();
	for (const QJsonValue &value : p4Clients) {
		const QJsonObject item = value.toObject();
		P4Client client;
		client.pathPrefix = item.value(QStringLiteral("pathPrefix")).toString();
		client.client = item.value(QStringLiteral("client")).toString();
		client.port = item.value(QStringLiteral("port")).toString();
		client.user = item.value(QStringLiteral("user")).toString();
		if (!client.pathPrefix.isEmpty() || !client.client.isEmpty())
			settings.p4Clients.append(client);
	}
	if (root.contains(QStringLiteral("p4ShowBadges")))
		settings.p4ShowBadges = root.value(QStringLiteral("p4ShowBadges")).toBool(settings.p4ShowBadges);
	settings.externalGvim = root.value(QStringLiteral("externalGvim")).toString();
	settings.externalTerminal = root.value(QStringLiteral("externalTerminal")).toString();
	settings.terminalShell = root.value(QStringLiteral("terminalShell")).toString();
	settings.terminalOpenMode = root.value(QStringLiteral("terminalOpenMode")).toString();
	settings.terminalBackend = root.value(QStringLiteral("terminalBackend")).toString();
	settings.terminalTabsMode = root.value(QStringLiteral("terminalTabsMode")).toString();
	settings.projectRestoreFileLimit = root.value(QStringLiteral("projectRestoreFileLimit")).toInt(8);
	if (root.contains(QStringLiteral("terminalFontFamily")))
		settings.terminalFontFamily = root.value(QStringLiteral("terminalFontFamily")).toString();
	if (root.contains(QStringLiteral("terminalFontSize")))
		settings.terminalFontSize = root.value(QStringLiteral("terminalFontSize")).toInt();
	settings.logAutoScroll = root.value(QStringLiteral("logAutoScroll")).toBool(true);
	settings.logAppendSameSource = root.value(QStringLiteral("logAppendSameSource")).toBool(false);
	settings.logHighlightColor = root.value(QStringLiteral("logHighlightColor"))
		.toString(QStringLiteral("mint"));
	settings.p4Program = root.value(QStringLiteral("p4Program")).toString();
	if (root.contains(QStringLiteral("fallbackToTerminalVim")))
		settings.fallbackToTerminalVim = root.value(QStringLiteral("fallbackToTerminalVim"))
			.toBool(settings.fallbackToTerminalVim);

	if (root.contains(QStringLiteral("taskTags"))) {
		settings.taskTags.clear();
		for (const QJsonValue &value : root.value(QStringLiteral("taskTags")).toArray()) {
			const QJsonObject item = value.toObject();
			TaskTag tag;
			tag.name = item.value(QStringLiteral("tag")).toString().trimmed();
			tag.priority = priorityFromKey(item.value(QStringLiteral("priority")).toString());
			if (!tag.name.isEmpty())
				settings.taskTags.append(tag);
		}
	}

	if (root.contains(QStringLiteral("lintTools"))) {
		settings.lintTools.clear();
		for (const QJsonValue &value : root.value(QStringLiteral("lintTools")).toArray()) {
			const lint::ToolConfig tool = lint::toolFromJson(value.toObject());
			if (!tool.id.isEmpty())
				settings.lintTools.append(tool);
		}
	}
	if (root.contains(QStringLiteral("lintSelectedTool")))
		settings.lintSelectedTool = root.value(QStringLiteral("lintSelectedTool"))
			.toString(settings.lintSelectedTool);
	if (root.contains(QStringLiteral("lintAutoDiscoveryDone")))
		settings.lintAutoDiscoveryDone = root.value(QStringLiteral("lintAutoDiscoveryDone"))
			.toBool(settings.lintAutoDiscoveryDone);
	if (root.contains(QStringLiteral("hideBuiltinTemplatesOnDuplicate")))
		settings.hideBuiltinTemplatesOnDuplicate = root.value(
			QStringLiteral("hideBuiltinTemplatesOnDuplicate"))
			.toBool(settings.hideBuiltinTemplatesOnDuplicate);

	const QJsonObject shortcuts = root.value(QStringLiteral("shortcuts")).toObject();
	for (auto it = shortcuts.constBegin(); it != shortcuts.constEnd(); ++it)
		settings.shortcuts.insert(it.key(), it.value().toString());
	return settings;
}

} // namespace

QVector<TaskTag> defaultTaskTags() {
	return {
		{ QStringLiteral("FIXME"), TaskPriority::High },
		{ QStringLiteral("TODO"), TaskPriority::Medium },
		{ QStringLiteral("INFO"), TaskPriority::Low },
		{ QStringLiteral("MARK"), TaskPriority::Low },
	};
}

QString taskPriorityKey(TaskPriority priority) {
	switch (priority) {
	case TaskPriority::High:
		return QStringLiteral("high");
	case TaskPriority::Medium:
		return QStringLiteral("medium");
	case TaskPriority::Low:
		return QStringLiteral("low");
	}
	return QStringLiteral("medium");
}

QString taskPriorityTitle(TaskPriority priority) {
	switch (priority) {
	case TaskPriority::High:
		return QStringLiteral("高");
	case TaskPriority::Medium:
		return QStringLiteral("中");
	case TaskPriority::Low:
		return QStringLiteral("低");
	}
	return QStringLiteral("中");
}

bool AppSettings::operator==(const AppSettings &other) const {
	return fonts == other.fonts && useWorkbookFonts == other.useWorkbookFonts
		&& fontFamily == other.fontFamily && workspaceRoot == other.workspaceRoot
		&& doubleClickDriveOverrides == other.doubleClickDriveOverrides
		&& projectFile == other.projectFile
		&& fileTreeHistoryLimit == other.fileTreeHistoryLimit
		&& fileTreeIconMode == other.fileTreeIconMode
		&& directoryBookmarks == other.directoryBookmarks
		&& fileTreeBookmarkStripPreferred == other.fileTreeBookmarkStripPreferred
		&& fileTreeBookmarkStripRows == other.fileTreeBookmarkStripRows
		&& fileTreeHiddenColumns == other.fileTreeHiddenColumns
		&& issueHiddenColumns == other.issueHiddenColumns
		&& uvmMemberColumnWidths == other.uvmMemberColumnWidths
		&& uvmMemberHiddenColumns == other.uvmMemberHiddenColumns
		&& recentProjects == other.recentProjects
		&& recentFiles == other.recentFiles
		&& projectFiles == other.projectFiles
		&& searchWindowGeometry == other.searchWindowGeometry
		&& searchHistory == other.searchHistory && replaceHistory == other.replaceHistory
		&& windowState == other.windowState && windowGeometry == other.windowGeometry
		&& layoutHasFlowBar == other.layoutHasFlowBar
		&& autoCheckUpdates == other.autoCheckUpdates
		&& pointSize == other.pointSize
		&& theme == other.theme && candidateTheme == other.candidateTheme
		&& uiPointSize == other.uiPointSize
		&& panelPointSize == other.panelPointSize
		&& signalCycleTimeoutSeconds == other.signalCycleTimeoutSeconds
		&& notificationMaxCount == other.notificationMaxCount
		&& notificationMaxAgeDays == other.notificationMaxAgeDays
		&& qFuzzyCompare(lineSpacing, other.lineSpacing) && useTabs == other.useTabs
		&& tabConversion == other.tabConversion
		&& tabWidth == other.tabWidth && indentWidth == other.indentWidth
		&& detachedCloseBehavior == other.detachedCloseBehavior
		&& showLineNumbers == other.showLineNumbers
		&& highlightCurrentLine == other.highlightCurrentLine
		&& showWhitespace == other.showWhitespace
		&& showIndentGuides == other.showIndentGuides
		&& minimapMode == other.minimapMode
		&& builtinPinyin == other.builtinPinyin
		&& pinyinLearning == other.pinyinLearning
		&& pinyinFuzzy == other.pinyinFuzzy
		&& fileListConditionals == other.fileListConditionals
		&& conditionalCompilation == other.conditionalCompilation
		&& fastProjectAnalysis == other.fastProjectAnalysis
		&& reusePreprocessShadow == other.reusePreprocessShadow
		&& sharedAnalysisCache == other.sharedAnalysisCache
		&& dimInactiveBranches == other.dimInactiveBranches
		&& changeHistoryMargin == other.changeHistoryMargin
		&& outlineEmbeddedInHierarchy == other.outlineEmbeddedInHierarchy
		&& tracePopupLayout == other.tracePopupLayout
		&& diagramScheme == other.diagramScheme
		&& diagramTitleInside == other.diagramTitleInside
		&& diagramAdaptiveHeight == other.diagramAdaptiveHeight
		&& diagramRememberOptions == other.diagramRememberOptions
		&& diagramBlockFill == other.diagramBlockFill
		&& diagramBlockFillCustom == other.diagramBlockFillCustom
		&& diagramInputBusColor == other.diagramInputBusColor
		&& diagramInputLineColor == other.diagramInputLineColor
		&& diagramOutputBusColor == other.diagramOutputBusColor
		&& diagramOutputLineColor == other.diagramOutputLineColor
		&& diagramTitlePosition == other.diagramTitlePosition
		&& traceNumbering == other.traceNumbering
		&& traceTreeExpandAll == other.traceTreeExpandAll
		&& tracePopupWidth == other.tracePopupWidth
		&& languageSuffixes == other.languageSuffixes && p4Clients == other.p4Clients
		&& dumpCmdBranchMap == other.dumpCmdBranchMap
		&& dumpColumnBase == other.dumpColumnBase
		&& p4ShowBadges == other.p4ShowBadges
		&& externalGvim == other.externalGvim
		&& externalTerminal == other.externalTerminal
		&& terminalShell == other.terminalShell
		&& terminalOpenMode == other.terminalOpenMode
		&& terminalBackend == other.terminalBackend
		&& terminalTabsMode == other.terminalTabsMode
		&& projectRestoreFileLimit == other.projectRestoreFileLimit
		&& terminalFontFamily == other.terminalFontFamily
		&& terminalFontSize == other.terminalFontSize
		&& logAutoScroll == other.logAutoScroll
		&& logAppendSameSource == other.logAppendSameSource
		&& logHighlightColor == other.logHighlightColor
		&& p4Program == other.p4Program
		&& fallbackToTerminalVim == other.fallbackToTerminalVim
		&& taskTags == other.taskTags && shortcuts == other.shortcuts
		&& lintTools == other.lintTools
		&& lintSelectedTool == other.lintSelectedTool
		&& lintAutoDiscoveryDone == other.lintAutoDiscoveryDone
		&& hideBuiltinTemplatesOnDuplicate == other.hideBuiltinTemplatesOnDuplicate;
}

QString SettingsStore::defaultPath() {
	const QString stateDir = stateDirectoryOverride();
	if (!stateDir.isEmpty())
		return QDir(stateDir).filePath(QStringLiteral("settings.json"));
	const QString config = QStandardPaths::writableLocation(QStandardPaths::AppConfigLocation);
	const QString base = config.isEmpty() ? QDir::homePath() + QStringLiteral("/.config/svedit") : config;
	return QDir(base).filePath(QStringLiteral("settings.json"));
}

SettingsStore::SettingsStore(QString path)
	: m_path(path.isEmpty() ? defaultPath() : std::move(path)) {
}

AppSettings SettingsStore::sanitized(AppSettings settings) {
	settings.pointSize = std::clamp(settings.pointSize, kMinPointSize, kMaxPointSize);
	if (settings.uiPointSize != 0)
		settings.uiPointSize = std::clamp(settings.uiPointSize, kMinUiPointSize, kMaxUiPointSize);
	settings.panelPointSize = std::clamp(settings.panelPointSize, kMinPanelPointSize,
		kMaxPanelPointSize);
	settings.signalCycleTimeoutSeconds = std::clamp(settings.signalCycleTimeoutSeconds,
		kMinSignalCycleTimeout, kMaxSignalCycleTimeout);
	settings.notificationMaxCount = std::clamp(settings.notificationMaxCount, 1, 200);
	settings.notificationMaxAgeDays = std::clamp(settings.notificationMaxAgeDays, 1, 365);
	settings.lineSpacing = std::clamp(settings.lineSpacing, kMinLineSpacing, kMaxLineSpacing);
	settings.tabWidth = std::clamp(settings.tabWidth, kMinWidth, kMaxWidth);
	settings.indentWidth = std::clamp(settings.indentWidth, kMinWidth, kMaxWidth);
	if (settings.tabConversion != QLatin1String("none")
		&& settings.tabConversion != QLatin1String("save")
		&& settings.tabConversion != QLatin1String("realtime")) {
		settings.tabConversion = QStringLiteral("none");
	}
	// 字体家族只保留非空值；是否存在由应用侧按 QFontDatabase 再校验一次
	settings.fontFamily = settings.fontFamily.trimmed();
	for (auto it = settings.fonts.begin(); it != settings.fonts.end();) {
		auto &choice = it.value();
		choice.latin = choice.latin.trimmed();
		choice.chinese = choice.chinese.trimmed();
		if (choice.size)
			choice.size = std::clamp(choice.size, 6, 48);
		if (choice.empty())
			it = settings.fonts.erase(it);
		else
			++it;
	}
	settings.workspaceRoot = settings.workspaceRoot.trimmed();
	settings.projectFile = settings.projectFile.trimmed();
	settings.fileTreeHistoryLimit = std::clamp(settings.fileTreeHistoryLimit, 1, 500);
	settings.fileTreeBookmarkStripRows = std::clamp(settings.fileTreeBookmarkStripRows, 1, 5);
	{
		// 书签：按 path 去重（保留先出现的那条命名），空路径丢弃，最多 24 条。
		QVector<DirectoryBookmark> unique;
		QStringList seen;
		for (const DirectoryBookmark &bookmark : settings.directoryBookmarks) {
			const QString path = bookmark.path.trimmed();
			if (path.isEmpty() || seen.contains(path))
				continue;
			seen.append(path);
			DirectoryBookmark cleaned;
			cleaned.name = bookmark.name.trimmed();
			cleaned.path = path;
			unique.append(cleaned);
			if (unique.size() >= 24)
				break;
		}
		settings.directoryBookmarks = unique;
	}
	{
		// 隐藏的列只认 size / modified：名称列不可隐藏，类型列本来就常隐。
		QStringList hidden;
		for (const QString &column : settings.fileTreeHiddenColumns) {
			if ((column == QLatin1String("size") || column == QLatin1String("modified"))
				&& !hidden.contains(column))
				hidden.append(column);
		}
		settings.fileTreeHiddenColumns = hidden;
	}
	{
		// 问题列不可隐藏；来源/位置两列按稳定 id 保存。
		QStringList hidden;
		for (const QString &column : settings.issueHiddenColumns) {
			if ((column == QLatin1String("source") || column == QLatin1String("location"))
				&& !hidden.contains(column))
				hidden.append(column);
		}
		settings.issueHiddenColumns = hidden;
	}
	if (settings.tracePopupLayout != QLatin1String("submenu"))
		settings.tracePopupLayout = QStringLiteral("tree");
	if (settings.diagramScheme != QLatin1String("simple")
		&& settings.diagramScheme != QLatin1String("refine")
		&& settings.diagramScheme != QLatin1String("grid"))
		settings.diagramScheme = QStringLiteral("fast");
	if (settings.diagramTitlePosition != QLatin1String("bottom"))
		settings.diagramTitlePosition = QStringLiteral("top");
	if (settings.diagramBlockFill != QLatin1String("elegant")
		&& settings.diagramBlockFill != QLatin1String("custom"))
		settings.diagramBlockFill = QStringLiteral("theme");
	{
		const auto cleanColor = [](QString value) {
			value = value.trimmed();
			return QColor(value).isValid() ? value.toLower() : QString();
		};
		settings.diagramBlockFillCustom = cleanColor(settings.diagramBlockFillCustom);
		if (settings.diagramBlockFillCustom.isEmpty())
			settings.diagramBlockFillCustom = QStringLiteral("#d9d6f6");
		settings.diagramInputBusColor = cleanColor(settings.diagramInputBusColor);
		settings.diagramInputLineColor = cleanColor(settings.diagramInputLineColor);
		settings.diagramOutputBusColor = cleanColor(settings.diagramOutputBusColor);
		settings.diagramOutputLineColor = cleanColor(settings.diagramOutputLineColor);
	}
	if (settings.traceNumbering != QLatin1String("hierarchical"))
		settings.traceNumbering = QStringLiteral("global");
	settings.recentProjects = project::sanitizeRecentProjects(settings.recentProjects, 50);
	settings.recentFiles = recent_files::sanitizeRecentFiles(settings.recentFiles,
		recent_files::kRecentFileLimit);
	{
		QVector<ProjectFilesState> projectFiles;
		QSet<QString> seenProjects;
		for (ProjectFilesState state : settings.projectFiles) {
			state.projectPath = project::canonicalHistoryPath(state.projectPath);
			if (state.projectPath.isEmpty() || seenProjects.contains(state.projectPath))
				continue;
			seenProjects.insert(state.projectPath);
			state.files = recent_files::sanitizeRecentFiles(state.files,
				recent_files::kProjectRecentFileLimit);
			state.activeCaret = std::max(0, state.activeCaret);
			state.activeScrollLine = std::max(0, state.activeScrollLine);
			projectFiles.append(state);
		}
		std::stable_sort(projectFiles.begin(), projectFiles.end(),
			[](const ProjectFilesState &a, const ProjectFilesState &b) {
				return a.savedMs > b.savedMs;
			});
		constexpr int kMaxProjectFilesStates = 20;
		if (projectFiles.size() > kMaxProjectFilesStates)
			projectFiles.resize(kMaxProjectFilesStates);
		settings.projectFiles = projectFiles;
	}
	settings.windowState = settings.windowState.trimmed();
	settings.windowGeometry = settings.windowGeometry.trimmed();
	settings.searchWindowGeometry = settings.searchWindowGeometry.trimmed();
	settings.externalGvim = settings.externalGvim.trimmed();
	settings.externalTerminal = settings.externalTerminal.trimmed();
	settings.terminalShell = settings.terminalShell.trimmed();
	settings.terminalFontFamily = settings.terminalFontFamily.trimmed();
	if (settings.terminalOpenMode != QLatin1String("embedded")
		&& settings.terminalOpenMode != QLatin1String("external"))
		settings.terminalOpenMode = QStringLiteral("embedded");
	if (settings.terminalBackend != QLatin1String("ghostty")
		&& settings.terminalBackend != QLatin1String("line"))
		settings.terminalBackend = QStringLiteral("ghostty");
	if (settings.terminalTabsMode != QLatin1String("capsules")
		&& settings.terminalTabsMode != QLatin1String("dropdown"))
		settings.terminalTabsMode = QStringLiteral("dropdown");
	settings.projectRestoreFileLimit = std::clamp(settings.projectRestoreFileLimit, 0,
		recent_files::kProjectRecentFileLimit);
	if (settings.terminalFontSize != 0
		&& (settings.terminalFontSize < 8 || settings.terminalFontSize > 32))
		settings.terminalFontSize = 13;
	if (settings.minimapMode != QLatin1String("ruler")
		&& settings.minimapMode != QLatin1String("map"))
		settings.minimapMode = QStringLiteral("off");
	static const QStringList kHighlightIds = {QStringLiteral("mint"), QStringLiteral("lime"),
		QStringLiteral("amber"), QStringLiteral("magenta"), QStringLiteral("violet")};
	if (!kHighlightIds.contains(settings.logHighlightColor))
		settings.logHighlightColor = QStringLiteral("mint");
	settings.p4Program = settings.p4Program.trimmed();
	// 搜索历史：去空、去重、最新在前，最多 20 条。
	auto sanitizeHistory = [](QStringList list) {
		static constexpr int kLimit = 20;
		QStringList out;
		for (QString entry : list) {
			entry = entry.trimmed();
			if (entry.isEmpty() || out.contains(entry))
				continue;
			out << entry;
			if (out.size() >= kLimit)
				break;
		}
		return out;
	};
	settings.searchHistory = sanitizeHistory(settings.searchHistory);
	settings.replaceHistory = sanitizeHistory(settings.replaceHistory);
	// 正常状态只有几十 KB；损坏/恶意配置不应让界面读取无限数据。
	if (settings.windowState.size() > 4 * 1024 * 1024)
		settings.windowState.clear();
	if (settings.windowGeometry.size() > 1024 * 1024)
		settings.windowGeometry.clear();
	if (settings.searchWindowGeometry.size() > 1024 * 1024)
		settings.searchWindowGeometry.clear();
	static const QSet<QString> allowedThemes{QStringLiteral("light"), QStringLiteral("system"),
		QStringLiteral("dark"), QStringLiteral("sepia"), QStringLiteral("green"),
		QStringLiteral("one-dark"), QStringLiteral("monokai"), QStringLiteral("solarized-light"),
		QStringLiteral("dracula"), QStringLiteral("navy")};
	if (!allowedThemes.contains(settings.theme))
		settings.theme = QStringLiteral("sepia");
	static const QSet<QString> allowedCandidateThemes{QStringLiteral("glass"),
		QStringLiteral("paper"), QStringLiteral("bean"), QStringLiteral("sand"),
		QStringLiteral("mist"), QStringLiteral("qingfeng")};
	if (!allowedCandidateThemes.contains(settings.candidateTheme))
		settings.candidateTheme = QStringLiteral("glass");

	QMap<QString, QString> sanitizedSuffixes;
	for (auto it = settings.languageSuffixes.constBegin(); it != settings.languageSuffixes.constEnd(); ++it) {
		const QString suffix = lang::normalizeSuffix(it.key());
		if (suffix.isEmpty())
			continue;
		const QString key = it.value().trimmed();
		if (lang::languageByKey(key).key != key)
			continue;
		sanitizedSuffixes.insert(suffix, key);
	}
	settings.languageSuffixes = sanitizedSuffixes;

	QMap<QString, QString> sanitizedDumpBranches;
	for (auto it = settings.dumpCmdBranchMap.constBegin();
		it != settings.dumpCmdBranchMap.constEnd(); ++it) {
		const QString key = it.key().trimmed();
		const QString branch = it.value().trimmed();
		const int separator = key.indexOf(QLatin1Char('|'));
		if (separator <= 0 || separator >= key.size() - 1 || branch.isEmpty())
			continue;
		if (sanitizedDumpBranches.size() >= 512)
			break;
		sanitizedDumpBranches.insert(key, branch);
	}
	settings.dumpCmdBranchMap = sanitizedDumpBranches;
	if (settings.dumpColumnBase != 0 && settings.dumpColumnBase != 1)
		settings.dumpColumnBase = 1;

	QVector<P4Client> clients;
	for (P4Client client : settings.p4Clients) {
		client.pathPrefix = client.pathPrefix.trimmed();
		client.client = client.client.trimmed();
		client.port = client.port.trimmed();
		client.user = client.user.trimmed();
		if (client.pathPrefix.isEmpty() && client.client.isEmpty())
			continue;
		clients.append(client);
	}
	settings.p4Clients = clients;

	QVector<TaskTag> taskTags;
	QSet<QString> seenTags;
	static const QRegularExpression validTag(QStringLiteral("^[A-Za-z0-9_]{1,32}$"));
	for (TaskTag tag : settings.taskTags) {
		tag.name = tag.name.trimmed();
		if (!validTag.match(tag.name).hasMatch())
			continue;
		const QString lower = tag.name.toLower();
		if (seenTags.contains(lower))
			continue;
		if (static_cast<int>(tag.priority) < 0 || static_cast<int>(tag.priority) > 2)
			tag.priority = TaskPriority::Medium;
		seenTags.insert(lower);
		taskTags.append(tag);
		if (taskTags.size() >= 32)
			break;
	}
	settings.taskTags = taskTags;
	return settings;
}

AppSettings SettingsStore::load(QString *error) const {
	if (error)
		error->clear();
	const QFileInfo info(m_path);
	if (!info.exists())
		return AppSettings();

	QFile file(m_path);
	if (!file.open(QIODevice::ReadOnly)) {
		if (error)
			*error = QStringLiteral("设置文件无法读取: %1").arg(file.errorString());
		return AppSettings();
	}
	QJsonParseError parseError{};
	const QJsonDocument document = QJsonDocument::fromJson(file.readAll(), &parseError);
	if (parseError.error != QJsonParseError::NoError || !document.isObject()) {
		if (error)
			*error = QStringLiteral("设置文件已损坏，已使用默认值: %1").arg(parseError.errorString());
		return AppSettings();
	}
	return sanitized(fromJson(document.object()));
}

bool SettingsStore::save(const AppSettings &settings, QString *error) const {
	if (error)
		error->clear();
	const QFileInfo info(m_path);
	QDir().mkpath(info.absolutePath());

	QSaveFile file(m_path);
	if (!file.open(QIODevice::WriteOnly)) {
		if (error)
			*error = QStringLiteral("设置无法写入: %1").arg(file.errorString());
		return false;
	}
	file.write(QJsonDocument(toJson(sanitized(settings))).toJson(QJsonDocument::Indented));
	if (!file.commit()) {
		if (error)
			*error = QStringLiteral("设置保存失败: %1").arg(file.errorString());
		return false;
	}
	return true;
}

} // namespace svedit
