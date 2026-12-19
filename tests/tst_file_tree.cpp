// 文件树面板验收：越界防护（含软链逃逸）、新建/重命名规则、外部变化、定位与激活。
// 这些规则直接决定"用户不会在编辑器里误改工作区外的文件"，属于 R01 的安全边界。
#include "tree/FileTreePanel.h"
#include "tree/BookmarkStrip.h"

#include <QApplication>
#include <QClipboard>
#include <QContextMenuEvent>
#include <QDockWidget>
#include <QMainWindow>
#include <QDir>
#include <QFile>
#include <QFileIconProvider>
#include <QFileSystemModel>
#include <QFileInfo>
#include <QHeaderView>
#include <QLayout>
#include <QItemSelectionModel>
#include <QLabel>
#include <QLineEdit>
#include <QListView>
#include <QMenu>
#include <QMessageBox>
#include <QMimeData>
#include <QSignalSpy>
#include <QTimer>
#include <QTemporaryDir>
#include <QToolButton>

#include <functional>
#include <QTreeView>
#include <QtTest>

using svedit::FileTreePanel;
using svedit::BookmarkStrip;
using svedit::DirectoryBookmark;

namespace {

void writeText(const QString &path, const QByteArray &content = "module a;\n") {
	QFile file(path);
	QVERIFY2(file.open(QIODevice::WriteOnly | QIODevice::Truncate), qPrintable(path));
	file.write(content);
}

/// 树里当前根下的同名目录项（模型换过之后索引会变，所以每次都按名字重新找）。
QModelIndex dirIndexByName(QTreeView *view, const QString &name) {
	const QModelIndex root = view->rootIndex();
	const int rows = view->model()->rowCount(root);
	for (int row = 0; row < rows; ++row) {
		const QModelIndex child = view->model()->index(row, 0, root);
		if (child.data(Qt::DisplayRole).toString() == name)
			return child;
	}
	return QModelIndex();
}

/// 展开后的子项索引；目录还没加载完时返回无效索引，供 QTRY_VERIFY 轮询。
QModelIndex childIndexByName(QTreeView *view, const QString &dirName, const QString &name) {
	const QModelIndex dir = dirIndexByName(view, dirName);
	if (!dir.isValid())
		return QModelIndex();
	const int rows = view->model()->rowCount(dir);
	for (int row = 0; row < rows; ++row) {
		const QModelIndex child = view->model()->index(row, 0, dir);
		if (child.data(Qt::DisplayRole).toString() == name)
			return child;
	}
	return QModelIndex();
}

QString makeP4Script(const QString &dirPath) {
	const QString path = QDir(dirPath).filePath(QStringLiteral("p4"));
	QFile file(path);
	if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate))
		return QString();
	file.write("#!/bin/sh\n"
		// 后台状态查询与 add 可并发，单独记录 add 参数，避免多进程逐行交错。
		"for arg in \"$@\"; do\n"
		"  if [ \"$arg\" = add ]; then printf '%s\\n' \"$@\" >> \"$P4_TEST_LOG\"; break; fi\n"
		"done\n"
		"exit 0\n");
	file.close();
	QFile::setPermissions(path, QFileDevice::ReadOwner | QFileDevice::WriteOwner
		| QFileDevice::ExeOwner | QFileDevice::ReadGroup | QFileDevice::ExeGroup);
	return path;
}

QStringList childNamesOf(QTreeView *view, const QString &dirName) {
	const QModelIndex dir = dirIndexByName(view, dirName);
	if (!dir.isValid() || !view->isExpanded(dir))
		return {};
	QStringList names;
	const int rows = view->model()->rowCount(dir);
	for (int row = 0; row < rows; ++row)
		names << view->model()->index(row, 0, dir).data(Qt::DisplayRole).toString();
	return names;
}

} // namespace

class TestFileTree : public QObject {
	Q_OBJECT

private slots:
	void rootMustBeDirectory() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		FileTreePanel panel;
		QCOMPARE(panel.setRootDirectory(dir.path()), true);
		QCOMPARE(panel.rootDirectory(), QFileInfo(dir.path()).canonicalFilePath());

