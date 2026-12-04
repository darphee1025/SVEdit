#include "resources/FontPolicy.h"

#include "resources/BundledFont.h"

#include <QFontDatabase>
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
