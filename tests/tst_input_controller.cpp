// 输入状态机验收：覆盖目标计划 5.3 的规则与 AT-14/AT-15 的可自动化部分。
#include "input/PinyinEngine.h"
#include "input/PinyinUserStore.h"
#include "input/TextInputController.h"
#include "resources/ResourcePaths.h"

#include <QElapsedTimer>
#include <QFile>
#include <QTemporaryDir>
#include <QEvent>
#include <QKeyEvent>
#include <QString>
#include <QStringList>
#include <QtTest>

#include <algorithm>

using svedit::PinyinEngine;
using svedit::TextInputController;

namespace {

class MockTarget : public svedit::TextTarget {
public:
	bool insertCommittedText(const QString &text) override {
		if (!acceptsCommit)
			return false;
		commits << text;
		return true;
	}
	bool hasMultipleCarets() const override { return multipleCarets; }
	bool allowsLearning() const override { return learningAllowed; }
	void showNotice(const QString &message) override { notices << message; }

	QStringList commits;
	QStringList notices;
	bool multipleCarets = false;
	bool acceptsCommit = true;
	bool learningAllowed = true;
};

bool press(TextInputController &controller, MockTarget &target, int key,
	const QString &text, Qt::KeyboardModifiers modifiers = Qt::NoModifier) {
	QKeyEvent event(QEvent::KeyPress, key, modifiers, text);
	return controller.filterKeyPress(&event, &target);
}

void type(TextInputController &controller, MockTarget &target, const QString &text) {
	for (QChar ch : text)
		press(controller, target, ch == QLatin1Char('\'') ? Qt::Key_Apostrophe : ch.toUpper().unicode(), QString(ch));
}

bool selectWord(TextInputController &controller, MockTarget &target, const QString &word) {
	for (int i = 0; i < controller.candidates().size(); ++i) {
		if (controller.candidates().at(i).word == word)
			return controller.selectCandidate(i, &target);
	}
	return false;
}

bool loadShorthandDictionary(PinyinEngine &engine, const QTemporaryDir &dir) {
	QFile file(dir.filePath(QStringLiteral("shorthand.tsv")));
	if (!file.open(QIODevice::WriteOnly))
		return false;
	file.write(QStringLiteral("时间\tshi jian\t500\n时钟\tshi zhong\t600\n约束\tyue shu\t400\n"
		"时钟约束\tshi zhong yue shu\t800\n中文\tzhong wen\t500\n"
		"时\tshi\t100\n钟\tzhong\t100\n约\tyue\t100\n束\tshu\t100\n中\tzhong\t100\n文\twen\t100\n").toUtf8());
	file.close();
	return engine.loadDictionary(file.fileName());
}

bool loadCompositionDictionary(PinyinEngine &engine, const QTemporaryDir &dir) {
	QFile file(dir.filePath(QStringLiteral("mini.tsv")));
	if (!file.open(QIODevice::WriteOnly))
		return false;
	file.write(QStringLiteral("复位\tfu wei\t1000\n释放\tshi fang\t1000\n窗口\tchuang kou\t1000\n"
		"复\tfu\t100\n位\twei\t100\n释\tshi\t100\n放\tfang\t100\n"
		"窗\tchuang\t100\n口\tkou\t100\n西\txi\t100\n安\tan\t100\n先\txian\t100\n").toUtf8());
	file.close();
	return engine.loadDictionary(file.fileName());
}

} // namespace

class TestInputController : public QObject {
	Q_OBJECT

private:
	PinyinEngine m_engine;

private slots:
	void initTestCase() {
		const QString path = QStringLiteral(SVEDIT_SOURCE_RESOURCE_DIR)
			+ QStringLiteral("/data/pinyin_prototype.tsv");
		QString error;
		QVERIFY2(m_engine.loadDictionary(path, &error), qPrintable(error));
		QCOMPARE(m_engine.entryCount() > 100, true);
	}

	// 控制器不再有“内置英文模式”：英文由基础键盘提供，关闭内置拼音时控件根本不会调用这里。
	// 因此取消预编辑（关开关/失焦）的语义必须单独锁住：不提交、不写文档、要有反馈。
	void resetPreeditCancelsWithoutCommitting() {
		TextInputController controller;
		controller.setEngine(&m_engine);
		MockTarget target;
		QCOMPARE(press(controller, target, Qt::Key_L, "l"), true);
		QCOMPARE(controller.isPreeditActive(), true);

		controller.resetPreedit(&target, QStringLiteral("已关闭内置拼音，未确认拼音已取消"));
		QCOMPARE(controller.isPreeditActive(), false);
		QCOMPARE(target.commits.size(), 0);
		QCOMPARE(target.notices.size(), 1);
	}

	void lettersBuildPreeditAndCandidates() {
		TextInputController controller;
		controller.setEngine(&m_engine);
		MockTarget target;

		QCOMPARE(press(controller, target, Qt::Key_N, "n"), true);
		QCOMPARE(press(controller, target, Qt::Key_I, "i"), true);
		QCOMPARE(controller.preeditRaw(), QStringLiteral("ni"));
		QCOMPARE(controller.isPreeditActive(), true);
		QCOMPARE(controller.candidates().isEmpty(), false);
		// 预编辑阶段不向文档提交任何文本
		QCOMPARE(target.commits.size(), 0);
	}

