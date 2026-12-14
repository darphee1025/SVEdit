#pragma once
#include <QJsonObject>
#include <QJsonArray>
#include <QPainterPath>
#include <QImage>
#include <QSet>
#include <QWidget>
#include <functional>
class QGraphicsView;
class QGraphicsScene;
class QComboBox;
class QToolBar;
class QLineEdit;
class QLabel;
class QMenu;
class QTableWidget;
class QUndoStack;
class QPlainTextEdit;

namespace svdiag {
struct Shape {
	QPainterPath path;
	QColor stroke, fill, ink;
	qreal width = 1;
	bool dashed = false;
	QString label, layer;
	QRectF rect;
	QFont font;
	int align = Qt::AlignCenter;
	double rotation = 0;
	QImage image;
};
struct Page {
	QString name;
	QVector<Shape> shapes;
	QMap<QString, QString> layers;
	QSet<QString> hidden;
	QRectF bounds;
	QStringList warnings;
	QColor paper = Qt::white;
	void paint(QPainter &p, const QString &layer = {}) const;
	QImage raster(int maxWidth = 4096, int maxHeight = 4096) const;
	QByteArray svg(const QByteArray &wave = {}) const;
};
QString readDiagram(const QByteArray &xml, QVector<Page> &pages);
QByteArray compressed(const QByteArray &input);
QByteArray embeddedWave(const QByteArray &input);
QByteArray png(const QImage &image, const QByteArray &wave);
QString writeFile(const QString &file, const QByteArray &data);

class Viewer : public QWidget {
	Q_OBJECT
  public:
	explicit Viewer(QWidget *parent = nullptr);
	QString load(const QByteArray &xml);
	void focusSearch();
	const Page *page() const;
	void fit();
  signals:
	void locate(const QString &label);

  private:
	void render();
	void search();
	QGraphicsScene *scene;
	QGraphicsView *view;
	QComboBox *tabs;
	QLineEdit *query;
	QLabel *status;
	QMenu *layers;
	QVector<Page> pages;
	int hit = -1;
};

struct Row {
	QString group;
	QJsonObject fields;
	QString wave() const { return fields.value("wave").toString(); }
	QString name() const { return fields.value("name").toString(); }
	QStringList labels() const;
};
struct Wave {
	QJsonObject root;
	QVector<Row> rows;
	int columns() const;
	QString parse(const QByteArray &data);
	QByteArray json() const;
	QByteArray drawio() const;
	static QMap<QString, QByteArray> examples();
	static QByteArray fromRtl(const QString &source);
};
bool editWave(QWidget *parent, QByteArray &data);
class WaveEditor : public QWidget {
	Q_OBJECT
  public:
	explicit WaveEditor(QWidget *parent = nullptr);
	QString load(const QByteArray &json);
	QByteArray bytes() const;
	bool apply();
	bool dirty() const;
	void markSaved();
	QString exportFile(const QString &path);
  signals:
	void modified();

  protected:
	bool eventFilter(QObject *, QEvent *) override;

  private:
	void showData();
	void editRow(int r);
	void cycles(bool insert);
	void change(Wave next);
	void paintCell(int r, int c);
	void editBlock(bool paste);
	void drawPreview();
	Wave wave;
	QTableWidget *grid;
	Viewer *preview;
	QPlainTextEdit *code;
	QLabel *status;
	QUndoStack *undo;
	QByteArray original;
	bool painting = false, updating = false;
	QChar brush = '1';
	Wave draft;
	int lastColumn = -1;
};
} // namespace svdiag
