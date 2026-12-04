// 路径/层次导航条测试：文件面包屑、层次段、模式切换与进入/向上/复制信号；
// 面包屑尺寸按样式留白给足，避免标签被省略成「d…a」。
#include "app/PathBar.h"

#include <QFontMetrics>
#include <QLabel>
#include <QMenu>
#include <QScrollBar>
#include <QSignalSpy>
#include <QToolButton>
#include <QtTest>

using svedit::PathBar;

namespace {

QToolButton *buttonWithText(const PathBar &bar, const QString &text) {
	for (QToolButton *button : bar.findChildren<QToolButton *>()) {
		if (button->text() == text)
			return button;
	}
	return nullptr;
}

QVector<QToolButton *> crumbButtons(PathBar &bar) {
	QVector<QToolButton *> result;
	for (QToolButton *button : bar.findChildren<QToolButton *>()) {
		if (button->text().isEmpty() || button->text() == QStringLiteral("复制")
			|| button->text() == QStringLiteral("路径")
			|| button->text() == QStringLiteral("层次")
			|| button->text() == QStringLiteral("向上")
			|| button->text() == QStringLiteral("进入"))
			continue;
		result.append(button);
	}
	return result;
}

} // namespace

class TestPathBar : public QObject {
	Q_OBJECT

private slots:
	void fileCrumbsEmitDirectoryAndFileActivation() {
		PathBar bar;
		QSignalSpy directorySpy(&bar, &PathBar::directoryActivated);
		QSignalSpy fileSpy(&bar, &PathBar::fileActivated);
		bar.setFilePath(QStringLiteral("/tmp/demo/top.sv"));

		QToolButton *tmp = buttonWithText(bar, QStringLiteral("tmp"));
		QVERIFY(tmp);
		tmp->click();
		QCOMPARE(directorySpy.size(), 1);
		QCOMPARE(directorySpy.at(0).at(0).toString(), QStringLiteral("/tmp"));

		QToolButton *file = buttonWithText(bar, QStringLiteral("top.sv"));
		QVERIFY(file);
		file->click();
		QCOMPARE(fileSpy.size(), 1);
		QCOMPARE(fileSpy.at(0).at(0).toString(), QStringLiteral("/tmp/demo/top.sv"));
	}

	void rootCrumbSwitchesToRootDirectory() {
		PathBar bar;
		QSignalSpy directorySpy(&bar, &PathBar::directoryActivated);
		bar.setFilePath(QStringLiteral("/home/demo/a.sv"));
		QToolButton *root = buttonWithText(bar, QStringLiteral("/"));
		QVERIFY(root);
		root->click();
		QCOMPARE(directorySpy.size(), 1);
		QCOMPARE(directorySpy.at(0).at(0).toString(), QStringLiteral("/"));
	}

	void fileCrumbsUseSlashAndStayLeftAligned() {
		PathBar bar;
		bar.setFilePath(QStringLiteral("/tmp/demo/top.sv"));
		bar.resize(800, 80);
		bar.show();
		QWidget *view = bar.findChild<QWidget *>(QStringLiteral("crumbView"));
		QVERIFY(view);
		QToolButton *tmp = buttonWithText(bar, QStringLiteral("tmp"));
		QToolButton *demo = buttonWithText(bar, QStringLiteral("demo"));
		QToolButton *file = buttonWithText(bar, QStringLiteral("top.sv"));
		QVERIFY(tmp);
		QVERIFY(demo);
		QVERIFY(file);
		QTRY_VERIFY(file->isVisible());
		auto gap = [&](QWidget *left, QWidget *right) {
			const QRect leftRect(left->mapTo(view, QPoint(0, 0)), left->size());
			const QRect rightRect(right->mapTo(view, QPoint(0, 0)), right->size());
			return rightRect.left() - leftRect.right();
		};
		// 靠左排列时段间只隔一个 "/" 标签；分散对齐会把间距拉大成数百像素。
		QVERIFY2(gap(tmp, demo) < 14, "路径段应紧贴分隔符");
		QVERIFY2(gap(demo, file) < 14, "路径段应紧贴分隔符");
		int slashes = 0;
		for (QLabel *label : bar.findChildren<QLabel *>()) {
			if (label->text() == QStringLiteral("/"))
				++slashes;
		}
		// /tmp/demo/top.sv：根段本身是 /，只应有 tmp/demo、demo/top.sv 两个分隔符。
		QCOMPARE(slashes, 2);
	}

