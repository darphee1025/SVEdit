#pragma once
#include "settings/AppSettings.h"
#include <QWidget>

class QComboBox;
class QCheckBox;
class QDoubleSpinBox;
class QSpinBox;
class QLabel;

namespace svedit {
class FontSettingsPage final : public QWidget {
public:
	FontSettingsPage(const AppSettings &settings, QWidget *parent);
	void store(AppSettings &settings) const;
	void restore(const AppSettings &settings);
private:
	bool eventFilter(QObject *watched, QEvent *event) override;
	struct Row {
		QString key, title;
		QComboBox *chinese, *latin;
		QSpinBox *size;
	};
	void restoreRow(const Row &row, const AppSettings &settings);
	void preview(const QString &key);
	void preset(int index);
	QVector<Row> rows;
	QComboBox *base;
	QDoubleSpinBox *spacing;
	QCheckBox *workbook;
	QLabel *example, *caption;
	bool loading = true;
};
}