	void digitSelectsCandidateAndCommitsOnce() {
		TextInputController controller;
		controller.setEngine(&m_engine);
		MockTarget target;

		QCOMPARE(press(controller, target, Qt::Key_N, "n"), true);
		QCOMPARE(press(controller, target, Qt::Key_I, "i"), true);
		QCOMPARE(press(controller, target, Qt::Key_2, "2"), true);
		QCOMPARE(controller.isPreeditActive(), false);
		QCOMPARE(target.commits.size(), 1);
		QVERIFY(target.commits.at(0).size() >= 1);
	}

	void spaceCommitsFirstCandidate() {
		TextInputController controller;
		controller.setEngine(&m_engine);
		MockTarget target;
		press(controller, target, Qt::Key_Z, "z");
		press(controller, target, Qt::Key_H, "h");
		press(controller, target, Qt::Key_O, "o");
		press(controller, target, Qt::Key_N, "n");
		QCOMPARE(controller.preeditRaw(), QStringLiteral("zhon"));
		QCOMPARE(press(controller, target, Qt::Key_Space, " "), true);
		QCOMPARE(target.commits.size(), 1);
		QCOMPARE(controller.isPreeditActive(), false);
	}

	void enterWithPreeditCommitsRawLetters() {
		TextInputController controller;
		controller.setEngine(&m_engine);
		MockTarget target;
		press(controller, target, Qt::Key_X, "x");
		press(controller, target, Qt::Key_Y, "y");
		QCOMPARE(press(controller, target, Qt::Key_Return, "\r"), true);
		QCOMPARE(target.commits, QStringList{ QStringLiteral("xy") });
	}

	void uppercaseLettersStayUppercaseInPreeditAndRawCommit() {
		TextInputController controller;
		controller.setEngine(&m_engine);
		MockTarget target;
		QVERIFY(press(controller, target, Qt::Key_N, "N", Qt::ShiftModifier));
		QVERIFY(press(controller, target, Qt::Key_I, "I", Qt::ShiftModifier));
		QCOMPARE(controller.preeditRaw(), QStringLiteral("NI"));
		QCOMPARE(controller.preeditDisplay(), QStringLiteral("NI|"));
		QVERIFY(!controller.candidates().isEmpty()); // 查询仍在引擎边界转小写
		QVERIFY(press(controller, target, Qt::Key_H, "H", Qt::ShiftModifier));
		QVERIFY(press(controller, target, Qt::Key_A, "A", Qt::ShiftModifier));
		QVERIFY(press(controller, target, Qt::Key_O, "O", Qt::ShiftModifier));
		QCOMPARE(press(controller, target, Qt::Key_Return, "\r"), true);
		QCOMPARE(target.commits, QStringList{QStringLiteral("NIHAO")});
	}

	void capsLockUppercaseAlsoSurvivesRawCommit() {
		TextInputController controller;
		controller.setEngine(&m_engine);
		MockTarget target;
		QVERIFY(press(controller, target, Qt::Key_F, "F"));
		QVERIFY(press(controller, target, Qt::Key_P, "P"));
		QCOMPARE(controller.preeditRaw(), QStringLiteral("FP"));
		QVERIFY(press(controller, target, Qt::Key_Return, "\r"));
		QCOMPARE(target.commits, QStringList{QStringLiteral("FP")});
	}

	void enterWithoutPreeditPassesThrough() {
		TextInputController controller;
		controller.setEngine(&m_engine);
		MockTarget target;
		QCOMPARE(press(controller, target, Qt::Key_Return, "\r"), false);
	}

	void escapeCancelsWithoutCommit() {
		TextInputController controller;
		controller.setEngine(&m_engine);
		MockTarget target;
		press(controller, target, Qt::Key_N, "n");
		QCOMPARE(press(controller, target, Qt::Key_Escape, QString()), true);
		QCOMPARE(controller.isPreeditActive(), false);
		QCOMPARE(target.commits.size(), 0);
	}

	void backspaceEditsThenReleases() {
		TextInputController controller;
		controller.setEngine(&m_engine);
		MockTarget target;
		press(controller, target, Qt::Key_H, "h");
		press(controller, target, Qt::Key_A, "a");
		QCOMPARE(press(controller, target, Qt::Key_Backspace, QString()), true);
		QCOMPARE(controller.preeditRaw(), QStringLiteral("h"));
		QCOMPARE(press(controller, target, Qt::Key_Backspace, QString()), true);
		QCOMPARE(controller.isPreeditActive(), false);
		// 缓冲为空后 Backspace 交回编辑器处理文档删除
		QCOMPARE(press(controller, target, Qt::Key_Backspace, QString()), false);
		QCOMPARE(target.commits.size(), 0);
	}

	void resetPreeditAlsoReleasesMultiCaretPause() {
		TextInputController controller;
		controller.setEngine(&m_engine);
		MockTarget target;

		target.multipleCarets = true;
		QCOMPARE(press(controller, target, Qt::Key_N, "n"), false);
		// 开关切换（resetPreedit）后粘性冻结必须复位，否则下一次开启拼音会继续沿用上次的暂停状态
		controller.resetPreedit(&target, QStringLiteral("切换开关"));
		target.multipleCarets = false;
		QCOMPARE(press(controller, target, Qt::Key_N, "n"), true);
		QCOMPARE(controller.isPreeditActive(), true);
	}

	void controlCombinationsAreNotSwallowed() {
		TextInputController controller;
		controller.setEngine(&m_engine);
		MockTarget target;
		press(controller, target, Qt::Key_N, "n");
		// Ctrl+S 走保存路径：不被输入层消费，预编辑仍在（只保存已提交文本）
		QCOMPARE(press(controller, target, Qt::Key_S, QString(), Qt::ControlModifier), false);
		QCOMPARE(controller.isPreeditActive(), true);
	}