	void hierarchyCrumbsUseDotsAndStayLeftAligned() {
		PathBar bar;
		bar.setHierarchy({ QStringLiteral("top"), QStringLiteral("u_sub"),
			QStringLiteral("u_leaf") }, {}, 2);
		bar.setMode(PathBar::Mode::Hierarchy);
		bar.resize(800, 80);
		bar.show();
		QWidget *view = bar.findChild<QWidget *>(QStringLiteral("crumbView"));
		QVERIFY(view);
		QToolButton *root = buttonWithText(bar, QStringLiteral("top"));
		QToolButton *sub = buttonWithText(bar, QStringLiteral("u_sub"));
		QToolButton *leaf = buttonWithText(bar, QStringLiteral("u_leaf"));
		QVERIFY(root);
		QVERIFY(sub);
		QVERIFY(leaf);
		QTRY_VERIFY(leaf->isVisible());
		auto gap = [&](QWidget *left, QWidget *right) {
			const QRect leftRect(left->mapTo(view, QPoint(0, 0)), left->size());
			const QRect rightRect(right->mapTo(view, QPoint(0, 0)), right->size());
			return rightRect.left() - leftRect.right();
		};
		QVERIFY2(gap(root, sub) < 14, "层次段应紧贴分隔符");
		QVERIFY2(gap(sub, leaf) < 14, "层次段应紧贴分隔符");
		int dots = 0;
		for (QLabel *label : bar.findChildren<QLabel *>()) {
			if (label->text() == QStringLiteral("."))
				++dots;
			QVERIFY(label->text() != QStringLiteral("/"));
		}
		QCOMPARE(dots, 2);
	}

	void emptyPathShowsPlaceholder() {
		PathBar bar;
		bar.setFilePath(QString());
		QToolButton *placeholder =
			buttonWithText(bar, QStringLiteral("（未打开文件）"));
		QVERIFY(placeholder);
		QVERIFY(!placeholder->isEnabled() || placeholder->cursor().shape() == Qt::ArrowCursor);
	}

	void modeButtonTogglesBetweenFileAndHierarchy() {
		PathBar bar;
		QSignalSpy modeSpy(&bar, &PathBar::modeChanged);
		QCOMPARE(bar.mode(), PathBar::Mode::File);
		QToolButton *mode = buttonWithText(bar, QStringLiteral("路径"));
		QVERIFY(mode);
		mode->click();
		QCOMPARE(bar.mode(), PathBar::Mode::Hierarchy);
		QCOMPARE(modeSpy.size(), 1);
		QCOMPARE(modeSpy.at(0).at(0).value<PathBar::Mode>(), PathBar::Mode::Hierarchy);
		QVERIFY(buttonWithText(bar, QStringLiteral("层次")));
		buttonWithText(bar, QStringLiteral("层次"))->click();
		QCOMPARE(bar.mode(), PathBar::Mode::File);
		QCOMPARE(modeSpy.size(), 2);
	}

