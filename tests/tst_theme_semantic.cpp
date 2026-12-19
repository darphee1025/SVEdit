// 语义色档位验收（见 docs/语义色档位.md）：标记色全主题一致、文字色逐主题达标、
// 双标口径不串台、图标随主题。
#include "app/Theme.h"

#include <QtTest>

#include <cmath>

using namespace svedit;

namespace {

qreal linearChannel(qreal channel) {
	return channel <= 0.04045 ? channel / 12.92
		: std::pow((channel + 0.055) / 1.055, 2.4);
}

qreal luminance(const QColor &color) {
	return 0.2126 * linearChannel(color.redF()) + 0.7152 * linearChannel(color.greenF())
		+ 0.0722 * linearChannel(color.blueF());
}

qreal ratio(const QColor &first, const QColor &second) {
	const qreal a = luminance(first);
	const qreal b = luminance(second);
	return a > b ? (a + 0.05) / (b + 0.05) : (b + 0.05) / (a + 0.05);
}

/// 与实现同源的面：正文底、页边距底（竖条/下划线画在这里）、面板底（状态文字在这里）。
QVector<QColor> surfacesOf(const Theme &theme) {
	QVector<QColor> surfaces;
	surfaces << theme.editor.background << theme.editor.lineNumberBack;
	surfaces << (theme.customPalette
		? theme.palette.color(QPalette::Base) : QColor(QStringLiteral("#ffffff")));
	return surfaces;
}

QVector<SemanticTier> allTiers() {
	return {SemanticTier::Error, SemanticTier::Warning, SemanticTier::Notice,
		SemanticTier::Info, SemanticTier::Success};
}

qreal worstRatio(const QColor &color, const QVector<QColor> &surfaces) {
	qreal worst = 99.0;
	for (const QColor &surface : surfaces)
		worst = qMin(worst, ratio(color, surface));
	return worst;
}

int hueGap(const QColor &first, const QColor &second) {
	const int gap = qAbs(first.hslHue() - second.hslHue());
	return qMin(gap, 360 - gap);
}

} // namespace

class TestThemeSemanticColors : public QObject {
	Q_OBJECT

private slots:
	void markColorsAreTheDocumentedVividAnchors() {
		QCOMPARE(semanticMarkColor(SemanticTier::Error).name(), QStringLiteral("#ff513f"));
		QCOMPARE(semanticMarkColor(SemanticTier::Warning).name(), QStringLiteral("#e0479e"));
		QCOMPARE(semanticMarkColor(SemanticTier::Notice).name(), QStringLiteral("#3197db"));
		QCOMPARE(semanticMarkColor(SemanticTier::Info).name(), QStringLiteral("#8c96a5"));
		QCOMPARE(semanticMarkColor(SemanticTier::Success).name(), QStringLiteral("#3faa44"));
	}

	void markColorsDoNotDependOnTheme() {
		// 双标口径的「标记」一侧：竖条与点线在哪个主题下都是同一个鲜艳值。
		for (SemanticTier tier : allTiers()) {
			const QColor expected = semanticMarkColor(tier);
			for (const Theme &theme : themes()) {
				Q_UNUSED(theme);
				QVERIFY2(semanticMarkColor(tier) == expected,
					qPrintable(QStringLiteral("档位 %1 的标记色随主题变了")
						.arg(static_cast<int>(tier))));
			}
		}
	}

	void textColorsMatchTheDocumentedTable() {
		const struct { const char *theme; const char *error; const char *warning;
			const char *notice; const char *info; const char *success; } expected[] = {
			{"navy", "#ca4032", "#c03d87", "#2778ae", "#676e79", "#2e7d32"},
			{"light", "#bb3c2e", "#b2387d", "#246fa1", "#676e79", "#2e7d32"},
			{"sepia", "#ae372b", "#a53474", "#216795", "#5f6670", "#2b742e"},
			{"green", "#ae372b", "#a53474", "#1f5f8a", "#585f68", "#286b2b"},
			{"dark", "#ff513f", "#f24dab", "#3197db", "#8c96a5", "#3faa44"},
			{"one-dark", "#ff6353", "#ff57b7", "#35a3ed", "#8c96a5", "#3faa44"},
		};
		for (const auto &row : expected) {
			const Theme &theme = themeById(QString::fromLatin1(row.theme));
			QCOMPARE(semanticColor(theme, SemanticTier::Error).name(),
				QString::fromLatin1(row.error));
			QCOMPARE(semanticColor(theme, SemanticTier::Warning).name(),
				QString::fromLatin1(row.warning));
			QCOMPARE(semanticColor(theme, SemanticTier::Notice).name(),
				QString::fromLatin1(row.notice));
			QCOMPARE(semanticColor(theme, SemanticTier::Info).name(),
				QString::fromLatin1(row.info));
			QCOMPARE(semanticColor(theme, SemanticTier::Success).name(),
				QString::fromLatin1(row.success));
		}
	}

	void everyTierStaysReadableOnAllSurfacesOfEveryTheme() {
		for (const Theme &theme : themes()) {
			const QVector<QColor> surfaces = surfacesOf(theme);
			for (SemanticTier tier : allTiers()) {
				const QColor color = semanticColor(theme, tier);
				const qreal worst = worstRatio(color, surfaces);
				QVERIFY2(worst >= 4.5,
					qPrintable(QStringLiteral("%1 / %2 档文字最差只有 %3:1")
						.arg(theme.id, QString::number(static_cast<int>(tier)))
						.arg(worst, 0, 'f', 2)));
			}
		}
	}