	void firstUndoOnlyCancelsPreedit() {
		TextInputController controller;
		controller.setEngine(&m_engine);
		MockTarget target;
		press(controller, target, Qt::Key_N, "n");
		const int undoKey = Qt::Key_Z;
		QCOMPARE(press(controller, target, undoKey, QString(), Qt::ControlModifier), true);
		QCOMPARE(controller.isPreeditActive(), false);
		QCOMPARE(target.commits.size(), 0);
		// 第二次撤销不再被输入层消费
		QCOMPARE(press(controller, target, undoKey, QString(), Qt::ControlModifier), false);
	}

	void redoWithPreeditAlsoCancelsFirst() {
		TextInputController controller;
		controller.setEngine(&m_engine);
		MockTarget target;
		press(controller, target, Qt::Key_N, "n");
		QCOMPARE(press(controller, target, Qt::Key_Y, QString(), Qt::ControlModifier), true);
		QCOMPARE(controller.isPreeditActive(), false);
	}

	void punctuationCancelsThenInsertsHalfWidth() {
		TextInputController controller;
		controller.setEngine(&m_engine);
		MockTarget target;
		press(controller, target, Qt::Key_N, "n");
		QCOMPARE(press(controller, target, Qt::Key_Comma, ",", Qt::NoModifier), false);
		QCOMPARE(controller.isPreeditActive(), false);
		QCOMPARE(target.commits.size(), 0);
	}

	void multiCaretBlocksChineseInput() {
		TextInputController controller;
		controller.setEngine(&m_engine);
		MockTarget target;
		target.multipleCarets = true;

		// 连续输入多个字母：每次都应放行给编辑器，且始终不形成预编辑
		QCOMPARE(press(controller, target, Qt::Key_N, "n"), false);
		QCOMPARE(press(controller, target, Qt::Key_I, "i"), false);
		QCOMPARE(press(controller, target, Qt::Key_H, "h"), false);
		QCOMPARE(controller.isPreeditActive(), false);
		QCOMPARE(target.commits.size(), 0);
		QCOMPARE(target.notices.join(QLatin1Char('|')).contains(QStringLiteral("多光标")), true);
		// 提示只在进入多光标时给一次，不逐键刷屏
		QCOMPARE(target.notices.size(), 1);
	}

	void multiCaretFreezeHoldsUntilSingleCaretRestored() {
		TextInputController controller;
		controller.setEngine(&m_engine);
		MockTarget target;

		target.multipleCarets = true;
		QCOMPARE(press(controller, target, Qt::Key_N, "n"), false);
		QCOMPARE(press(controller, target, Qt::Key_I, "i"), false);
		QCOMPARE(controller.isPreeditActive(), false);

		// 回到单光标后，中文输入恢复，不再吞键
		target.multipleCarets = false;
		QCOMPARE(press(controller, target, Qt::Key_H, "h"), true);
		QCOMPARE(controller.isPreeditActive(), true);

		// 再次进入多光标：重新冻结，且只提示一次
		target.multipleCarets = true;
		QCOMPARE(press(controller, target, Qt::Key_A, "a"), false);
		QCOMPARE(press(controller, target, Qt::Key_O, "o"), false);
		QCOMPARE(target.notices.size(), 2);
	}

	void pagingWrapsAround() {
		TextInputController controller;
		controller.setEngine(&m_engine);
		MockTarget target;
		// sh 前缀候选较多，可翻页
		press(controller, target, Qt::Key_S, "s");
		press(controller, target, Qt::Key_H, "h");
		QCOMPARE(controller.pageCount() >= 2, true);
		const int before = controller.currentPage();
		QCOMPARE(press(controller, target, Qt::Key_PageDown, QString()), true);
		QCOMPARE(controller.currentPage(), before + 1);
		QCOMPARE(press(controller, target, Qt::Key_PageUp, QString()), true);
		QCOMPARE(controller.currentPage(), before);
	}

	void commaAndPeriodPageOnlyWithMultiplePages() {
		TextInputController controller;
		controller.setEngine(&m_engine);
		MockTarget target;
		type(controller, target, QStringLiteral("sh"));
		QVERIFY(controller.pageCount() > 1);
		QVERIFY(press(controller, target, Qt::Key_Period, "."));
		QCOMPARE(controller.currentPage(), 1);
		QVERIFY(press(controller, target, Qt::Key_Comma, ","));
		QCOMPARE(controller.currentPage(), 0);
		QVERIFY(press(controller, target, Qt::Key_Comma, "<", Qt::ShiftModifier) == false);
		QCOMPARE(controller.currentPage(), 0);
		QVERIFY(!controller.isPreeditActive());

		// 单页候选仍按普通标点处理：取消 preedit，不吞逗号/句号。
		type(controller, target, QStringLiteral("n"));
		QCOMPARE(controller.pageCount(), 1);
		QVERIFY(!press(controller, target, Qt::Key_Comma, ","));
		QVERIFY(!controller.isPreeditActive());

		// 没有 preedit 时永远放行标点。
		QVERIFY(!press(controller, target, Qt::Key_Period, "."));
	}

	void noCandidateStillAcceptsEnterRaw() {
		TextInputController controller;
		controller.setEngine(&m_engine);
		MockTarget target;
		type(controller, target, QStringLiteral("qqqq"));
		const QString raw = controller.preeditRaw();
		if (controller.candidates().isEmpty()) {
			QCOMPARE(press(controller, target, Qt::Key_Return, "\r"), true);
			QCOMPARE(target.commits, QStringList{ raw });
		} else {
			QVERIFY2(false, qPrintable(QStringLiteral("原型词库意外包含前缀 %1 的候选").arg(raw)));
		}
	}

