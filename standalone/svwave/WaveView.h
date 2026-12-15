#pragma once
#include <QWidget>
#include <QJsonArray>
#include <QPointer>
#include <QHash>
class QAction;
class QSplitter;
class QLabel;
class QTreeWidget;
class QTreeWidgetItem;
class QLineEdit;
class QComboBox;
class QProcess;
class QTimer;
class QListWidget;
class QScrollBar;
namespace svwave {
class Canvas;
class WaveView final : public QWidget {
	Q_OBJECT
  public:
	explicit WaveView(QWidget *parent = nullptr);
	~WaveView() override;
	void open(const QString &file);
	void addSymbol(QString name, QString source = {}, int line = -1);
	void focusSearch();
	void enableProjectBrowser();
	static bool launchNWave(QWidget *parent, const QString &path = {});
	QJsonObject layoutData() const;
	bool applyLayout(const QJsonObject &data);
	QString path() const { return file; }
	QStringList selectedNames() const;
	bool ready() const { return loaded; }
  signals:
	void browseProject();
	void initialized();
	void updated();
	void locate(QString source, int line);

  private:
	friend class Canvas;
	bool eventFilter(QObject *object, QEvent *event) override;
	void addSelected();
	struct Trace {
		QString name, group, value;
		QJsonArray points;
		int radix = 0;
		bool expanded = false;
	};
	struct DisplayRow {
		int trace;
		int bit;
	};
	QVector<DisplayRow> display;
	QHash<QString, int> widths;
	int selectedTrace() const;
	void selectTrace(int index);
	void updateMeasurement();
	void stop();
	void consume();
	void query();
	void queue();
	void resetRange();
	void zoom(double factor, double anchor = .5);
	void setRange(quint64 start, quint64 width);
	void fillTree();
	void addId(int index);
	void redraw();
	void rebuildList();
	void loadLayout();
	void saveLayout();
	void external(QString app);
	QString format(const QString &text, int mode) const;
	QString timeLabel(quint64 tick) const;
	QString file, unit;
	QStringList names, pending;
	QHash<QString, QPair<QString, int>> locations, requests;
	QHash<QString, int> byName;
	QVector<Trace> traces;
	QProcess *worker = nullptr;
	QTimer *timer;
	QLineEdit *search;
	QTreeWidget *tree;
	QListWidget *list;
	QComboBox *radix, *units, *clockSource;
	QLabel *measurement;
	QAction *projectAction;
	QSplitter *split;
	QJsonArray cycle;
	QString clockName;
	QLabel *status, *cursor;
	Canvas *canvas;
	QScrollBar *pan;
	quint64 left = 0, span = 1, total = 1, a = 0, b = 0;
	int serial = 0;
	bool loaded = false, busy = false;
};
} // namespace svwave