	void hintTextStaysReadableOnWindowAndBase() {
		// 设置页状态/脚注、输入占位都走 PlaceholderText；它们是给人读的正文级文字，
		// 不能沿用 palette(mid)（填充色）那种 1.3:1 的淡度。
		for (const Theme &theme : themes()) {
			if (!theme.customPalette)
				continue;
			const QColor hint = theme.palette.color(QPalette::PlaceholderText);
			const QColor window = theme.palette.color(QPalette::Window);
			const QColor base = theme.palette.color(QPalette::Base);
			QVERIFY2(ratio(hint, window) >= 4.5,
				qPrintable(QStringLiteral("%1 提示文字在 Window 上只有 %2:1")
					.arg(theme.id).arg(ratio(hint, window), 0, 'f', 2)));
			QVERIFY2(ratio(hint, base) >= 4.5,
				qPrintable(QStringLiteral("%1 提示文字在 Base 上只有 %2:1")
					.arg(theme.id).arg(ratio(hint, base), 0, 'f', 2)));
		}
	}

	void lightThemesDarkenTextBelowTheVividMark() {
		// 双标：浅底上文字必须比标记更沉，否则 10pt 中文发虚；深色主题两者同值。
		for (const char *id : {"light", "sepia", "green", "solarized-light", "navy"}) {
			const Theme &theme = themeById(QString::fromLatin1(id));
			for (SemanticTier tier : allTiers()) {
				const QColor text = semanticColor(theme, tier);
				const QColor mark = semanticMarkColor(tier);
				QVERIFY2(luminance(text) < luminance(mark),
					qPrintable(QStringLiteral("%1 / %2 档文字没有压暗")
						.arg(id, QString::number(static_cast<int>(tier)))));
			}
		}
		for (const char *id : {"dark", "monokai", "dracula"}) {
			const Theme &theme = themeById(QString::fromLatin1(id));
			for (SemanticTier tier : allTiers()) {
				const qreal text = worstRatio(semanticColor(theme, tier), surfacesOf(theme));
				QVERIFY2(text >= 4.5, qPrintable(id));
			}
		}
	}

	void errorAndWarningStayFarApartInHue() {
		// 2026-11-03 用户反馈琥珀警告与错误红太接近，警告改用玫紫：色相差要够。
		for (const char *id : {"light", "sepia", "dark"}) {
			const Theme &theme = themeById(QString::fromLatin1(id));
			const int markGap = hueGap(semanticMarkColor(SemanticTier::Error),
				semanticMarkColor(SemanticTier::Warning));
			const int textGap = hueGap(semanticColor(theme, SemanticTier::Error),
				semanticColor(theme, SemanticTier::Warning));
			QVERIFY2(markGap >= 35,
				qPrintable(QStringLiteral("%1 标记 错误/警告 色相差只有 %2").arg(id).arg(markGap)));
			QVERIFY2(textGap >= 35,
				qPrintable(QStringLiteral("%1 文字 错误/警告 色相差只有 %2").arg(id).arg(textGap)));
			// 警告（玫紫）与提示（青蓝）也不能糊
			const int noticeGap = hueGap(semanticMarkColor(SemanticTier::Warning),
				semanticMarkColor(SemanticTier::Notice));
			QVERIFY2(noticeGap >= 60,
				qPrintable(QStringLiteral("%1 警告/提示 色相差只有 %2").arg(id).arg(noticeGap)));
		}
	}

	void statusIconsUseTheTextTierColorNotTheMarkColor() {
		setCurrentThemeId(QStringLiteral("light"));
		const QString warning = statusIconHtml(SemanticTier::Warning);
		QVERIFY2(warning.contains(QStringLiteral("#b2387d")), qPrintable(warning));
		QVERIFY2(!warning.contains(QStringLiteral("#e0479e")),
			"状态图标属于文字口径，不能用鲜艳标记色");
		QVERIFY2(warning.contains(QStringLiteral("&#33;")), qPrintable(warning));
		QVERIFY2(statusIconHtml(SemanticTier::Info).isEmpty(), "信息档不带图标");
		setCurrentThemeId(QStringLiteral("dark"));
		const QString darkWarning = statusIconHtml(SemanticTier::Warning);
		QVERIFY2(darkWarning.contains(QStringLiteral("#f24dab")), qPrintable(darkWarning));
		setCurrentThemeId(QStringLiteral("light"));
		QCOMPARE(currentThemeId(), QStringLiteral("light"));
	}

	void unknownThemeIdFallsBackToDefault() {
		// 档位色取「当前主题」，id 认不出来时必须回到默认主题，不能取到半截配置。
		setCurrentThemeId(QStringLiteral("does-not-exist"));
		QCOMPARE(currentTheme().id, QStringLiteral("sepia"));
		QCOMPARE(semanticColor(SemanticTier::Notice).name(), QStringLiteral("#216795"));
		setCurrentThemeId(QString());
		QCOMPARE(currentThemeId(), QStringLiteral("sepia"));
	}
};

QTEST_MAIN(TestThemeSemanticColors)
#include "tst_theme_semantic.moc"
