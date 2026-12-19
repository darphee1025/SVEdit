#pragma once

#include <QWidget>
#include <QPointer>

class QLabel;
class QLineEdit;
class QListWidget;
class QThread;

namespace svedit {
class ProjectWaves final : public QWidget {
	Q_OBJECT
public:
	explicit ProjectWaves(QWidget *parent);
	~ProjectWaves() override;
	static QString waveDirectory(const QString &workspace);
	void scan(const QString &directory);
signals:
	void openRequested(const QString &path);
private:
	void filter();
	QString root;
	QPointer<QThread> scanThread;
	QLabel *summary;
	QLineEdit *search;
	QListWidget *files;
};
}