	void missingWholeWordIsSelectedInSegmentsAndLearnt() {
		QTemporaryDir dir;
		PinyinEngine engine;
		QVERIFY(loadCompositionDictionary(engine, dir));
		svedit::PinyinUserStore store;
		QVERIFY(store.load(dir.filePath(QStringLiteral("learning.json"))));
		engine.setUserStore(&store);
		QVERIFY(!engine.containsWord(QStringLiteral("复位释放窗口"), QStringLiteral("fu wei shi fang chuang kou")));
		TextInputController controller;
		controller.setEngine(&engine);
		MockTarget target;
		type(controller, target, QStringLiteral("fuweishifangchuangkou"));
		QVERIFY(selectWord(controller, target, QStringLiteral("复位")));
		QCOMPARE(controller.selectedText(), QStringLiteral("复位"));
		QCOMPARE(controller.remainingRaw(), QStringLiteral("shifangchuangkou"));
		QVERIFY(target.commits.isEmpty());
		QVERIFY(store.entries().isEmpty());
		QVERIFY(selectWord(controller, target, QStringLiteral("释放")));
		QCOMPARE(controller.selectedText(), QStringLiteral("复位释放"));
		QVERIFY(selectWord(controller, target, QStringLiteral("窗口")));
		QCOMPARE(target.commits, QStringList{QStringLiteral("复位释放窗口")});
		QVERIFY(!controller.isPreeditActive());
		type(controller, target, QStringLiteral("fuweishifangchuangkou"));
		QVERIFY(selectWord(controller, target, QStringLiteral("复位释放窗口")));
		QCOMPARE(target.commits.size(), 2);
		QVERIFY(store.flush());
		svedit::PinyinUserStore reloaded;
		QVERIFY(reloaded.load(dir.filePath(QStringLiteral("learning.json"))));
		bool found = false;
		for (const auto &entry : reloaded.entries())
			found |= entry.word == QStringLiteral("复位释放窗口") && entry.pinyin == QStringLiteral("fu wei shi fang chuang kou");
		QVERIFY(found);
	}

	void sentenceCandidateCommitsOnceAndCanBeCorrected() {
		QTemporaryDir dir;
		PinyinEngine engine;
		QVERIFY(loadCompositionDictionary(engine, dir));
		svedit::PinyinUserStore store;
		QVERIFY(store.load(dir.filePath(QStringLiteral("learning.json"))));
		engine.setUserStore(&store);
		TextInputController controller;
		controller.setEngine(&engine);
		MockTarget target;
		type(controller, target, QStringLiteral("fuweishifangchuangkou"));
		QVERIFY(!controller.candidates().isEmpty());
		QCOMPARE(controller.candidates().first().kind, PinyinEngine::Sentence);
		QCOMPARE(controller.candidates().first().word, QStringLiteral("复位释放窗口"));
		QCOMPARE(controller.candidates().first().consumed, int(controller.remainingRaw().size()));
		QCOMPARE(press(controller, target, Qt::Key_Space, " "), true);
		QCOMPARE(target.commits, QStringList{QStringLiteral("复位释放窗口")});
		QVERIFY(!controller.isPreeditActive());
		QVERIFY(store.entries().size() >= 4);
		const auto learned = engine.lookupSegments(QStringLiteral("fuweishifangchuangkou"));
		QCOMPARE(learned.first().word, QStringLiteral("复位释放窗口"));
		QCOMPARE(learned.first().kind, PinyinEngine::Plain);

		// 取消整句候选不会提交，也不会留下可学习内容。
		const int before = store.entries().size();
		type(controller, target, QStringLiteral("fuweishifangchuangkou"));
		QVERIFY(press(controller, target, Qt::Key_Escape, QString()));
		QCOMPARE(target.commits.size(), 1);
		QCOMPARE(store.entries().size(), before);

		// 先选前段，再用剩余部分的整句候选补完，仍然只提交一次。
		type(controller, target, QStringLiteral("fuweishifangchuangkou"));
		QVERIFY(selectWord(controller, target, QStringLiteral("复位")));
		QVERIFY(!controller.candidates().isEmpty());
		QCOMPARE(controller.candidates().first().kind, PinyinEngine::Sentence);
		QCOMPARE(controller.candidates().first().word, QStringLiteral("释放窗口"));
		QVERIFY(selectWord(controller, target, QStringLiteral("释放窗口")));
		QCOMPARE(target.commits.last(), QStringLiteral("复位释放窗口"));
		QCOMPARE(target.commits.size(), 2);
	}

	void weakExactWordDoesNotHideSentenceCandidate() {
		QTemporaryDir dir;
		PinyinEngine engine;
		QVERIFY(loadCompositionDictionary(engine, dir));
		QFile extra(dir.filePath(QStringLiteral("weak-exact.tsv")));
		QVERIFY(extra.open(QIODevice::WriteOnly));
		extra.write(QStringLiteral("示例\tshi li\t1000\n示例复位\tshi li fu wei\t1\n").toUtf8());
		extra.close();
		QVERIFY(engine.appendDictionary(extra.fileName()));
		TextInputController controller;
		controller.setEngine(&engine);
		MockTarget target;

		type(controller, target, QStringLiteral("shilifuwei"));
		QVERIFY(!controller.candidates().isEmpty());
		QCOMPARE(controller.candidates().first().kind, PinyinEngine::Sentence);
		QCOMPARE(controller.candidates().first().word, QStringLiteral("示例复位"));
		QVERIFY(selectWord(controller, target, QStringLiteral("示例复位")));
		QCOMPARE(target.commits, QStringList{QStringLiteral("示例复位")});

		type(controller, target, QStringLiteral("fuwei"));
		QCOMPARE(controller.candidates().first().kind, PinyinEngine::Plain);
		QCOMPARE(controller.candidates().first().word, QStringLiteral("复位"));
		for (const auto &candidate : controller.candidates())
			QVERIFY(candidate.kind != PinyinEngine::Sentence);
	}

