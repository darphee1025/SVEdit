// 候选窗定位验收（AT-15 第 4 项）：贴边翻转与夹取，不越出可用屏幕。
#include "input/CandidatePopup.h"

#include <QSet>
#include <QtTest>

using svedit::CandidatePopup;

class TestCandidatePopup : public QObject {
	Q_OBJECT

private slots:
	void flipsAboveWhenCaretNearBottom() {
		CandidatePopup popup;
		popup.setContent(QStringLiteral("nihao"),
			{{QStringLiteral("你好"), QStringLiteral("ni hao"), 700}}, 0);
		const QRect available(0, 0, 1920, 1080);
		const QRect caret(800, 1040, 2, 20); // 底部附近
		popup.placeNear(caret, available);
		QVERIFY2(popup.y() < caret.top(), qPrintable(QString::number(popup.y())));
		QVERIFY(popup.geometry().bottom() <= available.bottom());
	}

	void staysBelowWhenRoomExists() {
		CandidatePopup popup;
		popup.setContent(QStringLiteral("ni"),
			{{QStringLiteral("你"), QStringLiteral("ni"), 900}}, 0);
		const QRect available(0, 0, 1920, 1080);
		const QRect caret(400, 200, 2, 20);
		popup.placeNear(caret, available);
		QVERIFY(popup.y() > caret.top());
	}

	void clampsAtRightEdge() {
		CandidatePopup popup;
		popup.setContent(QStringLiteral("zhongwen"),
			{{QStringLiteral("中文"), QStringLiteral("zhong wen"), 500}}, 0);
		const QRect available(0, 0, 1920, 1080);
		const QRect caret(1900, 300, 2, 20); // 右边缘
		popup.placeNear(caret, available);
		QVERIFY2(popup.geometry().right() <= available.right(), qPrintable(QString::number(popup.x())));
		QVERIFY(popup.x() >= available.left());
	}

	void clampsInsideTinyAvailableArea() {
		CandidatePopup popup;
		popup.setContent(QStringLiteral("shurufa"),
			{{QStringLiteral("输入法"), QStringLiteral("shu ru fa"), 100}}, 0);
		const QRect available(100, 100, 120, 60); // 比窗口还小
		const QRect caret(110, 130, 2, 20);
		popup.placeNear(caret, available);
		QVERIFY(popup.x() >= available.left());
		QVERIFY(popup.y() >= available.top());
	}

	void hiddenPopupDoesNotMove() {
		CandidatePopup popup;
		popup.move(10, 10);
		const QRect before = popup.geometry();
		popup.placeNear(QRect(500, 500, 2, 20), QRect(0, 0, 800, 600));
		QCOMPARE(popup.geometry(), before);
	}

	void offersDistinctLightAndDarkThemes() {
		const QVector<svedit::CandidateTheme> &all = svedit::candidateThemes();
		QVERIFY(all.size() >= 4);
		QSet<QString> ids;
		QSet<QRgb> backgrounds;
		bool hasLight = false;
		bool hasDark = false;
		for (const svedit::CandidateTheme &theme : all) {
			QVERIFY(!theme.id.isEmpty());
			QVERIFY(!theme.title.isEmpty());
			ids.insert(theme.id);
			backgrounds.insert(theme.colors.background.rgb());
			if (theme.colors.background.lightness() > 160)
				hasLight = true;
			else
				hasDark = true;
		}
		QCOMPARE(ids.size(), all.size());
		QCOMPARE(backgrounds.size(), all.size());
		QVERIFY(hasLight);
		QVERIFY(hasDark);

		// 未知 id 回落到第一套主题，不允许出现未初始化的颜色
		QCOMPARE(svedit::candidateThemeById(QStringLiteral("missing")).id, all.first().id);

		CandidatePopup popup;
		popup.setThemeColors(all.last().colors);
		popup.setContent(QStringLiteral("ni"),
			{{QStringLiteral("你"), QStringLiteral("ni"), 900}}, 0);
		QVERIFY(popup.isVisible());
	}