		// 文件、不存在的路径都不能作为根
		const QString file = dir.filePath(QStringLiteral("a.sv"));
		writeText(file);
		QCOMPARE(panel.setRootDirectory(file), false);
		QCOMPARE(panel.rootDirectory(), QFileInfo(dir.path()).canonicalFilePath());
		QCOMPARE(panel.setRootDirectory(dir.filePath(QStringLiteral("nope"))), false);
	}

	void externalDirectoryModeShowsReturnAndRestoresWorkspace() {
		QTemporaryDir projectDir;
		QTemporaryDir externalDir;
		QVERIFY(projectDir.isValid());
		QVERIFY(externalDir.isValid());
		const QString project = QFileInfo(projectDir.path()).canonicalFilePath();
		const QString external = QFileInfo(externalDir.path()).canonicalFilePath();
		writeText(project + QStringLiteral("/a.sv"));
		writeText(external + QStringLiteral("/demo.tmpl"), "module ${name};\n");

		FileTreePanel panel;
		QVERIFY(panel.setRootDirectory(project));
		panel.resize(500, 400);
		panel.show();
		QToolButton *back = panel.findChild<QToolButton *>(
			QStringLiteral("fileTreeExternalBackButton"));
		QLabel *rootLabel = panel.findChild<QLabel *>(
			QStringLiteral("fileTreeRootLabel"));
		QVERIFY(back);
		QVERIFY(rootLabel);
		QVERIFY(back->isHidden());

		QString error;
		QVERIFY2(panel.switchToExternalDirectory(external, QStringLiteral("模板目录"), &error),
			qPrintable(error));
		QVERIFY(panel.externalMode());
		QCOMPARE(panel.rootDirectory(), external);
		QVERIFY2(rootLabel->text().contains(QStringLiteral("模板目录")),
			qPrintable(rootLabel->text()));
		QVERIFY(!back->isHidden());

		panel.switchToWorkspace();
		QVERIFY(!panel.externalMode());
		QCOMPARE(panel.rootDirectory(), project);
		QVERIFY(back->isHidden());
	}

	void multiSelectionOffersCompareOfTwoFiles() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString root = QFileInfo(dir.path()).canonicalFilePath();
		writeText(root + QStringLiteral("/a.sv"));
		writeText(root + QStringLiteral("/b.sv"));
		FileTreePanel panel;
		QVERIFY(panel.setRootDirectory(root));
		panel.resize(500, 400);
		panel.show();
		QTreeView *view = panel.findChild<QTreeView *>(QStringLiteral("fileTreeView"));
		QVERIFY(view);
		QVERIFY(QTest::qWaitForWindowExposed(&panel));
		QVERIFY(panel.selectPath(root + QStringLiteral("/a.sv")));
		QModelIndex indexB;
		for (int attempt = 0; attempt < 30 && !indexB.isValid(); ++attempt) {
			const QModelIndexList matches = view->model()->match(view->rootIndex(),
				Qt::DisplayRole, QStringLiteral("b.sv"), 1,
				Qt::MatchExactly | Qt::MatchRecursive);
			if (!matches.isEmpty())
				indexB = matches.first();
			else
				QTest::qWait(100);
		}
		QVERIFY(indexB.isValid());
		view->selectionModel()->select(indexB,
			QItemSelectionModel::Select | QItemSelectionModel::Rows);
		QCOMPARE(view->selectionModel()->selectedRows(0).size(), 2);

		QSignalSpy spy(&panel, &FileTreePanel::compareFilesRequested);
		bool sawAction = false;
		QTimer::singleShot(20, [&] {
			auto *menu = qobject_cast<QMenu *>(QApplication::activePopupWidget());
			if (!menu)
				return;
			QAction *target = nullptr;
			for (QAction *action : menu->actions()) {
				if (action->text() == QStringLiteral("对比选中的两个文件"))
					target = action;
			}
			if (!target || !target->isEnabled())
				return;
			sawAction = true;
			QTimer::singleShot(200, menu, &QMenu::close);
			QTest::mouseClick(menu, Qt::LeftButton, Qt::NoModifier,
				menu->actionGeometry(target).center());
		});
		const QPoint pos = view->visualRect(indexB).center();
		QContextMenuEvent event(QContextMenuEvent::Mouse, pos,
			view->viewport()->mapToGlobal(pos));
		QApplication::sendEvent(view->viewport(), &event);
		QVERIFY2(sawAction, "多选两个文件时右键应提供“对比选中的两个文件”");
		QCOMPARE(spy.size(), 1);
		const QStringList paths = spy.at(0).at(0).toStringList();
		QCOMPARE(paths.size(), 2);
		QVERIFY(paths.contains(QFileInfo(root + QStringLiteral("/a.sv")).canonicalFilePath()));
		QVERIFY(paths.contains(QFileInfo(root + QStringLiteral("/b.sv")).canonicalFilePath()));
	}

	// 选中的两个文件夹交给文件夹对比时按树里的上下顺序：上面的在左侧，与点击先后无关。
	void multiSelectionOffersCompareOfTwoFoldersInTreeOrder() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString root = QFileInfo(dir.path()).canonicalFilePath();
		QVERIFY(QDir().mkdir(root + QStringLiteral("/alpha")));
		QVERIFY(QDir().mkdir(root + QStringLiteral("/beta")));
		FileTreePanel panel;
		QVERIFY(panel.setRootDirectory(root));
		panel.resize(500, 400);
		panel.show();
		QTreeView *view = panel.findChild<QTreeView *>(QStringLiteral("fileTreeView"));
		QVERIFY(view);
		QVERIFY(QTest::qWaitForWindowExposed(&panel));
		auto findDir = [&](const QString &name) {
			QModelIndex found;
			for (int attempt = 0; attempt < 30 && !found.isValid(); ++attempt) {
				const QModelIndexList matches = view->model()->match(view->rootIndex(),
					Qt::DisplayRole, name, 1, Qt::MatchExactly | Qt::MatchRecursive);
				if (!matches.isEmpty())
					found = matches.first();
				else
					QTest::qWait(100);
			}
			return found;
		};
		const QModelIndex alpha = findDir(QStringLiteral("alpha"));
		const QModelIndex beta = findDir(QStringLiteral("beta"));
		QVERIFY(alpha.isValid() && beta.isValid());
		// 先选下面的 beta，再补选上面的 alpha：交给文件夹对比时仍应 alpha 在左。
		view->selectionModel()->select(beta,
			QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
		view->selectionModel()->select(alpha,
			QItemSelectionModel::Select | QItemSelectionModel::Rows);
		QCOMPARE(view->selectionModel()->selectedRows(0).size(), 2);

		QSignalSpy spy(&panel, &FileTreePanel::compareFoldersRequested);
		bool sawAction = false;
		QTimer::singleShot(20, [&] {
			auto *menu = qobject_cast<QMenu *>(QApplication::activePopupWidget());
			if (!menu)
				return;
			QAction *target = nullptr;
			for (QAction *action : menu->actions()) {
				if (action->text() == QStringLiteral("对比选中的两个文件夹"))
					target = action;
			}
			if (!target || !target->isEnabled())
				return;
			sawAction = true;
			QTimer::singleShot(200, menu, &QMenu::close);
			QTest::mouseClick(menu, Qt::LeftButton, Qt::NoModifier,
				menu->actionGeometry(target).center());
		});
		const QPoint pos = view->visualRect(alpha).center();
		QContextMenuEvent event(QContextMenuEvent::Mouse, pos,
			view->viewport()->mapToGlobal(pos));
		QApplication::sendEvent(view->viewport(), &event);
		QVERIFY2(sawAction, "多选两个文件夹时右键应提供“对比选中的两个文件夹”");
		QCOMPARE(spy.size(), 1);
		const QStringList paths = spy.at(0).at(0).toStringList();
		QCOMPARE(paths.size(), 2);
		QCOMPARE(paths.at(0), QFileInfo(root + QStringLiteral("/alpha")).canonicalFilePath());
		QCOMPARE(paths.at(1), QFileInfo(root + QStringLiteral("/beta")).canonicalFilePath());
	}

	// 头行瘦身后的右键菜单口径：顶部固定「向上」、目录项给「打开目录」、
	// 视图切换与「加入书签」都在菜单里。
	//
	// 这里只断言菜单内容与可用性，不合成点击：这条菜单现在有 24 项，比屏幕还高时
	// Qt5 的 QMenu 会挂上上下滚动扩展件，按 actionGeometry 合成点击在 5.15 离屏下
	// 会随机段错误（实测），而点击派发本身由同套里
	// `directoryContextMenuAddsToProjectInclude` 等用例覆盖，
	// 「向上」的信号由 `upButtonRequestsParentDirectory` 覆盖（菜单项连的是同一个信号）。
	void contextMenuOffersUpOpenDirectoryAndBookmark() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString root = QFileInfo(dir.path()).canonicalFilePath();
		QVERIFY(QDir().mkdir(root + QStringLiteral("/sub")));
		FileTreePanel panel;
		QVERIFY(panel.setRootDirectory(root));
		panel.resize(500, 400);
		panel.show();
		QTreeView *view = panel.findChild<QTreeView *>();
		QVERIFY(view);
		QTRY_VERIFY_WITH_TIMEOUT(panel.selectPath(root + QStringLiteral("/sub")), 3000);
		const QModelIndex index = view->currentIndex();
		QVERIFY(index.isValid());

		// 头行瘦身：没有「打开」按钮，「图标」切换与根路径标签都不占头行
		QVERIFY(panel.findChild<QToolButton *>(QStringLiteral("openFolderButton")) == nullptr);
		QToolButton *iconButton = panel.findChild<QToolButton *>(
			QStringLiteral("fileTreeIconModeButton"));
		QVERIFY(iconButton && iconButton->isHidden());
		QLabel *rootLabel = panel.findChild<QLabel *>(QStringLiteral("fileTreeRootLabel"));
		QVERIFY(rootLabel && rootLabel->isHidden());
		// 新增的两颗按钮在位：书签菜单与面板菜单
		QToolButton *bookmarkButton = panel.findChild<QToolButton *>(
			QStringLiteral("fileTreeBookmarkMenuButton"));
		QVERIFY(bookmarkButton);
		QCOMPARE(bookmarkButton->text(), QStringLiteral("书签 ▾"));
		QVERIFY(panel.findChild<QToolButton *>(QStringLiteral("panelMenuButton")));

		bool upIsFirst = false;
		bool openDirEnabled = false;
		bool offersViewToggle = false;
		bool offersBookmark = false;
		QTimer::singleShot(20, [&] {
			auto *menu = qobject_cast<QMenu *>(QApplication::activePopupWidget());
			if (!menu)
				return;
			const QAction *first = menu->actions().isEmpty() ? nullptr : menu->actions().first();
			upIsFirst = first && first->text() == QStringLiteral("向上（到上一级目录）")
				&& first->isEnabled();
			for (QAction *action : menu->actions()) {
				const QString text = action->text();
				if (text == QStringLiteral("打开目录"))
					openDirEnabled = action->isEnabled();
				else if (text == QStringLiteral("切换为图标视图"))
					offersViewToggle = true;
				else if (text == QStringLiteral("加入书签「sub」"))
					offersBookmark = action->isEnabled();
			}
			QTimer::singleShot(200, menu, &QMenu::close);
		});
		const QPoint pos = view->visualRect(index).center();
		QContextMenuEvent event(QContextMenuEvent::Mouse, pos,
			view->viewport()->mapToGlobal(pos));
		QApplication::sendEvent(view->viewport(), &event);
		QVERIFY2(upIsFirst, "右键菜单第一项应是可用的「向上（到上一级目录）」");
		QVERIFY2(openDirEnabled, "右键目录应提供可用的「打开目录」");
		QVERIFY2(offersViewToggle, "图标/列表切换应在右键菜单里（头行按钮已撤）");
		QVERIFY2(offersBookmark, "右键目录应提供「加入书签」");
	}

	// 表头右键：大小/修改时间可隐藏，名称列锁定；隐藏列省出的宽度归名称列。
	void headerContextMenuTogglesColumns() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString root = QFileInfo(dir.path()).canonicalFilePath();
		writeText(root + QStringLiteral("/a.sv"), "module a; endmodule\n");
		FileTreePanel panel;
		QVERIFY(panel.setRootDirectory(root));
		panel.resize(420, 400);
		panel.show();
		QTreeView *view = panel.findChild<QTreeView *>();
		QVERIFY(view);
		QTRY_VERIFY_WITH_TIMEOUT(panel.selectPath(root + QStringLiteral("/a.sv")), 3000);
		QHeaderView *header = view->header();
		const int nameBefore = header->sectionSize(0);

		QSignalSpy spy(&panel, &FileTreePanel::columnVisibilityChanged);
		bool nameLocked = false;
		bool sawSizeToggle = false;
		QTimer::singleShot(20, [&] {
			auto *menu = qobject_cast<QMenu *>(QApplication::activePopupWidget());
			if (!menu)
				return;
			QAction *size = nullptr;
			for (QAction *action : menu->actions()) {
				if (action->text() == QStringLiteral("名称"))
					nameLocked = action->isEnabled() == false;
				if (action->text() == QStringLiteral("大小"))
					size = action;
			}
			if (!size)
				return;
			sawSizeToggle = true;
			QTimer::singleShot(200, menu, &QMenu::close);
			QTest::mouseClick(menu, Qt::LeftButton, Qt::NoModifier,
				menu->actionGeometry(size).center());
		});
		const QPoint pos(header->sectionSize(0) / 2, header->height() / 2);
		QContextMenuEvent event(QContextMenuEvent::Mouse, pos, header->mapToGlobal(pos));
		QApplication::sendEvent(header, &event);
		QCoreApplication::processEvents();
		QVERIFY2(sawSizeToggle, "表头右键菜单缺少「大小」勾选项");
		QVERIFY2(nameLocked, "名称列必须锁定不可隐藏");
		QCOMPARE(spy.size(), 1);
		QCOMPARE(spy.at(0).at(0).toStringList(), QStringList{QStringLiteral("size")});
		QVERIFY(view->isColumnHidden(1));
		QVERIFY(!view->isColumnHidden(3));
		QVERIFY2(header->sectionSize(0) > nameBefore, "隐藏大小列后宽度应补给名称列");

		// 再点一次恢复；程序化设置也走同一套
		panel.setHiddenColumns({QStringLiteral("size"), QStringLiteral("modified")});
		QVERIFY(view->isColumnHidden(1));
		QVERIFY(view->isColumnHidden(3));
		panel.setHiddenColumns({});
		QVERIFY(!view->isColumnHidden(1));
		QVERIFY(!view->isColumnHidden(3));
	}

	// 书签：＋ 添加、去重、重名自动加限定、删除、排序、行数上限都按信号回写
	void bookmarkAddDedupeQualifierRemoveAndReorder() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString root = QFileInfo(dir.path()).canonicalFilePath();
		const QString chipA = root + QStringLiteral("/chipA");
		const QString blk2 = root + QStringLiteral("/blk2");
		QVERIFY(QDir().mkpath(chipA + QStringLiteral("/rtl")));
		QVERIFY(QDir().mkpath(blk2 + QStringLiteral("/rtl")));
		FileTreePanel panel;
		QVERIFY(panel.setRootDirectory(chipA + QStringLiteral("/rtl")));
		panel.resize(520, 400);
		panel.show();
		panel.setBookmarks({});

		QToolButton *addChip = panel.findChild<QToolButton *>(QStringLiteral("bookmarkAddChip"));
		QVERIFY(addChip);
		QSignalSpy changed(&panel, &FileTreePanel::bookmarksChanged);
		addChip->click();
		QCOMPARE(changed.size(), 1);
		QCOMPARE(panel.bookmarks().size(), 1);
		QCOMPARE(panel.bookmarks().at(0).name, QStringLiteral("rtl"));
		QCOMPARE(panel.bookmarks().at(0).path, chipA + QStringLiteral("/rtl"));

		// 同一目录再加：去重，只提示不新增
		addChip->click();
		QCOMPARE(panel.bookmarks().size(), 1);

		// 同名不同路径：默认名自动带父目录限定，两颗芯片不会长一样
		QVERIFY(panel.setRootDirectory(blk2 + QStringLiteral("/rtl")));
		addChip->click();
		QCOMPARE(panel.bookmarks().size(), 2);
		const QString secondName = panel.bookmarks().at(1).name;
		QVERIFY2(secondName != QStringLiteral("rtl"),
			qPrintable(QStringLiteral("重名应加限定，实际得到 %1").arg(secondName)));
		QVERIFY(secondName.contains(QStringLiteral("blk2")));
		QVERIFY(panel.bookmarkStripVisible());

		auto *strip = panel.findChild<BookmarkStrip *>(QStringLiteral("bookmarkStrip"));
		QVERIFY(strip);
		// 删除直接删：不弹确认、不做撤销
		Q_EMIT strip->removeRequested(chipA + QStringLiteral("/rtl"));
		QCOMPARE(panel.bookmarks().size(), 1);
		QCOMPARE(panel.bookmarks().at(0).path, blk2 + QStringLiteral("/rtl"));

		// 排序：把尾部那条挪到最前
		QVector<DirectoryBookmark> ordered = panel.bookmarks();
		ordered.append({QStringLiteral("仿真顶层"), chipA + QStringLiteral("/rtl")});
		panel.setBookmarks(ordered);
		Q_EMIT strip->reorderRequested(chipA + QStringLiteral("/rtl"), 0);
		QCOMPARE(panel.bookmarks().at(0).path, chipA + QStringLiteral("/rtl"));

		QSignalSpy rowsChanged(&panel, &FileTreePanel::bookmarkMaxRowsChanged);
		Q_EMIT strip->maxRowsRequested(3);
		QCOMPARE(rowsChanged.size(), 1);
		QCOMPARE(panel.bookmarkMaxRows(), 3);
		QCOMPARE(strip->maxRows(), 3);
	}

	// 空态与偏好：没书签强制隐藏，加回来恢复用户原来的选择
	void bookmarkStripEmptyStateKeepsPreference() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString root = QFileInfo(dir.path()).canonicalFilePath();
		QVERIFY(QDir().mkpath(root + QStringLiteral("/rtl")));
		FileTreePanel panel;
		QVERIFY(panel.setRootDirectory(root));
		panel.resize(520, 400);
		panel.show();
		panel.setBookmarkStripPreferred(true);
		panel.setBookmarks({});
		QVERIFY(!panel.bookmarkStripVisible());
		QVERIFY(panel.bookmarkStripPreferred());

		panel.setBookmarks({{QStringLiteral("rtl"), root + QStringLiteral("/rtl")}});
		QTRY_VERIFY_WITH_TIMEOUT(panel.bookmarkStripVisible(), 2000);

		// 关掉偏好 → 隐藏；偏好本身仍是“想显示”，加回书签就恢复
		QSignalSpy preferredSpy(&panel, &FileTreePanel::bookmarkStripPreferredChanged);
		panel.setBookmarkStripPreferred(false);
		QVERIFY(!panel.bookmarkStripVisible());
		panel.setBookmarks({});
		QVERIFY(!panel.bookmarkStripVisible());
		panel.setBookmarkStripPreferred(true);
		panel.setBookmarks({{QStringLiteral("rtl"), root + QStringLiteral("/rtl")}});
		QTRY_VERIFY_WITH_TIMEOUT(panel.bookmarkStripVisible(), 2000);
		// 程序化设置不回写信号，避免启动加载时立刻脏写设置
		QCOMPARE(preferredSpy.size(), 0);
	}

	// 目录不存在：灰显但保留，点它只提示不跳转
	void bookmarkInvalidPathStaysAndJumpNotifies() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString root = QFileInfo(dir.path()).canonicalFilePath();
		QVERIFY(QDir().mkpath(root + QStringLiteral("/rtl")));
		FileTreePanel panel;
		QVERIFY(panel.setRootDirectory(root));
		panel.resize(520, 400);
		panel.show();
		const QString missing = root + QStringLiteral("/gone");
		panel.setBookmarks({
			{QStringLiteral("没了"), missing},
			{QStringLiteral("rtl"), root + QStringLiteral("/rtl")},
		});
		auto *strip = panel.findChild<BookmarkStrip *>(QStringLiteral("bookmarkStrip"));
		QVERIFY(strip);
		const QList<QToolButton *> chips = strip->findChildren<QToolButton *>(
			QStringLiteral("bookmarkChip"));
		QCOMPARE(chips.size(), 2);
		bool disabledKept = false;
		for (QToolButton *chip : chips) {
			if (chip->text().contains(QStringLiteral("没了")))
				disabledKept = !chip->isEnabled();
		}
		QVERIFY2(disabledKept, "不存在的书签目录应灰显但保留");
		QCOMPARE(panel.bookmarks().size(), 2);

		QSignalSpy navigate(&panel, &FileTreePanel::openSelectedDirectoryRequested);
		Q_EMIT strip->bookmarkClicked(root + QStringLiteral("/rtl"));
		QCOMPARE(navigate.size(), 1);
		QCOMPARE(navigate.at(0).at(0).toString(), root + QStringLiteral("/rtl"));

		QSignalSpy noticeSpy(&panel, &FileTreePanel::notice);
		Q_EMIT strip->bookmarkClicked(missing);
		QCOMPARE(navigate.size(), 1);
		QCOMPARE(noticeSpy.size(), 1);
		QVERIFY(noticeSpy.at(0).at(0).toString().contains(QStringLiteral("不存在")));
	}

	// 外部浏览态点书签：留在外部目录，「返回项目」照常可用
	void bookmarkJumpInExternalModeKeepsReturnToProject() {
		QTemporaryDir projectDir;
		QTemporaryDir externalDir;
		QVERIFY(projectDir.isValid());
		QVERIFY(externalDir.isValid());
		const QString project = QFileInfo(projectDir.path()).canonicalFilePath();
		const QString external = QFileInfo(externalDir.path()).canonicalFilePath();
		FileTreePanel panel;
		QVERIFY(panel.setRootDirectory(project));
		panel.resize(520, 400);
		panel.show();
		// 先进入外部浏览态（例如「打开模板目录…」），再点书签
		QVERIFY(panel.switchToExternalDirectory(external, QStringLiteral("模板目录")));
		QVERIFY(panel.externalMode());
		panel.setBookmarks({{QStringLiteral("外部目录"), external}});
		auto *strip = panel.findChild<BookmarkStrip *>(QStringLiteral("bookmarkStrip"));
		QVERIFY(strip);
		QSignalSpy navigate(&panel, &FileTreePanel::openSelectedDirectoryRequested);
		Q_EMIT strip->bookmarkClicked(external);
		QCOMPARE(navigate.size(), 0);
		QVERIFY(panel.externalMode());
		QCOMPARE(panel.rootDirectory(), external);
		QToolButton *back = panel.findChild<QToolButton *>(
			QStringLiteral("fileTreeExternalBackButton"));
		QVERIFY(back && !back->isHidden());
	}

	// 单行不换行、靠滚轮左右滑并出现渐隐三角；多行才换行
	void bookmarkStripSingleRowScrollsAndMultiRowWraps() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString root = QFileInfo(dir.path()).canonicalFilePath();
		FileTreePanel panel;
		QVERIFY(panel.setRootDirectory(root));
		panel.resize(360, 400);
		panel.show();
		QVector<DirectoryBookmark> bookmarks;
		for (int i = 0; i < 6; ++i)
			bookmarks.append({QStringLiteral("目录名称%1").arg(i), root});
		panel.setBookmarks(bookmarks);
		auto *strip = panel.findChild<BookmarkStrip *>(QStringLiteral("bookmarkStrip"));
		QVERIFY(strip);
		QTRY_VERIFY_WITH_TIMEOUT(strip->isVisible(), 2000);

		panel.setBookmarkMaxRows(1);
		QCOMPARE(strip->usedRows(), 1);
		QCOMPARE(strip->hiddenCount(), 0);   // 单行不换行，靠滚动而不是溢出
		QToolButton *fadeRight = strip->findChild<QToolButton *>(
			QStringLiteral("bookmarkFadeRight"));
		QToolButton *fadeLeft = strip->findChild<QToolButton *>(
			QStringLiteral("bookmarkFadeLeft"));
		QVERIFY(fadeRight && fadeLeft);
		QTRY_VERIFY_WITH_TIMEOUT(fadeRight->isVisible(), 2000);
		QVERIFY(!fadeLeft->isVisible());

		QWheelEvent wheelEvent(QPointF(60, 10), QPointF(60, 10), QPoint(0, 0),
			QPoint(0, -240), Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
		QApplication::sendEvent(strip, &wheelEvent);
		QTRY_VERIFY_WITH_TIMEOUT(fadeLeft->isVisible(), 2000);

		panel.setBookmarkMaxRows(2);
		QCOMPARE(strip->maxRows(), 2);
		QVERIFY2(strip->usedRows() >= 2, "两行模式应占到第二行");
		int visibleChips = 0;
		const QList<QToolButton *> chips = strip->findChildren<QToolButton *>(
			QStringLiteral("bookmarkChip"));
		for (QToolButton *chip : chips) {
			if (chip->isVisible())
				++visibleChips;
		}
		QCOMPARE(visibleChips + strip->hiddenCount(), 6);
		if (strip->hiddenCount() > 0) {
			QToolButton *overflow = strip->findChild<QToolButton *>(
				QStringLiteral("bookmarkOverflowChip"));
			QVERIFY(overflow);
			QVERIFY(overflow->isVisible());
		}
	}

	// 去标题栏后的关键边界：停靠时没有标题栏，浮动时必须恢复（否则浮动窗口拖不动也关不掉）
	void panelDockTitleBarFollowsFloating() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		QMainWindow window;
		auto *dock = new QDockWidget(QStringLiteral("文件树"), &window);
		auto *panel = new FileTreePanel;
		QVERIFY(panel->setRootDirectory(QFileInfo(dir.path()).canonicalFilePath()));
		dock->setWidget(panel);
		window.addDockWidget(Qt::LeftDockWidgetArea, dock);
		window.resize(900, 600);
		window.show();
		QTRY_VERIFY_WITH_TIMEOUT(window.isVisible(), 2000);

		panel->setPanelDock(dock);
		QToolButton *menuButton = panel->findChild<QToolButton *>(
			QStringLiteral("panelMenuButton"));
		QVERIFY(menuButton);
		QTRY_VERIFY_WITH_TIMEOUT(menuButton->isVisible(), 2000);

		QWidget *titleBar = dock->titleBarWidget();
		QVERIFY2(titleBar && titleBar->height() == 0, "停靠时标题栏应被摘掉");
		dock->setFloating(true);
		QTRY_VERIFY_WITH_TIMEOUT(dock->isFloating(), 2000);
		QVERIFY2(dock->titleBarWidget() == nullptr,
			"浮动窗口必须带回标题栏，否则无法拖动和关闭");
		dock->setFloating(false);
		QTRY_VERIFY_WITH_TIMEOUT(!dock->isFloating(), 2000);
		QVERIFY2(dock->titleBarWidget() != nullptr, "重新停靠后应再次摘掉标题栏");

		// 没绑定 dock 的面板（例如大纲嵌入项目层次）不显示面板菜单
		panel->setPanelDock(nullptr);
		QTRY_VERIFY_WITH_TIMEOUT(!menuButton->isVisible(), 2000);
	}

	void directoryContextMenuAddsToProjectInclude() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString root = QFileInfo(dir.path()).canonicalFilePath();
		const QString includeDir = root + QStringLiteral("/include");
		QVERIFY(QDir().mkpath(includeDir));
		FileTreePanel panel;
		QVERIFY(panel.setRootDirectory(root));
		panel.setProjectAvailable(true);
		panel.resize(500, 400);
		panel.show();
		QTreeView *view = panel.findChild<QTreeView *>();
		QVERIFY(view != nullptr);
		QTRY_VERIFY_WITH_TIMEOUT(panel.selectPath(includeDir), 3000);
		view->scrollTo(view->currentIndex());
		QTest::qWait(20);
		const QRect rowRect = view->visualRect(view->currentIndex());
		QVERIFY(!rowRect.isEmpty());

		QSignalSpy spy(&panel, &FileTreePanel::addToProjectRequested);
		bool sawAction = false;
		bool actionEnabled = false;
		QTimer::singleShot(20, [&] {
			auto *menu = qobject_cast<QMenu *>(QApplication::activePopupWidget());
			if (!menu)
				return;
			QAction *target = nullptr;
			for (QAction *action : menu->actions()) {
				if (action->text() == QStringLiteral("添加到 svedit-project"))
					target = action;
			}
			if (!target)
				return;
			sawAction = true;
			actionEnabled = target->isEnabled();
			QTimer::singleShot(300, menu, &QMenu::close);
			QTest::mouseClick(menu, Qt::LeftButton, Qt::NoModifier,
				menu->actionGeometry(target).center());
		});
		const QPoint pos = rowRect.center();
		QContextMenuEvent event(QContextMenuEvent::Mouse, pos,
			view->viewport()->mapToGlobal(pos));
		QApplication::sendEvent(view->viewport(), &event);

		QVERIFY2(sawAction, "目录右键菜单缺少“添加到 svedit-project”");
		QVERIFY2(actionEnabled, "目录右键“添加到 svedit-project”应可用");
		QCOMPARE(spy.size(), 1);
		QCOMPARE(spy.at(0).at(0).toString(), QFileInfo(includeDir).canonicalFilePath());
	}

	void copiesFilesAndDirectoriesWithoutOverwriting() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString root = QFileInfo(dir.path()).canonicalFilePath();
		const QString sourceDir = root + QStringLiteral("/source dir");
		const QString destination = root + QStringLiteral("/destination");
		QVERIFY(QDir().mkpath(sourceDir + QStringLiteral("/nested")));
		QVERIFY(QDir().mkpath(destination));
		writeText(sourceDir + QStringLiteral("/a.sv"), "module a;\n");
		writeText(sourceDir + QStringLiteral("/nested/b.sv"), "module b;\n");
		const QString single = root + QStringLiteral("/single.sv");
		writeText(single, "module single;\n");

		FileTreePanel panel;
		QVERIFY(panel.setRootDirectory(root));
		QString error;
		QVERIFY2(panel.copyEntryTo(single, destination, &error), qPrintable(error));
		QVERIFY(QFileInfo::exists(destination + QStringLiteral("/single.sv")));
		QVERIFY2(panel.copyEntryTo(sourceDir, destination, &error), qPrintable(error));
		QVERIFY(QFileInfo::exists(destination + QStringLiteral("/source dir/a.sv")));
		QVERIFY(QFileInfo::exists(destination + QStringLiteral("/source dir/nested/b.sv")));

		QVERIFY2(!panel.copyEntryTo(single, destination, &error), "同名目标不得静默覆盖");
		QVERIFY2(error.contains(QStringLiteral("已存在")), qPrintable(error));
		QVERIFY2(!panel.copyEntryTo(sourceDir, sourceDir + QStringLiteral("/nested"), &error),
			"目录不得复制到自身子目录");
	}

	void pastesClipboardFilesAndDirectories() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString root = QFileInfo(dir.path()).canonicalFilePath();
		const QString sourceFile = root + QStringLiteral("/clip.sv");
		const QString sourceDir = root + QStringLiteral("/clip dir");
		const QString destination = root + QStringLiteral("/pasted");
		writeText(sourceFile, "module clip;\n");
		QVERIFY(QDir().mkpath(sourceDir));
		writeText(sourceDir + QStringLiteral("/inner.sv"), "module inner;\n");
		QVERIFY(QDir().mkpath(destination));

		auto *mime = new QMimeData;
		mime->setUrls({ QUrl::fromLocalFile(sourceFile), QUrl::fromLocalFile(sourceDir) });
		QApplication::clipboard()->setMimeData(mime);

		FileTreePanel panel;
		QVERIFY(panel.setRootDirectory(root));
		QString error;
		QVERIFY2(panel.pasteFromClipboard(destination, &error), qPrintable(error));
		QVERIFY(QFileInfo::exists(destination + QStringLiteral("/clip.sv")));
		QVERIFY(QFileInfo::exists(destination + QStringLiteral("/clip dir/inner.sv")));
		QVERIFY2(!panel.pasteFromClipboard(destination, &error), "重复粘贴不得覆盖");
		QVERIFY2(error.contains(QStringLiteral("已存在")), qPrintable(error));
	}

	void terminalContextMenuRequestsDirectory() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString root = QFileInfo(dir.path()).canonicalFilePath();
		const QString sub = root + QStringLiteral("/sub");
		QVERIFY(QDir().mkpath(sub));
		FileTreePanel panel;
		QVERIFY(panel.setRootDirectory(root));
		panel.resize(500, 400);
		panel.show();
		QTreeView *view = panel.findChild<QTreeView *>();
		QVERIFY(view != nullptr);
		QTRY_VERIFY_WITH_TIMEOUT(panel.selectPath(sub), 3000);
		view->scrollTo(view->currentIndex());
		QTest::qWait(20);
		const QRect rowRect = view->visualRect(view->currentIndex());
		QVERIFY(!rowRect.isEmpty());

		QSignalSpy spy(&panel, &FileTreePanel::terminalRequested);
		bool sawAction = false;
		QTimer::singleShot(20, [&] {
			auto *menu = qobject_cast<QMenu *>(QApplication::activePopupWidget());
			if (!menu)
				return;
			for (QAction *action : menu->actions()) {
				if (action->text() != QStringLiteral("在这里打开终端"))
					continue;
				sawAction = true;
				QTimer::singleShot(300, menu, &QMenu::close);
				QTest::mouseClick(menu, Qt::LeftButton, Qt::NoModifier,
					menu->actionGeometry(action).center());
			}
		});
		const QPoint pos = rowRect.center();
		QContextMenuEvent event(QContextMenuEvent::Mouse, pos,
			view->viewport()->mapToGlobal(pos));
		QApplication::sendEvent(view->viewport(), &event);

		QVERIFY2(sawAction, "目录右键菜单缺少“在这里打开终端”");
		QCOMPARE(spy.size(), 1);
		QCOMPARE(spy.at(0).at(0).toString(), QFileInfo(sub).canonicalFilePath());
	}

	void collapseButtonCollapsesExpandedTree() {
		QTemporaryDir root;
		QVERIFY(root.isValid());
		const QString r = QFileInfo(root.path()).canonicalFilePath();
		QVERIFY(QDir().mkdir(r + QStringLiteral("/rtl")));
		writeText(r + QStringLiteral("/rtl/a.sv"));

		FileTreePanel panel;
		QVERIFY(panel.setRootDirectory(r));
		panel.show();
		QVERIFY(QTest::qWaitForWindowExposed(&panel));
		QTreeView *view = panel.findChild<QTreeView *>(QStringLiteral("fileTreeView"));
		QVERIFY(view);
		QTRY_VERIFY_WITH_TIMEOUT(panel.selectPath(r + QStringLiteral("/rtl")), 3000);
		const QModelIndex rtl = view->currentIndex();
		QVERIFY(rtl.isValid());
		view->expand(rtl);
		QVERIFY(view->isExpanded(rtl));

		QToolButton *collapse =
			panel.findChild<QToolButton *>(QStringLiteral("fileTreeCollapseButton"));
		QVERIFY(collapse != nullptr);
		QCOMPARE(collapse->text(), QStringLiteral("折叠"));
		collapse->click();
		QVERIFY(!view->isExpanded(rtl));
	}

	// 筛选行右侧的「折叠 / 展开」：无筛选只展开两层，有筛选展开到命中链。
	// 目录是懒加载的，两层与命中链都靠 directoryLoaded 后的有界补走落地。
	void expandButtonShowsReasonableDepthAndMatches() {
		QTemporaryDir root;
		QVERIFY(root.isValid());
		const QString r = QFileInfo(root.path()).canonicalFilePath();
		QVERIFY(QDir().mkdir(r + QStringLiteral("/a")));
		QVERIFY(QDir().mkdir(r + QStringLiteral("/a/b")));
		writeText(r + QStringLiteral("/a/a1.sv"));
		writeText(r + QStringLiteral("/a/b/deep_target.sv"));
		writeText(r + QStringLiteral("/top.sv"));

		FileTreePanel panel;
		QVERIFY(panel.setRootDirectory(r));
		panel.show();
		QVERIFY(QTest::qWaitForWindowExposed(&panel));
		QTreeView *view = panel.findChild<QTreeView *>(QStringLiteral("fileTreeView"));
		QVERIFY(view);
		QToolButton *collapse =
			panel.findChild<QToolButton *>(QStringLiteral("fileTreeCollapseButton"));
		QToolButton *expand =
			panel.findChild<QToolButton *>(QStringLiteral("fileTreeExpandButton"));
		QVERIFY(collapse != nullptr && expand != nullptr);
		QCOMPARE(collapse->text(), QStringLiteral("折叠"));
		QCOMPARE(expand->text(), QStringLiteral("展开"));

		std::function<QModelIndex(const QModelIndex &, const QString &)> findRow =
			[&](const QModelIndex &parent, const QString &name) -> QModelIndex {
				const int rows = view->model()->rowCount(parent);
				for (int i = 0; i < rows; ++i) {
					const QModelIndex child = view->model()->index(i, 0, parent);
					if (child.data().toString() == name)
						return child;
					const QModelIndex found = findRow(child, name);
					if (found.isValid())
						return found;
				}
				return QModelIndex();
			};

		// 无筛选：展开两层——a 与 a/b 都展开，deep_target.sv 可见。
		expand->click();
		QTRY_VERIFY_WITH_TIMEOUT(findRow(view->rootIndex(), QStringLiteral("b")).isValid(), 3000);
		const QModelIndex a = findRow(view->rootIndex(), QStringLiteral("a"));
		QVERIFY(a.isValid());
		QVERIFY2(view->isExpanded(a), "展开应展开第一层目录");
		QTRY_VERIFY_WITH_TIMEOUT(view->isExpanded(
			findRow(view->rootIndex(), QStringLiteral("b"))), 3000);

		// 有筛选：deep_target 在两层目录之下，展开要沿命中链铺开。
		collapse->click();
		QLineEdit *filter = panel.findChild<QLineEdit *>(QStringLiteral("fileTreeFilter"));
		QVERIFY(filter != nullptr);
		filter->setText(QStringLiteral("deep_target"));
		QCoreApplication::processEvents();
		expand->click();
		QTRY_VERIFY_WITH_TIMEOUT(view->isExpanded(
			findRow(view->rootIndex(), QStringLiteral("a"))), 4000);
		QTRY_VERIFY_WITH_TIMEOUT(view->isExpanded(
			findRow(view->rootIndex(), QStringLiteral("b"))), 4000);
	}

	void p4FilterGroupsOpenedFilesByChangelist() {
		QTemporaryDir root;
		QVERIFY(root.isValid());
		const QString r = QFileInfo(root.path()).canonicalFilePath();
		QVERIFY(QDir().mkdir(r + QStringLiteral("/rtl")));
		writeText(r + QStringLiteral("/a.sv"));
		writeText(r + QStringLiteral("/b.sv"));
		writeText(r + QStringLiteral("/clean.sv"));
		writeText(r + QStringLiteral("/rtl/c.sv"));
		writeText(r + QStringLiteral("/rtl/d.sv"));

		FileTreePanel panel;
		QVERIFY(panel.setRootDirectory(r));
		panel.show();
		QVERIFY(QTest::qWaitForWindowExposed(&panel));
		QTreeView *view = panel.findChild<QTreeView *>(QStringLiteral("fileTreeView"));
		QVERIFY(view);
		QTRY_COMPARE_WITH_TIMEOUT(view->rootIndex().data(QFileSystemModel::FilePathRole).toString(),
			r, 3000);
		QToolButton *filter =
			panel.findChild<QToolButton *>(QStringLiteral("fileTreeP4FilterButton"));
		QVERIFY(filter != nullptr);
		QVERIFY(filter->isHidden()); // 没有 P4 数据时不占位置

		QHash<QString, svedit::p4::FileStatus> statuses;
		statuses.insert(r + QStringLiteral("/a.sv"), svedit::p4::FileStatus::Edited);
		statuses.insert(r + QStringLiteral("/b.sv"), svedit::p4::FileStatus::Edited);
		statuses.insert(r + QStringLiteral("/rtl/c.sv"), svedit::p4::FileStatus::Added);
		statuses.insert(r + QStringLiteral("/rtl/d.sv"), svedit::p4::FileStatus::Edited);
		statuses.insert(r + QStringLiteral("/clean.sv"), svedit::p4::FileStatus::Clean);
		panel.setP4StatusMap(statuses);
		QVERIFY(!filter->isHidden());

		svedit::p4::OpenedSnapshot snapshot;
		snapshot.ok = true;
		svedit::p4::OpenedFile first;
		first.depotPath = QStringLiteral("//depot/a.sv");
		first.action = QStringLiteral("edit");
		first.change = QStringLiteral("58");
		svedit::p4::OpenedFile second;
		second.depotPath = QStringLiteral("//depot/c.sv");
		second.action = QStringLiteral("add");
		second.change = QStringLiteral("42");
		svedit::p4::OpenedFile third;
		third.depotPath = QStringLiteral("//depot/b.sv");
		third.action = QStringLiteral("edit");
		third.change = QStringLiteral("42");
		svedit::p4::OpenedFile fourth;
		fourth.depotPath = QStringLiteral("//depot/d.sv");
		fourth.action = QStringLiteral("edit");
		fourth.change = QStringLiteral("default");
		fourth.defaultChange = true;
		snapshot.files = {first, second, third, fourth};
		snapshot.localByDepot.insert(QStringLiteral("//depot/a.sv"),
			r + QStringLiteral("/a.sv"));
		snapshot.localByDepot.insert(QStringLiteral("//depot/b.sv"),
			r + QStringLiteral("/b.sv"));
		snapshot.localByDepot.insert(QStringLiteral("//depot/c.sv"),
			r + QStringLiteral("/rtl/c.sv"));
		snapshot.localByDepot.insert(QStringLiteral("//depot/d.sv"),
			r + QStringLiteral("/rtl/d.sv"));
		svedit::p4::PendingChange change58;
		change58.change = QStringLiteral("58");
		change58.user = QStringLiteral("devuser");
		change58.client = QStringLiteral("demo");
		change58.description = QStringLiteral("AES sram depth");
		svedit::p4::PendingChange change42 = change58;
		change42.change = QStringLiteral("42");
		change42.description = QStringLiteral("proj_b BC");
		snapshot.changes = {change58, change42};
		panel.setP4OpenedSnapshot(snapshot);

		filter->click();
		QVERIFY(panel.p4FilterActive());
		QVERIFY(filter->isChecked());
		QCOMPARE(panel.p4OpenedCount(), 4);
		QCOMPARE(panel.p4ChangelistCount(), 3);
		QCOMPARE(view->model()->rowCount(), 3);
		QCOMPARE(view->model()->rowCount(view->model()->index(0, 0)), 1);
		QVERIFY(view->model()->index(0, 0).data().toString().contains(QStringLiteral("Change 58")));
		QVERIFY(view->model()->index(1, 0).data().toString().contains(QStringLiteral("Change 42")));
		QVERIFY(view->model()->index(2, 0).data().toString().contains(QStringLiteral("default")));
		QCOMPARE(view->model()->rowCount(view->model()->index(2, 0)), 1);
		QCOMPARE(view->model()->columnCount(), 4);
		QVERIFY(!view->isColumnHidden(3)); // 操作列在最窄 dock 也必须可见
		QCOMPARE(view->isColumnHidden(1), view->viewport()->width() < 360);
		QCOMPARE(view->model()->headerData(1, Qt::Horizontal).toString(), QStringLiteral("大小"));
		QCOMPARE(view->model()->headerData(2, Qt::Horizontal).toString(),
			QStringLiteral("修改时间"));
		QCOMPARE(view->model()->headerData(3, Qt::Horizontal).toString(), QStringLiteral("操作"));
		const QModelIndex firstGroup = view->model()->index(0, 0);
		const QModelIndex firstChild = view->model()->index(0, 0, firstGroup);
		QCOMPARE(firstGroup.data(Qt::UserRole + 4).toString(), QStringLiteral("58"));
		QCOMPARE(firstChild.data(Qt::UserRole + 2).toString(), QStringLiteral("//depot/a.sv"));
		QVERIFY(!firstChild.sibling(firstChild.row(), 1).data().toString().isEmpty());
		QVERIFY(!firstChild.sibling(firstChild.row(), 2).data().toString().isEmpty());
		QCOMPARE(firstChild.sibling(firstChild.row(), 3).data().toString(), QStringLiteral("edit"));
		QCOMPARE(firstChild.data(Qt::UserRole + 3).toString(), QStringLiteral("58"));
		// 名称列只显示文件名，完整路径放到悬停提示里（窄 dock 也能看清文件名）。
		QCOMPARE(firstChild.data().toString(), QStringLiteral("a.sv"));
		const QIcon p4Icon = firstChild.data(Qt::DecorationRole).value<QIcon>();
		QVERIFY(!p4Icon.isNull());
		const QIcon normalIcon = QFileIconProvider().icon(QFileInfo(r + QStringLiteral("/a.sv")));
		QCOMPARE(p4Icon.pixmap(16, 16).toImage(), normalIcon.pixmap(16, 16).toImage());
		QVERIFY2(firstChild.data(Qt::ToolTipRole).toString().contains(r
			+ QStringLiteral("/a.sv")), qPrintable(firstChild.data(Qt::ToolTipRole).toString()));
		QVERIFY(firstChild.data(Qt::ToolTipRole).toString()
			.contains(QStringLiteral("//depot/a.sv")));
		QStringList submitPaths;
		QString submitChange;
		QVERIFY(panel.p4SubmitTargetForIndex(firstGroup, &submitPaths, &submitChange));
		QCOMPARE(submitChange, QStringLiteral("58"));
		QCOMPARE(submitPaths, QStringList{QStringLiteral("//depot/a.sv")});
		QVERIFY(panel.p4SubmitTargetForIndex(firstChild, &submitPaths, &submitChange));
		QCOMPARE(submitChange, QStringLiteral("58"));
		QCOMPARE(submitPaths, QStringList{QStringLiteral("//depot/a.sv")});
		const QModelIndex secondGroup = view->model()->index(1, 0);
		const QModelIndex secondChild = view->model()->index(0, 0, secondGroup);
		QCOMPARE(secondChild.data().toString(), QStringLiteral("b.sv"));
		QVERIFY2(secondChild.data(Qt::ToolTipRole).toString().contains(r
			+ QStringLiteral("/b.sv")),
			qPrintable(secondChild.data(Qt::ToolTipRole).toString()));
		QVERIFY(panel.p4SubmitTargetForIndex(secondChild, &submitPaths, &submitChange));
		QCOMPARE(submitChange, QStringLiteral("42"));
		QCOMPARE(submitPaths.size(), 2); // 编号 changelist 只能整单提交
		QVERIFY(panel.p4SubmitTargetForIndex(QModelIndex(), &submitPaths, &submitChange));
		QCOMPARE(submitChange, QStringLiteral("default"));
		QCOMPARE(submitPaths, QStringList{QStringLiteral("//depot/d.sv")});

		QTRY_VERIFY_WITH_TIMEOUT(panel.selectPath(r + QStringLiteral("/b.sv")), 3000);
		QCOMPARE(QFileInfo(panel.selectedPath()).absoluteFilePath(),
			QFileInfo(r + QStringLiteral("/b.sv")).absoluteFilePath());
		QSignalSpy activated(&panel, &FileTreePanel::fileActivated);
		panel.activateCurrent();
		QCOMPARE(activated.size(), 1);
		QCOMPARE(QFileInfo(activated.at(0).at(0).toString()).absoluteFilePath(),
			QFileInfo(r + QStringLiteral("/b.sv")).absoluteFilePath());
		QVERIFY(!panel.selectPath(r + QStringLiteral("/clean.sv")));

		QVERIFY(view->isExpanded(view->model()->index(0, 0)));
		QToolButton *collapse =
			panel.findChild<QToolButton *>(QStringLiteral("fileTreeCollapseButton"));
		QVERIFY(collapse != nullptr);
		collapse->click();
		QVERIFY(!view->isExpanded(view->model()->index(0, 0)));

		QLabel *rootLabel = panel.findChild<QLabel *>(QStringLiteral("fileTreeRootLabel"));
		QVERIFY(rootLabel != nullptr);
		QVERIFY2(rootLabel->text().contains(QStringLiteral("P4 未提交 4")),
			qPrintable(rootLabel->text()));
		QVERIFY2(rootLabel->text().contains(QStringLiteral("3 个 change")),
			qPrintable(rootLabel->text()));

		filter->click();
		QVERIFY(!panel.p4FilterActive());
		QTRY_VERIFY_WITH_TIMEOUT(panel.selectPath(r + QStringLiteral("/clean.sv")), 3000);
	}

	void groupedP4ModeKeepsWholeChangelistVisible() {
		QTemporaryDir root;
		QTemporaryDir outside;
		QVERIFY(root.isValid() && outside.isValid());
		const QString r = QFileInfo(root.path()).canonicalFilePath();
		const QString o = QFileInfo(outside.path()).canonicalFilePath();
		writeText(r + QStringLiteral("/inside.sv"));
		writeText(o + QStringLiteral("/outside.sv"));

		FileTreePanel panel;
		QVERIFY(panel.setRootDirectory(r));
		panel.show();
		QVERIFY(QTest::qWaitForWindowExposed(&panel));
		svedit::p4::OpenedSnapshot snapshot;
		snapshot.ok = true;
		svedit::p4::OpenedFile inside;
		inside.depotPath = QStringLiteral("//depot/inside.sv");
		inside.action = QStringLiteral("edit");
		inside.change = QStringLiteral("77");
		svedit::p4::OpenedFile outsideFile;
		outsideFile.depotPath = QStringLiteral("//depot/outside.sv");
		outsideFile.action = QStringLiteral("edit");
		outsideFile.change = QStringLiteral("77");
		snapshot.files = {inside, outsideFile};
		snapshot.localByDepot.insert(inside.depotPath, r + QStringLiteral("/inside.sv"));
		snapshot.localByDepot.insert(outsideFile.depotPath,
			o + QStringLiteral("/outside.sv"));
		panel.setP4StatusMap({
			{ r + QStringLiteral("/inside.sv"), svedit::p4::FileStatus::Edited },
			{ o + QStringLiteral("/outside.sv"), svedit::p4::FileStatus::Edited },
		});
		panel.setP4OpenedSnapshot(snapshot);
		panel.setP4FilterActive(true);
		QCOMPARE(panel.p4OpenedCount(), 2);
		QCOMPARE(panel.p4ChangelistCount(), 1);
		QTreeView *view = panel.findChild<QTreeView *>(QStringLiteral("fileTreeView"));
		QVERIFY(view);
		const QModelIndex group = view->model()->index(0, 0);
		QCOMPARE(view->model()->rowCount(group), 2);
		QStringList paths;
		QString change;
		QVERIFY(panel.p4SubmitTargetForIndex(group, &paths, &change));
		QCOMPARE(change, QStringLiteral("77"));
		QCOMPARE(paths.size(), 2);
	}

	void treeSortsDirectoriesFirstAndColumnsAreResizable() {
		QTemporaryDir root;
		QVERIFY(root.isValid());
		const QString r = QFileInfo(root.path()).canonicalFilePath();
		QVERIFY(QDir().mkpath(r + QStringLiteral("/z_dir")));
		QVERIFY(QDir().mkpath(r + QStringLiteral("/a_dir")));
		writeText(r + QStringLiteral("/b.sv"));
		writeText(r + QStringLiteral("/a.sv"));

		FileTreePanel panel;
		QVERIFY(panel.setRootDirectory(r));
		panel.show();
		QVERIFY(QTest::qWaitForWindowExposed(&panel));
		QTreeView *view = panel.findChild<QTreeView *>(QStringLiteral("fileTreeView"));
		QVERIFY(view);
		QTRY_COMPARE_WITH_TIMEOUT(view->model()->rowCount(view->rootIndex()), 4, 3000);
		QStringList names;
		for (int row = 0; row < view->model()->rowCount(view->rootIndex()); ++row)
			names << view->model()->index(row, 0, view->rootIndex()).data().toString();
		QCOMPARE(names, (QStringList{QStringLiteral("a_dir"), QStringLiteral("z_dir"),
			QStringLiteral("a.sv"), QStringLiteral("b.sv")}));

		QVERIFY(!view->isHeaderHidden());
		QHeaderView *header = view->header();
		QVERIFY(header != nullptr);
		QCOMPARE(header->sectionResizeMode(0), QHeaderView::Interactive);
		const int before = header->sectionSize(0);
		header->resizeSection(0, before + 40);
		QCOMPARE(header->sectionSize(0), before + 40);
	}

	void p4BadgeUsesGreenOnlyForCleanStatus() {
		const auto greenish = [](const QColor &color) {
			if (!color.isValid())
				return false;
			const int hue = color.hslHue();
			return hue >= 70 && hue <= 170;
		};
		const QColor clean = FileTreePanel::p4BadgeColor(svedit::p4::FileStatus::Clean);
		QVERIFY(clean.isValid());
		QVERIFY2(greenish(clean), "服务器最新且未签出应使用绿色");
		for (svedit::p4::FileStatus status : { svedit::p4::FileStatus::Added,
			svedit::p4::FileStatus::Edited, svedit::p4::FileStatus::Differs,
			svedit::p4::FileStatus::Conflict }) {
			const QColor color = FileTreePanel::p4BadgeColor(status);
			QVERIFY(color.isValid());
			QVERIFY2(!greenish(color), "只有 Clean 允许绿色底色");
			QVERIFY(color != clean);
		}
		QVERIFY(!FileTreePanel::p4BadgeColor(svedit::p4::FileStatus::NotManaged).isValid());
	}

	void fileSizeUsesCompactBinaryUnits() {
		QCOMPARE(FileTreePanel::formatFileSize(0), QStringLiteral("0 B"));
		QCOMPARE(FileTreePanel::formatFileSize(512), QStringLiteral("512 B"));
		QCOMPARE(FileTreePanel::formatFileSize(1023), QStringLiteral("1023 B"));
		QCOMPARE(FileTreePanel::formatFileSize(1024), QStringLiteral("1 K"));
		QCOMPARE(FileTreePanel::formatFileSize(1536), QStringLiteral("1.5 K"));
		QCOMPARE(FileTreePanel::formatFileSize(10 * 1024), QStringLiteral("10 K"));
		QCOMPARE(FileTreePanel::formatFileSize(1024 * 1024), QStringLiteral("1 M"));
		QCOMPARE(FileTreePanel::formatFileSize(1048575), QStringLiteral("1 M"));
		QCOMPARE(FileTreePanel::formatFileSize(15 * 1024 * 1024), QStringLiteral("15 M"));
		QCOMPARE(FileTreePanel::formatFileSize(Q_INT64_C(1024) * 1024 * 1024),
			QStringLiteral("1 G"));
	}

	void treeShowsSizeAndModifiedButHidesType() {
		QTemporaryDir root;
		QVERIFY(root.isValid());
		const QString r = QFileInfo(root.path()).canonicalFilePath();
		QVERIFY(QDir().mkdir(r + QStringLiteral("/rtl")));
		writeText(r + QStringLiteral("/small.sv"), QByteArray(512, 'x'));
		writeText(r + QStringLiteral("/medium.sv"), QByteArray(1536, 'y'));

		FileTreePanel panel;
		QVERIFY(panel.setRootDirectory(r));
		panel.show();
		QVERIFY(QTest::qWaitForWindowExposed(&panel));
		QTreeView *view = panel.findChild<QTreeView *>(QStringLiteral("fileTreeView"));
		QVERIFY(view);
		QTRY_COMPARE_WITH_TIMEOUT(view->model()->rowCount(view->rootIndex()), 3, 3000);
		QVERIFY(view->isColumnHidden(2));
		QVERIFY(!view->isColumnHidden(0));
		QVERIFY(!view->isColumnHidden(1));
		QVERIFY(!view->isColumnHidden(3));
		QCOMPARE(view->model()->headerData(0, Qt::Horizontal).toString(), QStringLiteral("名称"));
		QCOMPARE(view->model()->headerData(1, Qt::Horizontal).toString(), QStringLiteral("大小"));
		QCOMPARE(view->model()->headerData(3, Qt::Horizontal).toString(), QStringLiteral("修改时间"));
		QHeaderView *header = view->header();
		QVERIFY(header);
		for (int column : {0, 1, 3})
			QCOMPARE(header->sectionResizeMode(column), QHeaderView::Interactive);
		QTRY_VERIFY(header->sectionSize(0) + header->sectionSize(1)
			+ header->sectionSize(3) <= view->viewport()->width() + 2);
		const int sizeBefore = header->sectionSize(1);
		header->resizeSection(1, sizeBefore + 24);
		QCOMPARE(header->sectionSize(1), sizeBefore + 24);
		const int timeBefore = header->sectionSize(3);
		header->resizeSection(3, timeBefore + 30);
		QCOMPARE(header->sectionSize(3), timeBefore + 30);

		QString smallSize;
		QString mediumSize;
		QString modified;
		for (int row = 0; row < view->model()->rowCount(view->rootIndex()); ++row) {
			const QModelIndex index = view->model()->index(row, 0, view->rootIndex());
			const QString name = index.data().toString();
			if (name == QLatin1String("small.sv"))
				smallSize = index.sibling(row, 1).data().toString();
			else if (name == QLatin1String("medium.sv")) {
				mediumSize = index.sibling(row, 1).data().toString();
				modified = index.sibling(row, 3).data().toString();
			} else if (name == QLatin1String("rtl")) {
				QVERIFY(index.sibling(row, 1).data().toString().isEmpty());
			}
		}
		QCOMPARE(smallSize, QStringLiteral("512 B"));
		QCOMPARE(mediumSize, QStringLiteral("1.5 K"));
		QVERIFY(modified.contains(QLatin1Char(':'))); // 保留时间，不只显示日期
	}

	void dismissingTreeContextMenuDoesNotSubmit() {
		QTemporaryDir root;
		QVERIFY(root.isValid());
		const QString r = QFileInfo(root.path()).canonicalFilePath();
		writeText(r + QStringLiteral("/a.sv"));

		FileTreePanel panel;
		QVERIFY(panel.setRootDirectory(r));
		panel.show();
		QVERIFY(QTest::qWaitForWindowExposed(&panel));
		QTreeView *view = panel.findChild<QTreeView *>(QStringLiteral("fileTreeView"));
		QVERIFY(view);
		QTRY_VERIFY_WITH_TIMEOUT(view->model()->rowCount(view->rootIndex()) > 0, 3000);
		QSignalSpy submitSpy(&panel, &FileTreePanel::p4SubmitRequested);
		QTimer::singleShot(120, [] {
			if (QWidget *popup = QApplication::activePopupWidget())
				popup->close();
		});
		const QPoint local = view->visualRect(view->model()->index(0, 0, view->rootIndex())).center();
		QContextMenuEvent event(QContextMenuEvent::Mouse, local,
			view->viewport()->mapToGlobal(local));
		QApplication::sendEvent(view->viewport(), &event);
		QTest::qWait(30);
		QCOMPARE(submitSpy.count(), 0);
	}

	void iconModeSwitchesViewsAndKeepsActivation() {
		QTemporaryDir root;
		QVERIFY(root.isValid());
		const QString r = QFileInfo(root.path()).canonicalFilePath();
		writeText(r + QStringLiteral("/a.sv"));

		FileTreePanel panel;
		QVERIFY(panel.setRootDirectory(r));
		panel.show();
		QVERIFY(QTest::qWaitForWindowExposed(&panel));
		QToolButton *toggle = panel.findChild<QToolButton *>(
			QStringLiteral("fileTreeIconModeButton"));
		QTreeView *tree = panel.findChild<QTreeView *>(QStringLiteral("fileTreeView"));
		QListView *icons = panel.findChild<QListView *>(QStringLiteral("fileTreeIconView"));
		QVERIFY(toggle && tree && icons);
		QVERIFY(!panel.iconMode());
		QVERIFY(tree->isVisible());
		QVERIFY(!icons->isVisible());
		QCOMPARE(toggle->text(), QStringLiteral("图标"));

		toggle->click();
		QVERIFY(panel.iconMode());
		QVERIFY(!tree->isVisible());
		QVERIFY(icons->isVisible());
		QCOMPARE(toggle->text(), QStringLiteral("列表"));
		QTRY_VERIFY_WITH_TIMEOUT(panel.selectPath(r + QStringLiteral("/a.sv")), 3000);
		QSignalSpy activated(&panel, &FileTreePanel::fileActivated);
		panel.activateCurrent();
		QCOMPARE(activated.size(), 1);
		QCOMPARE(QFileInfo(activated.at(0).at(0).toString()).absoluteFilePath(),
			QFileInfo(r + QStringLiteral("/a.sv")).absoluteFilePath());

		// P4 分组模式必须使用树视图，退出后恢复图标网格。
		panel.setP4StatusMap({{ r + QStringLiteral("/a.sv"), svedit::p4::FileStatus::Edited }});
		svedit::p4::OpenedSnapshot snapshot;
		snapshot.ok = true;
		svedit::p4::OpenedFile opened;
		opened.depotPath = QStringLiteral("//depot/a.sv");
		opened.action = QStringLiteral("edit");
		opened.change = QStringLiteral("default");
		snapshot.files = { opened };
		snapshot.localByDepot.insert(opened.depotPath, r + QStringLiteral("/a.sv"));
		panel.setP4OpenedSnapshot(snapshot);
		panel.setP4FilterActive(true);
		QVERIFY(tree->isVisible());
		QVERIFY(!icons->isVisible());
		QVERIFY(!toggle->isEnabled());
		panel.setP4FilterActive(false);
		QVERIFY(icons->isVisible());
		QVERIFY(toggle->isEnabled());

		toggle->click();
		QVERIFY(!panel.iconMode());
		QVERIFY(tree->isVisible());
	}

	void trashViewListsAndClearsHomeTrash() {
		QTemporaryDir root;
		QVERIFY(root.isValid());
		const QString r = QFileInfo(root.path()).canonicalFilePath();
		const QByteArray oldHome = qgetenv("HOME");
		const QByteArray oldXdg = qgetenv("XDG_DATA_HOME");
		const QString dataHome = r + QStringLiteral("/xdg");
		qputenv("HOME", r.toLocal8Bit());
		qputenv("XDG_DATA_HOME", dataHome.toLocal8Bit());
		const QString trashFiles = dataHome + QStringLiteral("/Trash/files");
		const QString trashInfo = dataHome + QStringLiteral("/Trash/info");
		QVERIFY(QDir().mkpath(trashFiles + QStringLiteral("/deleted_dir/sub")));
		QVERIFY(QDir().mkpath(trashInfo));
		writeText(trashFiles + QStringLiteral("/one.txt"), "one");
		writeText(trashFiles + QStringLiteral("/deleted_dir/sub/two.txt"), "two");
		writeText(trashInfo + QStringLiteral("/one.txt.trashinfo"), "[Trash Info]\n");

		const QString workspace = r + QStringLiteral("/work");
		QVERIFY(QDir().mkpath(workspace));
		FileTreePanel panel;
		QVERIFY(panel.setRootDirectory(workspace));
		panel.show();
		QVERIFY(QTest::qWaitForWindowExposed(&panel));
		QString error;
		QVERIFY2(panel.switchToTrash(&error), qPrintable(error));
		QVERIFY(panel.trashMode());
		QCOMPARE(panel.trashItemCount(), 2);
		QTRY_COMPARE_WITH_TIMEOUT(
			panel.findChild<QTreeView *>(QStringLiteral("fileTreeView"))
				->rootIndex().data(QFileSystemModel::FilePathRole).toString(),
			trashFiles, 3000);
		QCOMPARE(panel.rootDirectory(), QFileInfo(workspace).canonicalFilePath());
		QLabel *rootLabel = panel.findChild<QLabel *>(QStringLiteral("fileTreeRootLabel"));
		QVERIFY(rootLabel && rootLabel->text().contains(QStringLiteral("回收站")));
		QVERIFY2(panel.clearTrash(&error), qPrintable(error));
		QCOMPARE(panel.trashItemCount(), 0);
		QVERIFY(QDir(trashFiles).entryList(QDir::AllEntries | QDir::NoDotAndDotDot).isEmpty());
		QVERIFY(QDir(trashInfo).entryList(QDir::AllEntries | QDir::NoDotAndDotDot).isEmpty());
		QVERIFY(rootLabel->text().contains(QStringLiteral("空")));
		QVERIFY(panel.trashMode());
		panel.switchToWorkspace();
		QVERIFY(!panel.trashMode());
		QTRY_COMPARE_WITH_TIMEOUT(
			panel.findChild<QTreeView *>(QStringLiteral("fileTreeView"))
				->rootIndex().data(QFileSystemModel::FilePathRole).toString(),
			QFileInfo(workspace).canonicalFilePath(), 3000);
		qputenv("HOME", oldHome);
		qputenv("XDG_DATA_HOME", oldXdg);
	}

	void upButtonRequestsParentDirectory() {
		FileTreePanel panel;
		auto *up = panel.findChild<QToolButton *>(QStringLiteral("fileTreeUpButton"));
		QVERIFY(up != nullptr);
		QCOMPARE(up->text(), QStringLiteral("向上"));
		QSignalSpy spy(&panel, &FileTreePanel::upRequested);
		up->click();
		QCOMPARE(spy.size(), 1);
	}

	void boundaryChecks() {
		QTemporaryDir root;
		QTemporaryDir outside;
		QVERIFY(root.isValid() && outside.isValid());
		const QString r = QFileInfo(root.path()).canonicalFilePath();

		QCOMPARE(FileTreePanel::isInsideRoot(r, r), true);
		QCOMPARE(FileTreePanel::isInsideRoot(r, r + QStringLiteral("/a.sv")), true);
		// 父目录存在时，多级子路径允许
		QVERIFY(QDir().mkdir(r + QStringLiteral("/sub")));
		QCOMPARE(FileTreePanel::isInsideRoot(r, r + QStringLiteral("/sub/a.sv")), true);
		// 父目录都不存在时无法解析 canonical，一律拒绝（不允许凭空造目录）
		QCOMPARE(FileTreePanel::isInsideRoot(r, r + QStringLiteral("/nope/a.sv")), false);
		QCOMPARE(FileTreePanel::isInsideRoot(r, outside.path() + QStringLiteral("/a.sv")), false);
		// .. 逃逸：目标不存在时按父目录 canonical 判定
		QCOMPARE(FileTreePanel::isInsideRoot(r, r + QStringLiteral("/../escape.sv")), false);
		// 前缀相似但不是子目录（/tmp/x 与 /tmp/xy）
		QCOMPARE(FileTreePanel::isInsideRoot(r, r + QStringLiteral("2/a.sv")), false);
	}

	void symlinkEscapeRejected() {
		QTemporaryDir root;
		QTemporaryDir outside;
		QVERIFY(root.isValid() && outside.isValid());
		const QString r = QFileInfo(root.path()).canonicalFilePath();
		const QString o = QFileInfo(outside.path()).canonicalFilePath();

		const QString link = r + QStringLiteral("/escape");
#ifdef Q_OS_UNIX
		QVERIFY(QFile::link(o, link));
#else
		QSKIP("需要软链接支持");
#endif
		FileTreePanel panel;
		QVERIFY(panel.setRootDirectory(r));
		QString error;
		QCOMPARE(panel.createFileNamed(link, QStringLiteral("x.sv"), &error), false);
		QVERIFY2(error.contains(QStringLiteral("越出工作区")) || error.contains(QStringLiteral("不在工作区")),
			qPrintable(error));
		QCOMPARE(QFile::exists(o + QStringLiteral("/x.sv")), false);
	}

	void createAndRenameWithinRoot() {
		QTemporaryDir root;
		QVERIFY(root.isValid());
		const QString r = QFileInfo(root.path()).canonicalFilePath();
		FileTreePanel panel;
		QVERIFY(panel.setRootDirectory(r));

		QString error;
		QVERIFY2(panel.createFileNamed(r, QStringLiteral("a.sv"), &error), qPrintable(error));
		QCOMPARE(QFile::exists(r + QStringLiteral("/a.sv")), true);
		QVERIFY2(panel.createDirectoryNamed(r, QStringLiteral("rtl"), &error), qPrintable(error));
		QVERIFY(QFileInfo(r + QStringLiteral("/rtl")).isDir());

		const QString oldPath = r + QStringLiteral("/a.sv");
		QVERIFY2(panel.renameTo(oldPath, QStringLiteral("b.sv"), &error), qPrintable(error));
		QCOMPARE(QFile::exists(oldPath), false);
		QCOMPARE(QFile::exists(r + QStringLiteral("/b.sv")), true);
	}

	void createDoesNotOverwrite() {
		QTemporaryDir root;
		QVERIFY(root.isValid());
		const QString r = QFileInfo(root.path()).canonicalFilePath();
		writeText(r + QStringLiteral("/a.sv"), "original\n");

		FileTreePanel panel;
		QVERIFY(panel.setRootDirectory(r));
		QString error;
		QCOMPARE(panel.createFileNamed(r, QStringLiteral("a.sv"), &error), false);
		QVERIFY2(error.contains(QStringLiteral("已存在")), qPrintable(error));
		QFile file(r + QStringLiteral("/a.sv"));
		QVERIFY(file.open(QIODevice::ReadOnly));
		QCOMPARE(file.readAll(), QByteArray("original\n")); // 原文不得被截断
	}

	void createFileEmitsActivationForAutoOpen() {
		QTemporaryDir root;
		QVERIFY(root.isValid());
		const QString r = QFileInfo(root.path()).canonicalFilePath();
		FileTreePanel panel;
		QVERIFY(panel.setRootDirectory(r));
		QSignalSpy activated(&panel, &FileTreePanel::fileActivated);
		QString error;
		QVERIFY2(panel.createFileNamed(r, QStringLiteral("new.sv"), &error), qPrintable(error));
		QCOMPARE(activated.size(), 1);
		QCOMPARE(QFileInfo(activated.at(0).at(0).toString()).absoluteFilePath(),
			QFileInfo(r + QStringLiteral("/new.sv")).absoluteFilePath());
		QVERIFY(QFileInfo::exists(r + QStringLiteral("/new.sv")));
	}

	void createFileNamedWritesTemplateContentAndOpens() {
		QTemporaryDir root;
		QVERIFY(root.isValid());
		const QString r = QFileInfo(root.path()).canonicalFilePath();
		FileTreePanel panel;
		QVERIFY(panel.setRootDirectory(r));
		QSignalSpy activated(&panel, &FileTreePanel::fileActivated);
		QString error;
		QVERIFY2(panel.createFileNamed(r, QStringLiteral("foo.sv"), &error,
			QStringLiteral("module foo;\nendmodule\n")), qPrintable(error));
		QFile file(r + QStringLiteral("/foo.sv"));
		QVERIFY(file.open(QIODevice::ReadOnly));
		QCOMPARE(file.readAll(), QByteArray("module foo;\nendmodule\n"));
		QCOMPARE(activated.size(), 1);
	}

	void quickFilterHidesNonMatchingFiles() {
		QTemporaryDir root;
		QVERIFY(root.isValid());
		const QString r = QFileInfo(root.path()).canonicalFilePath();
		QVERIFY(QDir().mkpath(r + QStringLiteral("/sub")));
		writeText(r + QStringLiteral("/a.sv"));
		writeText(r + QStringLiteral("/b.v"));
		writeText(r + QStringLiteral("/sub/c.sv"));

		FileTreePanel panel;
		QVERIFY(panel.setRootDirectory(r));
		panel.resize(500, 400);
		panel.show();
		QVERIFY(QTest::qWaitForWindowExposed(&panel));
		QTreeView *view = panel.findChild<QTreeView *>(QStringLiteral("fileTreeView"));
		QVERIFY(view);
		QTRY_COMPARE_WITH_TIMEOUT(view->model()->rowCount(view->rootIndex()), 3, 3000);

		QLineEdit *filter = panel.findChild<QLineEdit *>(QStringLiteral("fileTreeFilter"));
		QVERIFY(filter);
		filter->setText(QStringLiteral("A.S"));
		QTRY_COMPARE_WITH_TIMEOUT(view->model()->rowCount(view->rootIndex()), 2, 2000);
		QStringList names;
		for (int row = 0; row < view->model()->rowCount(view->rootIndex()); ++row)
			names << view->model()->index(row, 0, view->rootIndex()).data().toString();
		QCOMPARE(names, (QStringList{QStringLiteral("sub"), QStringLiteral("a.sv")}));

		// 目录始终保留，便于展开后继续筛选；不匹配的文件隐藏。
		filter->setText(QStringLiteral("zzz"));
		QTRY_COMPARE_WITH_TIMEOUT(view->model()->rowCount(view->rootIndex()), 1, 2000);
		QVERIFY(panel.selectPath(r + QStringLiteral("/a.sv")));
		QVERIFY(filter->text().isEmpty());
		QTRY_COMPARE_WITH_TIMEOUT(view->model()->rowCount(view->rootIndex()), 3, 2000);
	}

	// 默认只按文件名（含后缀）匹配，目录名不参与；关键字带路径分隔符才按整条路径命中。
	void quickFilterMatchesNameUnlessNeedleHasPath() {
		QTemporaryDir root;
		QVERIFY(root.isValid());
		const QString r = QFileInfo(root.path()).canonicalFilePath();
		QVERIFY(QDir().mkpath(r + QStringLiteral("/code")));
		writeText(r + QStringLiteral("/a.sv"));
		writeText(r + QStringLiteral("/code/top.sv"));

		FileTreePanel panel;
		QVERIFY(panel.setRootDirectory(r));
		panel.resize(500, 400);
		panel.show();
		QVERIFY(QTest::qWaitForWindowExposed(&panel));
		QTreeView *view = panel.findChild<QTreeView *>(QStringLiteral("fileTreeView"));
		QVERIFY(view);
		QTRY_COMPARE_WITH_TIMEOUT(view->model()->rowCount(view->rootIndex()), 2, 3000);
		QLineEdit *filter = panel.findChild<QLineEdit *>(QStringLiteral("fileTreeFilter"));
		QVERIFY(filter);

		// 目录名不参与默认匹配：code 目录保留，code/top.sv 不因目录名而显示。
		filter->setText(QStringLiteral("code"));
		QTRY_COMPARE_WITH_TIMEOUT(view->model()->rowCount(view->rootIndex()), 1, 2000);
		QCOMPARE(view->model()->index(0, 0, view->rootIndex()).data().toString(),
			QStringLiteral("code"));

		// 显式写路径才按路径命中：code/top.sv 显示，根下的 a.sv 隐藏。
		// 模型刷新会换掉源模型，代理索引必须现取，不能在事件循环里缓存。
		filter->setText(QStringLiteral("code/top"));
		auto rootCodeIndex = [&] {
			return view->model()->index(0, 0, view->rootIndex());
		};
		QTRY_COMPARE_WITH_TIMEOUT(view->model()->rowCount(view->rootIndex()), 1, 2000);
		QCOMPARE(rootCodeIndex().data().toString(), QStringLiteral("code"));
		// 目录行是懒加载的：展开让源模型把子项取回来，再看过滤结果。
		view->expand(rootCodeIndex());
		QTRY_COMPARE_WITH_TIMEOUT(view->model()->rowCount(rootCodeIndex()), 1, 2000);
		QCOMPARE(view->model()->index(0, 0, rootCodeIndex()).data().toString(),
			QStringLiteral("top.sv"));

		// 文件名（含后缀）照旧命中。
		filter->setText(QStringLiteral("a.sv"));
		QTRY_COMPARE_WITH_TIMEOUT(view->model()->rowCount(view->rootIndex()), 2, 2000);
		QStringList names;
		for (int row = 0; row < view->model()->rowCount(view->rootIndex()); ++row)
			names << view->model()->index(row, 0, view->rootIndex()).data().toString();
		QCOMPARE(names, (QStringList{QStringLiteral("code"), QStringLiteral("a.sv")}));
		filter->clear();
	}

	void moveEntryToValidatesAndMoves() {
		QTemporaryDir root;
		QTemporaryDir outside;
		QVERIFY(root.isValid() && outside.isValid());
		const QString r = QFileInfo(root.path()).canonicalFilePath();
		const QString o = QFileInfo(outside.path()).canonicalFilePath();
		QVERIFY(QDir().mkpath(r + QStringLiteral("/d1")));
		QVERIFY(QDir().mkpath(r + QStringLiteral("/d2")));
		QVERIFY(QDir().mkpath(r + QStringLiteral("/d1/sub")));
		writeText(r + QStringLiteral("/a.sv"), "moved\n");
		writeText(r + QStringLiteral("/d2/a.sv"), "occupied\n");

		FileTreePanel panel;
		QVERIFY(panel.setRootDirectory(r));
		QString error;
		QVERIFY2(panel.moveEntryTo(r + QStringLiteral("/a.sv"), r + QStringLiteral("/d1"), &error),
			qPrintable(error));
		QVERIFY(QFileInfo::exists(r + QStringLiteral("/d1/a.sv")));
		QVERIFY(!QFileInfo::exists(r + QStringLiteral("/a.sv")));

		QCOMPARE(panel.moveEntryTo(r + QStringLiteral("/d1/a.sv"), r + QStringLiteral("/d1"), &error),
			false);
		QVERIFY2(error.contains(QStringLiteral("相同")), qPrintable(error));

		writeText(r + QStringLiteral("/b.sv"));
		writeText(r + QStringLiteral("/d2/b.sv"));
		QCOMPARE(panel.moveEntryTo(r + QStringLiteral("/b.sv"), r + QStringLiteral("/d2"), &error),
			false);
		QVERIFY2(error.contains(QStringLiteral("已存在")), qPrintable(error));

		QCOMPARE(panel.moveEntryTo(r + QStringLiteral("/d1"), r + QStringLiteral("/d1/sub"), &error),
			false);
		QVERIFY2(error.contains(QStringLiteral("自身")), qPrintable(error));

		QCOMPARE(panel.moveEntryTo(r + QStringLiteral("/d1/a.sv"), o, &error), false);
		QVERIFY2(error.contains(QStringLiteral("工作区")), qPrintable(error));

		panel.setOpenFiles({QFileInfo(r + QStringLiteral("/d1/a.sv")).absoluteFilePath()});
		QCOMPARE(panel.moveEntryTo(r + QStringLiteral("/d1/a.sv"), r + QStringLiteral("/d2"), &error),
			false);
		QVERIFY2(error.contains(QStringLiteral("打开")), qPrintable(error));
		QVERIFY(QFileInfo::exists(r + QStringLiteral("/d1/a.sv")));
	}

	void contextMenuOffersMoveAndProperties() {
		QTemporaryDir root;
		QVERIFY(root.isValid());
		const QString r = QFileInfo(root.path()).canonicalFilePath();
		writeText(r + QStringLiteral("/a.sv"));
		FileTreePanel panel;
		QVERIFY(panel.setRootDirectory(r));
		panel.resize(500, 400);
		panel.show();
		QVERIFY(QTest::qWaitForWindowExposed(&panel));
		QTreeView *view = panel.findChild<QTreeView *>(QStringLiteral("fileTreeView"));
		QVERIFY(view);
		QTRY_VERIFY_WITH_TIMEOUT(panel.selectPath(r + QStringLiteral("/a.sv")), 3000);
		view->scrollTo(view->currentIndex());
		QTest::qWait(20);

		QStringList texts;
		QTimer::singleShot(20, [&] {
			auto *menu = qobject_cast<QMenu *>(QApplication::activePopupWidget());
			if (!menu)
				return;
			for (QAction *action : menu->actions())
				texts << action->text();
			QTimer::singleShot(50, menu, &QMenu::close);
		});
		const QPoint pos = view->visualRect(view->currentIndex()).center();
		QContextMenuEvent event(QContextMenuEvent::Mouse, pos,
			view->viewport()->mapToGlobal(pos));
		QApplication::sendEvent(view->viewport(), &event);
		QVERIFY2(texts.contains(QStringLiteral("移动到…")), qPrintable(texts.join(QStringLiteral("|"))));
		QVERIFY2(texts.contains(QStringLiteral("属性…")), qPrintable(texts.join(QStringLiteral("|"))));
	}

	void clickTogglesFolderAndDoubleClickOpens() {
		QTemporaryDir root;
		QVERIFY(root.isValid());
		const QString r = QFileInfo(root.path()).canonicalFilePath();
		QVERIFY(QDir().mkpath(r + QStringLiteral("/sub")));
		writeText(r + QStringLiteral("/a.sv"));
		FileTreePanel panel;
		QVERIFY(panel.setRootDirectory(r));
		panel.resize(500, 400);
		panel.show();
		QVERIFY(QTest::qWaitForWindowExposed(&panel));
		QTreeView *view = panel.findChild<QTreeView *>(QStringLiteral("fileTreeView"));
		QVERIFY(view);
		QTRY_COMPARE_WITH_TIMEOUT(view->model()->rowCount(view->rootIndex()), 2, 3000);

		QModelIndex dirIndex;
		QModelIndex fileIndex;
		for (int row = 0; row < view->model()->rowCount(view->rootIndex()); ++row) {
			const QModelIndex index = view->model()->index(row, 0, view->rootIndex());
			if (index.data().toString() == QStringLiteral("sub"))
				dirIndex = index;
			else if (index.data().toString() == QStringLiteral("a.sv"))
				fileIndex = index;
		}
		QVERIFY(dirIndex.isValid() && fileIndex.isValid());
		QVERIFY(!view->isExpanded(dirIndex));
		QTest::mouseClick(view->viewport(), Qt::LeftButton, Qt::NoModifier,
			view->visualRect(dirIndex).center());
		QVERIFY(view->isExpanded(dirIndex));
		QTest::mouseClick(view->viewport(), Qt::LeftButton, Qt::NoModifier,
			view->visualRect(dirIndex).center());
		QVERIFY(!view->isExpanded(dirIndex));

		QSignalSpy dirSpy(&panel, &FileTreePanel::openSelectedDirectoryRequested);
		QTest::mouseDClick(view->viewport(), Qt::LeftButton, Qt::NoModifier,
			view->visualRect(dirIndex).center());
		QTRY_COMPARE_WITH_TIMEOUT(dirSpy.size(), 1, 2000);
		QCOMPARE(QFileInfo(dirSpy.at(0).at(0).toString()).absoluteFilePath(),
			QFileInfo(r + QStringLiteral("/sub")).absoluteFilePath());

		QSignalSpy fileSpy(&panel, &FileTreePanel::fileActivated);
		// QTest 的 DblClick 只发送 DblClick 事件；先按下一次让视图记录 pressedIndex。
		QTest::mouseClick(view->viewport(), Qt::LeftButton, Qt::NoModifier,
			view->visualRect(fileIndex).center());
		QVERIFY(!view->isExpanded(fileIndex));
		QTest::mouseDClick(view->viewport(), Qt::LeftButton, Qt::NoModifier,
			view->visualRect(fileIndex).center());
		QTRY_COMPARE_WITH_TIMEOUT(fileSpy.size(), 1, 2000);
		QCOMPARE(QFileInfo(fileSpy.at(0).at(0).toString()).absoluteFilePath(),
			QFileInfo(r + QStringLiteral("/a.sv")).absoluteFilePath());
	}

	void showsHiddenFilesOnDemand() {
		QTemporaryDir root;
		QVERIFY(root.isValid());
		const QString r = QFileInfo(root.path()).canonicalFilePath();
		const QString visible = r + QStringLiteral("/visible.sv");
		const QString hidden = r + QStringLiteral("/.hidden.sv");
		writeText(visible);
		writeText(hidden);
		FileTreePanel panel;
		QVERIFY(panel.setRootDirectory(r));
		panel.resize(500, 400);
		panel.show();
		QVERIFY(QTest::qWaitForWindowExposed(&panel));
		QTRY_VERIFY_WITH_TIMEOUT(panel.selectPath(visible), 3000);
		QVERIFY(!panel.showHidden());
		QVERIFY(!panel.selectPath(hidden));
		panel.setShowHidden(true);
		QVERIFY(panel.showHidden());
		QTRY_VERIFY_WITH_TIMEOUT(panel.selectPath(visible), 3000);
		QTRY_VERIFY_WITH_TIMEOUT(panel.selectPath(hidden), 3000);
	}

	void blankContextMenuOffersRevealCurrentDirectory() {
		QTemporaryDir root;
		QVERIFY(root.isValid());
		const QString r = QFileInfo(root.path()).canonicalFilePath();
		FileTreePanel panel;
		QVERIFY(panel.setRootDirectory(r));
		panel.resize(500, 400);
		panel.show();
		QVERIFY(QTest::qWaitForWindowExposed(&panel));
		QTreeView *view = panel.findChild<QTreeView *>(QStringLiteral("fileTreeView"));
		QVERIFY(view);
		bool sawAction = false;
		bool enabled = false;
		QTimer::singleShot(20, [&] {
			auto *menu = qobject_cast<QMenu *>(QApplication::activePopupWidget());
			if (!menu)
				return;
			for (QAction *action : menu->actions()) {
				if (action->text() != QStringLiteral("在文件管理器中显示"))
					continue;
				sawAction = true;
				enabled = action->isEnabled();
			}
			QTimer::singleShot(100, menu, &QMenu::close);
		});
		const QPoint pos = view->viewport()->rect().center();
		QContextMenuEvent event(QContextMenuEvent::Mouse, pos,
			view->viewport()->mapToGlobal(pos));
		QApplication::sendEvent(view->viewport(), &event);
		QVERIFY2(sawAction, "空白处右键缺少“在文件管理器中显示”");
		QVERIFY2(enabled, "空白处应能显示当前工作目录");
	}

	void p4SubmenuOffersSubmitForOpenedFile() {
		QTemporaryDir root;
		QVERIFY(root.isValid());
		const QString r = QFileInfo(root.path()).canonicalFilePath();
		const QString file = r + QStringLiteral("/a.sv");
		writeText(file);
		svedit::P4Client client;
		client.pathPrefix = r;
		client.client = QStringLiteral("demo");
		FileTreePanel panel;
		QVERIFY(panel.setRootDirectory(r));
		panel.setP4Settings({client}, false);
		panel.setP4StatusMap({{ file, svedit::p4::FileStatus::Edited }});
		svedit::p4::OpenedSnapshot snapshot;
		snapshot.ok = true;
		svedit::p4::OpenedFile opened;
		opened.depotPath = QStringLiteral("//depot/a.sv");
		opened.action = QStringLiteral("edit");
		opened.change = QStringLiteral("58");
		snapshot.files = {opened};
		snapshot.localByDepot.insert(opened.depotPath, file);
		panel.setP4OpenedSnapshot(snapshot);
		panel.resize(500, 400);
		panel.show();
		QVERIFY(QTest::qWaitForWindowExposed(&panel));
		QTreeView *view = panel.findChild<QTreeView *>(QStringLiteral("fileTreeView"));
		QVERIFY(view);
		QTRY_VERIFY_WITH_TIMEOUT(panel.selectPath(file), 3000);
		const QRect row = view->visualRect(view->currentIndex());
		QVERIFY(!row.isEmpty());
		bool sawSubmit = false;
		bool submitEnabled = false;
		QSignalSpy submitSpy(&panel, &FileTreePanel::p4SubmitRequested);
		QTimer::singleShot(20, [&] {
			auto *menu = qobject_cast<QMenu *>(QApplication::activePopupWidget());
			if (!menu)
				return;
			for (QAction *action : menu->actions()) {
				if (action->text() != QStringLiteral("Perforce") || !action->menu())
					continue;
				for (QAction *child : action->menu()->actions()) {
					if (child->text() != QStringLiteral("提交…"))
						continue;
					sawSubmit = true;
					submitEnabled = child->isEnabled();
					child->trigger();
				}
			}
			QTimer::singleShot(100, menu, &QMenu::close);
		});
		const QPoint pos = row.center();
		QContextMenuEvent event(QContextMenuEvent::Mouse, pos,
			view->viewport()->mapToGlobal(pos));
		QApplication::sendEvent(view->viewport(), &event);
		QVERIFY2(sawSubmit, "Perforce 子菜单缺少提交项");
		QVERIFY2(submitEnabled, "已打开文件的提交项应可用");
		QTRY_COMPARE(submitSpy.size(), 1);
		QCOMPARE(submitSpy.at(0).at(1).toString(), QStringLiteral("58"));
	}

	void p4AddUsesEverySelectedUnmanagedFile() {
		QTemporaryDir root;
		QTemporaryDir bin;
		QVERIFY(root.isValid());
		QVERIFY(bin.isValid());
		const QString r = QFileInfo(root.path()).canonicalFilePath();
		const QString a = r + QStringLiteral("/a.sv");
		const QString b = r + QStringLiteral("/b.sv");
		const QString managed = r + QStringLiteral("/managed.sv");
		writeText(a);
		writeText(b);
		writeText(managed);
		const QString script = makeP4Script(bin.path());
		QVERIFY(!script.isEmpty());
		const QString log = QDir(bin.path()).filePath(QStringLiteral("p4.log"));
		const QByteArray oldPath = qgetenv("PATH");
		const QByteArray oldLog = qgetenv("P4_TEST_LOG");
		qputenv("PATH", bin.path().toLocal8Bit() + ':' + oldPath);
		qputenv("P4_TEST_LOG", log.toLocal8Bit());

		svedit::P4Client client;
		client.pathPrefix = r;
		client.client = QStringLiteral("demo");
		FileTreePanel panel;
		QVERIFY(panel.setRootDirectory(r));
		panel.setP4Settings({client}, false);
		panel.setP4StatusMap({{a, svedit::p4::FileStatus::NotManaged},
			{b, svedit::p4::FileStatus::NotManaged},
			{managed, svedit::p4::FileStatus::Edited}});
		panel.resize(500, 400);
		panel.show();
		QVERIFY(QTest::qWaitForWindowExposed(&panel));
		QTreeView *view = panel.findChild<QTreeView *>(QStringLiteral("fileTreeView"));
		QVERIFY(view);
		QTRY_VERIFY_WITH_TIMEOUT(panel.selectPath(a), 3000);
		// QFileSystemModel can insert or sort siblings after selecting a.
		QModelIndex ia, ib;
		QTRY_VERIFY_WITH_TIMEOUT(([&] {
			if (!panel.selectPath(a)) return false;
			ia = view->currentIndex();
			if (!ia.isValid()) return false;
			auto *model = view->model();
			for (int row = 0; row < model->rowCount(ia.parent()); ++row) {
				ib = model->index(row, 0, ia.parent());
				if (model->data(ib).toString() == QStringLiteral("b.sv")) return true;
			}
			return false;
		}()), 3000);
		view->selectionModel()->select(ib, QItemSelectionModel::Select | QItemSelectionModel::Rows);
		QCOMPARE(view->selectionModel()->selectedRows(0).size(), 2);

		bool sawAdd = false;
		bool addEnabled = false;
		QString addText;
		QTimer::singleShot(20, [&] {
			auto *menu = qobject_cast<QMenu *>(QApplication::activePopupWidget());
			if (!menu)
				return;
			for (QAction *action : menu->actions()) {
				if (action->text() != QStringLiteral("Perforce") || !action->menu())
					continue;
				for (QAction *child : action->menu()->actions()) {
					if (!child->text().contains(QStringLiteral("p4 add")))
						continue;
					sawAdd = true;
					addEnabled = child->isEnabled();
					addText = child->text();
					child->trigger();
				}
			}
			QTimer::singleShot(100, menu, &QMenu::close);
		});
		const QPoint pos = view->visualRect(ia).center();
		QContextMenuEvent event(QContextMenuEvent::Mouse, pos,
			view->viewport()->mapToGlobal(pos));
		QApplication::sendEvent(view->viewport(), &event);
		QVERIFY2(sawAdd, "Perforce 子菜单缺少 p4 add");
		QVERIFY(addEnabled);
		QCOMPARE(addText, QStringLiteral("添加 2 个文件到 Perforce（p4 add）"));

		QFile logFile(log);
		QVERIFY(logFile.open(QIODevice::ReadOnly));
		const QStringList arguments = QString::fromLocal8Bit(logFile.readAll())
			.split(QLatin1Char('\n'), Qt::SkipEmptyParts);
		const int addIndex = arguments.indexOf(QStringLiteral("add"));
		QVERIFY(addIndex >= 0);
		QCOMPARE(arguments.mid(addIndex, 3),
			(QStringList{QStringLiteral("add"), a, b}));

		qputenv("PATH", oldPath);
		qputenv("P4_TEST_LOG", oldLog);
	}

	void p4GroupModeOffersFlatP4MenuAndDiff() {
		QTemporaryDir root;
		QVERIFY(root.isValid());
		const QString r = QFileInfo(root.path()).canonicalFilePath();
		const QString file = r + QStringLiteral("/a.sv");
		writeText(file);
		svedit::P4Client client;
		client.pathPrefix = r;
		client.client = QStringLiteral("demo");
		FileTreePanel panel;
		QVERIFY(panel.setRootDirectory(r));
		panel.setP4Settings({client}, false);
		svedit::p4::OpenedSnapshot snapshot;
		snapshot.ok = true;
		svedit::p4::OpenedFile opened;
		opened.depotPath = QStringLiteral("//depot/a.sv");
		opened.action = QStringLiteral("edit");
		opened.change = QStringLiteral("58");
		snapshot.files = {opened};
		snapshot.localByDepot.insert(opened.depotPath, file);
		panel.setP4FilterActive(true);
		panel.setP4OpenedSnapshot(snapshot);
		panel.resize(600, 400);
		panel.show();
		QVERIFY(QTest::qWaitForWindowExposed(&panel));
		QTreeView *view = panel.findChild<QTreeView *>(QStringLiteral("fileTreeView"));
		QVERIFY(view);
		QTRY_COMPARE_WITH_TIMEOUT(view->model()->rowCount(), 1, 3000);
		const QModelIndex group = view->model()->index(0, 0);
		const QModelIndex child = view->model()->index(0, 0, group);
		QVERIFY(child.isValid());
		view->expand(group);
		view->setCurrentIndex(child);
		QTest::qWait(20);
		bool sawDiff = false;
		bool diffEnabled = false;
		bool sawNewFile = false;
		QSignalSpy diffSpy(&panel, &FileTreePanel::p4DiffRequested);
		QTimer::singleShot(20, [&] {
			auto *menu = qobject_cast<QMenu *>(QApplication::activePopupWidget());
			if (!menu)
				return;
			for (QAction *action : menu->actions()) {
				if (action->text() == QStringLiteral("新建文件…"))
					sawNewFile = true;
				if (action->text() != QStringLiteral("与服务器最新版比较（双栏）"))
					continue;
				sawDiff = true;
				diffEnabled = action->isEnabled();
				action->trigger();
			}
			QTimer::singleShot(100, menu, &QMenu::close);
		});
		const QPoint pos = view->visualRect(child).center();
		QContextMenuEvent event(QContextMenuEvent::Mouse, pos,
			view->viewport()->mapToGlobal(pos));
		QApplication::sendEvent(view->viewport(), &event);
		QVERIFY2(sawDiff, "P4 模式下右键应直接提供与服务器最新版比较");
		QVERIFY2(diffEnabled, "P4 已打开文件即使状态扫描缺失也应能比较");
		QVERIFY2(!sawNewFile, "P4 模式右键不应混入普通文件树操作");
		QCOMPARE(diffSpy.size(), 1);
		QCOMPARE(diffSpy.at(0).at(0).toString(), file);
	}

	void p4GroupModeSubmitUsesEverySelectedFile() {
		QTemporaryDir root;
		QVERIFY(root.isValid());
		const QString r = QFileInfo(root.path()).canonicalFilePath();
		const QString a = r + QStringLiteral("/a.sv");
		const QString b = r + QStringLiteral("/b.sv");
		const QString c = r + QStringLiteral("/c.sv");
		writeText(a);
		writeText(b);
		writeText(c);
		svedit::P4Client client;
		client.pathPrefix = r;
		client.client = QStringLiteral("demo");
		FileTreePanel panel;
		QVERIFY(panel.setRootDirectory(r));
		panel.setP4Settings({client}, false);
		svedit::p4::OpenedSnapshot snapshot;
		snapshot.ok = true;
		svedit::p4::OpenedFile first;
		first.depotPath = QStringLiteral("//depot/a.sv");
		first.action = QStringLiteral("edit");
		first.change = QStringLiteral("default");
		first.defaultChange = true;
		svedit::p4::OpenedFile second = first;
		second.depotPath = QStringLiteral("//depot/b.sv");
		svedit::p4::OpenedFile third = first;
		third.depotPath = QStringLiteral("//depot/c.sv");
		snapshot.files = {first, second, third};
		snapshot.localByDepot.insert(first.depotPath, a);
		snapshot.localByDepot.insert(second.depotPath, b);
		snapshot.localByDepot.insert(third.depotPath, c);
		panel.setP4FilterActive(true);
		panel.setP4OpenedSnapshot(snapshot);
		panel.resize(600, 400);
		panel.show();
		QVERIFY(QTest::qWaitForWindowExposed(&panel));
		QTreeView *view = panel.findChild<QTreeView *>(QStringLiteral("fileTreeView"));
		QVERIFY(view);
		QTRY_COMPARE_WITH_TIMEOUT(view->model()->rowCount(), 1, 3000);
		const QModelIndex group = view->model()->index(0, 0);
		view->expand(group);
		QTest::qWait(20);
		const QModelIndex firstRow = view->model()->index(0, 0, group);
		const QModelIndex lastRow = view->model()->index(2, 0, group);
		QVERIFY(firstRow.isValid());
		QVERIFY(lastRow.isValid());
		// 多选两项后在「最后选中的那一项」上右键：提交范围必须是整份选区，
		// 只带右键那一项会让提交窗口退化成勾选一个文件。
		view->selectionModel()->select(firstRow,
			QItemSelectionModel::Select | QItemSelectionModel::Rows);
		view->selectionModel()->select(lastRow,
			QItemSelectionModel::Select | QItemSelectionModel::Rows);
		QCOMPARE(view->selectionModel()->selectedRows(0).size(), 2);

		QSignalSpy submitSpy(&panel, &FileTreePanel::p4SubmitRequested);
		QString submitText;
		bool submitEnabled = false;
		QTimer::singleShot(20, [&] {
			auto *menu = qobject_cast<QMenu *>(QApplication::activePopupWidget());
			if (!menu)
				return;
			for (QAction *action : menu->actions()) {
				if (!action->text().contains(QStringLiteral("提交所选")))
					continue;
				submitText = action->text();
				submitEnabled = action->isEnabled();
				action->trigger();
				break;
			}
			QTimer::singleShot(100, menu, &QMenu::close);
		});
		const QPoint pos = view->visualRect(lastRow).center();
		QContextMenuEvent event(QContextMenuEvent::Mouse, pos,
			view->viewport()->mapToGlobal(pos));
		QApplication::sendEvent(view->viewport(), &event);
		QVERIFY2(submitText.contains(QStringLiteral("2")), qPrintable(submitText));
		QVERIFY2(submitEnabled, "多选已打开文件的提交项应可用");
		QTRY_COMPARE(submitSpy.size(), 1);
		const QStringList depots = submitSpy.at(0).at(0).toStringList();
		QCOMPARE(depots.size(), 2);
		QVERIFY2(depots.contains(QStringLiteral("//depot/a.sv")), qPrintable(depots.join(',')));
		QVERIFY2(depots.contains(QStringLiteral("//depot/c.sv")), qPrintable(depots.join(',')));
		QVERIFY2(!depots.contains(QStringLiteral("//depot/b.sv")), qPrintable(depots.join(',')));
		QCOMPARE(submitSpy.at(0).at(1).toString(), QStringLiteral("default"));
	}

	void p4GroupModeKeepsExpandedChangelistsAcrossRefresh() {
		QTemporaryDir root;
		QVERIFY(root.isValid());
		const QString r = QFileInfo(root.path()).canonicalFilePath();
		const QString a = r + QStringLiteral("/a.sv");
		const QString b = r + QStringLiteral("/b.sv");
		writeText(a);
		writeText(b);

		FileTreePanel panel;
		QVERIFY(panel.setRootDirectory(r));
		svedit::p4::OpenedSnapshot snapshot;
		snapshot.ok = true;
		svedit::p4::OpenedFile inDefault;
		inDefault.depotPath = QStringLiteral("//depot/a.sv");
		inDefault.action = QStringLiteral("edit");
		inDefault.change = QStringLiteral("default");
		inDefault.defaultChange = true;
		svedit::p4::OpenedFile inChange = inDefault;
		inChange.depotPath = QStringLiteral("//depot/b.sv");
		inChange.change = QStringLiteral("58");
		snapshot.files = {inDefault, inChange};
		snapshot.localByDepot.insert(inDefault.depotPath, a);
		snapshot.localByDepot.insert(inChange.depotPath, b);
		// 不配 client：refreshP4Opened 走同步快照路径，用例不依赖本机 p4。
		panel.setP4OpenedSnapshot(snapshot);
		panel.setP4FilterActive(true);
		panel.resize(600, 400);
		panel.show();
		QVERIFY(QTest::qWaitForWindowExposed(&panel));
		QTreeView *view = panel.findChild<QTreeView *>(QStringLiteral("fileTreeView"));
		QVERIFY(view);
		QCOMPARE(view->model()->rowCount(), 2);

		const auto groupIndex = [view](const QString &change) -> QModelIndex {
			for (int row = 0; row < view->model()->rowCount(); ++row) {
				const QModelIndex group = view->model()->index(row, 0);
				if (group.data(Qt::UserRole + 4).toString() == change)
					return group;
			}
			return QModelIndex();
		};

		// 首次填充默认全部展开；随后模拟用户只留 default 展开、把 58 折叠。
		QVERIFY(view->isExpanded(groupIndex(QStringLiteral("default"))));
		QVERIFY(view->isExpanded(groupIndex(QStringLiteral("58"))));
		view->collapse(groupIndex(QStringLiteral("58")));
		view->setCurrentIndex(view->model()->index(0, 0,
			groupIndex(QStringLiteral("default"))));

		// 刷新途中的中间重建（读取中 / 空列表）不能把记住的展开位冲掉。
		svedit::p4::OpenedSnapshot empty;
		empty.ok = true;
		panel.setP4OpenedSnapshot(empty);
		QCOMPARE(view->model()->rowCount(), 1); // 占位行
		panel.setP4OpenedSnapshot(snapshot);

		QCOMPARE(view->model()->rowCount(), 2);
		QVERIFY2(view->isExpanded(groupIndex(QStringLiteral("default"))),
			"用户展开的 changelist 不该在刷新后被折叠");
		QVERIFY2(!view->isExpanded(groupIndex(QStringLiteral("58"))),
			"用户折叠的 changelist 不该在刷新后被展开");
		const QModelIndex current = view->currentIndex();
		QVERIFY(current.isValid() && current.parent().isValid());
		QCOMPARE(current.data(Qt::UserRole + 2).toString(), QStringLiteral("//depot/a.sv"));
	}

	void deleteDirectlyProtectsRootOpenAndP4Files() {
		QTemporaryDir root;
		QVERIFY(root.isValid());
		const QString r = QFileInfo(root.path()).canonicalFilePath();
		const QString file = r + QStringLiteral("/trash.sv");
		writeText(file);

		const QByteArray oldHome = qgetenv("HOME");
		const QByteArray oldXdg = qgetenv("XDG_DATA_HOME");
		QVERIFY(QDir().mkpath(r + QStringLiteral("/xdg")));
		qputenv("HOME", r.toLocal8Bit());
		qputenv("XDG_DATA_HOME", (r + QStringLiteral("/xdg")).toLocal8Bit());

		FileTreePanel panel;
		QVERIFY(panel.setRootDirectory(r));
		QString error;
		QCOMPARE(panel.deletePath(r, &error), false);
		QVERIFY2(error.contains(QStringLiteral("根目录")), qPrintable(error));

		panel.setOpenFiles(QStringList{file});
		QCOMPARE(panel.deletePath(file, &error), false);
		QVERIFY2(error.contains(QStringLiteral("打开")), qPrintable(error));

		panel.setOpenFiles({});
		panel.setP4StatusMap({{ file, svedit::p4::FileStatus::Edited }});
		QCOMPARE(panel.deletePath(file, &error), false);
		QVERIFY2(error.contains(QStringLiteral("Perforce")), qPrintable(error));

		panel.setP4StatusMap({});
		QVERIFY2(panel.deletePath(file, &error), qPrintable(error));
		QCOMPARE(QFile::exists(file), false);
		const QString dir = r + QStringLiteral("/dir");
		QVERIFY(QDir().mkpath(dir + QStringLiteral("/sub")));
		writeText(dir + QStringLiteral("/sub/b.sv"));
		QVERIFY2(panel.deletePath(dir, &error), qPrintable(error));
		QVERIFY(!QFileInfo::exists(dir));
		qputenv("HOME", oldHome);
		qputenv("XDG_DATA_HOME", oldXdg);
	}

	void renameRefusesOpenFilesAndBadNames() {
		QTemporaryDir root;
		QVERIFY(root.isValid());
		const QString r = QFileInfo(root.path()).canonicalFilePath();
		writeText(r + QStringLiteral("/open.sv"));

		FileTreePanel panel;
		QVERIFY(panel.setRootDirectory(r));
		panel.setOpenFiles(QStringList{r + QStringLiteral("/open.sv")});

		QString error;
		QCOMPARE(panel.renameTo(r + QStringLiteral("/open.sv"), QStringLiteral("renamed.sv"), &error), false);
		QVERIFY2(error.contains(QStringLiteral("已在标签")), qPrintable(error));

		QCOMPARE(panel.createFileNamed(r, QStringLiteral("../x.sv"), &error), false);
		QCOMPARE(panel.createFileNamed(r, QStringLiteral("sub/x.sv"), &error), false);
		QCOMPARE(panel.createFileNamed(r, QString(), &error), false);
	}

	void activationEmitsOnlyForFiles() {
		QTemporaryDir root;
		QVERIFY(root.isValid());
		const QString r = QFileInfo(root.path()).canonicalFilePath();
		writeText(r + QStringLiteral("/a.sv"));
		QDir().mkdir(r + QStringLiteral("/rtl"));

		FileTreePanel panel;
		QVERIFY(panel.setRootDirectory(r));
		panel.show();
		QVERIFY(QTest::qWaitForWindowExposed(&panel));

		QSignalSpy spy(&panel, &FileTreePanel::fileActivated);
		QTRY_VERIFY_WITH_TIMEOUT(panel.selectPath(r + QStringLiteral("/a.sv")), 3000);
		panel.activateCurrent();
		QCOMPARE(spy.count(), 1);
		QCOMPARE(spy.at(0).at(0).toString(), r + QStringLiteral("/a.sv"));

		QTRY_VERIFY_WITH_TIMEOUT(panel.selectPath(r + QStringLiteral("/rtl")), 3000);
		panel.activateCurrent();
		QCOMPARE(spy.count(), 1); // 目录不触发
	}

	void externalCreationAppearsAfterRefresh() {
		QTemporaryDir root;
		QVERIFY(root.isValid());
		const QString r = QFileInfo(root.path()).canonicalFilePath();
		FileTreePanel panel;
		QVERIFY(panel.setRootDirectory(r));

		// 绕过面板直接在磁盘上新建（模拟外部工具），刷新后应能定位到
		writeText(r + QStringLiteral("/external.sv"));
		panel.refresh();
		QTRY_VERIFY_WITH_TIMEOUT(panel.selectPath(r + QStringLiteral("/external.sv")), 3000);
	}

	// Qt 的 setRootPath 只把"上一个根"标脏，已展开子目录留在旧缓存里；跨机/NFS 写入
	// 又收不到 inotify。刷新必须重读屏上所有层级，并且不丢展开状态。
	void refreshReloadsExpandedSubdirectory() {
		QTemporaryDir root;
		QVERIFY(root.isValid());
		const QString r = QFileInfo(root.path()).canonicalFilePath();
		const QString sub = r + QStringLiteral("/rtl");
		QVERIFY(QDir().mkpath(sub));
		writeText(sub + QStringLiteral("/a.sv"));

		FileTreePanel panel;
		QVERIFY(panel.setRootDirectory(r));
		panel.show();
		QVERIFY(QTest::qWaitForWindowExposed(&panel));
		QTreeView *view = panel.findChild<QTreeView *>(QStringLiteral("fileTreeView"));
		QVERIFY(view);
		QTRY_VERIFY_WITH_TIMEOUT(panel.selectPath(sub), 3000);
		view->expand(view->currentIndex());
		QTRY_COMPARE_WITH_TIMEOUT(childNamesOf(view, QStringLiteral("rtl")).size(), 1, 3000);

		// 本机直接新建文件会被 QFileSystemWatcher 立刻通报，测不出缓存失效；
		// 把目录换一个新 inode（等价于跨机/NFS 写入）后 watcher 便指向旧目录了。
		QVERIFY(QFile::rename(sub, r + QStringLiteral("/rtl_old")));
		QVERIFY(QDir().mkpath(sub));
		writeText(sub + QStringLiteral("/a.sv"));
		const QString lateFile = sub + QStringLiteral("/external.sv");
		writeText(lateFile);
		QTest::qWait(300);

		panel.refresh();
		QTRY_VERIFY_WITH_TIMEOUT(
			childNamesOf(view, QStringLiteral("rtl")).contains(QStringLiteral("external.sv")), 4000);
		QVERIFY2(panel.selectPath(lateFile), qPrintable(QStringLiteral("刷新后未能定位 %1").arg(lateFile)));
	}

	void batchDeleteRemovesAllSelectedAndReportsFailures() {
		QTemporaryDir root;
		QVERIFY(root.isValid());
		const QString r = QFileInfo(root.path()).canonicalFilePath();
		writeText(r + QStringLiteral("/a.sv"));
		writeText(r + QStringLiteral("/b.sv"));
		writeText(r + QStringLiteral("/open.sv"));

		FileTreePanel panel;
		QVERIFY(panel.setRootDirectory(r));
		panel.setOpenFiles(QStringList{r + QStringLiteral("/open.sv")});

		QStringList failed;
		QString error;
		const int removed = panel.deletePaths(QStringList{r + QStringLiteral("/a.sv"),
			r + QStringLiteral("/b.sv"), r + QStringLiteral("/open.sv")}, &failed, &error);
		QCOMPARE(removed, 2);
		QCOMPARE(failed.size(), 1);
		if (!failed.isEmpty())
			QCOMPARE(failed.at(0), r + QStringLiteral("/open.sv"));
		QVERIFY2(error.contains(QStringLiteral("打开")), qPrintable(error));
		QVERIFY(!QFile::exists(r + QStringLiteral("/a.sv")));
		QVERIFY(!QFile::exists(r + QStringLiteral("/b.sv")));
		QVERIFY(QFile::exists(r + QStringLiteral("/open.sv")));

		// 父目录和子项同时选中：子项随父目录一起消失，不该报成删除失败
		const QString sub = r + QStringLiteral("/sub");
		QVERIFY(QDir().mkpath(sub));
		writeText(sub + QStringLiteral("/c.sv"));
		failed.clear();
		error.clear();
		QCOMPARE(panel.deletePaths(QStringList{sub, sub + QStringLiteral("/c.sv")},
			&failed, &error), 1);
		QVERIFY(failed.isEmpty());
		QVERIFY(!QFileInfo::exists(sub));
	}

	// 键盘三键与右键菜单同源：Ctrl+C/Ctrl+V 走整份选中，Del 只问一次再删全部。
	void keyboardShortcutsMatchContextMenuSemantics() {
		QTemporaryDir root;
		QVERIFY(root.isValid());
		const QString r = QFileInfo(root.path()).canonicalFilePath();
		const QString src = r + QStringLiteral("/src");
		const QString dst = r + QStringLiteral("/dst");
		QVERIFY(QDir().mkpath(src));
		QVERIFY(QDir().mkpath(dst));
		writeText(src + QStringLiteral("/a.sv"));
		writeText(src + QStringLiteral("/b.sv"));

		FileTreePanel panel;
		QVERIFY(panel.setRootDirectory(r));
		panel.show();
		QVERIFY(QTest::qWaitForWindowExposed(&panel));
		QTreeView *view = panel.findChild<QTreeView *>(QStringLiteral("fileTreeView"));
		QVERIFY(view);
		QTRY_VERIFY_WITH_TIMEOUT(panel.selectPath(src), 3000);
		view->expand(view->currentIndex());
		QTRY_COMPARE_WITH_TIMEOUT(childNamesOf(view, QStringLiteral("src")).size(), 2, 4000);

		auto *clip = QApplication::clipboard();
		clip->clear();
		const QModelIndex a = childIndexByName(view, QStringLiteral("src"), QStringLiteral("a.sv"));
		const QModelIndex b = childIndexByName(view, QStringLiteral("src"), QStringLiteral("b.sv"));
		QVERIFY(a.isValid() && b.isValid());
		view->setCurrentIndex(a);
		view->selectionModel()->select(b, QItemSelectionModel::Select | QItemSelectionModel::Rows);
		QCOMPARE(view->selectionModel()->selectedRows(0).size(), 2);
		QTest::keyClick(view, Qt::Key_C, Qt::ControlModifier);
		QStringList copied;
		for (const QUrl &url : clip->mimeData()->urls())
			copied << url.toLocalFile();
		QVERIFY2(copied.contains(src + QStringLiteral("/a.sv"))
			&& copied.contains(src + QStringLiteral("/b.sv")),
			qPrintable(QStringLiteral("Ctrl+C 要放进整份选中：%1").arg(copied.join(QStringLiteral("、")))));

		// Ctrl+V 以当前项所在目录为目标：光标在 dst 上就粘贴进 dst，且不改源
		QTRY_VERIFY_WITH_TIMEOUT(panel.selectPath(dst), 3000);
		QTest::keyClick(view, Qt::Key_V, Qt::ControlModifier);
		QVERIFY2(QFile::exists(dst + QStringLiteral("/a.sv")), "Ctrl+V 应粘贴全部复制项");
		QTRY_VERIFY_WITH_TIMEOUT(QFile::exists(dst + QStringLiteral("/b.sv")), 4000);
		QVERIFY(QFile::exists(src + QStringLiteral("/a.sv")));

		view->expand(view->currentIndex());
		QTRY_COMPARE_WITH_TIMEOUT(childNamesOf(view, QStringLiteral("dst")).size(), 2, 4000);
		const QModelIndex da = childIndexByName(view, QStringLiteral("dst"), QStringLiteral("a.sv"));
		const QModelIndex db = childIndexByName(view, QStringLiteral("dst"), QStringLiteral("b.sv"));
		QVERIFY(da.isValid() && db.isValid());
		view->setCurrentIndex(da);
		view->selectionModel()->select(db, QItemSelectionModel::Select | QItemSelectionModel::Rows);
		int confirmations = 0;
		QTimer::singleShot(0, this, [&confirmations] {
			auto *box = qobject_cast<QMessageBox *>(QApplication::activeModalWidget());
			if (!box || !box->button(QMessageBox::Yes))
				return;
			++confirmations;
			box->button(QMessageBox::Yes)->click();
		});
		QTest::keyClick(view, Qt::Key_Delete);
		QTRY_VERIFY_WITH_TIMEOUT(!QFile::exists(dst + QStringLiteral("/a.sv")), 4000);
		QVERIFY2(!QFile::exists(dst + QStringLiteral("/b.sv")), "Del 要删掉整份选中");
		QCOMPARE(confirmations, 1);

		// 快捷键只绑在树上：焦点在筛选框时 Ctrl+C 不能被文件树抢走
		clip->setText(QStringLiteral("keep-me"));
		auto *filter = panel.findChild<QLineEdit *>(QStringLiteral("fileTreeFilter"));
		QVERIFY(filter);
		filter->setFocus();
		QTest::keyClick(filter, Qt::Key_C, Qt::ControlModifier);
		QCOMPARE(clip->text(), QStringLiteral("keep-me"));

		// 回收站视图里三键必须无效：那里的右键菜单本来就不提供删除/复制/粘贴
		const QByteArray oldHome = qgetenv("HOME");
		const QByteArray oldXdg = qgetenv("XDG_DATA_HOME");
		const QString dataHome = r + QStringLiteral("/xdg");
		qputenv("HOME", r.toLocal8Bit());
		qputenv("XDG_DATA_HOME", dataHome.toLocal8Bit());
		const QString trashFiles = dataHome + QStringLiteral("/Trash/files");
		QVERIFY(QDir().mkpath(trashFiles));
		QVERIFY(QDir().mkpath(dataHome + QStringLiteral("/Trash/info")));
		writeText(trashFiles + QStringLiteral("/gone.txt"), "gone");
		writeText(trashFiles + QStringLiteral("/gone2.txt"), "gone2");
		QString error;
		QVERIFY2(panel.switchToTrash(&error), qPrintable(error));
		// 真正选中回收站里的两项，否则"没有删除"可能只是因为没选中
		QTRY_VERIFY_WITH_TIMEOUT(
			dirIndexByName(view, QStringLiteral("gone2.txt")).isValid(), 4000);
		const QModelIndex first = dirIndexByName(view, QStringLiteral("gone.txt"));
		const QModelIndex second = dirIndexByName(view, QStringLiteral("gone2.txt"));
		QVERIFY(first.isValid() && second.isValid());
		view->setCurrentIndex(first);
		view->selectionModel()->select(second,
			QItemSelectionModel::Select | QItemSelectionModel::Rows);
		QCOMPARE(view->selectionModel()->selectedRows(0).size(), 2);
		QTest::keyClick(view, Qt::Key_C, Qt::ControlModifier);
		QTest::keyClick(view, Qt::Key_V, Qt::ControlModifier);
		QTest::keyClick(view, Qt::Key_Delete);
		QVERIFY(QApplication::activeModalWidget() == nullptr);
		QVERIFY(QFile::exists(trashFiles + QStringLiteral("/gone.txt")));
		QVERIFY(QFile::exists(trashFiles + QStringLiteral("/gone2.txt")));
		QCOMPARE(clip->text(), QStringLiteral("keep-me"));
		panel.switchToWorkspace();
		qputenv("HOME", oldHome);
		qputenv("XDG_DATA_HOME", oldXdg);
	}

	void windowActivationReloadsAfterThrottle() {
		QTemporaryDir root;
		QVERIFY(root.isValid());
		const QString r = QFileInfo(root.path()).canonicalFilePath();
		const QString sub = r + QStringLiteral("/rtl");
		QVERIFY(QDir().mkpath(sub));
		writeText(sub + QStringLiteral("/a.sv"));

		FileTreePanel panel;
		QVERIFY(panel.setRootDirectory(r));
		panel.show();
		QVERIFY(QTest::qWaitForWindowExposed(&panel));
		QTreeView *view = panel.findChild<QTreeView *>(QStringLiteral("fileTreeView"));
		QVERIFY(view);
		QTRY_VERIFY_WITH_TIMEOUT(panel.selectPath(sub), 3000);
		view->expand(view->currentIndex());
		QTRY_COMPARE_WITH_TIMEOUT(childNamesOf(view, QStringLiteral("rtl")).size(), 1, 3000);

		// 模型换新 = 重读了一次目录；用它来观察激活有没有触发重读
		QSignalSpy reload(view->model(), &QAbstractItemModel::modelReset);
		writeText(sub + QStringLiteral("/late.sv"));
		QEvent activate(QEvent::WindowActivate);
		QApplication::sendEvent(panel.window(), &activate);
		QCOMPARE(reload.count(), 0); // 刚重读过，节流窗口内不再重建

		QTest::qWait(2100);
		QApplication::sendEvent(panel.window(), &activate);
		QTRY_COMPARE_WITH_TIMEOUT(reload.count(), 1, 4000);
		QTRY_VERIFY_WITH_TIMEOUT(
			childNamesOf(view, QStringLiteral("rtl")).contains(QStringLiteral("late.sv")), 4000);
	}

	void locatorRefusesOutsidePaths() {
		QTemporaryDir root;
		QTemporaryDir outside;
		QVERIFY(root.isValid() && outside.isValid());
		const QString r = QFileInfo(root.path()).canonicalFilePath();
		writeText(outside.path() + QStringLiteral("/x.sv"));

		FileTreePanel panel;
		QVERIFY(panel.setRootDirectory(r));
		QCOMPARE(panel.selectPath(outside.path() + QStringLiteral("/x.sv")), false);
	}
};

QTEST_MAIN(TestFileTree)
#include "tst_file_tree.moc"