	void shorthandAndCorrectionPreserveOriginalInput() {
		QTemporaryDir dir;
		PinyinEngine engine;
		QVERIFY(loadShorthandDictionary(engine, dir));
		svedit::PinyinUserStore store;
		QVERIFY(store.load(dir.filePath(QStringLiteral("learning.json"))));
		engine.setUserStore(&store);
		TextInputController controller;
		controller.setEngine(&engine);
		MockTarget target;

		type(controller, target, QStringLiteral("sj"));
		QVERIFY(!controller.candidates().isEmpty());
		const auto time = std::find_if(controller.candidates().cbegin(), controller.candidates().cend(),
			[](const PinyinEngine::Candidate &candidate) { return candidate.word == QStringLiteral("时间"); });
		QVERIFY(time != controller.candidates().cend());
		QCOMPARE(time->kind, PinyinEngine::Shorthand);
		QCOMPARE(time->pinyin, QStringLiteral("shi jian"));
		QVERIFY(press(controller, target, Qt::Key_Space, " "));
		QCOMPARE(target.commits.last(), QStringLiteral("时间"));

		type(controller, target, QStringLiteral("zhongwne"));
		QCOMPARE(controller.preeditRaw(), QStringLiteral("zhongwne"));
		const auto chinese = std::find_if(controller.candidates().cbegin(), controller.candidates().cend(),
			[](const PinyinEngine::Candidate &candidate) { return candidate.word == QStringLiteral("中文"); });
		QVERIFY(chinese != controller.candidates().cend());
		QCOMPARE(chinese->kind, PinyinEngine::Corrected);
		QVERIFY(selectWord(controller, target, QStringLiteral("中文")));
		QCOMPARE(target.commits.last(), QStringLiteral("中文"));

		// Enter 仍输出用户实际输入的简拼字母，不学习。
		const int beforeRaw = store.entries().size();
		type(controller, target, QStringLiteral("sj"));
		QCOMPARE(press(controller, target, Qt::Key_Return, "\r"), true);
		QCOMPARE(target.commits.last(), QStringLiteral("sj"));
		QCOMPARE(store.entries().size(), beforeRaw);

		type(controller, target, QStringLiteral("shizhongys"));
		const auto clock = std::find_if(controller.candidates().cbegin(), controller.candidates().cend(),
			[](const PinyinEngine::Candidate &candidate) { return candidate.word == QStringLiteral("时钟约束"); });
		QVERIFY(clock != controller.candidates().cend());
		QCOMPARE(clock->kind, PinyinEngine::Shorthand);
		QCOMPARE(clock->pinyin, QStringLiteral("shi zhong yue shu"));
		QVERIFY(selectWord(controller, target, QStringLiteral("时钟约束")));
		QCOMPARE(target.commits.last(), QStringLiteral("时钟约束"));

		type(controller, target, QStringLiteral("zhongwen"));
		QCOMPARE(controller.candidates().first().kind, PinyinEngine::Plain);
		QVERIFY(press(controller, target, Qt::Key_Space, " "));
		QCOMPARE(target.commits.last(), QStringLiteral("中文"));
	}

	void fuzzyCandidateIsOptInAndLearnsCanonicalReading() {
		QTemporaryDir dir;
		PinyinEngine engine;
		QVERIFY(loadShorthandDictionary(engine, dir));
		svedit::PinyinUserStore store;
		QVERIFY(store.load(dir.filePath(QStringLiteral("learning.json"))));
		engine.setUserStore(&store);
		TextInputController controller;
		controller.setEngine(&engine);
		MockTarget target;
		type(controller, target, QStringLiteral("zongwen"));
		for (const auto &candidate : controller.candidates())
			QVERIFY(candidate.kind != PinyinEngine::Fuzzy);
		press(controller, target, Qt::Key_Escape, QString());

		engine.setFuzzyEnabled(true);
		type(controller, target, QStringLiteral("zongwen"));
		const auto chinese = std::find_if(controller.candidates().cbegin(), controller.candidates().cend(),
			[](const PinyinEngine::Candidate &candidate) { return candidate.word == QStringLiteral("中文"); });
		QVERIFY(chinese != controller.candidates().cend());
		QCOMPARE(chinese->kind, PinyinEngine::Fuzzy);
		QVERIFY(selectWord(controller, target, QStringLiteral("中文")));
		QCOMPARE(target.commits.last(), QStringLiteral("中文"));
		bool canonical = false;
		for (const auto &entry : store.entries())
			canonical |= entry.word == QStringLiteral("中文") && entry.pinyin == QStringLiteral("zhong wen");
		QVERIFY(canonical);
	}

