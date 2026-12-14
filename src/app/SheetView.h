#pragma once
#include <QWidget>
class QLabel;
class QTabBar;
class QLineEdit;
class QTableView;
class QToolBar;
namespace svedit {
class SheetModel;
class SheetView final : public QWidget {
public:
	SheetView(QWidget *parent, QToolBar *bar);
	void load(const QByteArray &bytes, bool csv);
	void focusSearch();
	bool legacyCsv() const;

protected:
	bool eventFilter(QObject *, QEvent *) override;
private:
	void showSheet(int index);
	void search();
	void copy();
	void freeze();
	void arrange();
	void updateRows();
	SheetModel *model;
	QTableView *table;
	QTableView *frozen[3]{};
	QLineEdit *query;
	QLabel *status, *detail;
	QTabBar *tabs;
	QAction *filter, *pinRow, *pinCol, *ascending, *descending;
};
}
