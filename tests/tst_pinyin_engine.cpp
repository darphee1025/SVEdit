// 拼音引擎测试：验证词库加载、覆盖、精确/前缀排序、组合与错误处理。
#include "input/PinyinEngine.h"
#include "resources/ResourcePaths.h"

#include <QByteArray>
#include <QElapsedTimer>
#include <QFile>
#include <QTemporaryDir>
#include <QtTest>

#include <cstdio>

using svedit::PinyinEngine;
using svedit::ResourcePaths;

class TestPinyinEngine : public QObject {
	Q_OBJECT

private:
	PinyinEngine m_engine;

	static bool writeMini(const QString &path, const QByteArray &extra = {}) {
		QFile file(path);
		if (!file.open(QIODevice::WriteOnly)) return false;
		const QByteArray rows = QByteArray("复位\tfu wei\t500\n释放\tshi fang\t400\n窗口\tchuang kou\t300\n"
			"复\tfu\t100\n位\twei\t100\n释\tshi\t100\n放\tfang\t100\n窗\tchuang\t100\n口\tkou\t100\n"
			"西安\txi an\t600\n先\txian\t1000\n西\txi\t100\n安\tan\t100\n"
			"行\txing\t200\n行\thang\t180\n重行\tchong xing\t100\n重行\tzhong hang\t100\n"
			"示例\tshi li\t1000\n实例\tshi li\t800\n失礼\tshi li\t1\n");
		return file.write(rows + extra) == rows.size() + extra.size();
	}
	static PinyinEngine::Candidate findWord(const QVector<PinyinEngine::Candidate> &rows, const QString &word) {
		for (const auto &row : rows) if (row.word == word) return row;
		return {};
	}
	static QString candidateSignature(const QVector<PinyinEngine::Candidate> &rows) {
		QStringList result;
		for (const auto &row : rows) {
			result << row.word << row.key << QString::number(row.frequency) << row.pinyin
				<< QString::number(row.consumed) << (row.userWord ? QStringLiteral("1") : QStringLiteral("0"))
				<< QString::number(int(row.kind)) << row.pieces.join(QChar(0x1f)) << row.correction;
		}
		return result.join(QChar(0x1e));
	}
	static QString querySignature(PinyinEngine &engine) {
		QStringList result;
		const auto add = [&result](const QVector<PinyinEngine::Candidate> &rows) {
			result << candidateSignature(rows);
		};
		for (const auto &raw : {QStringLiteral("fu"), QStringLiteral("fuwei"), QStringLiteral("shili"),
			QStringLiteral("xi'an"), QStringLiteral("zhongwen"), QStringLiteral("shizhongys"),
			QStringLiteral("zhongwne"), QStringLiteral("zongwenshurufa")}) {
			add(engine.lookup(raw));
			add(engine.lookupSegments(raw));
			add(engine.lookupSentence(raw));
			add(engine.lookupShorthand(raw));
			add(engine.lookupCorrected(raw));
			add(engine.lookupFuzzy(raw));
		}
		return result.join(QChar(0x1d));
	}

private slots:
	void initTestCase() {
		QString error;
		QVERIFY2(m_engine.loadDictionary(ResourcePaths::pinyinDictionaryFile(), &error), qPrintable(error));
		QVERIFY(m_engine.entryCount() > 100);
		QVERIFY(m_engine.isReady());
		QVERIFY(!m_engine.sourcePath().isEmpty());
	}

	void missingPathReportsError() {
		PinyinEngine engine;
		QString error;
		QCOMPARE(engine.loadDictionary(QString(), &error), false);
		QVERIFY(!error.isEmpty());
		QCOMPARE(engine.isReady(), false);
	}

	void indexCacheRoundTripMatchesUncached() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString dictionary = dir.filePath(QStringLiteral("mini.tsv"));
		const QString cache = dir.filePath(QStringLiteral("mini.index"));
		QVERIFY(writeMini(dictionary));

		PinyinEngine uncached;
		QString error;
		QVERIFY2(uncached.loadDictionaryUncached(dictionary, &error), qPrintable(error));
		QVERIFY2(uncached.saveIndexCache(cache, &error), qPrintable(error));
		QVERIFY(QFile::exists(cache));