	void qingfengThemeKeepsItsOwnVisualRules() {
		const svedit::CandidateTheme &theme = svedit::candidateThemeById(QStringLiteral("qingfeng"));
		QCOMPARE(theme.title, QStringLiteral("清风"));
		QCOMPARE(theme.colors.radius, 12);
		QVERIFY(!theme.colors.showPageNumber);
		QVERIFY(theme.colors.selectedBackground.isValid());
		QVERIFY(theme.colors.selectedBackground.alpha() < theme.colors.background.alpha());
		QVERIFY(theme.colors.separator.isValid());
		QCOMPARE(svedit::candidateThemeById(QStringLiteral("glass")).id, QStringLiteral("glass"));

		CandidatePopup popup;
		popup.setThemeColors(theme.colors);
		popup.setContent(QStringLiteral("nihao"),
			{{QStringLiteral("你好"), QStringLiteral("ni hao"), 700},
			 {QStringLiteral("拟好"), QStringLiteral("ni hao"), 600}}, 0);
		QVERIFY(!popup.grab().isNull());
	}

	void clickingCandidateUsesAbsolutePageIndex() {
		CandidatePopup popup;
		QVector<svedit::PinyinEngine::Candidate> candidates;
		for (int i = 0; i < 12; ++i)
			candidates.append({QStringLiteral("词%1").arg(i), QStringLiteral("ci"), 100});
		popup.setContent(QStringLiteral("ci|"), candidates, 1);
		QSignalSpy spy(&popup, &CandidatePopup::candidateActivated);
		const int height = popup.fontMetrics().height();
		QTest::mouseClick(&popup, Qt::LeftButton, Qt::NoModifier,
			QPoint(18, 6 + height + 4 + qMax(22, height + 8) / 2));
		QCOMPARE(spy.size(), 1);
		QCOMPARE(spy.first().at(0).toInt(), 9);
		QCOMPARE(popup.focusPolicy(), Qt::NoFocus);
		QVERIFY(popup.windowFlags().testFlag(Qt::WindowDoesNotAcceptFocus));
	}

	void reselectActionAndStaleClickAreSafe() {
		CandidatePopup popup;
		const QVector<svedit::PinyinEngine::Candidate> candidates = {
			{QStringLiteral("窗口"), QStringLiteral("chuangkou"), 100}};
		popup.setContent(QStringLiteral("复位释放  |chuangkou"), candidates, 0);
		QSignalSpy previous(&popup, &CandidatePopup::previousSegmentRequested);
		QTest::mouseClick(&popup, Qt::LeftButton, Qt::NoModifier,
			QPoint(popup.width() - 20, popup.height() - 12));
		QCOMPARE(previous.size(), 1);
		QSignalSpy selected(&popup, &CandidatePopup::candidateActivated);
		const int height = popup.fontMetrics().height();
		const QPoint item(18, 6 + height + 4 + qMax(22, height + 8) / 2);
		QTest::mousePress(&popup, Qt::LeftButton, Qt::NoModifier, item);
		popup.setContent(QStringLiteral("chuang|"), candidates, 0);
		QTest::mouseRelease(&popup, Qt::LeftButton, Qt::NoModifier, item);
		QCOMPARE(selected.size(), 0);
	}

	void longPreeditDoesNotExpandBeyondScreen() {
		CandidatePopup popup;
		popup.setContent(QString(1000, QLatin1Char('a')) + QStringLiteral("|"), {}, 0);
		const QRect available(0, 0, 300, 200);
		popup.placeNear(QRect(250, 140, 2, 18), available);
		QVERIFY(popup.width() <= available.width());
		QVERIFY(popup.geometry().right() <= available.right());
		QVERIFY(!popup.grab().isNull());
	}
};

QTEST_MAIN(TestCandidatePopup)
#include "tst_candidate_popup.moc"