	void reselectAndMiddleEditPreserveOriginalInput() {
		QTemporaryDir dir;
		PinyinEngine engine;
		QVERIFY(loadCompositionDictionary(engine, dir));
		TextInputController controller;
		controller.setEngine(&engine);
		MockTarget target;
		type(controller, target, QStringLiteral("fuweishifangchuangkou"));
		QVERIFY(selectWord(controller, target, QStringLiteral("复位")));
		QVERIFY(selectWord(controller, target, QStringLiteral("释放")));
		QVERIFY(press(controller, target, Qt::Key_Backspace, QString()));
		QCOMPARE(controller.selectedText(), QStringLiteral("复位"));
		QCOMPARE(controller.remainingRaw(), QStringLiteral("shifangchuangkou"));
		QVERIFY(selectWord(controller, target, QStringLiteral("释放")));
		controller.movePreeditCursor(2);
		QCOMPARE(controller.selectedText(), QString());
		QCOMPARE(controller.preeditCursor(), 2);
		QVERIFY(press(controller, target, Qt::Key_Delete, QString()));
		QCOMPARE(controller.preeditRaw(), QStringLiteral("fueishifangchuangkou"));
		type(controller, target, QStringLiteral("w"));
		QCOMPARE(controller.preeditRaw(), QStringLiteral("fuweishifangchuangkou"));
		QVERIFY(selectWord(controller, target, QStringLiteral("复位")));
		QVERIFY(selectWord(controller, target, QStringLiteral("释放")));
		QVERIFY(selectWord(controller, target, QStringLiteral("窗口")));
		QCOMPARE(target.commits, QStringList{QStringLiteral("复位释放窗口")});
	}

	void rawEnterAfterPartialSelectionDoesNotLearn() {
		QTemporaryDir dir;
		PinyinEngine engine;
		QVERIFY(loadCompositionDictionary(engine, dir));
		svedit::PinyinUserStore store;
		QVERIFY(store.load(dir.filePath(QStringLiteral("learning.json"))));
		engine.setUserStore(&store);
		TextInputController controller;
		controller.setEngine(&engine);
		MockTarget target;
		type(controller, target, QStringLiteral("fuweishifang"));
		QVERIFY(selectWord(controller, target, QStringLiteral("复位")));
		QVERIFY(press(controller, target, Qt::Key_Return, "\r"));
		QCOMPARE(target.commits, QStringList{QStringLiteral("fuweishifang")});
		QVERIFY(store.entries().isEmpty());
	}

	void refusedCommitPreservesPreeditWithoutLearning() {
		QTemporaryDir dir;
		PinyinEngine engine;
		QVERIFY(loadCompositionDictionary(engine, dir));
		svedit::PinyinUserStore store;
		QVERIFY(store.load(dir.filePath(QStringLiteral("learning.json"))));
		engine.setUserStore(&store);
		TextInputController controller;
		controller.setEngine(&engine);
		MockTarget target;
		target.acceptsCommit = false;
		type(controller, target, QStringLiteral("fuweishifang"));
		QVERIFY(selectWord(controller, target, QStringLiteral("复位")));
		QVERIFY(selectWord(controller, target, QStringLiteral("释放")));
		QVERIFY(target.commits.isEmpty());
		QVERIFY(store.entries().isEmpty());
		QCOMPARE(controller.selectedText(), QStringLiteral("复位"));
		QCOMPARE(controller.preeditRaw(), QStringLiteral("fuweishifang"));
		target.acceptsCommit = true;
		QVERIFY(selectWord(controller, target, QStringLiteral("释放")));
		QCOMPARE(target.commits, QStringList{QStringLiteral("复位释放")});
		QVERIFY(!store.entries().isEmpty());
	}

	void temporaryFocusLossDuringCommitDoesNotLoseComposition() {
		QTemporaryDir dir;
		PinyinEngine engine;
		QVERIFY(loadCompositionDictionary(engine, dir));
		TextInputController controller;
		controller.setEngine(&engine);
		class ModalTarget : public MockTarget {
		public:
			TextInputController *controller = nullptr;
			bool insertCommittedText(const QString &text) override {
				controller->resetPreedit(this, QStringLiteral("写入确认对话框"));
				return MockTarget::insertCommittedText(text);
			}
		} target;
		target.controller = &controller;
		target.acceptsCommit = false;
		type(controller, target, QStringLiteral("fuweishifang"));
		QVERIFY(selectWord(controller, target, QStringLiteral("复位")));
		QVERIFY(selectWord(controller, target, QStringLiteral("释放")));
		QCOMPARE(controller.preeditRaw(), QStringLiteral("fuweishifang"));
		QCOMPARE(controller.selectedText(), QStringLiteral("复位"));
		target.acceptsCommit = true;
		QVERIFY(selectWord(controller, target, QStringLiteral("释放")));
		QCOMPARE(target.commits, QStringList{QStringLiteral("复位释放")});
		QVERIFY(!controller.isPreeditActive());
	}

	void deletingUnselectedTailStillCommitsSelectedChinese() {
		QTemporaryDir dir;
		PinyinEngine engine;
		QVERIFY(loadCompositionDictionary(engine, dir));
		svedit::PinyinUserStore store;
		QVERIFY(store.load(dir.filePath(QStringLiteral("learning.json"))));
		engine.setUserStore(&store);
		TextInputController controller;
		controller.setEngine(&engine);
		MockTarget target;
		type(controller, target, QStringLiteral("fuweishi"));
		QVERIFY(selectWord(controller, target, QStringLiteral("复位")));
		for (int i = 0; i < 3; ++i)
			QVERIFY(press(controller, target, Qt::Key_Delete, QString()));
		QCOMPARE(controller.remainingRaw(), QString());
		QCOMPARE(controller.selectedText(), QStringLiteral("复位"));
		target.acceptsCommit = false;
		QVERIFY(press(controller, target, Qt::Key_Space, " "));
		QVERIFY(target.commits.isEmpty());
		QVERIFY(store.entries().isEmpty());
		QVERIFY(controller.isPreeditActive());
		target.acceptsCommit = true;
		QVERIFY(press(controller, target, Qt::Key_Space, " "));
		QCOMPARE(target.commits, QStringList{QStringLiteral("复位")});
		QVERIFY(!store.entries().isEmpty());
	}