	void hierarchySegmentsEmitIndexesAndKeepActiveBold() {
		PathBar bar;
		QSignalSpy segmentSpy(&bar, &PathBar::hierarchySegmentActivated);
		bar.setHierarchy({ QStringLiteral("top"), QStringLiteral("u_sub : submod") },
			{ QStringLiteral("定义：top.sv:3"), QStringLiteral("例化：top.sv:11") }, 1);
		bar.setMode(PathBar::Mode::Hierarchy);

		QToolButton *top = buttonWithText(bar, QStringLiteral("top"));
		QVERIFY(top);
		QVERIFY(top->toolTip().contains(QStringLiteral("top.sv:3")));
		QToolButton *instance = buttonWithText(bar, QStringLiteral("u_sub : submod"));
		QVERIFY(instance);
		QVERIFY(instance->font().bold()); // active segment

		top->click();
		QCOMPARE(segmentSpy.size(), 1);
		QCOMPARE(segmentSpy.at(0).at(0).toInt(), 0);
		instance->click();
		QCOMPARE(segmentSpy.size(), 2);
		QCOMPARE(segmentSpy.at(1).at(0).toInt(), 1);
	}

	void navigationButtonsEmitAndHonourEnabledState() {
		PathBar bar;
		QSignalSpy upSpy(&bar, &PathBar::upRequested);
		QSignalSpy enterSpy(&bar, &PathBar::enterRequested);
		QToolButton *up = buttonWithText(bar, QStringLiteral("向上"));
		QToolButton *enter = buttonWithText(bar, QStringLiteral("进入"));
		QVERIFY(up);
		QVERIFY(enter);
		// 文件模式不显示层次用的向上/进入。
		QVERIFY(up->isHidden());
		QVERIFY(enter->isHidden());
		bar.setMode(PathBar::Mode::Hierarchy);
		QVERIFY(!up->isHidden());
		QVERIFY(!enter->isHidden());
		QVERIFY(up->toolTip().contains(QStringLiteral("例化")));

		QVERIFY(!up->isEnabled());
		QVERIFY(!enter->isEnabled());
		bar.setNavigationEnabled(true, true);
		up->click();
		enter->click();
		QCOMPARE(upSpy.size(), 1);
		QCOMPARE(enterSpy.size(), 1);
	}

	void copyButtonEmitsAndCopyTextIsStoredSeparately() {
		PathBar bar;
		QSignalSpy copySpy(&bar, &PathBar::copyRequested);
		bar.setCopyText(QStringLiteral("top / u_sub : submod"));
		QCOMPARE(bar.copyText(), QStringLiteral("top / u_sub : submod"));
		QToolButton *copy = buttonWithText(bar, QStringLiteral("复制"));
		QVERIFY(copy);
		copy->click();
		QCOMPARE(copySpy.size(), 1);
	}

	void longPathStaysSingleLineAndScrollsHorizontally() {
		PathBar bar;
		bar.setFilePath(QStringLiteral(
			"/tmp/very_long_top_directory/block_name/level_three/level_four/"
			"level_five/final_file.sv"));
		bar.resize(420, 80);
		bar.show();
		QWidget *view = bar.findChild<QWidget *>(QStringLiteral("crumbView"));
		QWidget *host = bar.findChild<QWidget *>(QStringLiteral("crumbHost"));
		QScrollBar *hbar = bar.findChild<QScrollBar *>(QStringLiteral("crumbScrollBar"));
		QVERIFY(view);
		QVERIFY(host);
		QVERIFY(hbar);
		QTRY_VERIFY(hbar->maximum() > hbar->minimum());
		QVERIFY(!hbar->isVisible()); // 只保留滚轮滚动，不额外占一行
		QVERIFY(bar.minimumSizeHint().height() < 40);
		QToolButton *file = buttonWithText(bar, QStringLiteral("final_file.sv"));
		QVERIFY(file);
		QVERIFY(file->parentWidget() == host);
		auto horizontallyVisible = [&](QWidget *item) {
			const QRect rect(item->mapTo(view, QPoint(0, 0)), item->size());
			return rect.left() >= view->rect().left() && rect.right() <= view->rect().right();
		};
		QTRY_VERIFY_WITH_TIMEOUT(horizontallyVisible(file), 1000);

		hbar->setValue(hbar->minimum());
		QToolButton *root = buttonWithText(bar, QStringLiteral("/"));
		QVERIFY(root);
		QTRY_VERIFY_WITH_TIMEOUT(horizontallyVisible(root), 1000);
	}

