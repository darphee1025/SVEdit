#include "resources/FontPolicy.h"

#include "resources/BundledFont.h"

#include "settings/AppSettings.h"

#include <QFontDatabase>
#include <QRawFont>
#include <QWidget>

namespace svedit {

QStringList fontFallbackFamilies(const QString &selectedFamily) {
	QStringList families;
	const QString selected = selectedFamily.trimmed();
	if (!selected.isEmpty())
		families.append(selected);

	const BundledFontReport &report = BundledFont::install();
	QString bundled = report.chosenFamily;
	if (bundled.isEmpty() && !report.families.isEmpty())
		bundled = report.families.first();
	if (!bundled.isEmpty()) {
		bool already = false;
		for (const QString &family : families) {
			if (family.compare(bundled, Qt::CaseInsensitive) == 0) {
				already = true;
				break;
			}
		}
		if (!already)
			families.append(bundled);
	}
	if (families.isEmpty()) {
		const QString system = QFontDatabase::systemFont(QFontDatabase::GeneralFont).family();
		if (!system.isEmpty())
			families.append(system);
	}
	return families;
}

QString availableFamily(const QString &name) {
	if (name.isEmpty())
		return {};
	QFontDatabase db;
	const auto names = db.families();
	return names.contains(name, Qt::CaseInsensitive) ? name : QString();
}

QFont areaFont(QFont base, const FontChoice &choice) {
	if (choice.size > 0)
		base.setPointSize(choice.size);
	if (choice.chinese.isEmpty() && choice.latin.isEmpty())
		return base;
	const auto bundled = BundledFont::install().chosenFamily;
	const auto latin = availableFamily(choice.latin);
	const auto han = availableFamily(choice.chinese);
	QStringList families = base.families();
	if (families.isEmpty() && !base.family().isEmpty())
		families.append(base.family());
	if (!latin.isEmpty())
		families.prepend(latin);
	if (!han.isEmpty() && han != families.value(0)) {
		// 默认文楷也含汉字。只改中文时，先用同源西文子集保留英数的字形和字宽。
		if (latin.isEmpty() && families.value(0) == bundled) {
			const auto subset = availableFamily("SVEdit Latin Mono");
			if (!subset.isEmpty())
				families.prepend(subset);
		}
		const bool bilingual = latin.isEmpty() && families.value(0) != "SVEdit Latin Mono"
			&& QRawFont::fromFont(base).supportsCharacter(0x4e2d);
		families.insert(families.isEmpty() || bilingual ? 0 : 1, han);
	}
	if (!bundled.isEmpty())
		families.append(bundled);
	families.removeDuplicates();
	base.setFamilies(families);
	return base;
}

QFont uiFontForSettings(QFont base, const AppSettings &settings) {
	if (settings.uiPointSize > 0)
		base.setPointSize(settings.uiPointSize);
	base.setFamilies(fontFallbackFamilies(settings.fontFamily));
	return areaFont(base, settings.fonts.value("ui"));
}

QFont codeFont(const AppSettings &settings) {
	QFont base;
	base.setFamilies(fontFallbackFamilies(settings.fontFamily));
	base.setPointSize(settings.pointSize);
	return areaFont(base, settings.fonts.value("code"));
}

// 状态图的排版、绘制和模块图共用同一份应用级字体，和应用主题同步切换。
static FontChoice diagramChoice;
static QMap<QFont, QFont> diagramFonts;
void setDiagramFontChoice(const FontChoice &choice) {
	diagramChoice = choice;
	diagramFonts.clear();
}

QFont diagramFont(const QFont &base) {
	if (diagramChoice.empty())
		return base;
	auto it = diagramFonts.constFind(base);
	if (it != diagramFonts.cend())
		return it.value();
	return diagramFonts.insert(base, areaFont(base, diagramChoice)).value();
}

QFont terminalFont(const QString &family) {
	QFont base = QFontDatabase::systemFont(QFontDatabase::FixedFont);
	const auto selected = family == "svedit-bundled-mono"
		? BundledFont::install().chosenFamily : family;
	if (!selected.isEmpty()) {
		base.setFamily(selected);
		base.setFamilies({selected});
	}
	return base;
}

void applyFontToWidgetTree(QWidget *root, const QFont &source) {
	if (!root)
		return;
	QList<QWidget *> widgets = root->findChildren<QWidget *>();
	widgets.prepend(root);
	for (QWidget *widget : widgets) {
		QFont font = widget->font();
		if (!source.families().isEmpty())
			font.setFamilies(source.families());
		if (source.pointSizeF() > 0)
			font.setPointSizeF(source.pointSizeF());
		widget->setFont(font);
	}
}

} // namespace svedit