	void keypadEnterCommitsRawWithoutNewline() {
		TextInputController controller;
		controller.setEngine(&m_engine);
		MockTarget target;
		type(controller, target, QStringLiteral("nihao"));
		QVERIFY(press(controller, target, Qt::Key_Enter, "\r", Qt::KeypadModifier));
		QCOMPARE(target.commits, QStringList{QStringLiteral("nihao")});
		QVERIFY(!controller.isPreeditActive());
	}

	void cancelledAndSensitiveInputsDoNotLearn() {
		QTemporaryDir dir;
		PinyinEngine engine;
		QVERIFY(loadCompositionDictionary(engine, dir));
		svedit::PinyinUserStore store;
		QVERIFY(store.load(dir.filePath(QStringLiteral("learning.json"))));
		engine.setUserStore(&store);
		TextInputController controller;
		controller.setEngine(&engine);
		MockTarget target;
		type(controller, target, QStringLiteral("fuweishifang"));
		QVERIFY(selectWord(controller, target, QStringLiteral("复位")));
		QVERIFY(press(controller, target, Qt::Key_Escape, QString()));
		QVERIFY(target.commits.isEmpty());
		QVERIFY(store.entries().isEmpty());
		target.learningAllowed = false;
		type(controller, target, QStringLiteral("fuweishifang"));
		QVERIFY(selectWord(controller, target, QStringLiteral("复位")));
		QVERIFY(selectWord(controller, target, QStringLiteral("释放")));
		QCOMPARE(target.commits, QStringList{QStringLiteral("复位释放")});
		QVERIFY(store.entries().isEmpty());
	}

	void partialCancellationNeverCommitsOrLearns_data() {
		QTest::addColumn<int>("action");
		QTest::newRow("escape") << 0;
		QTest::newRow("undo") << 1;
		QTest::newRow("redo") << 2;
		QTest::newRow("punctuation") << 3;
		QTest::newRow("focus-reset") << 4;
	}

	void partialCancellationNeverCommitsOrLearns() {
		QFETCH(int, action);
		QTemporaryDir dir;
		PinyinEngine engine;
		QVERIFY(loadCompositionDictionary(engine, dir));
		svedit::PinyinUserStore store;
		QVERIFY(store.load(dir.filePath(QStringLiteral("learning.json"))));
		engine.setUserStore(&store);
		TextInputController controller;
		controller.setEngine(&engine);
		MockTarget target;
		type(controller, target, QStringLiteral("fuweishifang"));
		QVERIFY(selectWord(controller, target, QStringLiteral("复位")));
		QVERIFY(!press(controller, target, Qt::Key_S, QString(), Qt::ControlModifier));
		QCOMPARE(controller.selectedText(), QStringLiteral("复位"));
		switch (action) {
		case 0: press(controller, target, Qt::Key_Escape, QString()); break;
		case 1: press(controller, target, Qt::Key_Z, QString(), Qt::ControlModifier); break;
		case 2: press(controller, target, Qt::Key_Y, QString(), Qt::ControlModifier); break;
		case 3: QVERIFY(!press(controller, target, Qt::Key_Comma, QStringLiteral(","))); break;
		case 4: controller.resetPreedit(&target, QStringLiteral("失焦")); break;
		}
		QVERIFY(!controller.isPreeditActive());
		QVERIFY(target.commits.isEmpty());
		QVERIFY(store.entries().isEmpty());
	}

	void changingTargetAndMultiCaretDiscardStaleSegments() {
		QTemporaryDir dir;
		PinyinEngine engine;
		QVERIFY(loadCompositionDictionary(engine, dir));
		TextInputController controller;
		controller.setEngine(&engine);
		MockTarget first;
		MockTarget second;
		type(controller, first, QStringLiteral("fuweishifang"));
		QVERIFY(selectWord(controller, first, QStringLiteral("复位")));
		type(controller, second, QStringLiteral("chuangkou"));
		QCOMPARE(controller.selectedText(), QString());
		QCOMPARE(controller.preeditRaw(), QStringLiteral("chuangkou"));
		QVERIFY(!controller.selectCandidate(0, &first));
		controller.resetPreedit(&first, QStringLiteral("旧控件失焦"));
		QVERIFY(controller.isPreeditActive());
		QVERIFY(selectWord(controller, second, QStringLiteral("窗口")));
		QCOMPARE(second.commits, QStringList{QStringLiteral("窗口")});
		QVERIFY(first.commits.isEmpty());
		type(controller, first, QStringLiteral("fuweishifang"));
		QVERIFY(selectWord(controller, first, QStringLiteral("复位")));
		first.multipleCarets = true;
		QVERIFY(!press(controller, first, Qt::Key_A, "a"));
		QVERIFY(!controller.isPreeditActive());
		first.multipleCarets = false;
		type(controller, first, QStringLiteral("chuangkou"));
		QCOMPARE(controller.selectedText(), QString());
		QVERIFY(selectWord(controller, first, QStringLiteral("窗口")));
		QCOMPARE(first.commits, QStringList{QStringLiteral("窗口")});
	}