	void submoduleArrowOffersChildren() {
		PathBar bar;
		QSignalSpy spy(&bar, &PathBar::submoduleActivated);
		bar.setSubmodules({QStringLiteral("u0 : sub")}, {QStringLiteral("定义：sub.sv:3")});
		bar.setHierarchy({QStringLiteral("top"), QStringLiteral("u0 : sub")}, {}, 1);
		bar.setMode(PathBar::Mode::Hierarchy);
		bar.show();
		QTest::qWait(10);
		auto *button = bar.findChild<QToolButton *>(QStringLiteral("submoduleArrow"));
		QVERIFY(button);
		QVERIFY(button->isVisible());
		QVERIFY(button->menu());
		QCOMPARE(button->menu()->actions().size(), 1);
		QCOMPARE(button->parentWidget(),
			bar.findChild<QWidget *>(QStringLiteral("crumbHost")));
		button->menu()->actions().first()->trigger();
		QCOMPARE(spy.size(), 1);
		QCOMPARE(spy.at(0).at(0).toInt(), 0);

		PathBar empty;
		empty.setMode(PathBar::Mode::Hierarchy);
		empty.setSubmodules({}, {});
		QVERIFY(!empty.findChild<QToolButton *>(QStringLiteral("submoduleArrow")));
	}

	/// 修复前 sizeHint = 文字宽 + 1，QSS 的 QToolButton 内边距/边框没有算进去，
	/// 样式于是把每段都省略成「d…a」。这里钉住「尺寸比文字宽出样式留白」。
	void crumbsKeepRoomForStylePadding() {
		PathBar bar;
		bar.resize(1400, 30);
		bar.setFilePath(
			QStringLiteral("/proj/work/sim/design/rtl/blk_a/SOC/SOC_TOP.v"));
		bar.show();
		QTest::qWait(30);
		const QVector<QToolButton *> crumbs = crumbButtons(bar);
		QVERIFY2(crumbs.size() >= 8, qPrintable(QString::number(crumbs.size())));
		for (QToolButton *button : crumbs) {
			const int textWidth = button->fontMetrics().horizontalAdvance(button->text());
			QVERIFY2(button->width() >= textWidth + 8,
				qPrintable(QStringLiteral("路径段「%1」宽 %2 只比文字 %3 多一点，样式会把它省略")
					.arg(button->text()).arg(button->width()).arg(textWidth)));
			QVERIFY2(button->sizeHint().width() >= textWidth + 8,
				qPrintable(QStringLiteral("路径段「%1」的 sizeHint 没有含样式留白")
					.arg(button->text())));
		}
	}

	/// 段落尺寸随字号一起长：换字体后不会按旧字宽画新字。
	void crumbsFollowFontChanges() {
		PathBar bar;
		bar.resize(1400, 30);
		bar.setFilePath(QStringLiteral("/proj/work/sim/design/rtl/blk_a/SOC/SOC_TOP.v"));
		bar.show();
		QTest::qWait(30);
		QFont font = bar.font();
		font.setPointSizeF(font.pointSizeF() + 4.0);
		bar.setFont(font);
		for (QWidget *child : bar.findChildren<QWidget *>())
			child->setFont(font);
		QTest::qWait(30);
		for (QToolButton *button : crumbButtons(bar)) {
			const int textWidth = button->fontMetrics().horizontalAdvance(button->text());
			QVERIFY2(button->width() >= textWidth + 8,
				qPrintable(QStringLiteral("换字体后「%1」宽 %2 / 文字 %3")
					.arg(button->text()).arg(button->width()).arg(textWidth)));
		}
	}
};

QTEST_MAIN(TestPathBar)
#include "tst_path_bar.moc"