		PinyinEngine cached;
		QVERIFY2(cached.loadDictionary(dictionary, &error), qPrintable(error));
		QCOMPARE(cached.entryCount(), uncached.entryCount());
		QCOMPARE(cached.sourcePath(), dictionary);
		cached.setFuzzyEnabled(true);
		uncached.setFuzzyEnabled(true);
		QCOMPARE(querySignature(cached), querySignature(uncached));
	}

	void bundledIndexMatchesUncachedQueriesAndLoadsWithinTarget() {
		const QString dictionary = ResourcePaths::pinyinDictionaryFile();
		PinyinEngine uncached;
		QString error;
		QVERIFY2(uncached.loadDictionaryUncached(dictionary, &error), qPrintable(error));

		PinyinEngine cached;
		QElapsedTimer timer;
		timer.start();
		QVERIFY2(cached.loadDictionary(dictionary, &error), qPrintable(error));
		const qint64 elapsed = timer.elapsed();
		fprintf(stderr, "TIMING pinyin-cache-load=%lldms entries=%d\n",
			static_cast<long long>(elapsed), cached.entryCount());
		QVERIFY2(elapsed < 1000, "正式缓存加载超过 1 秒，可能未命中缓存或未达到开启速度目标");
		QCOMPARE(cached.entryCount(), uncached.entryCount());
		cached.setFuzzyEnabled(true);
		uncached.setFuzzyEnabled(true);
		QCOMPARE(querySignature(cached), querySignature(uncached));
	}

	void changedDictionaryInvalidatesIndexCache() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString dictionary = dir.filePath(QStringLiteral("mini.tsv"));
		const QString cache = dir.filePath(QStringLiteral("mini.index"));
		QVERIFY(writeMini(dictionary));
		PinyinEngine engine;
		QString error;
		QVERIFY(engine.loadDictionaryUncached(dictionary, &error));
		QVERIFY(engine.saveIndexCache(cache, &error));
		const int before = engine.entryCount();

		QFile file(dictionary);
		QVERIFY(file.open(QIODevice::Append));
		file.write("新增词\txin zeng ci\t999\n");
		file.close();
		QVERIFY2(engine.loadDictionary(dictionary, &error), qPrintable(error));
		QVERIFY(engine.containsWord(QStringLiteral("新增词"), QStringLiteral("xin zeng ci")));
		QCOMPARE(engine.entryCount(), before + 1);
	}

	void damagedIndexCacheFallsBackToDictionary() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString dictionary = dir.filePath(QStringLiteral("mini.tsv"));
		const QString cache = dir.filePath(QStringLiteral("mini.index"));
		QVERIFY(writeMini(dictionary));
		PinyinEngine reference;
		QString error;
		QVERIFY(reference.loadDictionaryUncached(dictionary, &error));

		QFile source(cache);
		// 先借一次正常保存取得完整缓存，再分别制造截断、坏头和尾随数据。
		QVERIFY(reference.saveIndexCache(cache, &error));
		QVERIFY(source.open(QIODevice::ReadOnly));
		const QByteArray valid = source.readAll();
		source.close();

		const auto verifyFallback = [&]() {
			PinyinEngine engine;
			QString loadError;
			QVERIFY2(engine.loadDictionary(dictionary, &loadError), qPrintable(loadError));
			QCOMPARE(engine.entryCount(), reference.entryCount());
			QCOMPARE(querySignature(engine), querySignature(reference));
		};
		QVERIFY(source.open(QIODevice::WriteOnly | QIODevice::Truncate));
		source.write(valid.left(valid.size() / 2));
		source.close();
		verifyFallback();

		QVERIFY(source.open(QIODevice::WriteOnly | QIODevice::Truncate));
		source.write("not-a-pinyin-cache");
		source.close();
		verifyFallback();

		QByteArray flipped = valid;
		flipped[flipped.size() / 2] = char(flipped.at(flipped.size() / 2) ^ 0x01);
		QVERIFY(source.open(QIODevice::WriteOnly | QIODevice::Truncate));
		source.write(flipped);
		source.close();
		verifyFallback();

		QVERIFY(source.open(QIODevice::WriteOnly | QIODevice::Truncate));
		source.write(valid);
		source.close();
		QVERIFY(source.open(QIODevice::Append));
		source.write("extra");
		source.close();
		QVERIFY(source.open(QIODevice::ReadOnly));
		QCOMPARE(source.readAll(), valid + QByteArray("extra"));
		source.close();
		verifyFallback();
	}

	void invalidRowsAreSkipped() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString path = dir.filePath(QStringLiteral("mini.tsv"));
		QFile file(path);
		QVERIFY(file.open(QIODevice::WriteOnly));
		file.write("# 注释行\n");
		file.write("好\thao\t800\n");
		file.write("缺字段\tpiao\n");
		file.write("非法拼音\t1234\t10\n");
		file.write("字\tzi\t500\n");
		file.write("空拼音\t \t10\n");
		file.close();

		PinyinEngine engine;
		QString error;
		QVERIFY(engine.loadDictionary(path, &error));
		QCOMPARE(engine.entryCount(), 2);
	}

	void emptyDictionaryFailsExplicitly() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString path = dir.filePath(QStringLiteral("empty.tsv"));
		QFile file(path);
		QVERIFY(file.open(QIODevice::WriteOnly));
		file.write("# 只有注释\n");
		file.close();

		PinyinEngine engine;
		QString error;
		QCOMPARE(engine.loadDictionary(path, &error), false);
		QVERIFY(error.contains(QStringLiteral("没有有效条目")));
	}

	void emptyInputReturnsNoCandidates() {
		QCOMPARE(m_engine.lookup(QString()).isEmpty(), true);
		QCOMPARE(m_engine.lookup(QStringLiteral("123")).isEmpty(), true);
	}

	void exactMatchRanksBeforePrefix() {
		const auto candidates = m_engine.lookup(QStringLiteral("ni"));
		QVERIFY(!candidates.isEmpty());
		QCOMPARE(candidates.first().key, QStringLiteral("ni"));
		for (const PinyinEngine::Candidate &candidate : candidates)
			QVERIFY(candidate.key.startsWith(QStringLiteral("ni")));
	}

	void wholeWordLookupFindsExpectedWord() {
		const auto candidates = m_engine.lookup(QStringLiteral("zhong wen"));
		bool found = false;
		for (const PinyinEngine::Candidate &candidate : candidates) {
			if (candidate.word == QStringLiteral("中文"))
				found = true;
		}
		QVERIFY(found);
	}

	void sameKeyWordsAreBothOffered() {
		const auto candidates = m_engine.lookup(QStringLiteral("shili"));
		QStringList words;
		for (const PinyinEngine::Candidate &candidate : candidates)
			words << candidate.word;
		QVERIFY(words.contains(QStringLiteral("实例")));
		QVERIFY(words.contains(QStringLiteral("示例")));
	}

	void resultsSortedByFrequencyWithinExactGroup() {
		const auto candidates = m_engine.lookup(QStringLiteral("shi"));
		QVERIFY(candidates.size() >= 2);
		int previous = -1;
		for (const PinyinEngine::Candidate &candidate : candidates) {
			if (candidate.key == QStringLiteral("shi")) {
				QVERIFY2(previous < 0 || candidate.frequency <= previous,
					qPrintable(QStringLiteral("精确组内词频未按降序: %1").arg(candidate.word)));
				previous = candidate.frequency;
			}
		}
	}

	void lookupHonoursLimit() {
		const auto limited = m_engine.lookup(QStringLiteral("sh"), 3);
		QVERIFY(limited.size() <= 3);
	}

	void expandedDictionaryKeepsDomainsAndFiltersNoise() {
		QVERIFY(m_engine.entryCount() > 300000);
		QVERIFY(m_engine.containsWord(QStringLiteral("芯片"), QStringLiteral("xin pian")));
		QVERIFY(m_engine.containsWord(QStringLiteral("半导体"), QStringLiteral("ban dao ti")));
		QVERIFY(m_engine.containsWord(QStringLiteral("时序"), QStringLiteral("shi xu")));
		QVERIFY(m_engine.containsWord(QStringLiteral("视频编码"), QStringLiteral("shi pin bian ma")));
		QVERIFY(m_engine.containsWord(QStringLiteral("编译器"), QStringLiteral("bian yi qi")));
		QVERIFY(m_engine.containsWord(QStringLiteral("中文输入法"), QStringLiteral("zhong wen shu ru fa")));
		QVERIFY(m_engine.containsWord(QStringLiteral("更新使能"), QStringLiteral("geng xin shi neng")));
		QVERIFY(m_engine.containsWord(QStringLiteral("建立时间余量"), QStringLiteral("jian li shi jian yu liang")));
		QVERIFY(m_engine.containsWord(QStringLiteral("保持时间违例"), QStringLiteral("bao chi shi jian wei li")));
		QVERIFY(m_engine.containsWord(QStringLiteral("分像素坐标"), QStringLiteral("fen xiang su zuo biao")));

		QVERIFY(!m_engine.containsWord(QStringLiteral("北京"), QStringLiteral("bei jing")));
		QVERIFY(!m_engine.containsWord(QStringLiteral("姚明"), QStringLiteral("yao ming")));
		QVERIFY(!m_engine.containsWord(QStringLiteral("足球"), QStringLiteral("zu qiu")));
		QVERIFY(!m_engine.containsWord(QStringLiteral("美容"), QStringLiteral("mei rong")));
		QVERIFY(!m_engine.containsWord(QStringLiteral("细胞"), QStringLiteral("xi bao")));
		QVERIFY(!m_engine.containsWord(QStringLiteral("运动员"), QStringLiteral("yun dong yuan")));
	}

	void bundledDictionaryHasNoPrivateUseOrUnassignedCharacters() {
		QFile dictionary(ResourcePaths::pinyinDictionaryFile());
		QVERIFY(dictionary.open(QIODevice::ReadOnly));
		int lineNumber = 0;
		while (!dictionary.atEnd()) {
			const QByteArray bytes = dictionary.readLine();
			++lineNumber;
			if (bytes.startsWith('#')) continue;
			const QString line = QString::fromUtf8(bytes);
			for (int i = 0; i < line.size(); ++i) {
				const QChar ch = line.at(i);
				const QChar::Category category = ch.category();
				// Qt 5.15 的旧 Unicode 表把这两个已赋码 CJK 字标成 Cn；生成器按当前 Unicode 数据接收。
				const bool assignedButOldQt5Unassigned = ch.unicode() == 0x9ffe || ch.unicode() == 0x9fff;
				QVERIFY2(category != QChar::Other_PrivateUse
					&& (category != QChar::Other_NotAssigned || assignedButOldQt5Unassigned),
					qPrintable(QStringLiteral("第 %1 行含私有区/未赋码字符 U+%2")
						.arg(lineNumber).arg(uint(ch.unicode()), 4, 16, QLatin1Char('0'))));
			}
		}
	}

	void edaCommentVocabularyRanksExplicitPhrases() {
		struct Case {
			QString raw;
			QString word;
			QString pinyin;
		};
		const QVector<Case> cases = {
			{QStringLiteral("shineng"), QStringLiteral("使能"), QStringLiteral("shi neng")},
			{QStringLiteral("zhiwei"), QStringLiteral("置位"), QStringLiteral("zhi wei")},
			{QStringLiteral("qingling"), QStringLiteral("清零"), QStringLiteral("qing ling")},
			{QStringLiteral("kexie"), QStringLiteral("可写"), QStringLiteral("ke xie")},
			{QStringLiteral("yunxufasong"), QStringLiteral("允许发送"), QStringLiteral("yun xu fa song")},
			{QStringLiteral("benji"), QStringLiteral("本级"), QStringLiteral("ben ji")},
			{QStringLiteral("xiayiji"), QStringLiteral("下一级"), QStringLiteral("xia yi ji")},
			{QStringLiteral("tongpai"), QStringLiteral("同拍"), QStringLiteral("tong pai")},
			{QStringLiteral("benpai"), QStringLiteral("本拍"), QStringLiteral("ben pai")},
			{QStringLiteral("huanxin"), QStringLiteral("换新"), QStringLiteral("huan xin")},
			{QStringLiteral("fanya"), QStringLiteral("反压"), QStringLiteral("fan ya")},
			{QStringLiteral("beiya"), QStringLiteral("背压"), QStringLiteral("bei ya")},
			{QStringLiteral("citai"), QStringLiteral("次态"), QStringLiteral("ci tai")},
			{QStringLiteral("youxianji"), QStringLiteral("优先级"), QStringLiteral("you xian ji")},
			{QStringLiteral("xieru"), QStringLiteral("写入"), QStringLiteral("xie ru")},
			{QStringLiteral("duchu"), QStringLiteral("读出"), QStringLiteral("du chu")},
			{QStringLiteral("duxie"), QStringLiteral("读写"), QStringLiteral("du xie")},
			{QStringLiteral("feikong"), QStringLiteral("非空"), QStringLiteral("fei kong")},
			{QStringLiteral("youxiao"), QStringLiteral("有效"), QStringLiteral("you xiao")},
			{QStringLiteral("shujuyouxiao"), QStringLiteral("数据有效"), QStringLiteral("shu ju you xiao")},
			{QStringLiteral("tongbuxinxi"), QStringLiteral("同步信息"), QStringLiteral("tong bu xin xi")},
			{QStringLiteral("gengxinshineng"), QStringLiteral("更新使能"), QStringLiteral("geng xin shi neng")},
			{QStringLiteral("xinhaoqingling"), QStringLiteral("信号清零"), QStringLiteral("xin hao qing ling")},
			{QStringLiteral("xinhaozhiwei"), QStringLiteral("信号置位"), QStringLiteral("xin hao zhi wei")},
			{QStringLiteral("diyibishuju"), QStringLiteral("第一笔数据"), QStringLiteral("di yi bi shu ju")},
			{QStringLiteral("fenxiangsu"), QStringLiteral("分像素"), QStringLiteral("fen xiang su")},
			{QStringLiteral("fenxiangsuzuobiao"), QStringLiteral("分像素坐标"), QStringLiteral("fen xiang su zuo biao")},
			{QStringLiteral("zhaiyu"), QStringLiteral("窄域"), QStringLiteral("zhai yu")},
			{QStringLiteral("kuanyu"), QStringLiteral("宽域"), QStringLiteral("kuan yu")},
			{QStringLiteral("zhaiyuzuobiao"), QStringLiteral("窄域坐标"), QStringLiteral("zhai yu zuo biao")},
			{QStringLiteral("kuanyuzuobiao"), QStringLiteral("宽域坐标"), QStringLiteral("kuan yu zuo biao")},
			{QStringLiteral("tuxiangchicun"), QStringLiteral("图像尺寸"), QStringLiteral("tu xiang chi cun")},
			{QStringLiteral("xiangsushuju"), QStringLiteral("像素数据"), QStringLiteral("xiang su shu ju")},
			{QStringLiteral("jianlishijianyuliang"), QStringLiteral("建立时间余量"), QStringLiteral("jian li shi jian yu liang")},
			{QStringLiteral("baochishijianweili"), QStringLiteral("保持时间违例"), QStringLiteral("bao chi shi jian wei li")},
			{QStringLiteral("shixulujing"), QStringLiteral("时序路径"), QStringLiteral("shi xu lu jing")},
			{QStringLiteral("shizhongyujiaocha"), QStringLiteral("时钟域交叉"), QStringLiteral("shi zhong yu jiao cha")},
			{QStringLiteral("yawentaitongbu"), QStringLiteral("亚稳态同步"), QStringLiteral("ya wen tai tong bu")},
			{QStringLiteral("woshouxinhao"), QStringLiteral("握手信号"), QStringLiteral("wo shou xin hao")},
			{QStringLiteral("bianjie"), QStringLiteral("边界"), QStringLiteral("bian jie")},
			{QStringLiteral("zuobian"), QStringLiteral("左边"), QStringLiteral("zuo bian")},
			{QStringLiteral("youbian"), QStringLiteral("右边"), QStringLiteral("you bian")},
			{QStringLiteral("zuobiao"), QStringLiteral("坐标"), QStringLiteral("zuo biao")},
			{QStringLiteral("chicun"), QStringLiteral("尺寸"), QStringLiteral("chi cun")},
			{QStringLiteral("guifan"), QStringLiteral("规范"), QStringLiteral("gui fan")},
			{QStringLiteral("bianmaguifan"), QStringLiteral("编码规范"), QStringLiteral("bian ma gui fan")},
			{QStringLiteral("tongpaihuanxin"), QStringLiteral("同拍换新"), QStringLiteral("tong pai huan xin")},
			{QStringLiteral("benciyoushuju"), QStringLiteral("本次有数据"), QStringLiteral("ben ci you shu ju")},
		};
		for (const Case &item : cases) {
			QVERIFY2(m_engine.containsWord(item.word, item.pinyin), qPrintable(item.word));
			const auto rows = m_engine.lookupSegments(item.raw, 60);
			QVERIFY2(!rows.isEmpty(), qPrintable(item.raw));
			QCOMPARE(rows.first().word, item.word);
			QCOMPARE(rows.first().pinyin, item.pinyin);
			QCOMPARE(rows.first().kind, PinyinEngine::Plain);
		}
		QVERIFY(m_engine.containsWord(QStringLiteral("域坐标"), QStringLiteral("yu zuo biao")));
		QVERIFY(m_engine.containsWord(QStringLiteral("与坐标"), QStringLiteral("yu zuo biao")));
		const auto coordinate = m_engine.lookupSegments(QStringLiteral("yuzuobiao"), 60);
		QVERIFY(!findWord(coordinate, QStringLiteral("域坐标")).word.isEmpty());
		QVERIFY(!findWord(coordinate, QStringLiteral("与坐标")).word.isEmpty());
		QCOMPARE(m_engine.lookupSegments(QStringLiteral("keshi"), 60).first().word, QStringLiteral("刻蚀"));
		QCOMPARE(m_engine.lookupSegments(QStringLiteral("xinli"), 60).first().word, QStringLiteral("芯粒"));
	}

	void videoCodecVocabularyUsesRaisedPriorityTier() {
		const QByteArray rows =
			"视频编解码\tshi pin bian jie ma\n"
			"视频编码\tshi pin bian ma\n"
			"视频解码\tshi pin jie ma\n"
			"编码器\tbian ma qi\n"
			"解码器\tjie ma qi\n"
			"编解码器\tbian jie ma qi\n"
			"压缩\tya suo\n"
			"解压缩\tjie ya suo\n"
			"无损压缩\twu sun ya suo\n"
			"有损压缩\tyou sun ya suo\n"
			"码流\tma liu\n"
			"码率\tma lv\n"
			"码率控制\tma lv kong zhi\n"
			"恒定码率\theng ding ma lv\n"
			"可变码率\tke bian ma lv\n"
			"帧率\tzhen lv\n"
			"分辨率\tfen bian lv\n"
			"像素\txiang su\n"
			"色度\tse du\n"
			"亮度\tliang du\n"
			"色彩空间\tse cai kong jian\n"
			"色域\tse yu\n"
			"伽马校正\tga ma jiao zheng\n"
			"采样\tcai yang\n"
			"量化\tliang hua\n"
			"变换编码\tbian huan bian ma\n"
			"离散余弦变换\tli san yu xian bian huan\n"
			"小波变换\txiao bo bian huan\n"
			"熵编码\tshang bian ma\n"
			"哈夫曼编码\tha fu man bian ma\n"
			"算术编码\tsuan shu bian ma\n"
			"预测编码\tyu ce bian ma\n"
			"帧内预测\tzhen nei yu ce\n"
			"帧间预测\tzhen jian yu ce\n"
			"运动估计\tyun dong gu ji\n"
			"运动补偿\tyun dong bu chang\n"
			"运动矢量\tyun dong shi liang\n"
			"参考帧\tcan kao zhen\n"
			"关键帧\tguan jian zhen\n"
			"双向预测帧\tshuang xiang yu ce zhen\n"
			"环路滤波\thuan lu lv bo\n"
			"去块滤波\tqu kuai lv bo\n"
			"自适应滤波\tzi shi ying lv bo\n"
			"扫描\tsao miao\n"
			"交错\tjiao cuo\n"
			"逐行\tzhu xing\n"
			"图像处理\ttu xiang chu li\n"
			"图像增强\ttu xiang zeng qiang\n"
			"图像复原\ttu xiang fu yuan\n"
			"视频处理\tshi pin chu li\n"
			"视频采集\tshi pin cai ji\n"
			"视频渲染\tshi pin xuan ran\n"
			"视频显示\tshi pin xian shi\n"
			"视频会议\tshi pin hui yi\n"
			"流媒体\tliu mei ti\n"
			"直播\tzhi bo\n"
			"点播\tdian bo\n"
			"摄像头\tshe xiang tou\n"
			"图像传感器\ttu xiang chuan gan qi\n"
			"显示接口\txian shi jie kou\n"
			"高清\tgao qing\n"
			"超高清\tchao gao qing\n"
			"高动态范围\tgao dong tai fan wei\n"
			"宽色域\tkuan se yu\n"
			"视频质量评价\tshi pin zhi liang ping jia\n"
			"峰值信噪比\tfeng zhi xin zao bi\n"
			"结构相似性\tjie gou xiang si xing\n"
			"重编码\tchong bian ma\n"
			"视频\tshi pin\n"
			"编码\tbian ma\n"
			"解码\tjie ma\n"
			"图像\ttu xiang\n";
		int checked = 0;
		for (const QByteArray &line : rows.split('\n')) {
			if (line.isEmpty()) continue;
			const QList<QByteArray> fields = line.split('\t');
			QCOMPARE(fields.size(), 2);
			const QString word = QString::fromUtf8(fields.at(0));
			const QString pinyin = QString::fromUtf8(fields.at(1));
			QString key = pinyin;
			key.remove(QLatin1Char(' '));
			const auto candidates = m_engine.lookupSegments(key, 60);
			QVERIFY2(!candidates.isEmpty(), qPrintable(key));
			QCOMPARE(candidates.first().word, word);
			QCOMPARE(candidates.first().pinyin, pinyin);
			QCOMPARE(candidates.first().kind, PinyinEngine::Plain);
			QCOMPARE(candidates.first().frequency, 20000);
			++checked;
		}
		QCOMPARE(checked, 72);
		const auto frame = findWord(m_engine.lookupSegments(QStringLiteral("zhen"), 60), QStringLiteral("帧"));
		QVERIFY(!frame.word.isEmpty());
		QVERIFY(frame.frequency < 20000);
		const auto field = findWord(m_engine.lookupSegments(QStringLiteral("chang"), 60), QStringLiteral("场"));
		QVERIFY(!field.word.isEmpty());
		QVERIFY(field.frequency < 20000);
	}

	void weakExactWordDoesNotBlockSentenceComposition() {
		QTemporaryDir dir;
		const QString path = dir.filePath(QStringLiteral("weak-exact.tsv"));
		QVERIFY(writeMini(path, QByteArray("示例复位\tshi li fu wei\t1\n")));
		PinyinEngine engine;
		QString error;
		QVERIFY2(engine.loadDictionaryUncached(path, &error), qPrintable(error));
		const QString raw = QStringLiteral("shilifuwei");
		QVERIFY(!engine.hasStrongExactWord(raw));
		const auto rows = engine.lookupSentence(raw);
		QVERIFY2(!rows.isEmpty(), "权重 1 的弱整词不应阻断整句组合");
		bool hasFullSentence = false;
		for (const auto &row : rows) {
			if (row.kind == PinyinEngine::Sentence && row.consumed == raw.size()) {
				hasFullSentence = true;
				break;
			}
		}
		QVERIFY(hasFullSentence);
		const auto weakExact = findWord(engine.lookupSegments(raw, 60), QStringLiteral("示例复位"));
		QCOMPARE(weakExact.kind, PinyinEngine::Plain);
		QCOMPARE(weakExact.frequency, 1);
		QVERIFY(engine.hasStrongExactWord(QStringLiteral("fuwei")));
		QVERIFY(engine.lookupSentence(QStringLiteral("fuwei")).isEmpty());
	}

	void prefixCacheDoesNotShrinkLargerQueries() {
		const auto small = m_engine.lookup(QStringLiteral("sh"), 3);
		const auto larger = m_engine.lookup(QStringLiteral("sh"), 60);
		QVERIFY(small.size() <= 3);
		QVERIFY(larger.size() >= small.size());
		QVERIFY(larger.size() > 3);
	}

	void indexedLookupHasBoundedLatency() {
		QElapsedTimer timer;
		timer.start();
		for (int i = 0; i < 200; ++i) {
			m_engine.lookup(QStringLiteral("shi"), 60);
			m_engine.lookup(QStringLiteral("xin"), 60);
			m_engine.lookup(QStringLiteral("shipin"), 60);
		}
		const qint64 elapsed = timer.elapsed();
		fprintf(stderr, "TIMING pinyin-lookup 600=%lldms\n", static_cast<long long>(elapsed));
		QVERIFY(elapsed < 5000);
	}

	void appendDictionaryAddsUserEntries() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString path = dir.filePath(QStringLiteral("user.tsv"));
		QFile file(path);
		QVERIFY(file.open(QIODevice::WriteOnly));
		file.write("# user\n");
		file.write("自定义词汇\tzi ding yi ci hui\t500\n");
		file.close();

		PinyinEngine engine;
		QString error;
		QVERIFY2(engine.loadDictionary(ResourcePaths::pinyinDictionaryFile(), &error), qPrintable(error));
		const int before = engine.entryCount();
		QVERIFY2(engine.appendDictionary(path, &error), qPrintable(error));
		QCOMPARE(engine.entryCount(), before + 1);
		QVERIFY(engine.containsWord(QStringLiteral("自定义词汇"), QStringLiteral("zi ding yi ci hui")));
		const QString leakedCache = dir.filePath(QStringLiteral("must-not-save.index"));
		QVERIFY(!engine.saveIndexCache(leakedCache, &error));
		QVERIFY(!QFile::exists(leakedCache));
	}

	void segmentsWithoutWholeWordAndImmediateLearning() {
		QTemporaryDir dir;
		const QString path = dir.filePath(QStringLiteral("mini.tsv"));
		QVERIFY(writeMini(path));
		PinyinEngine engine;
		QVERIFY(engine.loadDictionary(path));
		svedit::PinyinUserStore store;
		QVERIFY(store.load(dir.filePath(QStringLiteral("pinyin_learning.json"))));
		engine.setUserStore(&store);
		QCOMPARE(engine.userStore(), &store);
		const QString raw = QStringLiteral("fuweishifangchuangkou");
		QVERIFY(engine.lookup(raw).isEmpty());
		QVector<PinyinEngine::Candidate> selected;
		QString remaining = raw;
		for (const auto &word : {QStringLiteral("复位"), QStringLiteral("释放"), QStringLiteral("窗口")}) {
			const auto rows = engine.lookupSegments(remaining);
			QVERIFY(!rows.isEmpty());
			QCOMPARE(rows.first().word, word);
			const auto candidate = findWord(rows, word);
			QVERIFY(candidate.consumed > 0);
			selected.append(candidate);
			remaining.remove(0, candidate.consumed);
		}
		QVERIFY(remaining.isEmpty());
		const int baseCount = engine.entryCount();
		engine.recordSelection(selected);
		QCOMPARE(engine.entryCount(), baseCount);
		const auto learned = findWord(engine.lookupSegments(raw), QStringLiteral("复位释放窗口"));
		QVERIFY(learned.userWord);
		QCOMPARE(learned.pinyin, QStringLiteral("fu wei shi fang chuang kou"));
		QCOMPARE(learned.consumed, int(raw.size()));
		QVERIFY(!findWord(engine.lookup(raw), learned.word).word.isEmpty());
		QVERIFY(store.flush());
	}

	void explicitBoundariesAndOriginalConsumption() {
		QTemporaryDir dir;
		const QString path = dir.filePath(QStringLiteral("mini.tsv"));
		QVERIFY(writeMini(path));
		PinyinEngine engine;
		QVERIFY(engine.loadDictionary(path));
		const auto unseparated = engine.lookupSegments(QStringLiteral("xian"));
		QVERIFY(!findWord(unseparated, QStringLiteral("西安")).word.isEmpty());
		QVERIFY(!findWord(unseparated, QStringLiteral("先")).word.isEmpty());
		const auto separated = engine.lookupSegments(QStringLiteral("xi'an"));
		QVERIFY(findWord(separated, QStringLiteral("先")).word.isEmpty());
		QCOMPARE(separated.first().word, QStringLiteral("西安"));
		QCOMPARE(separated.first().consumed, 5);
		QVERIFY(findWord(engine.lookup(QStringLiteral("xi an")), QStringLiteral("先")).word.isEmpty());
		const QString raw = QStringLiteral("  fu'wei  shi'fang chuang'kou");
		const auto first = findWord(engine.lookupSegments(raw), QStringLiteral("复位"));
		QCOMPARE(first.consumed, 10);
		const QString rest = raw.mid(first.consumed);
		QCOMPARE(rest, QStringLiteral("shi'fang chuang'kou"));
		QCOMPARE(engine.lookupSegments(rest).first().word, QStringLiteral("释放"));
		QVERIFY(findWord(engine.lookupSegments(QStringLiteral("x'ian")), QStringLiteral("先")).word.isEmpty());
		QVERIFY(findWord(engine.lookupSegments(QStringLiteral("xi'")), QStringLiteral("先")).word.isEmpty());
	}

	void incompleteSuffixNeverSwallowsFollowingInput() {
		QTemporaryDir dir;
		const QString path = dir.filePath(QStringLiteral("mini.tsv"));
		QVERIFY(writeMini(path));
		PinyinEngine engine;
		QVERIFY(engine.loadDictionary(path));
		const auto rows = engine.lookupSegments(QStringLiteral("fuweishifangqqq"));
		QCOMPARE(rows.first().word, QStringLiteral("复位"));
		QCOMPARE(rows.first().consumed, 5);
		QVERIFY(findWord(engine.lookupSegments(QStringLiteral("fuwshifang")), QStringLiteral("复位")).word.isEmpty());
		const auto partial = findWord(engine.lookupSegments(QStringLiteral("fuw")), QStringLiteral("复位"));
		QCOMPARE(partial.consumed, 3);
		QCOMPARE(partial.pinyin, QStringLiteral("fu wei"));
		// 已输入完整音节时仍可做整词补全，但只消费用户实际输入的 2 个字符。
		const auto boundaryCompletion = findWord(engine.lookupSegments(QStringLiteral("fu")), QStringLiteral("复位"));
		QVERIFY(!boundaryCompletion.word.isEmpty());
		QCOMPARE(boundaryCompletion.consumed, 2);
		QCOMPARE(engine.lookupSegments(QStringLiteral("fuxxxxx")).first().word, QStringLiteral("复"));
	}

	void singleCharacterFallbackSurvivesLimit() {
		QTemporaryDir dir;
		const QString path = dir.filePath(QStringLiteral("mini.tsv"));
		QVERIFY(writeMini(path, "复位释放\tfu wei shi fang\t1000\n复位释放窗\tfu wei shi fang chuang\t2000\n"));
		PinyinEngine engine;
		QVERIFY(engine.loadDictionary(path));
		const auto rows = engine.lookupSegments(QStringLiteral("fuweishifangchuangkou"), 2);
		QCOMPARE(rows.size(), 2);
		QCOMPARE(rows.first().word, QStringLiteral("复位释放窗"));
		QCOMPARE(rows.last().word, QStringLiteral("复"));
		const auto exact = engine.lookupSegments(QStringLiteral("fuwei"), 1);
		QCOMPARE(exact.first().word, QStringLiteral("复位"));
	}

	void cachedCompletionsKeepLowFrequencySingleCharacter() {
		QTemporaryDir dir;
		const QString path = dir.filePath(QStringLiteral("mini.tsv"));
		QFile file(path);
		QVERIFY(file.open(QIODevice::WriteOnly));
		for (int i = 0; i < 300; ++i) {
			const QString word = QString(QChar(0x4e00 + i)) + QStringLiteral("安");
			file.write(word.toUtf8() + "\txi an\t5000\n");
		}
		file.write("先\txian\t1\n");
		file.close();
		PinyinEngine engine;
		QVERIFY(engine.loadDictionary(path));
		for (int limit : {3, 60, 200}) {
			const auto rows = engine.lookupSegments(QStringLiteral("xia"), limit);
			QCOMPARE(rows.size(), limit);
			QVERIFY(!findWord(rows, QStringLiteral("先")).word.isEmpty());
		}
	}

	void distinctSyllableReadingsOfSameWordArePreserved() {
		QTemporaryDir dir;
		const QString path = dir.filePath(QStringLiteral("mini.tsv"));
		QVERIFY(writeMini(path, "方案\tfang an\t800\n方案\tfan gan\t700\n"));
		PinyinEngine engine;
		QVERIFY(engine.loadDictionary(path));
		QStringList pinyin;
		for (const auto &candidate : engine.lookupSegments(QStringLiteral("fangan")))
			if (candidate.word == QStringLiteral("方案")) pinyin.append(candidate.pinyin);
		QCOMPARE(pinyin.size(), 2);
		QVERIFY(pinyin.contains(QStringLiteral("fang an")));
		QVERIFY(pinyin.contains(QStringLiteral("fan gan")));
		int legacyCount = 0;
		for (const auto &candidate : engine.lookup(QStringLiteral("fangan")))
			if (candidate.word == QStringLiteral("方案")) ++legacyCount;
		QCOMPARE(legacyCount, 1);
	}

	void ambiguousReadingsAreNotGreedy() {
		QTemporaryDir dir;
		const QString path = dir.filePath(QStringLiteral("mini.tsv"));
		QVERIFY(writeMini(path, "方案\tfang an\t800\n反感\tfan gan\t900\n"));
		PinyinEngine engine;
		QVERIFY(engine.loadDictionary(path));
		const auto rows = engine.lookupSegments(QStringLiteral("fanganshifang"));
		QVERIFY(!findWord(rows, QStringLiteral("方案")).word.isEmpty());
		QVERIFY(!findWord(rows, QStringLiteral("反感")).word.isEmpty());
		QCOMPARE(findWord(rows, QStringLiteral("方案")).pinyin, QStringLiteral("fang an"));
		QVERIFY(findWord(engine.lookupSegments(QStringLiteral("fang'anshi")), QStringLiteral("反感")).word.isEmpty());
	}

	void disabledLearningAndModerateRanking() {
		QTemporaryDir dir;
		const QString path = dir.filePath(QStringLiteral("mini.tsv"));
		QVERIFY(writeMini(path));
		PinyinEngine engine;
		QVERIFY(engine.loadDictionary(path));
		svedit::PinyinUserStore store;
		engine.setUserStore(&store);
		const auto rare = findWord(engine.lookupSegments(QStringLiteral("shili")), QStringLiteral("失礼"));
		engine.recordSelection({rare});
		QCOMPARE(engine.lookup(QStringLiteral("shili")).first().word, QStringLiteral("示例"));
		const auto selected = findWord(engine.lookupSegments(QStringLiteral("shili")), QStringLiteral("实例"));
		for (int i = 0; i < 10; ++i) engine.recordSelection({selected});
		QCOMPARE(engine.lookup(QStringLiteral("shili")).first().word, QStringLiteral("实例"));
		store.setLearningEnabled(false);
		const int before = store.entries().size();
		engine.recordSelection({findWord(engine.lookupSegments(QStringLiteral("fuwei")), QStringLiteral("复位"))});
		QCOMPARE(store.entries().size(), before);
		QCOMPARE(engine.lookup(QStringLiteral("shili")).first().word, QStringLiteral("实例"));
		engine.setUserStore(nullptr);
		QCOMPARE(engine.lookup(QStringLiteral("shili")).first().word, QStringLiteral("示例"));
	}

	void combinationsValidateLengthsAndSelectedPronunciation() {
		PinyinEngine engine;
		svedit::PinyinUserStore store;
		engine.setUserStore(&store);
		const PinyinEngine::Candidate fu{QStringLiteral("复"), QStringLiteral("fu"), 1, QStringLiteral("fu"), 2};
		const PinyinEngine::Candidate hang{QStringLiteral("行"), QStringLiteral("hang"), 1, QStringLiteral("hang"), 4};
		const PinyinEngine::Candidate xing{QStringLiteral("行"), QStringLiteral("xing"), 1, QStringLiteral("xing"), 4};
		engine.recordSelection({fu, hang});
		engine.recordSelection({fu, xing});
		QCOMPARE(engine.lookupSegments(QStringLiteral("fuhang")).first().pinyin, QStringLiteral("fu hang"));
		QCOMPARE(engine.lookupSegments(QStringLiteral("fuxing")).first().pinyin, QStringLiteral("fu xing"));
		QVERIFY(engine.containsWord(QStringLiteral("复行"), QStringLiteral("fu hang")));
		QVector<PinyinEngine::Candidate> twelve(12, fu);
		engine.recordSelection(twelve);
		QVERIFY(engine.containsWord(QString(12, QChar(0x590d)), QStringList{QStringLiteral("fu"), QStringLiteral("fu"), QStringLiteral("fu"), QStringLiteral("fu"), QStringLiteral("fu"), QStringLiteral("fu"), QStringLiteral("fu"), QStringLiteral("fu"), QStringLiteral("fu"), QStringLiteral("fu"), QStringLiteral("fu"), QStringLiteral("fu")}.join(QLatin1Char(' '))));
		QVector<PinyinEngine::Candidate> thirteen(13, fu);
		engine.recordSelection(thirteen);
		for (const auto &entry : store.entries()) QVERIFY(entry.word.toUcs4().size() <= 12);
		const int before = store.entries().size();
		PinyinEngine::Candidate bad = fu;
		bad.word = QStringLiteral("复A");
		engine.recordSelection({fu, bad});
		bad = fu;
		bad.consumed = 0;
		engine.recordSelection({fu, bad});
		bad = fu;
		bad.pinyin = QStringLiteral("f");
		engine.recordSelection({fu, bad});
		QCOMPARE(store.entries().size(), before);
		for (const auto &entry : store.entries()) if (entry.word == QStringLiteral("复")) QVERIFY(!entry.userWord);
	}

	void ucs4AndStoreLifetime() {
		PinyinEngine engine;
		auto *store = new svedit::PinyinUserStore;
		engine.setUserStore(store);
		const QString supplementary = QString::fromUtf8("𠀀");
		const PinyinEngine::Candidate first{supplementary, QStringLiteral("he"), 1, QStringLiteral("he"), 2};
		const PinyinEngine::Candidate second{QStringLiteral("复"), QStringLiteral("fu"), 1, QStringLiteral("fu"), 2};
		engine.recordSelection({first, second});
		QVERIFY(engine.containsWord(supplementary + QStringLiteral("复"), QStringLiteral("he fu")));
		QVERIFY(engine.isReady());
		delete store;
		QVERIFY(!engine.userStore());
		QVERIFY(!engine.isReady());
	}

	void longInputIsBoundedWithoutTruncatingConsumption() {
		QTemporaryDir dir;
		const QString path = dir.filePath(QStringLiteral("mini.tsv"));
		QVERIFY(writeMini(path));
		PinyinEngine engine;
		QVERIFY(engine.loadDictionary(path));
		const QString raw = QStringLiteral("fuwei") + QString(1000000, QLatin1Char('s'));
		QElapsedTimer timer;
		timer.start();
		for (int i = 0; i < 30; ++i) {
			const auto rows = engine.lookupSegments(raw);
			QCOMPARE(rows.first().word, QStringLiteral("复位"));
			QCOMPARE(rows.first().consumed, 5);
			QCOMPARE(raw.mid(rows.first().consumed).size(), qsizetype(1000000));
		}
		QVERIFY(timer.elapsed() < 2000);
		QVERIFY(engine.lookup(raw).isEmpty());
	}

	void evaluationSetCoversOrdinaryAndEdaCompositions() {
		QTemporaryDir dir;
		PinyinEngine engine;
		QString error;
		QVERIFY2(engine.loadDictionary(ResourcePaths::pinyinDictionaryFile(), &error), qPrintable(error));
		svedit::PinyinUserStore store;
		QVERIFY(store.load(dir.filePath(QStringLiteral("pinyin_learning.json"))));
		engine.setUserStore(&store);
		struct Case {
			QString word;
			QStringList parts;
			QStringList pinyin;
		};
		const QVector<Case> cases = {
			{QStringLiteral("中文输入法"),
				{QStringLiteral("中文"), QStringLiteral("输入法")},
				{QStringLiteral("zhong wen"), QStringLiteral("shu ru fa")}},
			{QStringLiteral("测试数据文件"),
				{QStringLiteral("测试"), QStringLiteral("数据"), QStringLiteral("文件")},
				{QStringLiteral("ce shi"), QStringLiteral("shu ju"), QStringLiteral("wen jian")}},
			{QStringLiteral("时序约束"),
				{QStringLiteral("时序"), QStringLiteral("约束")},
				{QStringLiteral("shi xu"), QStringLiteral("yue shu")}},
			{QStringLiteral("检查时钟约束"),
				{QStringLiteral("检查"), QStringLiteral("时钟"), QStringLiteral("约束")},
				{QStringLiteral("jian cha"), QStringLiteral("shi zhong"), QStringLiteral("yue shu")}},
		};
		int initiallyWhole = 0;
		for (const Case &item : cases) {
			QString raw = item.pinyin.join(QString());
			raw.remove(QLatin1Char(' '));
			QCOMPARE(findWord(engine.lookupSegments(raw), item.word).word.isEmpty(),
				item.word != QStringLiteral("中文输入法"));
			if (!findWord(engine.lookupSegments(raw), item.word).word.isEmpty())
				++initiallyWhole;
			QString remaining = raw;
			QVector<PinyinEngine::Candidate> selected;
			for (int i = 0; i < item.parts.size(); ++i) {
				const auto rows = engine.lookupSegments(remaining);
				const auto candidate = findWord(rows, item.parts.at(i));
				QVERIFY2(!candidate.word.isEmpty(), qPrintable(item.parts.at(i)));
				QVERIFY2(candidate.consumed > 0, qPrintable(item.parts.at(i)));
				QCOMPARE(candidate.pinyin, item.pinyin.at(i));
				selected.append(candidate);
				remaining.remove(0, candidate.consumed);
			}
			QVERIFY(remaining.isEmpty());
			engine.recordSelection(selected);
			const auto learned = findWord(engine.lookupSegments(raw), item.word);
			QVERIFY2(!learned.word.isEmpty(), qPrintable(item.word));
			QCOMPARE(learned.pinyin, item.pinyin.join(QLatin1Char(' ')));
			QCOMPARE(engine.lookupSegments(raw).first().word, item.word);
		}
		QCOMPARE(initiallyWhole, 1);
		QElapsedTimer timer;
		timer.start();
		for (int i = 0; i < 200; ++i)
			QCOMPARE(engine.lookupSegments(QStringLiteral("jianchashizhongyueshu"), 60).first().word,
				QStringLiteral("检查时钟约束"));
		qInfo("EVAL pinyin cases=%d initially-whole=%d learned-lookup-200=%lldms",
			int(cases.size()), initiallyWhole, static_cast<long long>(timer.elapsed()));
		QVERIFY(timer.elapsed() < 5000);
	}

	void sentenceCompositionHonoursBoundariesAndLearning() {
		QTemporaryDir dir;
		const QString path = dir.filePath(QStringLiteral("mini.tsv"));
		QVERIFY(writeMini(path));
		PinyinEngine engine;
		QVERIFY(engine.loadDictionary(path));
		svedit::PinyinUserStore store;
		QVERIFY(store.load(dir.filePath(QStringLiteral("pinyin_learning.json"))));
		engine.setUserStore(&store);
		const QString raw = QStringLiteral("fuweishifangchuangkou");
		const auto rows = engine.lookupSentence(raw);
		QVERIFY2(!rows.isEmpty(), "缺少整词时应生成整句候选");
		const auto sentence = findWord(rows, QStringLiteral("复位释放窗口"));
		QVERIFY2(!sentence.word.isEmpty(), qPrintable(rows.first().word));
		QCOMPARE(sentence.kind, PinyinEngine::Sentence);
		QCOMPARE(sentence.consumed, int(raw.size()));
		QCOMPARE(sentence.pinyin, QStringLiteral("fu wei shi fang chuang kou"));
		QVERIFY(!sentence.pieces.isEmpty());
		QVERIFY(engine.lookupSentence(QStringLiteral("fuwei")).isEmpty());
		QVERIFY(!findWord(engine.lookupSentence(QStringLiteral("fu'weishifangchuangkou")),
			QStringLiteral("复位释放窗口")).word.isEmpty());
		QVERIFY(findWord(engine.lookupSentence(QStringLiteral("f'uwei")), QStringLiteral("复位")).word.isEmpty());
		engine.recordSelection({sentence});
		QVERIFY(engine.hasStrongExactWord(raw));
		QVERIFY(engine.lookupSentence(raw).isEmpty());
		QCOMPARE(engine.lookupSegments(raw).first().word, QStringLiteral("复位释放窗口"));
		QVERIFY(findWord(engine.lookupSegments(raw), QStringLiteral("复位释放窗口")).userWord);
		QVERIFY(store.flush());
	}

	void sentenceEvaluationCoversOrdinaryAndEdaPhrases() {
		QTemporaryDir dir;
		PinyinEngine engine;
		QString error;
		QVERIFY2(engine.loadDictionary(ResourcePaths::pinyinDictionaryFile(), &error), qPrintable(error));
		svedit::PinyinUserStore store;
		QVERIFY(store.load(dir.filePath(QStringLiteral("pinyin_learning.json"))));
		engine.setUserStore(&store);
		struct Case {
			QString raw;
			QString word;
		};
		const QVector<Case> cases = {
			{QStringLiteral("jianchashizhongyueshu"), QStringLiteral("检查时钟约束")},
			{QStringLiteral("shixuyueshu"), QStringLiteral("时序约束")},
			{QStringLiteral("ceshishujuwenjian"), QStringLiteral("测试数据文件")},
			{QStringLiteral("ceshiwenjian"), QStringLiteral("测试文件")},
		};
		int top1 = 0;
		int segmentedSelections = 0;
		for (const Case &item : cases) {
			const auto rows = engine.lookupSentence(item.raw);
			QVERIFY2(!rows.isEmpty(), qPrintable(item.raw));
			QCOMPARE(rows.first().word, item.word);
			QCOMPARE(rows.first().consumed, int(item.raw.size()));
			if (rows.first().word == item.word) ++top1;
			segmentedSelections += rows.first().pieces.size();
		}
		qInfo("EVAL sentence cases=%d top1=%d sentence-selections=%d segmented-selections=%d",
			int(cases.size()), top1, int(cases.size()), segmentedSelections);
		QVERIFY(engine.lookupSentence(QStringLiteral("zhongwenshurufa")).isEmpty());
		QCOMPARE(engine.lookupSegments(QStringLiteral("zhongwenshurufa")).first().word,
			QStringLiteral("中文输入法"));
		QElapsedTimer timer;
		timer.start();
		for (int i = 0; i < 100; ++i)
			engine.lookupSentence(QStringLiteral("jianchashizhongyueshu"));
		qInfo("TIMING pinyin-sentence 100=%lldms", static_cast<long long>(timer.elapsed()));
		QVERIFY(timer.elapsed() < 5000);
		QVERIFY(engine.lookupSentence(QString(96, QLatin1Char('a'))).isEmpty());
	}

	void shorthandAndAdjacentCorrectionStayBounded() {
		PinyinEngine engine;
		QString error;
		QVERIFY2(engine.loadDictionary(ResourcePaths::pinyinDictionaryFile(), &error), qPrintable(error));
		const auto pure = engine.lookupShorthand(QStringLiteral("sj"), 6);
		const auto time = findWord(pure, QStringLiteral("时间"));
		QVERIFY2(!time.word.isEmpty(), "sj 应能命中时间");
		QCOMPARE(time.kind, PinyinEngine::Shorthand);
		QCOMPARE(time.pinyin, QStringLiteral("shi jian"));
		QCOMPARE(time.consumed, 2);
		const auto mixed = engine.lookupShorthand(QStringLiteral("shizhongys"), 6);
		const auto clock = findWord(mixed, QStringLiteral("时钟约束"));
		QVERIFY2(!clock.word.isEmpty(), "shizhongys 应能命中时钟约束");
		QCOMPARE(clock.kind, PinyinEngine::Shorthand);
		QCOMPARE(clock.pinyin, QStringLiteral("shi zhong yue shu"));
		QCOMPARE(clock.consumed, 10);
		// 正常全拼前缀与完整词不叠加简拼，避免首选顺序回归。
		QVERIFY(engine.lookupShorthand(QStringLiteral("sh")).isEmpty());
		QVERIFY(engine.lookupShorthand(QStringLiteral("zhongwenshurufa")).isEmpty());

		const auto corrected = engine.lookupCorrected(QStringLiteral("zhongwne"), 6);
		const auto chinese = findWord(corrected, QStringLiteral("中文"));
		QVERIFY2(!chinese.word.isEmpty(), "zhongwne 应能纠正为中文");
		QCOMPARE(chinese.kind, PinyinEngine::Corrected);
		QCOMPARE(chinese.correction, QStringLiteral("zhongwen"));
		QCOMPARE(chinese.consumed, 8);
		QVERIFY(engine.lookupCorrected(QStringLiteral("sh"), 6).isEmpty());
		QElapsedTimer timer;
		timer.start();
		for (int i = 0; i < 50; ++i) {
			engine.lookupShorthand(QStringLiteral("shizhongys"), 6);
			engine.lookupCorrected(QStringLiteral("zhongwne"), 6);
		}
		qInfo("TIMING pinyin-shorthand-correct 50=%lldms", static_cast<long long>(timer.elapsed()));
		QVERIFY(timer.elapsed() < 5000);
	}

	void fuzzySoundsAreOptInAndWholeWordOnly() {
		PinyinEngine engine;
		QString error;
		QVERIFY2(engine.loadDictionary(ResourcePaths::pinyinDictionaryFile(), &error), qPrintable(error));
		QVERIFY(engine.lookupFuzzy(QStringLiteral("zongwenshurufa"), 6).isEmpty());
		engine.setFuzzyEnabled(true);
		QVERIFY(engine.fuzzyEnabled());
		const auto fuzzy = engine.lookupFuzzy(QStringLiteral("zongwenshurufa"), 6);
		const auto chinese = findWord(fuzzy, QStringLiteral("中文输入法"));
		QVERIFY2(!chinese.word.isEmpty(), "zongwenshurufa 应模糊命中中文输入法");
		QCOMPARE(chinese.kind, PinyinEngine::Fuzzy);
		QCOMPARE(chinese.pinyin, QStringLiteral("zhong wen shu ru fa"));
		QCOMPARE(chinese.consumed, 14);
		QVERIFY(engine.lookupFuzzy(QStringLiteral("zhongwenshurufa"), 6).isEmpty());
		engine.setFuzzyEnabled(false);
		QVERIFY(engine.lookupFuzzy(QStringLiteral("zongwenshurufa"), 6).isEmpty());
	}

	void shortPrefixColdAndWarmSegmentQueries() {
		QElapsedTimer timer;
		timer.start();
		const auto small = m_engine.lookupSegments(QStringLiteral("s"), 3);
		const auto larger = m_engine.lookupSegments(QStringLiteral("s"), 60);
		QVERIFY(larger.size() > small.size());
		QVERIFY(larger.size() <= 60);
		for (int i = 0; i < 200; ++i) m_engine.lookupSegments(QStringLiteral("s"), 60);
		fprintf(stderr, "TIMING segment-short-prefix 202=%lldms\n", static_cast<long long>(timer.elapsed()));
		QVERIFY(timer.elapsed() < 5000);
	}
};

QTEST_GUILESS_MAIN(TestPinyinEngine)
#include "tst_pinyin_engine.moc"