	void apostropheSplitsAndSingleCharactersCanBeSelected() {
		QTemporaryDir dir;
		PinyinEngine engine;
		QVERIFY(loadCompositionDictionary(engine, dir));
		TextInputController controller;
		controller.setEngine(&engine);
		MockTarget target;
		type(controller, target, QStringLiteral("xi'an"));
		for (const auto &candidate : controller.candidates())
			QVERIFY(candidate.word != QStringLiteral("先"));
		QVERIFY(selectWord(controller, target, QStringLiteral("西")));
		QVERIFY(selectWord(controller, target, QStringLiteral("安")));
		QCOMPARE(target.commits, QStringList{QStringLiteral("西安")});
		type(controller, target, QStringLiteral("fuwei"));
		QVERIFY(selectWord(controller, target, QStringLiteral("复")));
		QVERIFY(target.commits.size() == 1);
		QVERIFY(selectWord(controller, target, QStringLiteral("位")));
		QCOMPARE(target.commits.last(), QStringLiteral("复位"));
	}

	void characterFallbackWithoutSubwords_data() {
		QTest::addColumn<QString>("word");
		QTest::addColumn<QString>("pinyin");
		QTest::newRow("eda") << QStringLiteral("复位释放窗口") << QStringLiteral("fu wei shi fang chuang kou");
		QTest::newRow("ordinary") << QStringLiteral("中文输入") << QStringLiteral("zhong wen shu ru");
	}

	void characterFallbackWithoutSubwords() {
		QFETCH(QString, word);
		QFETCH(QString, pinyin);
		QTemporaryDir dir;
		QFile dictionary(dir.filePath(QStringLiteral("characters.tsv")));
		QVERIFY(dictionary.open(QIODevice::WriteOnly));
		const QStringList syllables = pinyin.split(QLatin1Char(' '));
		for (int i = 0; i < word.size(); ++i)
			dictionary.write(QStringLiteral("%1\t%2\t100\n").arg(word.mid(i, 1), syllables.at(i)).toUtf8());
		dictionary.close();
		PinyinEngine engine;
		QVERIFY(engine.loadDictionary(dictionary.fileName()));
		svedit::PinyinUserStore store;
		QVERIFY(store.load(dir.filePath(QStringLiteral("learning.json"))));
		engine.setUserStore(&store);
		TextInputController controller;
		controller.setEngine(&engine);
		MockTarget target;
		type(controller, target, syllables.join(QString()));
		for (int i = 0; i < word.size(); ++i) {
			QVERIFY(target.commits.isEmpty());
			QVERIFY(selectWord(controller, target, word.mid(i, 1)));
		}
		QCOMPARE(target.commits, QStringList{word});
		type(controller, target, syllables.join(QString()));
		QVERIFY(selectWord(controller, target, word));
		QCOMPARE(target.commits.size(), 2);
	}

	void fullDictionaryTypingAndBackspaceLatency() {
		PinyinEngine engine;
		QElapsedTimer timer;
		timer.start();
		QVERIFY(engine.loadDictionary(svedit::ResourcePaths::pinyinDictionaryFile()));
		const qint64 loadMs = timer.elapsed();
		TextInputController controller;
		controller.setEngine(&engine);
		MockTarget target;
		QVector<qint64> elapsed;
		const QStringList samples = {QStringLiteral("zhongwenshuru"), QStringLiteral("fuweishifangchuangkou"),
			QStringLiteral("jianchashizhongyueshu"), QString(128, QLatin1Char('a'))};
		for (const QString &sample : samples) {
			for (QChar ch : sample) {
				timer.restart();
				press(controller, target, ch.toUpper().unicode(), QString(ch));
				elapsed.append(timer.nsecsElapsed());
			}
			while (controller.isPreeditActive()) {
				timer.restart();
				press(controller, target, Qt::Key_Backspace, QString());
				elapsed.append(timer.nsecsElapsed());
			}
		}
		std::sort(elapsed.begin(), elapsed.end());
		const qint64 p95us = elapsed.at(elapsed.size() * 95 / 100) / 1000;
		qInfo("TIMING pinyin-controller load=%lldms keys=%d p95=%lldus max=%lldus",
			static_cast<long long>(loadMs), static_cast<int>(elapsed.size()), static_cast<long long>(p95us),
			static_cast<long long>(elapsed.last() / 1000));
		QVERIFY2(p95us < 20000, "普通输入及退格 P95 应低于 20ms");
		QVERIFY(target.commits.isEmpty());
	}

	void inputChangesResetPageAndRepeatedBackspaceStaysInPreedit() {
		TextInputController controller;
		controller.setEngine(&m_engine);
		MockTarget target;
		type(controller, target, QStringLiteral("sh"));
		QVERIFY(press(controller, target, Qt::Key_PageDown, QString()));
		QVERIFY(controller.currentPage() > 0);
		type(controller, target, QStringLiteral("i"));
		QCOMPARE(controller.currentPage(), 0);
		QKeyEvent event(QEvent::KeyPress, Qt::Key_Backspace, Qt::NoModifier, QString(), true);
		QVERIFY(controller.filterKeyPress(&event, &target));
		QCOMPARE(controller.preeditRaw(), QStringLiteral("sh"));
		QVERIFY(target.commits.isEmpty());
	}
};

QTEST_GUILESS_MAIN(TestInputController)
#include "tst_input_controller.moc"
